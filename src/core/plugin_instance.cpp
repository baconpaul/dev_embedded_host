#include "plugin_instance.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

namespace deh
{

namespace
{
thread_local bool tAudioThread = false;

struct AudioThreadScope
{
    bool previous;
    AudioThreadScope() : previous(tAudioThread) { tAudioThread = true; }
    ~AudioThreadScope() { tAudioThread = previous; }
};

const char *severityName(clap_log_severity s)
{
    switch (s) {
    case CLAP_LOG_DEBUG:
        return "debug";
    case CLAP_LOG_INFO:
        return "info";
    case CLAP_LOG_WARNING:
        return "warning";
    case CLAP_LOG_ERROR:
        return "error";
    case CLAP_LOG_FATAL:
        return "fatal";
    case CLAP_LOG_HOST_MISBEHAVING:
        return "host misbehaving";
    case CLAP_LOG_PLUGIN_MISBEHAVING:
        return "plugin misbehaving";
    default:
        return "log";
    }
}
} // namespace

embedded::EmbeddedHost *embedded::embeddedHostOf(const clap_host_t *host)
{
    return &static_cast<PluginInstance *>(host->host_data)->embedded();
}

PluginInstance::PluginInstance(MainLoop &loop, embedded::Device device)
    : loop_(loop), outEvents_(&outputSink, this)
{
    host_.clap_version = CLAP_VERSION_INIT;
    host_.host_data = this;
    host_.name = "dev_embedded_host";
    host_.vendor = "dev_embedded_host";
    host_.url = "";
    host_.version = "0.1.0";
    host_.get_extension = &PluginInstance::hostGetExtension;
    host_.request_restart = [](const clap_host_t *h) { from(h)->restartRequested_ = true; };
    host_.request_process = [](const clap_host_t *h) {
        // the host always processes while active, so there is nothing to wake
    };
    host_.request_callback = [](const clap_host_t *h) { from(h)->callbackRequested_ = true; };
    embedded_ = std::make_unique<embedded::EmbeddedHost>(loop_, std::move(device));
}

PluginInstance::~PluginInstance()
{
    destroy();
}

bool PluginInstance::create(const PluginLibrary &library, const clap_plugin_descriptor_t *desc,
                            std::string &err)
{
    return create(library.factory(), desc, err);
}

bool PluginInstance::create(const clap_plugin_factory_t *factory,
                            const clap_plugin_descriptor_t *desc, std::string &err)
{
    if (plugin_) {
        err = "already created";
        return false;
    }
    if (!desc || !factory) {
        err = "no such plugin";
        return false;
    }
    embedded_->beforeCreate();
    plugin_ = factory->create_plugin(factory, &host_, desc->id);
    if (!plugin_) {
        err = std::string("create_plugin failed for ") + desc->id;
        return false;
    }
    if (!plugin_->init(plugin_)) {
        err = std::string("init failed for ") + desc->id;
        plugin_->destroy(plugin_);
        plugin_ = nullptr;
        embedded_->beforeCreate();
        return false;
    }
    initialised_ = true;

    auto ext = [this](const char *id) { return plugin_->get_extension(plugin_, id); };
    gui_ = static_cast<const clap_plugin_gui_t *>(ext(CLAP_EXT_GUI));
    params_ = static_cast<const clap_plugin_params_t *>(ext(CLAP_EXT_PARAMS));
    audioPorts_ = static_cast<const clap_plugin_audio_ports_t *>(ext(CLAP_EXT_AUDIO_PORTS));
    notePorts_ = static_cast<const clap_plugin_note_ports_t *>(ext(CLAP_EXT_NOTE_PORTS));
    remoteControls_ =
        static_cast<const clap_plugin_remote_controls_t *>(ext(CLAP_EXT_REMOTE_CONTROLS));
    if (!remoteControls_)
        remoteControls_ = static_cast<const clap_plugin_remote_controls_t *>(
            ext(CLAP_EXT_REMOTE_CONTROLS_COMPAT));
    latency_ = static_cast<const clap_plugin_latency_t *>(ext(CLAP_EXT_LATENCY));
    state_ = static_cast<const clap_plugin_state_t *>(ext(CLAP_EXT_STATE));
    presetLoad_ = static_cast<const clap_plugin_preset_load_t *>(ext(CLAP_EXT_PRESET_LOAD));
    if (!presetLoad_)
        presetLoad_ =
            static_cast<const clap_plugin_preset_load_t *>(ext(CLAP_EXT_PRESET_LOAD_COMPAT));
    timerExt_ = static_cast<const clap_plugin_timer_support_t *>(ext(CLAP_EXT_TIMER_SUPPORT));
    fdExt_ = static_cast<const clap_plugin_posix_fd_support_t *>(ext(CLAP_EXT_POSIX_FD_SUPPORT));
    refreshNoteDialect();
    embedded_->afterInit(plugin_);
    return true;
}

void PluginInstance::destroy()
{
    if (!plugin_)
        return;
    embedded_->beforeDestroy();
    if (active_)
        deactivate();
    for (auto id : timers_)
        loop_.removeTimer(id);
    timers_.clear();
    for (auto fd : fds_)
        loop_.removeFd(fd);
    fds_.clear();
    plugin_->destroy(plugin_);
    plugin_ = nullptr;
    initialised_ = false;
    gui_ = nullptr;
    params_ = nullptr;
    audioPorts_ = nullptr;
    notePorts_ = nullptr;
    remoteControls_ = nullptr;
    latency_ = nullptr;
    state_ = nullptr;
    presetLoad_ = nullptr;
    timerExt_ = nullptr;
    fdExt_ = nullptr;
    alive_ = std::make_shared<int>(0);
}

const void *PluginInstance::extension(const char *id) const
{
    return plugin_ ? plugin_->get_extension(plugin_, id) : nullptr;
}

bool PluginInstance::loadPreset(uint32_t kind, const char *location, const char *loadKey)
{
    if (!plugin_ || !presetLoad_ || !loop_.isMainThread())
        return false;
    return presetLoad_->from_location(plugin_, kind, location, loadKey);
}

void PluginInstance::refreshNoteDialect()
{
    auto d = NoteDialect::None;
    notePort_ = 0;
    if (notePorts_ && notePorts_->count(plugin_, true) > 0) {
        clap_note_port_info_t info{};
        if (notePorts_->get(plugin_, 0, true, &info))
            d = chooseNoteDialect(info.supported_dialects, info.preferred_dialect);
    }
    dialect_ = (int)d;
}

void PluginInstance::buildBuffers(uint32_t maxFrames)
{
    inPorts_.clear();
    outPorts_.clear();
    inBuffers_.clear();
    outBuffers_.clear();
    mainOut_ = -1;

    auto build = [&](bool isInput, std::vector<Port> &ports,
                     std::vector<clap_audio_buffer_t> &bufs) {
        uint32_t n = audioPorts_ ? audioPorts_->count(plugin_, isInput) : 0;
        ports.resize(n);
        bufs.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            clap_audio_port_info_t info{};
            if (!audioPorts_->get(plugin_, i, isInput, &info))
                info.channel_count = 0;
            if (!isInput && mainOut_ < 0 && (info.flags & CLAP_AUDIO_PORT_IS_MAIN))
                mainOut_ = (int)i;
            auto &p = ports[i];
            p.channels.assign(info.channel_count, std::vector<float>(maxFrames, 0.f));
            p.pointers.resize(info.channel_count);
            for (uint32_t c = 0; c < info.channel_count; ++c)
                p.pointers[c] = p.channels[c].data();
            auto &b = bufs[i];
            b = {};
            b.data32 = p.pointers.empty() ? nullptr : p.pointers.data();
            b.channel_count = info.channel_count;
        }
    };
    build(true, inPorts_, inBuffers_);
    build(false, outPorts_, outBuffers_);
    if (mainOut_ < 0 && !outPorts_.empty())
        mainOut_ = 0;
}

bool PluginInstance::activate(const AudioConfig &config, std::string &err)
{
    if (!plugin_ || active_) {
        err = plugin_ ? "already active" : "no plugin";
        return false;
    }
    if (config.sampleRate <= 0 || config.maxFrames == 0) {
        err = "bad audio config";
        return false;
    }
    maxFrames_ = config.maxFrames;
    buildBuffers(maxFrames_);
    refreshNoteDialect();
    if (!plugin_->activate(plugin_, config.sampleRate, 1, maxFrames_)) {
        err = "plugin activate failed";
        return false;
    }
    processing_ = false;
    // a sleeping device stays stopped until it resumes
    stopRequested_ = embedded_->suspended();
    startFailed_ = false;
    active_ = true;
    return true;
}

void PluginInstance::deactivate()
{
    if (!plugin_ || !active_)
        return;
    if (processing_)
        stopProcessingWithoutAudioThread();
    active_ = false;
    plugin_->deactivate(plugin_);
}

void PluginInstance::stopProcessingWithoutAudioThread()
{
    if (!processing_)
        return;
    log(CLAP_LOG_WARNING, "audio stopped before the plugin did; calling stop_processing late");
    AudioThreadScope scope;
    plugin_->stop_processing(plugin_);
    processing_ = false;
}

void PluginInstance::requestStartProcessing()
{
    stopRequested_ = false;
    startFailed_ = false;
}

void PluginInstance::suspendDevice(const std::function<void()> &pumpAudio)
{
    if (!plugin_ || embedded_->suspended())
        return;
    embedded_->suspendBegin();
    requestStopProcessing();
    if (processing_) {
        if (audioRunning_) {
            auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            while (processing_ && std::chrono::steady_clock::now() < until)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        } else if (pumpAudio) {
            pumpAudio();
        }
        stopProcessingWithoutAudioThread();
    }
    embedded_->suspendEnd();
}

void PluginInstance::resumeDevice()
{
    if (!plugin_ || !embedded_->suspended())
        return;
    embedded_->resumeBegin();
    embedded_->resumeEnd();
    // processing restarts in the next callback, with its reset
    requestStartProcessing();
}

void PluginInstance::silence(const AudioBlock &block)
{
    for (uint32_t c = 0; c < block.outputChannels; ++c)
        std::fill(block.outputs[c], block.outputs[c] + block.frames, 0.f);
}

void PluginInstance::process(const AudioBlock &block)
{
    AudioThreadScope scope;
    if (!active_) {
        silence(block);
        return;
    }
    if (stopRequested_) {
        if (processing_) {
            plugin_->stop_processing(plugin_);
            processing_ = false;
        }
        silence(block);
        return;
    }
    if (!processing_ && !startFailed_) {
        if (plugin_->start_processing(plugin_)) {
            processing_ = true;
            justStarted_ = true;
        } else {
            startFailed_ = true;
        }
    }
    if (!processing_) {
        silence(block);
        return;
    }
    for (uint32_t offset = 0; offset < block.frames; offset += maxFrames_)
        processChunk(block, offset, std::min(maxFrames_, block.frames - offset));
}

void PluginInstance::processChunk(const AudioBlock &block, uint32_t offset, uint32_t frames)
{
    inEvents_.clear();
    if (offset == 0) {
        ParamChange pc;
        while (paramIn_.pop(pc))
            pushParamEvent(inEvents_, pc);
    }
    auto dialect = noteDialect();
    ClapEventStorage storage;
    if (offset == 0) {
        MidiEvent m;
        while (midiQueue_.pop(m)) {
            m.frame = 0;
            if (midiToClap(m, notePort_, dialect, storage))
                inEvents_.push(&storage.header);
        }
    }
    if (offset == 0) {
        embedded_->audioBlockStart(inEvents_, justStarted_);
        justStarted_ = false;
    }
    for (uint32_t i = 0; i < block.midiCount; ++i) {
        auto m = block.midi[i];
        if (m.frame < offset || m.frame >= offset + frames)
            continue;
        m.frame -= offset;
        if (midiToClap(m, notePort_, dialect, storage))
            inEvents_.push(&storage.header);
    }

    for (auto &p : inPorts_)
        for (auto &c : p.channels)
            std::fill(c.begin(), c.begin() + frames, 0.f);

    clap_process_t proc{};
    proc.steady_time = steadyTime_;
    proc.frames_count = frames;
    proc.transport = nullptr;
    proc.audio_inputs = inBuffers_.empty() ? nullptr : inBuffers_.data();
    proc.audio_inputs_count = (uint32_t)inBuffers_.size();
    proc.audio_outputs = outBuffers_.empty() ? nullptr : outBuffers_.data();
    proc.audio_outputs_count = (uint32_t)outBuffers_.size();
    proc.in_events = inEvents_.clap();
    proc.out_events = outEvents_.clap();

    auto status = plugin_->process(plugin_, &proc);
    if (status == CLAP_PROCESS_ERROR)
        processErrors_.fetch_add(1, std::memory_order_relaxed);
    steadyTime_ += frames;
    flushRequested_ = false;

    const Port *main = mainOut_ >= 0 ? &outPorts_[(size_t)mainOut_] : nullptr;
    for (uint32_t c = 0; c < block.outputChannels; ++c) {
        float *dst = block.outputs[c] + offset;
        if (status == CLAP_PROCESS_ERROR || !main || main->channels.empty()) {
            std::fill(dst, dst + frames, 0.f);
            continue;
        }
        auto &src = main->channels[std::min<size_t>(c, main->channels.size() - 1)];
        std::copy(src.begin(), src.begin() + frames, dst);
    }
}

bool PluginInstance::pushParamEvent(InputEventList &list, const ParamChange &pc)
{
    clap_event_param_value_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = CLAP_EVENT_PARAM_VALUE;
    ev.param_id = pc.id;
    ev.note_id = -1;
    ev.port_index = -1;
    ev.channel = -1;
    ev.key = -1;
    ev.value = pc.value;
    return list.push(&ev.header);
}

bool PluginInstance::setParamValue(clap_id id, double value)
{
    if (!paramIn_.push({id, value}))
        return false;
    // plugins do not echo host edits, so other views hear them here
    notify([&](Observer *o) { o->paramValueChanged(id, value); });
    return true;
}

void PluginInstance::addObserver(Observer *o)
{
    if (o && std::find(observers_.begin(), observers_.end(), o) == observers_.end())
        observers_.push_back(o);
}

void PluginInstance::removeObserver(Observer *o)
{
    observers_.erase(std::remove(observers_.begin(), observers_.end(), o), observers_.end());
}

template <typename Fn> void PluginInstance::notify(Fn &&fn)
{
    // an observer may remove itself or another while being told
    auto copy = observers_;
    for (auto *o : copy)
        if (std::find(observers_.begin(), observers_.end(), o) != observers_.end())
            fn(o);
}

void PluginInstance::flushOnMain()
{
    mainEvents_.clear();
    ParamChange pc;
    while (paramIn_.pop(pc))
        pushParamEvent(mainEvents_, pc);
    OutputEventList out(&mainFlushSink, this);
    params_->flush(plugin_, mainEvents_.clap(), out.clap());
}

bool PluginInstance::outputSink(void *ctx, const clap_event_header_t *ev)
{
    auto *self = static_cast<PluginInstance *>(ctx);
    if (ev->space_id == CLAP_CORE_EVENT_SPACE_ID && ev->type == CLAP_EVENT_PARAM_VALUE) {
        auto *p = reinterpret_cast<const clap_event_param_value_t *>(ev);
        return self->paramOut_.push({p->param_id, p->value});
    }
    if (ev->space_id == embedded::kSpaceId)
        return self->embedded_->audioOutput(ev);
    return true;
}

bool PluginInstance::mainFlushSink(void *ctx, const clap_event_header_t *ev)
{
    auto *self = static_cast<PluginInstance *>(ctx);
    if (ev->space_id == CLAP_CORE_EVENT_SPACE_ID && ev->type == CLAP_EVENT_PARAM_VALUE) {
        auto *p = reinterpret_cast<const clap_event_param_value_t *>(ev);
        self->notify([&](Observer *o) { o->paramValueChanged(p->param_id, p->value); });
    }
    return true;
}

void PluginInstance::idle()
{
    if (!plugin_)
        return;
    if (callbackRequested_.exchange(false))
        plugin_->on_main_thread(plugin_);
    // flush belongs to the audio thread while active, and the audio thread always processes
    if (!active_ && params_ && (flushRequested_ || !paramIn_.empty())) {
        flushRequested_ = false;
        flushOnMain();
    }
    ParamChange pc;
    while (paramOut_.pop(pc))
        notify([&](Observer *o) { o->paramValueChanged(pc.id, pc.value); });
    embedded_->idle();
    if (restartRequested_.exchange(false)) {
        if (restartHandler_)
            restartHandler_();
        else
            log(CLAP_LOG_WARNING, "restart requested but no restart handler");
    }
}

void PluginInstance::log(clap_log_severity severity, const char *msg) const
{
    std::fprintf(stderr, "[host] %s: %s\n", severityName(severity), msg);
}

bool PluginInstance::checkMainThread(const char *what) const
{
    if (loop_.isMainThread())
        return true;
    std::fprintf(stderr, "[plugin misbehaving] %s called off the main thread\n", what);
    return false;
}

void PluginInstance::runOnMain(std::function<void()> fn)
{
    if (loop_.isMainThread()) {
        fn();
        return;
    }
    std::weak_ptr<int> alive = alive_;
    loop_.post([alive, fn = std::move(fn)] {
        if (alive.lock())
            fn();
    });
}

const void *PluginInstance::hostGetExtension(const clap_host_t *h, const char *id)
{
    static const clap_host_log_t log = {
        [](const clap_host_t *, clap_log_severity s, const char *msg) {
            std::fprintf(stderr, "[plugin] %s: %s\n", severityName(s), msg ? msg : "");
        }};

    static const clap_host_thread_check_t threadCheck = {
        [](const clap_host_t *h) { return from(h)->loop_.isMainThread(); },
        [](const clap_host_t *) { return tAudioThread; }};

    static const clap_host_params_t params = {
        [](const clap_host_t *h, clap_param_rescan_flags flags) {
            auto *self = from(h);
            if (!self->checkMainThread("params.rescan"))
                return;
            if ((flags & CLAP_PARAM_RESCAN_ALL) && self->active_)
                std::fprintf(
                    stderr, "[plugin misbehaving] params.rescan(ALL) while the plugin is active\n");
            self->notify([&](Observer *o) { o->paramsRescanned(flags); });
        },
        [](const clap_host_t *h, clap_id, clap_param_clear_flags) {
            from(h)->checkMainThread("params.clear");
        },
        [](const clap_host_t *h) {
            if (tAudioThread)
                std::fprintf(stderr,
                             "[plugin misbehaving] params.request_flush from the audio thread\n");
            from(h)->flushRequested_ = true;
        }};

    static const clap_host_state_t state = {[](const clap_host_t *h) {
        auto *self = from(h);
        self->checkMainThread("state.mark_dirty");
        self->stateDirty_ = true;
    }};

    static const clap_host_latency_t latency = {[](const clap_host_t *h) {
        auto *self = from(h);
        self->checkMainThread("latency.changed");
        self->log(CLAP_LOG_INFO, "plugin reported a latency change");
    }};

    static const clap_host_audio_ports_t audioPorts = {
        [](const clap_host_t *, uint32_t) { return true; },
        [](const clap_host_t *h, uint32_t flags) {
            auto *self = from(h);
            self->checkMainThread("audio_ports.rescan");
            // ports are read at activation, so an active plugin needs a restart
            if (self->active_)
                self->restartRequested_ = true;
        }};

    static const clap_host_note_ports_t notePorts = {
        [](const clap_host_t *) -> uint32_t {
            return CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
        },
        [](const clap_host_t *h, uint32_t) {
            auto *self = from(h);
            if (self->checkMainThread("note_ports.rescan"))
                self->refreshNoteDialect();
        }};

    static const clap_host_gui_t gui = {[](const clap_host_t *h) {
                                            auto *self = from(h);
                                            self->runOnMain([self] {
                                                if (self->guiHandler_)
                                                    self->guiHandler_->resizeHintsChanged();
                                            });
                                        },
                                        [](const clap_host_t *h, uint32_t w, uint32_t hgt) {
                                            auto *self = from(h);
                                            if (!self->guiHandler_)
                                                return false;
                                            if (self->loop_.isMainThread())
                                                return self->guiHandler_->requestResize(w, hgt);
                                            self->runOnMain([self, w, hgt] {
                                                if (self->guiHandler_)
                                                    self->guiHandler_->requestResize(w, hgt);
                                            });
                                            return true;
                                        },
                                        [](const clap_host_t *h) {
                                            auto *self = from(h);
                                            if (!self->guiHandler_)
                                                return false;
                                            if (self->loop_.isMainThread())
                                                return self->guiHandler_->requestShow();
                                            self->runOnMain([self] {
                                                if (self->guiHandler_)
                                                    self->guiHandler_->requestShow();
                                            });
                                            return true;
                                        },
                                        [](const clap_host_t *h) {
                                            auto *self = from(h);
                                            if (!self->guiHandler_)
                                                return false;
                                            if (self->loop_.isMainThread())
                                                return self->guiHandler_->requestHide();
                                            self->runOnMain([self] {
                                                if (self->guiHandler_)
                                                    self->guiHandler_->requestHide();
                                            });
                                            return true;
                                        },
                                        [](const clap_host_t *h, bool wasDestroyed) {
                                            auto *self = from(h);
                                            self->runOnMain([self, wasDestroyed] {
                                                if (self->guiHandler_)
                                                    self->guiHandler_->closed(wasDestroyed);
                                            });
                                        }};

    static const clap_host_timer_support_t timers = {
        [](const clap_host_t *h, uint32_t periodMs, clap_id *timerId) {
            auto *self = from(h);
            if (!self->checkMainThread("timer_support.register_timer") || !timerId)
                return false;
            // the callback needs its own id, which exists only once the timer is added
            auto holder = std::make_shared<clap_id>(CLAP_INVALID_ID);
            auto id = self->loop_.addTimer(periodMs, [self, holder] {
                if (self->timerExt_ && self->plugin_)
                    self->timerExt_->on_timer(self->plugin_, *holder);
            });
            *holder = id;
            *timerId = id;
            self->timers_.insert(id);
            return true;
        },
        [](const clap_host_t *h, clap_id timerId) {
            auto *self = from(h);
            if (!self->checkMainThread("timer_support.unregister_timer"))
                return false;
            if (!self->timers_.erase(timerId))
                return false;
            self->loop_.removeTimer(timerId);
            return true;
        }};

    static const clap_host_posix_fd_support_t posixFd = {
        [](const clap_host_t *h, int fd, clap_posix_fd_flags_t flags) {
            auto *self = from(h);
            if (!self->checkMainThread("posix_fd_support.register_fd"))
                return false;
            bool ok = self->loop_.addFd(fd, flags, [self, fd](uint32_t f) {
                if (self->fdExt_ && self->plugin_)
                    self->fdExt_->on_fd(self->plugin_, fd, f);
            });
            if (ok)
                self->fds_.insert(fd);
            return ok;
        },
        [](const clap_host_t *h, int fd, clap_posix_fd_flags_t flags) {
            auto *self = from(h);
            if (!self->checkMainThread("posix_fd_support.modify_fd"))
                return false;
            return self->loop_.modifyFd(fd, flags);
        },
        [](const clap_host_t *h, int fd) {
            auto *self = from(h);
            if (!self->checkMainThread("posix_fd_support.unregister_fd"))
                return false;
            self->fds_.erase(fd);
            return self->loop_.removeFd(fd);
        }};

    static const clap_host_remote_controls_t remoteControls = {
        [](const clap_host_t *h) {
            auto *self = from(h);
            if (self->checkMainThread("remote_controls.changed"))
                self->notify([](Observer *o) { o->remoteControlsChanged(); });
        },
        [](const clap_host_t *h, clap_id pageId) {
            auto *self = from(h);
            if (self->checkMainThread("remote_controls.suggest_page"))
                self->notify([&](Observer *o) { o->remoteControlsPageSuggested(pageId); });
        }};

    static const clap_host_preset_load_t presetLoad = {
        [](const clap_host_t *h, uint32_t kind, const char *location, const char *loadKey,
           int32_t osError, const char *msg) {
            auto *self = from(h);
            if (!self->checkMainThread("preset_load.on_error"))
                return;
            std::string loc = location ? location : "", key = loadKey ? loadKey : "",
                        text = msg ? msg : "";
            self->notify([&](Observer *o) { o->presetLoadFailed(kind, loc, key, osError, text); });
        },
        [](const clap_host_t *h, uint32_t kind, const char *location, const char *loadKey) {
            auto *self = from(h);
            if (!self->checkMainThread("preset_load.loaded"))
                return;
            std::string loc = location ? location : "", key = loadKey ? loadKey : "";
            self->notify([&](Observer *o) { o->presetLoaded(kind, loc, key); });
        }};

    if (!id)
        return nullptr;
    if (auto *e = from(h)->embedded_->extension(id))
        return e;
    if (!std::strcmp(id, CLAP_EXT_LOG))
        return &log;
    if (!std::strcmp(id, CLAP_EXT_THREAD_CHECK))
        return &threadCheck;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))
        return &params;
    if (!std::strcmp(id, CLAP_EXT_STATE))
        return &state;
    if (!std::strcmp(id, CLAP_EXT_LATENCY))
        return &latency;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))
        return &audioPorts;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))
        return &notePorts;
    if (!std::strcmp(id, CLAP_EXT_GUI))
        return &gui;
    if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))
        return &timers;
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT))
        return &posixFd;
    if (!std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS) ||
        !std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS_COMPAT))
        return &remoteControls;
    if (!std::strcmp(id, CLAP_EXT_PRESET_LOAD) || !std::strcmp(id, CLAP_EXT_PRESET_LOAD_COMPAT))
        return &presetLoad;
    return nullptr;
}

} // namespace deh
