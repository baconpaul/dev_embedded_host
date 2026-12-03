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

#ifndef DEH_TESTS_SAW_FILTER_FAKES_H
#define DEH_TESTS_SAW_FILTER_FAKES_H

#include "saw_filter.h"

#include <clap/clap.h>
#include <clap/ext/event-registry.h>

#include <clap/ext/draft/embedded-hardware.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace sawtest
{

// a host for driving the plugin directly; offers the embedded extension when asked to
struct FakeHost
{
    static constexpr uint16_t kSpace = 0x4242;

    clap_host_t host{};
    bool hardware{false};
    int flushRequests{0}, callbackRequests{0}, rescans{0};
    int mainThreadRequests{0}, frameRequests{0};
    std::vector<clap_embedded_hardware_element_info_t> elements;
    std::vector<clap_id> panels{kPanelId};
    // light details by element, over the defaults detail() makes up
    std::vector<std::pair<clap_id, clap_embedded_hardware_detail_light_t>> lights;
    static constexpr clap_id kDeviceId = 5;
    static constexpr clap_id kPanelId = 1;

    explicit FakeHost(bool withHardware = false) : hardware(withHardware)
    {
        host.clap_version = CLAP_VERSION_INIT;
        host.host_data = this;
        host.name = "fake";
        host.vendor = "fake";
        host.url = "";
        host.version = "0";
        host.get_extension = &FakeHost::extension;
        host.request_restart = [](const clap_host_t *) {};
        host.request_process = [](const clap_host_t *) {};
        host.request_callback = [](const clap_host_t *h) { from(h)->callbackRequests++; };
        if (hardware)
            buildDevice();
    }

    static FakeHost *from(const clap_host_t *h) { return static_cast<FakeHost *>(h->host_data); }

    void add(clap_id id, uint32_t kind, uint32_t role, clap_id parent = CLAP_INVALID_ID,
             uint32_t flags = 0, clap_id panel = kPanelId)
    {
        clap_embedded_hardware_element_info_t e{};
        e.id = id;
        e.panel_id = panel;
        e.parent_id = parent;
        e.kind = kind;
        e.role = role;
        e.flags = flags;
        elements.push_back(e);
    }

    // the details the plugin reads: the ring's and LED's pixels, the screen, stick axes
    bool detail(clap_id id, uint32_t type, clap_embedded_hardware_detail_header_t *out,
                uint32_t capacity) const
    {
        const clap_embedded_hardware_element_info_t *e = nullptr;
        for (auto &x : elements)
            if (x.id == id)
                e = &x;
        if (!e)
            return false;
        auto fill = [&](auto d) {
            d.header.size = sizeof(d);
            d.header.type = type;
            if (capacity < sizeof(d))
                return false;
            std::memset(out, 0, capacity);
            std::memcpy(out, &d, sizeof(d));
            return true;
        };
        bool light = e->kind == CLAP_EMBEDDED_HARDWARE_KIND_LED ||
                     e->kind == CLAP_EMBEDDED_HARDWARE_KIND_LED_RING;
        for (auto &[lid, d] : lights)
            if (lid == id && type == CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT && light)
                return fill(d);
        if (type == CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT && light) {
            clap_embedded_hardware_detail_light_t d{};
            d.color_model = CLAP_EMBEDDED_HARDWARE_COLOR_RGB;
            d.pixel_count = e->kind == CLAP_EMBEDDED_HARDWARE_KIND_LED ? 1 : 16;
            return fill(d);
        }
        if (type == CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY &&
            e->kind == CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY) {
            clap_embedded_hardware_detail_display_t d{};
            d.display_kind = CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
            d.width = 640;
            d.height = 480;
            d.color_format = CLAP_EMBEDDED_HARDWARE_DISPLAY_COLOR_FORMAT_XRGB8888;
            return fill(d);
        }
        if (type == CLAP_EMBEDDED_HARDWARE_DETAIL_AXES &&
            e->kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK) {
            clap_embedded_hardware_detail_axes_t d{};
            d.axis_count = 2;
            return fill(d);
        }
        return false;
    }

    // a left stick with an LED ring round it, the ring on an arc
    void addLeftStick(clap_id stick, clap_id ring, uint32_t pixels, double arcStart,
                      double arcSweep)
    {
        add(stick, CLAP_EMBEDDED_HARDWARE_KIND_STICK, CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L);
        add(ring, CLAP_EMBEDDED_HARDWARE_KIND_LED_RING, CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_L,
            stick);
        clap_embedded_hardware_detail_light_t d{};
        d.color_model = CLAP_EMBEDDED_HARDWARE_COLOR_RGB;
        d.pixel_count = pixels;
        d.arc_start_deg = arcStart;
        d.arc_sweep_deg = arcSweep;
        lights.push_back({ring, d});
    }

    // moves an element to a panel of its own
    void moveToPanel(clap_id element, clap_id panel)
    {
        if (std::find(panels.begin(), panels.end(), panel) == panels.end())
            panels.push_back(panel);
        for (auto &e : elements)
            if (e.id == element)
                e.panel_id = panel;
    }

    std::vector<const clap_embedded_hardware_element_info_t *> onPanel(clap_id panel) const
    {
        std::vector<const clap_embedded_hardware_element_info_t *> r;
        for (auto &e : elements)
            if (e.panel_id == panel)
                r.push_back(&e);
        return r;
    }

    // ids differ from the roles on purpose, so nothing passes by matching one for the other
    void buildDevice()
    {
        auto none = CLAP_EMBEDDED_HARDWARE_NO_ROLE;
        auto button = CLAP_EMBEDDED_HARDWARE_KIND_BUTTON;
        add(110, button, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP);
        add(111, button, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN);
        add(112, button, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT);
        add(113, button, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT);
        add(120, button, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH);
        add(121, button, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST);
        add(122, button, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_WEST);
        add(123, button, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_NORTH);
        add(130, button, CLAP_EMBEDDED_HARDWARE_INPUT_START);
        add(131, button, CLAP_EMBEDDED_HARDWARE_INPUT_SELECT);
        add(132, button, CLAP_EMBEDDED_HARDWARE_INPUT_MENU, CLAP_INVALID_ID,
            CLAP_EMBEDDED_HARDWARE_FLAG_HOST_SHARED);
        add(140, button, CLAP_EMBEDDED_HARDWARE_INPUT_L1);
        add(141, button, CLAP_EMBEDDED_HARDWARE_INPUT_R1);
        add(150, CLAP_EMBEDDED_HARDWARE_KIND_ENCODER, none, CLAP_INVALID_ID,
            CLAP_EMBEDDED_HARDWARE_FLAG_PUSHABLE);
        add(151, button, none, 150);
        add(152, CLAP_EMBEDDED_HARDWARE_KIND_LED_RING, none, 150);
        add(160, CLAP_EMBEDDED_HARDWARE_KIND_LED, CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STATUS);
        add(170, CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY, CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN);
        add(180, CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE, CLAP_EMBEDDED_HARDWARE_OUTPUT_RUMBLE);
    }

    static const void *extension(const clap_host_t *h, const char *id)
    {
        static const clap_host_params_t params = {
            [](const clap_host_t *h, clap_param_rescan_flags) { from(h)->rescans++; },
            [](const clap_host_t *, clap_id, clap_param_clear_flags) {},
            [](const clap_host_t *h) { from(h)->flushRequests++; },
        };
        static const clap_host_event_registry_t registry = {
            [](const clap_host_t *, const char *name, uint16_t *space) {
                if (std::strcmp(name, CLAP_EXT_EMBEDDED_HARDWARE) != 0) {
                    *space = UINT16_MAX;
                    return false;
                }
                *space = kSpace;
                return true;
            }};
        static const clap_host_embedded_hardware_t hw = {
            [](const clap_host_t *) -> uint32_t { return 1; },
            [](const clap_host_t *, uint32_t index, clap_embedded_hardware_device_info_t *d) {
                if (index != 0)
                    return false;
                *d = {};
                d->id = kDeviceId;
                d->flags = CLAP_EMBEDDED_HARDWARE_DEVICE_HOST;
                std::strcpy(d->product, "Fake");
                return true;
            },
            [](const clap_host_t *h, clap_id device) -> uint32_t {
                return device == kDeviceId ? (uint32_t)from(h)->panels.size() : 0u;
            },
            [](const clap_host_t *h, clap_id device, uint32_t index,
               clap_embedded_hardware_panel_info_t *p) {
                auto &panels = from(h)->panels;
                if (device != kDeviceId || index >= panels.size())
                    return false;
                *p = {};
                p->id = panels[index];
                p->device_id = kDeviceId;
                return true;
            },
            [](const clap_host_t *h, clap_id panel) {
                return (uint32_t)from(h)->onPanel(panel).size();
            },
            [](const clap_host_t *h, clap_id panel, uint32_t index,
               clap_embedded_hardware_element_info_t *e) {
                auto els = from(h)->onPanel(panel);
                if (index >= els.size())
                    return false;
                *e = *els[index];
                return true;
            },
            [](const clap_host_t *h, clap_id id, uint32_t type,
               clap_embedded_hardware_detail_header_t *d,
               uint32_t capacity) { return from(h)->detail(id, type, d, capacity); },
            [](const clap_host_t *, clap_id, uint16_t, clap_event_header_t *, uint32_t) {
                return false;
            },
            [](const clap_host_t *) {},
            [](const clap_host_t *h) { from(h)->mainThreadRequests++; },
            [](const clap_host_t *) -> uint64_t { return 0; },
            [](const clap_host_t *, clap_id, uint32_t, uint32_t, const clap_color_t *) {
                return false;
            },
            [](const clap_host_t *h, clap_id) { from(h)->frameRequests++; },
            [](const clap_host_t *, const char *) {},
            [](const clap_host_t *, clap_id, const char *, char *value, uint32_t capacity) {
                if (value && capacity)
                    value[0] = 0;
                return (int32_t)-1;
            },
            [](const clap_host_t *, clap_id, const char *api) {
                return !std::strcmp(api, CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS);
            },
        };
        auto *self = from(h);
        if (!std::strcmp(id, CLAP_EXT_PARAMS))
            return &params;
        if (self->hardware && !std::strcmp(id, CLAP_EXT_EVENT_REGISTRY))
            return &registry;
        if (self->hardware && !std::strcmp(id, CLAP_EXT_EMBEDDED_HARDWARE))
            return &hw;
        return nullptr;
    }
};

// events kept as byte copies, in or out
struct Events
{
    std::vector<std::vector<uint8_t>> list;

    template <typename T> void add(const T &ev)
    {
        auto *p = reinterpret_cast<const uint8_t *>(&ev);
        list.emplace_back(p, p + ev.header.size);
    }

    const clap_input_events_t *in()
    {
        in_.ctx = this;
        in_.size = [](const clap_input_events_t *l) {
            return (uint32_t)static_cast<Events *>(l->ctx)->list.size();
        };
        in_.get = [](const clap_input_events_t *l, uint32_t i) {
            return reinterpret_cast<const clap_event_header_t *>(
                static_cast<Events *>(l->ctx)->list[i].data());
        };
        return &in_;
    }

    const clap_output_events_t *out()
    {
        out_.ctx = this;
        out_.try_push = [](const clap_output_events_t *l, const clap_event_header_t *ev) {
            auto *p = reinterpret_cast<const uint8_t *>(ev);
            static_cast<Events *>(l->ctx)->list.emplace_back(p, p + ev->size);
            return true;
        };
        return &out_;
    }

    template <typename T> std::vector<const T *> find(uint16_t space, uint16_t type) const
    {
        std::vector<const T *> r;
        for (auto &e : list) {
            auto *h = reinterpret_cast<const clap_event_header_t *>(e.data());
            if (h->space_id == space && h->type == type)
                r.push_back(reinterpret_cast<const T *>(h));
        }
        return r;
    }

    void clear() { list.clear(); }

  private:
    clap_input_events_t in_{};
    clap_output_events_t out_{};
};

// a plugin made through the factory function, on the fake host
struct Plugin
{
    FakeHost host;
    const clap_plugin_t *plugin{nullptr};
    sawfilter::SawFilter *impl{nullptr};
    std::vector<float> left, right;

    explicit Plugin(bool hardware = false) : host(hardware)
    {
        plugin = sawfilter::createPlugin(&host.host);
        plugin->init(plugin);
        impl = sawfilter::SawFilter::from(plugin);
    }
    ~Plugin() { plugin->destroy(plugin); }

    template <typename T> const T *ext(const char *id) const
    {
        return static_cast<const T *>(plugin->get_extension(plugin, id));
    }

    void activate(double sr = 48000)
    {
        plugin->activate(plugin, sr, 1, 4096);
        plugin->start_processing(plugin);
    }

    uint64_t constantMask{0};

    // one block; the audio lands in left and right
    void process(uint32_t frames, Events &in, Events &out)
    {
        left.assign(frames, 0.f);
        right.assign(frames, 0.f);
        float *chans[2] = {left.data(), right.data()};
        clap_audio_buffer_t buf{};
        buf.data32 = chans;
        buf.channel_count = 2;
        buf.constant_mask = ~0ull;
        clap_process_t p{};
        p.frames_count = frames;
        p.audio_outputs = &buf;
        p.audio_outputs_count = 1;
        p.in_events = in.in();
        p.out_events = out.out();
        plugin->process(plugin, &p);
        constantMask = buf.constant_mask;
    }
};

inline double rms(const std::vector<float> &v, size_t from = 0)
{
    double sum = 0;
    for (size_t i = from; i < v.size(); ++i)
        sum += (double)v[i] * v[i];
    return v.size() > from ? std::sqrt(sum / (double)(v.size() - from)) : 0.0;
}

inline clap_event_note_t noteEvent(uint16_t type, int16_t key, uint32_t time = 0)
{
    clap_event_note_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.time = time;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = type;
    ev.note_id = -1;
    ev.port_index = 0;
    ev.channel = 0;
    ev.key = key;
    ev.velocity = 1.0;
    return ev;
}

inline clap_event_param_value_t paramEvent(clap_id id, double value, uint32_t time = 0)
{
    clap_event_param_value_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.time = time;
    ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    ev.header.type = CLAP_EVENT_PARAM_VALUE;
    ev.param_id = id;
    ev.note_id = -1;
    ev.port_index = -1;
    ev.channel = -1;
    ev.key = -1;
    ev.value = value;
    return ev;
}

} // namespace sawtest

#endif // DEH_TESTS_SAW_FILTER_FAKES_H
