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

#ifndef DEH_TESTS_FAKE_EMBEDDED_PLUGIN_H
#define DEH_TESTS_FAKE_EMBEDDED_PLUGIN_H

#include "core/embedded/embedded_host.h"
#include "core/plugin_instance.h"
#include "core/poll_main_loop.h"

#include <clap/clap.h>
#include <clap/ext/event-registry.h>

#include <clap/ext/draft/embedded-hardware.h>

#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fake
{

// an event kept as bytes, with where it arrived
struct Received
{
    std::vector<uint8_t> bytes;
    const clap_event_header_t *header() const
    {
        return reinterpret_cast<const clap_event_header_t *>(bytes.data());
    }
    template <typename T> const T &as() const { return *reinterpret_cast<const T *>(bytes.data()); }
    uint16_t type() const { return header()->type; }
};

template <typename T> std::vector<uint8_t> bytesOf(const T &ev)
{
    auto *p = reinterpret_cast<const uint8_t *>(&ev);
    return {p, p + sizeof(T)};
}

// a minimal plugin side of the extension, with knobs to make it misbehave
struct Plugin
{
    bool queryInInit{true};
    bool pluginSide{true};
    std::function<uint32_t(clap_id, uint16_t)> inputRoute = [](clap_id, uint16_t) {
        return CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS | CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD;
    };
    std::function<uint32_t(clap_id, uint16_t)> outputRoute = [](clap_id, uint16_t) {
        return CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS | CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD;
    };
    bool claimDisplay{true};
    uint32_t renderResult{CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED};
    // listed as the damage of each rendered frame; empty for the whole canvas
    std::vector<clap_embedded_hardware_rect_t> damage;
    // what each render draws, with renders counting from 1
    std::function<uint32_t(uint32_t x, uint32_t y, uint32_t render)> paint =
        [](uint32_t, uint32_t, uint32_t render) { return 0x00102030u + render; };
    // words written past the end of the last row, and before the first
    uint32_t overdraw{0};
    uint32_t underdraw{0};
    // writes a rect into the damage slot just past damage_capacity
    bool damagePastCapacity{false};
    // changes the plugin side it offers, e.g. to leave a function null
    std::function<void(clap_plugin_embedded_hardware_t &)> editExtension;
    // asks for a DISPLAY detail in init with this many bytes too few
    uint32_t detailShortBy{0};
    // calls routing_changed in init, before asking for the space
    bool routingChangedInInit{false};
    bool activateFails{false};
    // outputs sent at the next process or process_main_thread
    std::vector<std::vector<uint8_t>> audioOut, mainOut;
    // requests a frame from inside each render
    bool animate{false};
    // calls a [main-thread] host function from process()
    bool mainCallFromAudio{false};

    std::vector<Received> audioIn, mainIn;
    std::vector<std::pair<clap_id, uint16_t>> inputAsks, outputAsks;
    std::vector<std::string> calls;
    bool inInit{false};
    int asksDuringInit{0};
    uint16_t space{UINT16_MAX};
    bool queried{false};
    uint32_t renders{0};
    std::vector<uint32_t> ages;
    uint32_t lastCanvasWidth{0}, lastCanvasHeight{0};

    const clap_host_t *host{nullptr};
    const clap_host_embedded_hardware_t *hw{nullptr};
    const clap_host_event_registry_t *registry{nullptr};
    clap_plugin_t plugin{};
    clap_plugin_embedded_hardware_t ext{};

    static Plugin *self(const clap_plugin_t *p) { return static_cast<Plugin *>(p->plugin_data); }

    void query()
    {
        if (!registry || queried)
            return;
        queried = registry->query(host, CLAP_EXT_EMBEDDED_HARDWARE, &space);
    }

    void record(std::vector<Received> &to, const clap_input_events_t *in)
    {
        for (uint32_t i = 0; in && i < in->size(in); ++i) {
            auto *ev = in->get(in, i);
            if (ev->space_id != space)
                continue;
            auto *b = reinterpret_cast<const uint8_t *>(ev);
            to.push_back({{b, b + ev->size}});
        }
    }

    static void send(std::vector<std::vector<uint8_t>> &from, const clap_output_events_t *out)
    {
        for (auto &e : from)
            out->try_push(out, reinterpret_cast<const clap_event_header_t *>(e.data()));
        from.clear();
    }

    void bind(const clap_host_t *h)
    {
        host = h;
        ext = extension();
        if (editExtension)
            editExtension(ext);
        plugin.desc = descriptor();
        plugin.plugin_data = this;
        plugin.init = [](const clap_plugin_t *p) {
            auto *s = self(p);
            s->inInit = true;
            s->hw = static_cast<const clap_host_embedded_hardware_t *>(
                s->host->get_extension(s->host, CLAP_EXT_EMBEDDED_HARDWARE));
            s->registry = static_cast<const clap_host_event_registry_t *>(
                s->host->get_extension(s->host, CLAP_EXT_EVENT_REGISTRY));
            if (s->routingChangedInInit)
                s->hw->routing_changed(s->host);
            if (s->queryInInit)
                s->query();
            if (s->detailShortBy) {
                clap_embedded_hardware_detail_display_t d{};
                s->hw->get_element_detail(s->host, deh::embedded::ids::kScreen,
                                          CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY, &d.header,
                                          (uint32_t)sizeof(d) - s->detailShortBy);
            }
            s->inInit = false;
            return true;
        };
        plugin.destroy = [](const clap_plugin_t *p) { self(p)->calls.push_back("destroy"); };
        plugin.activate = [](const clap_plugin_t *p, double, uint32_t, uint32_t) {
            return !self(p)->activateFails;
        };
        plugin.deactivate = [](const clap_plugin_t *) {};
        plugin.start_processing = [](const clap_plugin_t *p) {
            self(p)->calls.push_back("start_processing");
            return true;
        };
        plugin.stop_processing = [](const clap_plugin_t *p) {
            self(p)->calls.push_back("stop_processing");
        };
        plugin.reset = [](const clap_plugin_t *) {};
        plugin.process = [](const clap_plugin_t *p,
                            const clap_process_t *proc) -> clap_process_status {
            auto *s = self(p);
            s->record(s->audioIn, proc->in_events);
            send(s->audioOut, proc->out_events);
            if (s->mainCallFromAudio && s->hw)
                s->hw->count_elements(s->host, deh::embedded::ids::kPanelMain);
            return CLAP_PROCESS_CONTINUE;
        };
        plugin.get_extension = [](const clap_plugin_t *p, const char *id) -> const void * {
            if (self(p)->pluginSide && !std::strcmp(id, CLAP_EXT_EMBEDDED_HARDWARE))
                return &self(p)->ext;
            return nullptr;
        };
        plugin.on_main_thread = [](const clap_plugin_t *) {};
    }

    static const clap_plugin_descriptor_t *descriptor()
    {
        static const char *features[] = {CLAP_PLUGIN_FEATURE_EMBEDDED_HARDWARE, nullptr};
        static const clap_plugin_descriptor_t d = {
            CLAP_VERSION_INIT, "test.fake-embedded", "Fake Embedded", "test", "", "", "", "0", "",
            features};
        return &d;
    }

    static const clap_plugin_embedded_hardware_t &extension()
    {
        static const clap_plugin_embedded_hardware_t ext = {
            [](const clap_plugin_t *p, clap_id id, uint16_t type) {
                auto *s = self(p);
                s->inputAsks.push_back({id, type});
                s->asksDuringInit += s->inInit;
                return s->inputRoute(id, type);
            },
            [](const clap_plugin_t *p, clap_id id, uint16_t type) {
                auto *s = self(p);
                s->outputAsks.push_back({id, type});
                s->asksDuringInit += s->inInit;
                return s->outputRoute(id, type);
            },
            [](const clap_plugin_t *p, const clap_input_events_t *in,
               const clap_output_events_t *out) {
                auto *s = self(p);
                s->calls.push_back("process_main_thread");
                s->record(s->mainIn, in);
                send(s->mainOut, out);
            },
            [](const clap_plugin_t *p) { self(p)->calls.push_back("hardware_changed"); },
            [](const clap_plugin_t *, clap_id, const char **api) {
                *api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
                return true;
            },
            [](const clap_plugin_t *p, clap_id id,
               const clap_embedded_hardware_display_config_t *config) {
                auto *s = self(p);
                s->calls.push_back("open " + std::to_string(id));
                s->lastCanvasWidth = config->width;
                s->lastCanvasHeight = config->height;
                return s->claimDisplay;
            },
            [](const clap_plugin_t *p, clap_id id, bool visible) {
                self(p)->calls.push_back("visible " + std::to_string(id) + " " +
                                         (visible ? "1" : "0"));
            },
            [](const clap_plugin_t *p, clap_id id, const clap_embedded_hardware_frame_t *frame) {
                auto *s = self(p);
                ++s->renders;
                auto *px = frame->surface.pixels;
                s->ages.push_back(px->buffer_age);
                auto *data = static_cast<uint8_t *>(px->data);
                for (uint32_t y = 0; y < frame->height; ++y) {
                    auto *row = reinterpret_cast<uint32_t *>(data + (size_t)y * px->stride_bytes);
                    for (uint32_t x = 0; x < frame->width; ++x)
                        row[x] = s->paint(x, y, s->renders);
                }
                px->damage_count = (uint32_t)s->damage.size();
                for (uint32_t k = 0; k < px->damage_count && k < px->damage_capacity; ++k)
                    px->damage[k] = s->damage[k];
                auto *end = reinterpret_cast<uint32_t *>(
                    data + (size_t)(frame->height - 1) * px->stride_bytes + frame->width * 4);
                for (uint32_t k = 0; k < s->overdraw; ++k)
                    end[k] = 0xffffffffu;
                for (uint32_t k = 1; k <= s->underdraw; ++k)
                    reinterpret_cast<uint32_t *>(data)[-(ptrdiff_t)k] = 0xffffffffu;
                if (s->damagePastCapacity)
                    px->damage[px->damage_capacity] = {5, 5, 0, 0};
                if (s->animate)
                    s->hw->display_request_frame(s->host, id);
                return s->renderResult;
            },
            [](const clap_plugin_t *p, clap_id id) {
                self(p)->calls.push_back("close " + std::to_string(id));
            },
            [](const clap_plugin_t *p) { self(p)->calls.push_back("suspend"); },
            [](const clap_plugin_t *p) { self(p)->calls.push_back("resume"); },
        };
        return ext;
    }

    // the events of one type that arrived, in order
    std::vector<const Received *> of(const std::vector<Received> &from, uint16_t type) const
    {
        std::vector<const Received *> r;
        for (auto &e : from)
            if (e.type() == type)
                r.push_back(&e);
        return r;
    }

    bool called(const std::string &what) const
    {
        for (auto &c : calls)
            if (c == what)
                return true;
        return false;
    }
};

inline Plugin *&pending()
{
    static Plugin *p = nullptr;
    return p;
}

inline const clap_plugin_factory_t *factory()
{
    static const clap_plugin_factory_t f = {
        [](const clap_plugin_factory_t *) -> uint32_t { return 1; },
        [](const clap_plugin_factory_t *, uint32_t) { return Plugin::descriptor(); },
        [](const clap_plugin_factory_t *, const clap_host_t *host,
           const char *) -> const clap_plugin_t * {
            auto *p = pending();
            if (!p)
                return nullptr;
            p->bind(host);
            return &p->plugin;
        },
    };
    return &f;
}

// a host core with the fake plugin, driven by hand on one thread
struct Rig
{
    deh::PollMainLoop loop;
    Plugin fake;
    deh::PluginInstance instance;
    std::vector<float> left, right;

    explicit Rig(const std::function<void(Plugin &)> &setup = {},
                 deh::embedded::Device device = deh::embedded::makeHandheld())
        : instance(loop, std::move(device))
    {
        if (setup)
            setup(fake);
        pending() = &fake;
        host().setLogProblems(false);
        std::string err;
        created = instance.create(factory(), Plugin::descriptor(), err);
        pending() = nullptr;
    }
    ~Rig()
    {
        // stop_processing belongs to the audio thread, which is this one here
        if (!instance.processingStopped()) {
            instance.requestStopProcessing();
            process();
        }
        instance.destroy();
    }

    bool created{false};

    deh::embedded::EmbeddedHost &host() { return instance.embedded(); }

    void activate()
    {
        deh::AudioConfig c;
        c.sampleRate = 48000;
        c.maxFrames = 64;
        std::string err;
        instance.activate(c, err);
    }

    void process(uint32_t frames = 64)
    {
        left.assign(frames, 0.f);
        right.assign(frames, 0.f);
        float *outs[2] = {left.data(), right.data()};
        deh::AudioBlock b;
        b.outputs = outs;
        b.outputChannels = 2;
        b.frames = frames;
        instance.process(b);
    }

    void idle() { instance.idle(); }
};

template <typename T> T event(uint16_t type, uint16_t space = deh::embedded::kSpaceId)
{
    T e{};
    e.header.size = sizeof(T);
    e.header.space_id = space;
    e.header.type = type;
    return e;
}

// a PIXELS event with its colours behind it
inline std::vector<uint8_t> pixels(clap_id id, uint32_t first, uint32_t count, uint32_t mode,
                                   const std::vector<clap_color_t> &colors, int sizeAdjust = 0)
{
    clap_embedded_hardware_event_pixels_t p{};
    p.header.size = (uint32_t)((int)CLAP_EMBEDDED_HARDWARE_PIXELS_SIZE(colors.size()) + sizeAdjust);
    p.header.space_id = deh::embedded::kSpaceId;
    p.header.type = CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS;
    p.element_id = id;
    p.first = first;
    p.count = count;
    p.mode = mode;
    std::vector<uint8_t> b(sizeof(p) + colors.size() * sizeof(clap_color_t) + 64, 0);
    std::memcpy(b.data(), &p, sizeof(p));
    std::memcpy(b.data() + sizeof(p), colors.data(), colors.size() * sizeof(clap_color_t));
    return b;
}

} // namespace fake

#endif // DEH_TESTS_FAKE_EMBEDDED_PLUGIN_H
