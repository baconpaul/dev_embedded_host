/*
 * dev_embedded_host
 *
 * A CLAP test host for macOS and Linux, with an emulated handheld for the
 * clap.embedded-hardware extension.
 *
 * Copyright 2026, Paul Walker and Various authors, as described in the github
 * transaction log.
 *
 * This source repo is released under the MIT license.
 *
 * The source code and license are at https://github.com/baconpaul/dev_embedded_host
 */

#include "plugin_instance.h"
#include "util.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace deh
{

namespace
{
thread_local bool tAudioThread = false;

constexpr uint32_t kMaxAudioPorts = 64;
constexpr uint32_t kMaxPortChannels = 64;
constexpr uint32_t kMaxNotePorts = 64;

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

// every clap extension is a table of functions, all of them required
template <typename T> bool allFunctionsSet(const T *ext)
{
    using Fn = void (*)();
    static_assert(sizeof(T) % sizeof(Fn) == 0, "not a table of functions");
    for (size_t at = 0; at < sizeof(T); at += sizeof(Fn)) {
        Fn f;
        std::memcpy(&f, reinterpret_cast<const char *>(ext) + at, sizeof(f));
        if (!f)
            return false;
    }
    return true;
}

const char *missingFunction(const clap_plugin_t *p)
{
    if (!p->init)
        return "init";
    if (!p->destroy)
        return "destroy";
    if (!p->activate)
        return "activate";
    if (!p->deactivate)
        return "deactivate";
    if (!p->start_processing)
        return "start_processing";
    if (!p->stop_processing)
        return "stop_processing";
    if (!p->reset)
        return "reset";
    if (!p->process)
        return "process";
    if (!p->get_extension)
        return "get_extension";
    if (!p->on_main_thread)
        return "on_main_thread";
    return nullptr;
}

uint32_t queuedFrame(const MidiEvent &m, const AudioBlock &b)
{
    if (!m.hostTime || !b.midiHostTime || b.framesPerHostTick <= 0 || m.hostTime <= b.midiHostTime)
        return 0;
    double f = (double)(m.hostTime - b.midiHostTime) * b.framesPerHostTick;
    return f >= b.frames - 1 ? b.frames - 1 : (uint32_t)f;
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
    // lets a plugin whose start_processing failed ask to start again
    host_.request_process = [](const clap_host_t *h) { from(h)->startFailed_ = false; };
    host_.request_callback = [](const clap_host_t *h) { from(h)->callbackRequested_ = true; };
    embedded_ = std::make_unique<embedded::EmbeddedHost>(loop_, std::move(device));
}

PluginInstance::~PluginInstance()
{
    destroy();
    removeTimersAndFds(true);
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
    if (!desc || !desc->id || !factory || !factory->create_plugin) {
        err = "no such plugin";
        return false;
    }
    embedded_->beforeCreate();
    plugin_ = factory->create_plugin(factory, &host_, desc->id);
    if (!plugin_) {
        err = std::string("create_plugin failed for ") + desc->id;
        return false;
    }
    auto fail = [&](const std::string &why) {
        err = why + " for " + desc->id;
        if (plugin_->destroy)
            plugin_->destroy(plugin_);
        plugin_ = nullptr;
        removeTimersAndFds(true);
        embedded_->beforeCreate();
        return false;
    };
    if (auto *missing = missingFunction(plugin_))
        return fail(std::string("clap_plugin.") + missing + " is null");
    if (!plugin_->init(plugin_))
        return fail("init failed");
    queryExtensions();
    refreshNoteDialect();
    embedded_->afterInit(plugin_);
    return true;
}

template <typename T> const T *PluginInstance::findExtension(const char *id, const char *compatId)
{
    auto *e = static_cast<const T *>(plugin_->get_extension(plugin_, id));
    if (!e && compatId) {
        id = compatId;
        e = static_cast<const T *>(plugin_->get_extension(plugin_, id));
    }
    if (e && !allFunctionsSet(e)) {
        std::fprintf(stderr, "[plugin misbehaving] %s has a null function; treating it as absent\n",
                     id);
        return nullptr;
    }
    return e;
}

void PluginInstance::queryExtensions()
{
    gui_ = findExtension<clap_plugin_gui_t>(CLAP_EXT_GUI);
    params_ = findExtension<clap_plugin_params_t>(CLAP_EXT_PARAMS);
    audioPorts_ = findExtension<clap_plugin_audio_ports_t>(CLAP_EXT_AUDIO_PORTS);
    notePorts_ = findExtension<clap_plugin_note_ports_t>(CLAP_EXT_NOTE_PORTS);
    remoteControls_ = findExtension<clap_plugin_remote_controls_t>(CLAP_EXT_REMOTE_CONTROLS,
                                                                   CLAP_EXT_REMOTE_CONTROLS_COMPAT);
    latency_ = findExtension<clap_plugin_latency_t>(CLAP_EXT_LATENCY);
    state_ = findExtension<clap_plugin_state_t>(CLAP_EXT_STATE);
    presetLoad_ =
        findExtension<clap_plugin_preset_load_t>(CLAP_EXT_PRESET_LOAD, CLAP_EXT_PRESET_LOAD_COMPAT);
    timerExt_ = findExtension<clap_plugin_timer_support_t>(CLAP_EXT_TIMER_SUPPORT);
    fdExt_ = findExtension<clap_plugin_posix_fd_support_t>(CLAP_EXT_POSIX_FD_SUPPORT);
}

void PluginInstance::removeTimersAndFds(bool warn)
{
    // the callbacks hold this instance, so none may outlive the plugin
    for (auto id : timers_) {
        if (warn)
            std::fprintf(stderr, "[plugin misbehaving] timer %u still registered at destroy\n", id);
        loop_.removeTimer(id);
    }
    timers_.clear();
    for (auto fd : fds_) {
        if (warn)
            std::fprintf(stderr, "[plugin misbehaving] fd %d still registered at destroy\n", fd);
        loop_.removeFd(fd);
    }
    fds_.clear();
}

void PluginInstance::destroy()
{
    if (!plugin_)
        return;
    embedded_->beforeDestroy();
    if (active_)
        deactivate();
    plugin_->destroy(plugin_);
    plugin_ = nullptr;
    removeTimersAndFds(true);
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
    NoteRoute route;
    uint32_t n = notePorts_ ? std::min(notePorts_->count(plugin_, true), kMaxNotePorts) : 0;
    for (uint32_t i = 0; i < n; ++i) {
        clap_note_port_info_t info{};
        if (!notePorts_->get(plugin_, i, true, &info))
            continue;
        auto d = chooseNoteDialect(info.supported_dialects, info.preferred_dialect);
        if (d == NoteDialect::None)
            continue;
        route.supported = info.supported_dialects;
        route.port = (uint16_t)i;
        route.dialect = (uint8_t)d;
        break;
    }
    noteRoute_ = route;
}

bool PluginInstance::buildBuffers(uint32_t maxFrames, std::string &err)
{
    inPorts_.clear();
    outPorts_.clear();
    inBuffers_.clear();
    outBuffers_.clear();
    mainOut_ = -1;

    auto build = [&](bool isInput, std::vector<Port> &ports,
                     std::vector<clap_audio_buffer_t> &bufs) {
        const char *dir = isInput ? "input" : "output";
        uint32_t n = audioPorts_ ? audioPorts_->count(plugin_, isInput) : 0;
        if (n > kMaxAudioPorts) {
            err = "the plugin declares " + std::to_string(n) + " audio " + dir +
                  " ports; the host takes at most " + std::to_string(kMaxAudioPorts);
            return false;
        }
        ports.resize(n);
        bufs.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            clap_audio_port_info_t info{};
            if (!audioPorts_->get(plugin_, i, isInput, &info))
                info.channel_count = 0;
            if (info.channel_count > kMaxPortChannels) {
                err = "audio " + std::string(dir) + " port " + std::to_string(i) + " declares " +
                      std::to_string(info.channel_count) + " channels; the host takes at most " +
                      std::to_string(kMaxPortChannels);
                return false;
            }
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
        return true;
    };
    if (!build(true, inPorts_, inBuffers_) || !build(false, outPorts_, outBuffers_)) {
        std::fprintf(stderr, "[plugin misbehaving] %s\n", err.c_str());
        return false;
    }
    if (mainOut_ < 0 && !outPorts_.empty())
        mainOut_ = 0;
    return true;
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
    if (!buildBuffers(maxFrames_, err))
        return false;
    refreshNoteDialect();
    activating_ = true;
    bool ok = plugin_->activate(plugin_, config.sampleRate, 1, maxFrames_);
    activating_ = false;
    if (!ok) {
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
    log(CLAP_LOG_WARNING, "no audio thread called stop_processing; calling it late on main");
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
            // stop_processing must not race process, so a late stop stays with the audio thread
            if (!waitUntil([this] { return !processing_.load(); }))
                log(CLAP_LOG_WARNING, "the audio thread did not stop processing within 500 ms; "
                                      "it will when it next runs");
        } else {
            if (pumpAudio)
                pumpAudio();
            stopProcessingWithoutAudioThread();
        }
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
        flushOnAudio();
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
        flushOnAudio();
        silence(block);
        return;
    }
    if (block.frames == 0)
        return;
    takeQueuedMidi(block);
    for (uint32_t offset = 0; offset < block.frames; offset += maxFrames_)
        processChunk(block, offset, std::min(maxFrames_, block.frames - offset));
}

void PluginInstance::takeQueuedMidi(const AudioBlock &block)
{
    queuedMidiCount_ = 0;
    MidiEvent m;
    while (queuedMidiCount_ < queuedMidi_.size() && midiQueue_.pop(m)) {
        m.frame = queuedFrame(m, block);
        queuedMidi_[queuedMidiCount_++] = m;
    }
}

void PluginInstance::processChunk(const AudioBlock &block, uint32_t offset, uint32_t frames)
{
    inEvents_.clear();
    if (offset == 0)
        takeParamChanges(inEvents_);
    auto route = noteRoute_.load();
    ClapEventStorage storage;
    auto addMidi = [&](const MidiEvent *events, uint32_t count) {
        for (uint32_t i = 0; i < count; ++i) {
            auto m = events[i];
            if (m.frame < offset || m.frame >= offset + frames)
                continue;
            m.frame -= offset;
            if (midiToClap(m, route.port, (NoteDialect)route.dialect, route.supported, storage) &&
                !inEvents_.push(&storage.header))
                droppedEvents_.fetch_add(1, std::memory_order_relaxed);
        }
    };
    addMidi(queuedMidi_.data(), queuedMidiCount_);
    if (offset == 0) {
        embedded_->audioBlockStart(inEvents_, justStarted_);
        justStarted_ = false;
    }
    addMidi(block.midi, block.midiCount);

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

void PluginInstance::takeParamChanges(InputEventList &list)
{
    // what does not fit stays queued for the next block or flush
    ParamChange pc;
    while (!list.full() && paramIn_.pop(pc))
        pushParamEvent(list, pc);
}

void PluginInstance::flushOnAudio()
{
    bool requested = flushRequested_.exchange(false);
    if (!params_ || (!requested && paramIn_.empty()))
        return;
    inEvents_.clear();
    takeParamChanges(inEvents_);
    params_->flush(plugin_, inEvents_.clap(), outEvents_.clap());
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
    takeParamChanges(mainEvents_);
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
    if (ev->space_id == CLAP_CORE_EVENT_SPACE_ID && ev->type == CLAP_EVENT_PARAM_GESTURE_BEGIN) {
        auto *g = reinterpret_cast<const clap_event_param_gesture_t *>(ev);
        return self->paramOut_.push({g->param_id, 0, true});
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
    if (ev->space_id == CLAP_CORE_EVENT_SPACE_ID && ev->type == CLAP_EVENT_PARAM_GESTURE_BEGIN) {
        auto *g = reinterpret_cast<const clap_event_param_gesture_t *>(ev);
        self->notify([&](Observer *o) { o->paramGestureBegan(g->param_id); });
    }
    return true;
}

void PluginInstance::idle()
{
    if (!plugin_)
        return;
    if (callbackRequested_.exchange(false))
        plugin_->on_main_thread(plugin_);
    // while active the audio thread flushes, whether or not the plugin is processing
    if (!active_ && params_ && (flushRequested_ || !paramIn_.empty())) {
        flushRequested_ = false;
        flushOnMain();
    }
    ParamChange pc;
    while (paramOut_.pop(pc)) {
        if (pc.gestureBegin)
            notify([&](Observer *o) { o->paramGestureBegan(pc.id); });
        else
            notify([&](Observer *o) { o->paramValueChanged(pc.id, pc.value); });
    }
    embedded_->idle();
    if (auto dropped = droppedEvents_.load(); dropped != reportedDrops_) {
        std::fprintf(stderr, "[host] %u input events dropped, as the block's event list was full\n",
                     dropped - reportedDrops_);
        reportedDrops_ = dropped;
    }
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

template <typename Fn> bool PluginInstance::guiRequest(const clap_host_t *h, Fn fn)
{
    auto *self = from(h);
    if (!self->guiHandler_)
        return false;
    if (self->loop_.isMainThread())
        return fn(*self->guiHandler_);
    self->runOnMain([self, fn] {
        if (self->guiHandler_)
            fn(*self->guiHandler_);
    });
    return true;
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

    static const clap_host_state_t state = {
        [](const clap_host_t *h) { from(h)->checkMainThread("state.mark_dirty"); }};

    static const clap_host_latency_t latency = {[](const clap_host_t *h) {
        auto *self = from(h);
        if (!self->checkMainThread("latency.changed"))
            return;
        if (self->activating_)
            self->log(CLAP_LOG_INFO, "plugin reported a latency change");
        else
            std::fprintf(stderr, "[plugin misbehaving] latency.changed outside activate\n");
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

    static const clap_host_gui_t gui = {
        [](const clap_host_t *h) {
            auto *self = from(h);
            self->runOnMain([self] {
                if (self->guiHandler_)
                    self->guiHandler_->resizeHintsChanged();
            });
        },
        [](const clap_host_t *h, uint32_t w, uint32_t hgt) {
            return guiRequest(h, [w, hgt](GuiHandler &g) { return g.requestResize(w, hgt); });
        },
        [](const clap_host_t *h) {
            return guiRequest(h, [](GuiHandler &g) { return g.requestShow(); });
        },
        [](const clap_host_t *h) {
            return guiRequest(h, [](GuiHandler &g) { return g.requestHide(); });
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
#ifndef _WIN32
    // windows has no posix fds for a plugin to hand over
    if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT))
        return &posixFd;
#endif
    if (!std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS) ||
        !std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS_COMPAT))
        return &remoteControls;
    if (!std::strcmp(id, CLAP_EXT_PRESET_LOAD) || !std::strcmp(id, CLAP_EXT_PRESET_LOAD_COMPAT))
        return &presetLoad;
    return nullptr;
}

} // namespace deh
