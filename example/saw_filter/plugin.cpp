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

#include "saw_filter.h"

#include "gui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace sawfilter
{

namespace
{
const char *const kFeatures[] = {CLAP_PLUGIN_FEATURE_INSTRUMENT, CLAP_PLUGIN_FEATURE_SYNTHESIZER,
                                 CLAP_PLUGIN_FEATURE_STEREO, CLAP_PLUGIN_FEATURE_EMBEDDED_HARDWARE,
                                 nullptr};

SawFilter *self(const clap_plugin_t *p)
{
    return SawFilter::from(p);
}

void pushGesture(const clap_output_events_t *out, uint16_t type, clap_id id)
{
    clap_event_param_gesture_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = type;
    ev.param_id = id;
    out->try_push(out, &ev.header);
}

void pushValue(const clap_output_events_t *out, clap_id id, double value)
{
    clap_event_param_value_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = CLAP_EVENT_PARAM_VALUE;
    ev.param_id = id;
    ev.note_id = -1;
    ev.port_index = -1;
    ev.channel = -1;
    ev.key = -1;
    ev.value = value;
    out->try_push(out, &ev.header);
}

bool paramInfo(uint32_t index, clap_param_info_t *info)
{
    if (index >= (uint32_t)kNumParams || !info)
        return false;
    auto &p = kParams[index];
    *info = {};
    info->id = p.id;
    info->flags = CLAP_PARAM_IS_AUTOMATABLE;
    std::snprintf(info->name, sizeof(info->name), "%s", p.name);
    info->min_value = p.min;
    info->max_value = p.max;
    info->default_value = p.def;
    return true;
}

bool valueToText(clap_id id, double value, char *text, uint32_t size)
{
    if (paramIndex(id) < 0 || !text || !size)
        return false;
    std::snprintf(text, size, "%s", formatValue(id, value).c_str());
    return true;
}

bool audioPortInfo(uint32_t index, bool isInput, clap_audio_port_info_t *info)
{
    if (isInput || index != 0 || !info)
        return false;
    *info = {};
    info->id = 0;
    std::snprintf(info->name, sizeof(info->name), "Out");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
}

bool notePortInfo(uint32_t index, bool isInput, clap_note_port_info_t *info)
{
    if (!isInput || index != 0 || !info)
        return false;
    *info = {};
    info->id = 0;
    info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
    info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
    std::snprintf(info->name, sizeof(info->name), "Notes");
    return true;
}

bool remoteControlsPage(uint32_t index, clap_remote_controls_page_t *page)
{
    if (index != 0 || !page)
        return false;
    *page = {};
    std::snprintf(page->section_name, sizeof(page->section_name), "Saw Filter");
    page->page_id = 1;
    std::snprintf(page->page_name, sizeof(page->page_name), "Main");
    for (uint32_t i = 0; i < CLAP_REMOTE_CONTROLS_COUNT; ++i)
        page->param_ids[i] = i < (uint32_t)kNumParams ? kParams[i].id : CLAP_INVALID_ID;
    page->is_for_preset = false;
    return true;
}

const clap_plugin_params_t kParamsExtension = {
    [](const clap_plugin_t *) -> uint32_t { return kNumParams; },
    [](const clap_plugin_t *, uint32_t i, clap_param_info_t *info) { return paramInfo(i, info); },
    [](const clap_plugin_t *p, clap_id id, double *v) { return self(p)->paramValue(id, v); },
    [](const clap_plugin_t *, clap_id id, double v, char *text, uint32_t size) {
        return valueToText(id, v, text, size);
    },
    [](const clap_plugin_t *, clap_id id, const char *text, double *v) {
        return v && parseValue(id, text, *v);
    },
    [](const clap_plugin_t *p, const clap_input_events_t *in, const clap_output_events_t *out) {
        self(p)->flush(in, out);
    },
};

const clap_plugin_state_t kStateExtension = {
    [](const clap_plugin_t *p, const clap_ostream_t *s) { return self(p)->saveState(s); },
    [](const clap_plugin_t *p, const clap_istream_t *s) { return self(p)->loadState(s); },
};

const clap_plugin_audio_ports_t kAudioPortsExtension = {
    [](const clap_plugin_t *, bool isInput) -> uint32_t { return isInput ? 0 : 1; },
    [](const clap_plugin_t *, uint32_t i, bool isInput, clap_audio_port_info_t *info) {
        return audioPortInfo(i, isInput, info);
    },
};

const clap_plugin_note_ports_t kNotePortsExtension = {
    [](const clap_plugin_t *, bool isInput) -> uint32_t { return isInput ? 1 : 0; },
    [](const clap_plugin_t *, uint32_t i, bool isInput, clap_note_port_info_t *info) {
        return notePortInfo(i, isInput, info);
    },
};

const clap_plugin_remote_controls_t kRemoteControlsExtension = {
    [](const clap_plugin_t *) -> uint32_t { return 1; },
    [](const clap_plugin_t *, uint32_t i, clap_remote_controls_page_t *page) {
        return remoteControlsPage(i, page);
    },
};

const void *extension(const char *id)
{
    if (!id)
        return nullptr;
    if (!std::strcmp(id, CLAP_EXT_PARAMS))
        return &kParamsExtension;
    if (!std::strcmp(id, CLAP_EXT_STATE))
        return &kStateExtension;
    if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))
        return &kAudioPortsExtension;
    if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))
        return &kNotePortsExtension;
    if (!std::strcmp(id, CLAP_EXT_REMOTE_CONTROLS))
        return &kRemoteControlsExtension;
    if (!std::strcmp(id, CLAP_EXT_EMBEDDED_HARDWARE))
        return &kEmbeddedExtension;
    if (viewApi()) {
        if (!std::strcmp(id, CLAP_EXT_GUI))
            return &kGuiExtension;
        // only the x11 view lives on the host's loop
        if (!std::strcmp(viewApi(), CLAP_WINDOW_API_X11)) {
            if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))
                return &kTimerExtension;
            if (!std::strcmp(id, CLAP_EXT_POSIX_FD_SUPPORT))
                return &kFdExtension;
        }
    }
    return nullptr;
}
} // namespace

const clap_plugin_descriptor_t kDescriptor = {
    CLAP_VERSION_INIT,
    "org.dev-embedded-host.saw-filter",
    "Saw Filter",
    "dev_embedded_host",
    "",
    "",
    "",
    SAW_FILTER_VERSION,
    "Eight voice saw into a resonant low pass, with a gui and an embedded hardware side",
    kFeatures,
};

SawFilter::SawFilter(const clap_host_t *h) : host_(h)
{
    synth_.setListener(this);
    plugin_.desc = &kDescriptor;
    plugin_.plugin_data = this;
    plugin_.init = [](const clap_plugin_t *p) { return self(p)->init(); };
    plugin_.destroy = [](const clap_plugin_t *p) { delete self(p); };
    plugin_.activate = [](const clap_plugin_t *p, double sr, uint32_t, uint32_t) {
        return self(p)->activate(sr);
    };
    plugin_.deactivate = [](const clap_plugin_t *) {};
    plugin_.start_processing = [](const clap_plugin_t *) { return true; };
    plugin_.stop_processing = [](const clap_plugin_t *) {};
    plugin_.reset = [](const clap_plugin_t *p) { self(p)->reset(); };
    plugin_.process = [](const clap_plugin_t *p, const clap_process_t *proc) {
        return self(p)->process(proc);
    };
    plugin_.get_extension = [](const clap_plugin_t *, const char *id) { return extension(id); };
    plugin_.on_main_thread = [](const clap_plugin_t *p) { self(p)->onMainThread(); };
}

SawFilter::~SawFilter()
{
    // the gui ends any drag it holds, which needs the rest of us
    gui_.reset();
}

void SawFilter::log(clap_log_severity s, const char *msg) const
{
    if (hostLog_)
        hostLog_->log(host_, s, msg);
}

bool SawFilter::init()
{
    auto ext = [this](const char *id) { return host_->get_extension(host_, id); };
    hostParams_ = static_cast<const clap_host_params_t *>(ext(CLAP_EXT_PARAMS));
    hostLog_ = static_cast<const clap_host_log_t *>(ext(CLAP_EXT_LOG));
    hostTimer_ = static_cast<const clap_host_timer_support_t *>(ext(CLAP_EXT_TIMER_SUPPORT));
    hostFd_ = static_cast<const clap_host_posix_fd_support_t *>(ext(CLAP_EXT_POSIX_FD_SUPPORT));
    hardware_.init();
    return true;
}

bool SawFilter::activate(double sr)
{
    // a flush() while inactive changed the audio side's values; take them in first
    drainToMain();
    sampleRate_ = sr > 0 ? sr : 48000;
    synth_.setSampleRate(sampleRate_);
    audioValues_ = mainValues_;
    synth_.snapParams(audioValues_);
    levelState_ = 0;
    hardware_.audio().restart();
    return true;
}

void SawFilter::reset()
{
    synth_.reset();
    hardware_.audio().restart();
}

void SawFilter::requestFlush() const
{
    if (hostParams_)
        hostParams_->request_flush(host_);
}

void SawFilter::beginEdit(int index)
{
    sync_.beginGesture(index);
    requestFlush();
}

void SawFilter::edit(int index, double value)
{
    value = clampValue(index, value);
    if (value == mainValues_[(size_t)index])
        return;
    mainValues_[(size_t)index] = value;
    sync_.edit(index, value);
    requestFlush();
    valueChangedOnMain(index);
}

void SawFilter::endEdit(int index)
{
    sync_.endGesture(index);
    requestFlush();
}

void SawFilter::editOnce(int index, double value)
{
    if (clampValue(index, value) == mainValues_[(size_t)index])
        return;
    beginEdit(index);
    edit(index, value);
    endEdit(index);
}

void SawFilter::drainToMain()
{
    Values v;
    auto changed = sync_.takeHostChanges(v);
    for (int i = 0; i < kNumParams; ++i) {
        if (!(changed & (1u << i)) || mainValues_[(size_t)i] == v[(size_t)i])
            continue;
        mainValues_[(size_t)i] = v[(size_t)i];
        valueChangedOnMain(i);
    }
}

void SawFilter::valueChangedOnMain(int index)
{
    if (gui_)
        gui_->markDirty();
    hardware_.valueChanged(index);
}

void SawFilter::onMainThread()
{
    drainToMain();
    if (gui_)
        gui_->tick();
}

bool SawFilter::paramValue(clap_id id, double *value)
{
    int i = paramIndex(id);
    if (i < 0 || !value)
        return false;
    drainToMain();
    *value = mainValues_[(size_t)i];
    return true;
}

bool SawFilter::createGui()
{
    if (gui_)
        return false;
    gui_ = std::make_unique<Gui>(*this);
    return true;
}

void SawFilter::destroyGui()
{
    gui_.reset();
}

void SawFilter::drainToAudio(const clap_output_events_t *out)
{
    auto m = sync_.takeFromMain();
    for (int i = 0; i < kNumParams; ++i) {
        auto bit = 1u << i;
        auto id = kParams[(size_t)i].id;
        if (m.apply & bit) {
            audioValues_[(size_t)i] = m.values[(size_t)i];
            synth_.setParam(id, m.values[(size_t)i]);
        }
        if (m.begin & bit)
            pushGesture(out, CLAP_EVENT_PARAM_GESTURE_BEGIN, id);
        if (m.value & bit)
            pushValue(out, id, audioValues_[(size_t)i]);
        if (m.end & bit)
            pushGesture(out, CLAP_EVENT_PARAM_GESTURE_END, id);
    }
}

void SawFilter::handleNote(const clap_event_header_t *ev)
{
    auto *n = reinterpret_cast<const clap_event_note_t *>(ev);
    switch (ev->type) {
    case CLAP_EVENT_NOTE_ON:
        synth_.noteOn(n->key, n->velocity, n->note_id, n->port_index, n->channel);
        break;
    case CLAP_EVENT_NOTE_OFF:
        synth_.release(n->note_id, n->port_index, n->channel, n->key);
        break;
    case CLAP_EVENT_NOTE_CHOKE:
        synth_.choke(n->note_id, n->port_index, n->channel, n->key);
        break;
    default:
        break;
    }
}

void SawFilter::handleEvent(const clap_event_header_t *ev, bool notes)
{
    if (ev->space_id != CLAP_CORE_EVENT_SPACE_ID) {
        if (notes)
            hardware_.audio().handleEvent(ev, synth_);
        return;
    }
    switch (ev->type) {
    case CLAP_EVENT_PARAM_VALUE: {
        auto *p = reinterpret_cast<const clap_event_param_value_t *>(ev);
        int i = paramIndex(p->param_id);
        if (i < 0)
            break;
        double v = clampValue(i, p->value);
        audioValues_[(size_t)i] = v;
        synth_.setParam(p->param_id, v);
        sync_.reportHostChange(i, v);
        hostChangedParams_ = true;
        break;
    }
    case CLAP_EVENT_NOTE_ON:
    case CLAP_EVENT_NOTE_OFF:
    case CLAP_EVENT_NOTE_CHOKE:
        if (notes)
            handleNote(ev);
        break;
    case CLAP_EVENT_MIDI: {
        if (!notes)
            break;
        auto *m = reinterpret_cast<const clap_event_midi_t *>(ev);
        int status = m->data[0] & 0xf0;
        auto channel = (int16_t)(m->data[0] & 0x0f);
        auto port = (int16_t)m->port_index;
        auto key = (int16_t)(m->data[1] & 0x7f);
        int vel = m->data[2] & 0x7f;
        if (status == 0x90 && vel > 0)
            synth_.noteOn(key, vel / 127.0, -1, port, channel);
        else if (status == 0x80 || status == 0x90)
            synth_.release(-1, port, channel, key);
        else if (status == 0xb0 && key == 120)
            synth_.choke(-1, port, channel, -1);
        else if (status == 0xb0 && key == 123)
            synth_.release(-1, port, channel, -1);
        break;
    }
    default:
        break;
    }
}

void SawFilter::flush(const clap_input_events_t *in, const clap_output_events_t *out)
{
    drainToAudio(out);
    uint32_t n = in ? in->size(in) : 0;
    for (uint32_t i = 0; i < n; ++i)
        handleEvent(in->get(in, i), false);
    if (hostChangedParams_) {
        hostChangedParams_ = false;
        host_->request_callback(host_);
    }
}

void SawFilter::voiceEnded(const EndedVoice &v)
{
    // voices only end inside process(): from a note, a steal or the render
    if (!processOut_)
        return;
    clap_event_note_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.time = processFrame_ + v.time;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = CLAP_EVENT_NOTE_END;
    ev.note_id = v.noteId;
    ev.port_index = v.port;
    ev.channel = v.channel;
    ev.key = v.key;
    processOut_->try_push(processOut_, &ev.header);
}

clap_process_status SawFilter::process(const clap_process_t *p)
{
    auto *out = p->out_events;
    drainToAudio(out);
    processOut_ = out;
    processFrame_ = 0;

    uint32_t frames = p->frames_count;
    float *left = nullptr, *right = nullptr;
    if (p->audio_outputs_count > 0 && p->audio_outputs[0].channel_count > 0) {
        p->audio_outputs[0].constant_mask = 0;
        left = p->audio_outputs[0].data32[0];
        right = p->audio_outputs[0].channel_count > 1 ? p->audio_outputs[0].data32[1] : nullptr;
    }
    // render into scratch when the host gives fewer channels than we make
    float scratch[256];
    auto render = [&](uint32_t from, uint32_t to) {
        while (from < to) {
            uint32_t n = std::min<uint32_t>(to - from, 128);
            float *l = left ? left + from : scratch;
            float *r = right ? right + from : scratch + 128;
            processFrame_ = from;
            synth_.render(l, r, n);
            if (!left)
                measure(scratch, n);
            from += n;
        }
    };

    auto *in = p->in_events;
    uint32_t count = in->size(in), next = 0, pos = 0;
    while (pos < frames) {
        uint32_t until = frames;
        while (next < count) {
            auto *ev = in->get(in, next);
            if (ev->time > pos) {
                until = std::min(ev->time, frames);
                break;
            }
            processFrame_ = pos;
            handleEvent(ev, true);
            ++next;
        }
        render(pos, until);
        pos = until;
    }
    // events past the block's end land on its last frame
    processFrame_ = frames ? frames - 1 : 0;
    for (; next < count; ++next)
        handleEvent(in->get(in, next), true);
    processOut_ = nullptr;

    if (left)
        measure(left, frames);

    auto held = synth_.heldKeys();
    held_[0].store(held[0], std::memory_order_relaxed);
    held_[1].store(held[1], std::memory_order_relaxed);
    hardware_.audio().afterBlock(held);

    if (hostChangedParams_) {
        hostChangedParams_ = false;
        host_->request_callback(host_);
    }
    return CLAP_PROCESS_CONTINUE;
}

void SawFilter::measure(const float *samples, uint32_t frames)
{
    float peak = 0;
    for (uint32_t i = 0; i < frames; ++i) {
        peak = std::max(peak, std::fabs(samples[i]));
        if (++scopeDecimate_ >= 4) {
            scopeDecimate_ = 0;
            auto pos = scopePos_.load(std::memory_order_relaxed);
            scope_[pos & (scope_.size() - 1)].store(samples[i], std::memory_order_relaxed);
            scopePos_.store(pos + 1, std::memory_order_release);
        }
    }
    float decay = (float)std::exp(-(double)frames / (0.3 * sampleRate_));
    levelState_ = std::max(peak, levelState_ * decay);
    if (levelState_ < 1e-5f)
        levelState_ = 0;
    level_.store(levelState_, std::memory_order_relaxed);
}

std::array<uint64_t, 2> SawFilter::heldKeys() const
{
    return {held_[0].load(std::memory_order_relaxed), held_[1].load(std::memory_order_relaxed)};
}

void SawFilter::copyScope(std::array<float, kScopeSamples> &out) const
{
    // the newest 2 * kScopeSamples, from a rising zero crossing so a steady tone stands still
    constexpr uint32_t window = 2 * kScopeSamples;
    uint32_t end = scopePos_.load(std::memory_order_acquire);
    uint32_t start = end - window;
    auto at = [&](uint32_t i) {
        return scope_[(start + i) & (scope_.size() - 1)].load(std::memory_order_relaxed);
    };
    uint32_t from = 0;
    for (uint32_t i = 1; i < kScopeSamples; ++i)
        if (at(i - 1) < 0 && at(i) >= 0) {
            from = i;
            break;
        }
    for (uint32_t i = 0; i < kScopeSamples; ++i)
        out[i] = at(from + i);
}

bool SawFilter::saveState(const clap_ostream_t *stream)
{
    drainToMain();
    auto bytes = sawfilter::saveState(mainValues_);
    size_t done = 0;
    while (done < bytes.size()) {
        auto n = stream->write(stream, bytes.data() + done, bytes.size() - done);
        if (n <= 0)
            return false;
        done += (size_t)n;
    }
    return true;
}

bool SawFilter::loadState(const clap_istream_t *stream)
{
    std::vector<uint8_t> bytes;
    uint8_t buf[256];
    for (;;) {
        auto n = stream->read(stream, buf, sizeof(buf));
        if (n < 0)
            return false;
        if (n == 0)
            break;
        bytes.insert(bytes.end(), buf, buf + n);
        if (bytes.size() > kMaxStateBytes)
            return false;
    }
    Values v;
    if (!sawfilter::loadState(bytes.data(), bytes.size(), v))
        return false;
    mainValues_ = v;
    sync_.load(v);
    for (int i = 0; i < kNumParams; ++i)
        valueChangedOnMain(i);
    // an active plugin which is not processing takes the values in flush()
    requestFlush();
    if (hostParams_)
        hostParams_->rescan(host_, CLAP_PARAM_RESCAN_VALUES);
    return true;
}

const clap_plugin_t *createPlugin(const clap_host_t *host)
{
    if (!host)
        return nullptr;
    auto *p = new SawFilter(host);
    return p->clapPlugin();
}

} // namespace sawfilter
