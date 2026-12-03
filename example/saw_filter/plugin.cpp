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
    return static_cast<SawFilter *>(p->plugin_data);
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

const clap_plugin_params_t kParamsExtension = {
    [](const clap_plugin_t *) -> uint32_t { return kNumParams; },
    [](const clap_plugin_t *, uint32_t index, clap_param_info_t *info) {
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
    },
    [](const clap_plugin_t *plugin, clap_id id, double *value) {
        auto *s = self(plugin);
        int i = paramIndex(id);
        if (i < 0 || !value)
            return false;
        s->drainToMain();
        *value = s->mainValues[(size_t)i];
        return true;
    },
    [](const clap_plugin_t *, clap_id id, double value, char *text, uint32_t size) {
        if (paramIndex(id) < 0 || !text || !size)
            return false;
        std::snprintf(text, size, "%s", formatValue(id, value).c_str());
        return true;
    },
    [](const clap_plugin_t *, clap_id id, const char *text, double *value) {
        return value && parseValue(id, text, *value);
    },
    [](const clap_plugin_t *plugin, const clap_input_events_t *in,
       const clap_output_events_t *out) { self(plugin)->flush(in, out); },
};

const clap_plugin_state_t kStateExtension = {
    [](const clap_plugin_t *p, const clap_ostream_t *s) { return self(p)->saveState(s); },
    [](const clap_plugin_t *p, const clap_istream_t *s) { return self(p)->loadState(s); },
};

const clap_plugin_audio_ports_t kAudioPortsExtension = {
    [](const clap_plugin_t *, bool isInput) -> uint32_t { return isInput ? 0 : 1; },
    [](const clap_plugin_t *, uint32_t index, bool isInput, clap_audio_port_info_t *info) {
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
    },
};

const clap_plugin_note_ports_t kNotePortsExtension = {
    [](const clap_plugin_t *, bool isInput) -> uint32_t { return isInput ? 1 : 0; },
    [](const clap_plugin_t *, uint32_t index, bool isInput, clap_note_port_info_t *info) {
        if (!isInput || index != 0 || !info)
            return false;
        *info = {};
        info->id = 0;
        info->supported_dialects = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;
        info->preferred_dialect = CLAP_NOTE_DIALECT_CLAP;
        std::snprintf(info->name, sizeof(info->name), "Notes");
        return true;
    },
};

const clap_plugin_remote_controls_t kRemoteControlsExtension = {
    [](const clap_plugin_t *) -> uint32_t { return 1; },
    [](const clap_plugin_t *, uint32_t index, clap_remote_controls_page_t *page) {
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
    },
};
} // namespace

const clap_plugin_descriptor_t kDescriptor = {
    CLAP_VERSION_INIT,
    "org.dev-embedded-host.saw-filter",
    "Saw Filter",
    "dev_embedded_host",
    "",
    "",
    "",
    "0.1.0",
    "Eight voice saw into a resonant low pass, with a gui and an embedded hardware side",
    kFeatures,
};

SawFilter::SawFilter(const clap_host_t *h) : host(h)
{
    for (auto &f : faceIds)
        f = CLAP_INVALID_ID;
    for (auto &f : facePanels)
        f = CLAP_INVALID_ID;

    plugin.desc = &kDescriptor;
    plugin.plugin_data = this;
    plugin.init = [](const clap_plugin_t *p) { return self(p)->init(); };
    plugin.destroy = [](const clap_plugin_t *p) { delete self(p); };
    plugin.activate = [](const clap_plugin_t *p, double sr, uint32_t minFrames,
                         uint32_t maxFrames) {
        return self(p)->activate(sr, minFrames, maxFrames);
    };
    plugin.deactivate = [](const clap_plugin_t *p) { self(p)->deactivate(); };
    plugin.start_processing = [](const clap_plugin_t *) { return true; };
    plugin.stop_processing = [](const clap_plugin_t *) {};
    plugin.reset = [](const clap_plugin_t *p) { self(p)->reset(); };
    plugin.process = [](const clap_plugin_t *p, const clap_process_t *proc) {
        return self(p)->process(proc);
    };
    plugin.get_extension = [](const clap_plugin_t *p, const char *id) {
        return self(p)->extension(id);
    };
    plugin.on_main_thread = [](const clap_plugin_t *p) { self(p)->onMainThread(); };
}

SawFilter::~SawFilter()
{
    gui.reset();
}

void SawFilter::log(clap_log_severity s, const char *msg) const
{
    if (hostLog)
        hostLog->log(host, s, msg);
}

bool SawFilter::init()
{
    auto ext = [this](const char *id) { return host->get_extension(host, id); };
    hostParams = static_cast<const clap_host_params_t *>(ext(CLAP_EXT_PARAMS));
    hostLog = static_cast<const clap_host_log_t *>(ext(CLAP_EXT_LOG));
    hostTimer = static_cast<const clap_host_timer_support_t *>(ext(CLAP_EXT_TIMER_SUPPORT));
    hostFd = static_cast<const clap_host_posix_fd_support_t *>(ext(CLAP_EXT_POSIX_FD_SUPPORT));
    initHardware();
    return true;
}

bool SawFilter::activate(double sr, uint32_t, uint32_t)
{
    sampleRate = sr > 0 ? sr : 48000;
    synth.setSampleRate(sampleRate);
    audioValues = mainValues;
    synth.snapParams(audioValues);
    levelState_ = 0;
    faceKey.fill(-1);
    lastHeld = {};
    active = true;
    return true;
}

void SawFilter::deactivate()
{
    active = false;
}

void SawFilter::reset()
{
    synth.reset();
    faceKey.fill(-1);
}

const void *SawFilter::extension(const char *id) const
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

void SawFilter::requestFlush() const
{
    if (hostParams)
        hostParams->request_flush(host);
}

void SawFilter::beginEdit(int index)
{
    toAudio.push({Edit::Begin, kParams[(size_t)index].id, 0});
    requestFlush();
}

void SawFilter::edit(int index, double value)
{
    value = clampValue(index, value);
    if (value == mainValues[(size_t)index])
        return;
    mainValues[(size_t)index] = value;
    toAudio.push({Edit::Value, kParams[(size_t)index].id, value});
    requestFlush();
    valueChangedOnMain(index);
}

void SawFilter::endEdit(int index)
{
    toAudio.push({Edit::End, kParams[(size_t)index].id, 0});
    requestFlush();
}

void SawFilter::editOnce(int index, double value)
{
    if (clampValue(index, value) == mainValues[(size_t)index])
        return;
    beginEdit(index);
    edit(index, value);
    endEdit(index);
}

void SawFilter::drainToMain()
{
    Edit e;
    while (toMain.pop(e)) {
        int i = paramIndex(e.id);
        if (i < 0 || mainValues[(size_t)i] == e.value)
            continue;
        mainValues[(size_t)i] = e.value;
        valueChangedOnMain(i);
    }
}

void SawFilter::valueChangedOnMain(int index)
{
    if (gui)
        gui->markDirty();
    if (hwPresent) {
        if (index == selected)
            ringDirty = true;
        requestMainThread();
        requestFrame();
    }
}

void SawFilter::onMainThread()
{
    drainToMain();
    if (gui)
        gui->tick();
}

void SawFilter::drainToAudio(const clap_output_events_t *out)
{
    Edit e;
    while (toAudio.pop(e)) {
        int i = paramIndex(e.id);
        if (i < 0)
            continue;
        switch (e.kind) {
        case Edit::Begin:
            pushGesture(out, CLAP_EVENT_PARAM_GESTURE_BEGIN, e.id);
            break;
        case Edit::End:
            pushGesture(out, CLAP_EVENT_PARAM_GESTURE_END, e.id);
            break;
        case Edit::Value:
        case Edit::Set:
            audioValues[(size_t)i] = e.value;
            synth.setParam(e.id, e.value);
            if (e.kind == Edit::Value)
                pushValue(out, e.id, e.value);
            break;
        }
    }
}

void SawFilter::handleEvent(const clap_event_header_t *ev, bool notes)
{
    if (ev->space_id != CLAP_CORE_EVENT_SPACE_ID) {
        if (notes && hwPresent && ev->space_id == hwSpace)
            handleAudioHardwareEvent(ev);
        return;
    }
    switch (ev->type) {
    case CLAP_EVENT_PARAM_VALUE: {
        auto *p = reinterpret_cast<const clap_event_param_value_t *>(ev);
        int i = paramIndex(p->param_id);
        if (i < 0)
            break;
        double v = clampValue(i, p->value);
        audioValues[(size_t)i] = v;
        synth.setParam(p->param_id, v);
        toMain.push({Edit::Set, p->param_id, v});
        hostChangedParams = true;
        break;
    }
    case CLAP_EVENT_NOTE_ON:
    case CLAP_EVENT_NOTE_OFF:
    case CLAP_EVENT_NOTE_CHOKE: {
        if (!notes)
            break;
        auto *n = reinterpret_cast<const clap_event_note_t *>(ev);
        if (ev->type == CLAP_EVENT_NOTE_ON)
            synth.noteOn(n->key, n->velocity, n->note_id, n->port_index, n->channel);
        else if (n->key < 0)
            synth.releaseAll();
        else
            synth.noteOff(n->key, n->channel, n->note_id);
        break;
    }
    case CLAP_EVENT_MIDI: {
        if (!notes)
            break;
        auto *m = reinterpret_cast<const clap_event_midi_t *>(ev);
        int status = m->data[0] & 0xf0;
        auto channel = (int16_t)(m->data[0] & 0x0f);
        int key = m->data[1] & 0x7f, vel = m->data[2] & 0x7f;
        if (status == 0x90 && vel > 0)
            synth.noteOn(key, vel / 127.0, -1, (int16_t)m->port_index, channel);
        else if (status == 0x80 || status == 0x90)
            synth.noteOff(key, channel);
        else if (status == 0xb0 && (key == 120 || key == 123))
            synth.releaseAll();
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
    if (hostChangedParams) {
        hostChangedParams = false;
        host->request_callback(host);
    }
}

clap_process_status SawFilter::process(const clap_process_t *p)
{
    auto *out = p->out_events;
    drainToAudio(out);
    audioHardwareOutputs(out);

    uint32_t frames = p->frames_count;
    float *left = nullptr, *right = nullptr;
    if (p->audio_outputs_count > 0 && p->audio_outputs[0].channel_count > 0) {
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
            synth.render(l, r, n);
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
            handleEvent(ev, true);
            ++next;
        }
        render(pos, until);
        pos = until;
    }
    for (; next < count; ++next)
        handleEvent(in->get(in, next), true);

    if (left)
        measure(left, frames);

    EndedVoice ended[Synth::kVoices * 2];
    int n = synth.takeEnded(ended, (int)std::size(ended));
    for (int i = 0; i < n; ++i) {
        clap_event_note_t ev{};
        ev.header.size = sizeof(ev);
        ev.header.time = frames ? frames - 1 : 0;
        ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        ev.header.type = CLAP_EVENT_NOTE_END;
        ev.note_id = ended[i].noteId;
        ev.port_index = ended[i].port;
        ev.channel = ended[i].channel;
        ev.key = ended[i].key;
        out->try_push(out, &ev.header);
    }

    auto held = synth.heldKeys();
    held_[0].store(held[0], std::memory_order_relaxed);
    held_[1].store(held[1], std::memory_order_relaxed);
    afterAudioBlock();

    if (hostChangedParams) {
        hostChangedParams = false;
        host->request_callback(host);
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
    float decay = (float)std::exp(-(double)frames / (0.3 * sampleRate));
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
    auto bytes = sawfilter::saveState(mainValues);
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
    while (bytes.size() < 65536) {
        auto n = stream->read(stream, buf, sizeof(buf));
        if (n < 0)
            return false;
        if (n == 0)
            break;
        bytes.insert(bytes.end(), buf, buf + n);
    }
    Values v;
    if (!sawfilter::loadState(bytes.data(), bytes.size(), v))
        return false;
    drainToMain();
    for (int i = 0; i < kNumParams; ++i) {
        mainValues[(size_t)i] = v[(size_t)i];
        toAudio.push({Edit::Set, kParams[(size_t)i].id, v[(size_t)i]});
        valueChangedOnMain(i);
    }
    if (hostParams)
        hostParams->rescan(host, CLAP_PARAM_RESCAN_VALUES);
    return true;
}

const clap_plugin_t *createPlugin(const clap_host_t *host)
{
    if (!host)
        return nullptr;
    auto *p = new SawFilter(host);
    return &p->plugin;
}

} // namespace sawfilter
