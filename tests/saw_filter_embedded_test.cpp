#include "saw_filter_fakes.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <vector>

using namespace sawfilter;
using namespace sawtest;
using Catch::Approx;

namespace
{
constexpr uint16_t kSpace = FakeHost::kSpace;
constexpr clap_id kUp = 110, kDown = 111, kLeft = 112, kRight = 113;
constexpr clap_id kFaceS = 120, kFaceN = 123;
constexpr clap_id kStart = 130, kMenu = 132, kL1 = 140, kR1 = 141;
constexpr clap_id kEncoder = 150, kPush = 151, kRing = 152, kStatus = 160, kScreen = 170,
                  kRumble = 180;

clap_event_header_t header(uint16_t type, uint32_t size, uint32_t time = 0)
{
    clap_event_header_t h{};
    h.size = size;
    h.time = time;
    h.space_id = kSpace;
    h.type = type;
    return h;
}

clap_embedded_hardware_event_button_t button(clap_id id, bool pressed, uint32_t time = 0)
{
    clap_embedded_hardware_event_button_t e{};
    e.header = header(CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON, sizeof(e), time);
    e.header.flags = CLAP_EVENT_IS_LIVE;
    e.element_id = id;
    e.pressed = pressed;
    e.velocity = 1.0;
    return e;
}

clap_embedded_hardware_event_delta_t delta(clap_id id, int32_t steps)
{
    clap_embedded_hardware_event_delta_t e{};
    e.header = header(CLAP_EMBEDDED_HARDWARE_EVENT_DELTA, sizeof(e));
    e.header.flags = CLAP_EVENT_IS_LIVE;
    e.element_id = id;
    e.steps = steps;
    return e;
}

clap_embedded_hardware_event_reset_t reset(clap_id panel = CLAP_INVALID_ID)
{
    clap_embedded_hardware_event_reset_t e{};
    e.header = header(CLAP_EMBEDDED_HARDWARE_EVENT_RESET, sizeof(e));
    e.panel_id = panel;
    return e;
}

clap_embedded_hardware_event_focus_t focus(bool focused, clap_id panel = CLAP_INVALID_ID)
{
    clap_embedded_hardware_event_focus_t e{};
    e.header = header(CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS, sizeof(e));
    e.panel_id = panel;
    e.focused = focused;
    return e;
}

struct Device : Plugin
{
    const clap_plugin_embedded_hardware_t *eh;

    Device() : Plugin(true)
    {
        eh = ext<clap_plugin_embedded_hardware_t>(CLAP_EXT_EMBEDDED_HARDWARE);
    }

    template <typename... T> Events main(const T &...events)
    {
        Events in, out;
        (in.add(events), ...);
        eh->process_main_thread(plugin, in.in(), out.out());
        return out;
    }

    template <typename... T> Events audio(uint32_t frames, const T &...events)
    {
        Events in, out;
        (in.add(events), ...);
        process(frames, in, out);
        return out;
    }

    std::vector<const clap_embedded_hardware_event_pixels_t *> pixels(const Events &out,
                                                                      clap_id element)
    {
        std::vector<const clap_embedded_hardware_event_pixels_t *> r;
        for (auto *p : out.find<clap_embedded_hardware_event_pixels_t>(
                 kSpace, CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS))
            if (p->element_id == element)
                r.push_back(p);
        return r;
    }

    double value(clap_id id)
    {
        double v = 0;
        ext<clap_plugin_params_t>(CLAP_EXT_PARAMS)->get_value(plugin, id, &v);
        return v;
    }

    bool openScreen()
    {
        clap_embedded_hardware_display_config_t config{};
        config.api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
        config.width = 640;
        config.height = 480;
        config.refresh_rate_hz = 60;
        if (!eh->display_open(plugin, kScreen, &config))
            return false;
        eh->display_set_visible(plugin, kScreen, true);
        return true;
    }
};

uint32_t litPixels(const clap_embedded_hardware_event_pixels_t *p)
{
    uint32_t n = 0;
    auto *c = clap_embedded_hardware_pixels_colors_const(p);
    for (uint32_t i = 0; i < p->count; ++i)
        n += c[i].alpha > 0;
    return n;
}
} // namespace

TEST_CASE("saw filter embedded: a host without the extension gets a plain clap")
{
    Plugin p(false);
    auto *eh = p.ext<clap_plugin_embedded_hardware_t>(CLAP_EXT_EMBEDDED_HARDWARE);
    REQUIRE(eh);
    CHECK(eh->input_routing(p.plugin, kFaceS, CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON) == 0);
    CHECK(eh->output_routing(p.plugin, kRing, CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS) == 0);
    const char *api = nullptr;
    CHECK_FALSE(eh->display_get_preferred_api(p.plugin, kScreen, &api));
    CHECK_FALSE(p.impl->hwPresent);
}

TEST_CASE("saw filter embedded: routing found by role")
{
    Device d;
    REQUIRE(d.impl->hwPresent);
    auto in = [&](clap_id id, uint16_t type) { return d.eh->input_routing(d.plugin, id, type); };
    auto out = [&](clap_id id, uint16_t type) { return d.eh->output_routing(d.plugin, id, type); };
    constexpr uint16_t B = CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON;
    constexpr uint32_t P = CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS;
    constexpr uint32_t M = CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD;

    for (clap_id id = 120; id <= 123; ++id)
        CHECK(in(id, B) == P);
    for (clap_id id : {kUp, kDown, kLeft, kRight, kStart, (clap_id)131, kMenu, kL1, kR1, kPush})
        CHECK(in(id, B) == M);
    CHECK(in(kEncoder, CLAP_EMBEDDED_HARDWARE_EVENT_DELTA) == M);
    CHECK(in(kFaceS, CLAP_EMBEDDED_HARDWARE_EVENT_VALUE) == 0);
    CHECK(in(kUp, CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH) == 0);
    CHECK(in(999, B) == 0);

    CHECK(out(kRing, CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS) == M);
    CHECK(out(kStatus, CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS) == M);
    CHECK(out(kRumble, CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE) == P);
    CHECK(out(kScreen, CLAP_EMBEDDED_HARDWARE_EVENT_TEXT) == 0);
    CHECK(out(kRing, CLAP_EMBEDDED_HARDWARE_EVENT_TEXT) == 0);
}

TEST_CASE("saw filter embedded: main thread controls and lights")
{
    Device d;
    // nothing goes out before delivery starts
    auto out = d.main(button(kDown, true));
    CHECK(out.list.empty());
    d.main(button(kUp, true));

    out = d.main(reset());
    auto ring = d.pixels(out, kRing);
    auto status = d.pixels(out, kStatus);
    REQUIRE(ring.size() == 1);
    REQUIRE(status.size() == 1);
    CHECK(ring[0]->mode == CLAP_EMBEDDED_HARDWARE_PIXELS_EACH);
    CHECK(ring[0]->count == 16);
    CHECK(ring[0]->header.size == CLAP_EMBEDDED_HARDWARE_PIXELS_SIZE(16));
    // cutoff's default is two thirds of the ring
    CHECK(litPixels(ring[0]) == 11);
    CHECK(status[0]->mode == CLAP_EMBEDDED_HARDWARE_PIXELS_FILL);
    CHECK(clap_embedded_hardware_pixels_colors_const(status[0])[0].alpha == 0);

    // down selects resonance, the ring follows
    out = d.main(button(kDown, true), button(kDown, false));
    CHECK(d.impl->selected == 1);
    ring = d.pixels(out, kRing);
    REQUIRE(ring.size() == 1);
    CHECK(litPixels(ring[0]) == 5);
    auto c = clap_embedded_hardware_pixels_colors_const(ring[0])[0];
    CHECK(c.red == deh::red(paramColour(1)));
    CHECK(d.pixels(out, kStatus).empty());

    // the encoder moves it, and the host hears it as a gesture
    d.main(delta(kEncoder, 10));
    CHECK(d.value(kResonance) == Approx(0.4));
    Events in, flushed;
    d.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS)->flush(d.plugin, in.in(), flushed.out());
    CHECK(flushed.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_BEGIN).size() == 1);
    auto values = flushed.find<clap_event_param_value_t>(0, CLAP_EVENT_PARAM_VALUE);
    REQUIRE(values.size() == 1);
    CHECK(values[0]->param_id == kResonance);
    CHECK(flushed.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_END).size() == 1);

    d.main(button(kRight, true));
    CHECK(d.value(kResonance) == Approx(0.42));
    d.main(button(kLeft, true), button(kLeft, true));
    CHECK(d.value(kResonance) == Approx(0.38));
    // the push resets to the default
    d.main(button(kPush, true));
    CHECK(d.value(kResonance) == Approx(kParams[1].def));
    // up from the top wraps
    d.main(button(kUp, true), button(kUp, true));
    CHECK(d.impl->selected == 3);

    d.main(button(kL1, true));
    CHECK(d.impl->octave == -1);
    d.main(button(kR1, true), button(kR1, true));
    CHECK(d.impl->octave == 1);
    // menu is the host's
    out = d.main(button(kMenu, true));
    CHECK(d.impl->selected == 3);
}

TEST_CASE("saw filter embedded: face buttons play from process and reset releases them")
{
    Device d;
    d.activate();
    int requests = d.host.mainThreadRequests;
    d.audio(512, reset(), button(kFaceS, true, 100));
    CHECK(d.impl->heldKeys()[0] == 1ull << 60);
    CHECK(rms(d.left) > 0.01);
    // the first reset and the first held note each ask for the main thread
    CHECK(d.host.mainThreadRequests >= requests + 1);

    auto out = d.main();
    auto status = d.pixels(out, kStatus);
    REQUIRE(status.size() == 1);
    CHECK(clap_embedded_hardware_pixels_colors_const(status[0])[0].alpha == 255);

    // a reset of the panel lets go of everything held
    d.audio(64, reset(1));
    CHECK(d.impl->heldKeys()[0] == 0);
    out = d.main();
    status = d.pixels(out, kStatus);
    REQUIRE(status.size() == 1);
    CHECK(clap_embedded_hardware_pixels_colors_const(status[0])[0].alpha == 0);

    // a reset of some other panel does not
    d.audio(64, button(kFaceS, true));
    d.audio(64, reset(7));
    CHECK(d.impl->heldKeys()[0] == 1ull << 60);
    d.audio(64, button(kFaceS, false));
    CHECK(d.impl->heldKeys()[0] == 0);

    // the octave shift moves the face notes; north is an octave up
    d.main(reset(), button(kR1, true));
    d.audio(64, button(kFaceN, true));
    CHECK(d.impl->heldKeys()[1] == 1ull << (84 - 64));
    // the release finds the key it pressed even after the octave moved
    d.main(button(kL1, true));
    d.audio(64, button(kFaceN, false));
    CHECK(d.impl->heldKeys() == std::array<uint64_t, 2>{0, 0});
}

TEST_CASE("saw filter embedded: start rumbles from the audio thread")
{
    Device d;
    d.activate();
    d.audio(64, reset());
    d.main(reset(), button(kStart, true));
    auto out = d.audio(64);
    auto rumble = out.find<clap_embedded_hardware_event_rumble_t>(
        kSpace, CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE);
    REQUIRE(rumble.size() == 1);
    CHECK(rumble[0]->element_id == kRumble);
    CHECK(rumble[0]->intensity == 0.6);
    CHECK(rumble[0]->duration_ms == 120);
    CHECK(rumble[0]->header.size == sizeof(clap_embedded_hardware_event_rumble_t));
    // once only
    out = d.audio(64);
    CHECK(
        out.find<clap_embedded_hardware_event_rumble_t>(kSpace, CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE)
            .empty());

    // not while the panel is in the background
    d.audio(64, focus(false, 1));
    d.main(button(kStart, true));
    out = d.audio(64);
    CHECK(
        out.find<clap_embedded_hardware_event_rumble_t>(kSpace, CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE)
            .empty());
}

TEST_CASE("saw filter embedded: pixels/2 display")
{
    Device d;
    const char *api = nullptr;
    REQUIRE(d.eh->display_get_preferred_api(d.plugin, kScreen, &api));
    CHECK(std::string(api) == CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS);
    CHECK_FALSE(d.eh->display_get_preferred_api(d.plugin, kRing, &api));

    clap_embedded_hardware_display_config_t other{};
    other.api = "com.example.gles/1";
    other.width = 640;
    other.height = 480;
    CHECK_FALSE(d.eh->display_open(d.plugin, kScreen, &other));
    REQUIRE(d.openScreen());

    // a padded stride and a guard band after the last row, none of which may be touched
    constexpr uint32_t stride = 640 * 4 + 64;
    constexpr uint32_t guard = 4096;
    std::vector<uint8_t> buf(stride * 480 + guard, 0xab);
    clap_embedded_hardware_pixels_surface_t surface{};
    surface.data = buf.data();
    surface.stride_bytes = stride;
    surface.color_format = CLAP_EMBEDDED_HARDWARE_DISPLAY_COLOR_FORMAT_XRGB8888;
    clap_embedded_hardware_rect_t damage[4]{};
    surface.damage_capacity = 4;
    surface.damage = damage;
    surface.damage_count = 3;
    clap_embedded_hardware_frame_t frame{};
    frame.api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
    frame.surface.pixels = &surface;
    frame.width = 640;
    frame.height = 480;
    REQUIRE(d.eh->display_render(d.plugin, kScreen, &frame) ==
            CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED);
    // it redraws everything, so lists no damage
    CHECK(surface.damage_count == 0);

    uint32_t background;
    std::memcpy(&background, buf.data(), 4);
    int lit = 0;
    for (uint32_t y = 0; y < 480; ++y) {
        for (uint32_t x = 0; x < 640; ++x) {
            uint32_t px;
            std::memcpy(&px, buf.data() + y * stride + x * 4, 4);
            lit += px != background;
        }
        for (uint32_t b = 640 * 4; b < stride; ++b)
            REQUIRE(buf[y * stride + b] == 0xab);
    }
    for (uint32_t b = 0; b < guard; ++b)
        REQUIRE(buf[stride * 480 + b] == 0xab);
    CHECK(lit > 640 * 480 / 10);

    // changes ask for frames only while the screen is in front
    d.main(reset());
    int frames = d.host.frameRequests;
    d.main(button(kDown, true));
    CHECK(d.host.frameRequests > frames);
    d.main(focus(false));
    frames = d.host.frameRequests;
    d.main(button(kDown, true));
    CHECK(d.host.frameRequests == frames);
    d.main(focus(true));
    CHECK(d.host.frameRequests > frames);

    d.eh->suspend(d.plugin);
    frames = d.host.frameRequests;
    d.main(button(kDown, true));
    CHECK(d.host.frameRequests == frames);
    d.eh->resume(d.plugin);
    d.main(button(kDown, true));
    CHECK(d.host.frameRequests > frames);

    d.eh->display_close(d.plugin, kScreen);
    CHECK(d.eh->display_render(d.plugin, kScreen, &frame) == CLAP_EMBEDDED_HARDWARE_RENDER_FAILED);
}
