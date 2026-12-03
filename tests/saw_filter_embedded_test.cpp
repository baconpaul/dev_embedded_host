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

#include "saw_filter_fakes.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

clap_embedded_hardware_event_axis_t axis(clap_id id, double x, double y)
{
    clap_embedded_hardware_event_axis_t e{};
    e.header = header(CLAP_EMBEDDED_HARDWARE_EVENT_AXIS, sizeof(e));
    e.header.flags = CLAP_EVENT_IS_LIVE;
    e.element_id = id;
    e.axis_count = 2;
    e.values[0] = x;
    e.values[1] = y;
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

    HardwareUi &ui() { return impl->hardware(); }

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
    CHECK_FALSE(p.impl->hardware().present());
}

TEST_CASE("saw filter embedded: routing found by role")
{
    Device d;
    REQUIRE(d.ui().present());
    auto in = [&](clap_id id, uint16_t type) { return d.eh->input_routing(d.plugin, id, type); };
    auto out = [&](clap_id id, uint16_t type) { return d.eh->output_routing(d.plugin, id, type); };
    constexpr uint16_t B = CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON;
    constexpr uint32_t P = CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS;
    constexpr uint32_t M = CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD;

    for (clap_id id = 120; id <= 123; ++id)
        CHECK(in(id, B) == P);
    for (clap_id id : {kUp, kDown, kLeft, kRight, kStart, (clap_id)131, kL1, kR1, kPush})
        CHECK(in(id, B) == M);
    // nothing of ours hangs on menu, so it stays the host's
    CHECK(in(kMenu, B) == 0);
    CHECK(in(kEncoder, CLAP_EMBEDDED_HARDWARE_EVENT_DELTA) == M);
    CHECK(in(kFaceS, CLAP_EMBEDDED_HARDWARE_EVENT_VALUE) == 0);
    CHECK(in(kUp, CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH) == 0);
    CHECK(in(999, B) == 0);

    CHECK(out(kRing, CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS) == M);
    CHECK(out(kStatus, CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS) == M);
    CHECK(out(kRumble, CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE) == M);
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
    CHECK(d.ui().selected() == 1);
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
    CHECK(d.ui().selected() == 3);

    d.main(button(kL1, true));
    CHECK(d.ui().octave() == -1);
    d.main(button(kR1, true), button(kR1, true));
    CHECK(d.ui().octave() == 1);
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
    CHECK(d.host.mainThreadRequests == requests + 2);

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

TEST_CASE("saw filter embedded: start rumbles at once from the main thread")
{
    Device d;
    auto rumbles = [](const Events &out) {
        return out.find<clap_embedded_hardware_event_rumble_t>(kSpace,
                                                               CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE);
    };
    // before delivery starts there is nobody to feel it, and it is not kept for later
    CHECK(rumbles(d.main(button(kStart, true))).empty());
    CHECK(rumbles(d.main(reset())).empty());

    auto out = d.main(button(kStart, true));
    auto rumble = rumbles(out);
    REQUIRE(rumble.size() == 1);
    CHECK(rumble[0]->element_id == kRumble);
    CHECK(rumble[0]->intensity == 0.6);
    CHECK(rumble[0]->duration_ms == 120);
    CHECK(rumble[0]->header.size == sizeof(clap_embedded_hardware_event_rumble_t));
    // the audio thread never sends one, processing or not
    d.activate();
    CHECK(rumbles(d.audio(64, reset())).empty());
    CHECK(rumbles(d.main()).empty());

    // not while the panel is in the background or the device sleeps, nor afterwards
    d.main(focus(false, 1), button(kStart, true));
    CHECK(rumbles(d.main(focus(true, 1))).empty());
    d.eh->suspend(d.plugin);
    CHECK(rumbles(d.main(button(kStart, true))).empty());
    d.eh->resume(d.plugin);
    CHECK(rumbles(d.main()).empty());
    CHECK(rumbles(d.audio(64)).empty());
    CHECK(rumbles(d.main(button(kStart, true))).size() == 1);
}

TEST_CASE("saw filter embedded: a host note off on every channel leaves the face notes")
{
    Device d;
    d.activate();
    d.audio(64, reset(), button(kFaceS, true));
    auto off = noteEvent(CLAP_EVENT_NOTE_OFF, -1);
    off.channel = -1;
    off.port_index = -1;
    d.audio(64, off);
    CHECK(d.impl->heldKeys()[0] == 1ull << 60);
    auto choke = noteEvent(CLAP_EVENT_NOTE_CHOKE, 60);
    choke.channel = -1;
    auto out = d.audio(64, choke);
    CHECK(d.impl->heldKeys()[0] == 1ull << 60);
    // the plugin's own notes are never reported to the host
    d.audio(64, button(kFaceS, false));
    CHECK(out.find<clap_event_note_t>(0, CLAP_EVENT_NOTE_END).empty());
}

TEST_CASE("saw filter embedded: the stick ring follows its arc")
{
    constexpr clap_id kStickL = 190, kStickRing = 191;
    Device d;
    // seven lights from 7:30 round to 4:30, the top one fourth
    d.host.addLeftStick(kStickL, kStickRing, 7, 225, 270);
    d.eh->hardware_changed(d.plugin);
    CHECK(d.eh->input_routing(d.plugin, kStickL, CLAP_EMBEDDED_HARDWARE_EVENT_AXIS) ==
          (CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS | CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD));
    CHECK(d.eh->output_routing(d.plugin, kStickRing, CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS) ==
          CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD);

    auto brightest = [&](const Events &out) {
        auto ring = d.pixels(out, kStickRing);
        REQUIRE(ring.size() == 1);
        REQUIRE(ring[0]->count == 7);
        auto *c = clap_embedded_hardware_pixels_colors_const(ring[0]);
        uint32_t best = 0;
        for (uint32_t i = 1; i < ring[0]->count; ++i)
            if (c[i].alpha > c[best].alpha)
                best = i;
        return best;
    };
    d.main(reset());
    CHECK(brightest(d.main(axis(kStickL, 0, 1))) == 3);
    CHECK(brightest(d.main(axis(kStickL, -1, -1))) == 0);
    CHECK(brightest(d.main(axis(kStickL, 1, -1))) == 6);
    // the top light is red, as the hue goes round from 12 o'clock
    auto out = d.main(axis(kStickL, 0, 1));
    auto *c = clap_embedded_hardware_pixels_colors_const(d.pixels(out, kStickRing)[0]);
    CHECK(c[3].red == 255);
    CHECK(c[3].green == 0);
}

TEST_CASE("saw filter embedded: a status light without focus waits on its own")
{
    constexpr clap_id kOtherPanel = 2;
    Device d;
    d.host.moveToPanel(kStatus, kOtherPanel);
    d.eh->hardware_changed(d.plugin);
    d.main(reset(), focus(false, kOtherPanel));
    // nothing else is sent again while the status light waits
    for (int i = 0; i < 3; ++i) {
        auto out = d.main();
        CHECK(out.list.empty());
    }
    auto out = d.main(focus(true, kOtherPanel));
    CHECK(d.pixels(out, kStatus).size() == 1);
    CHECK(d.pixels(out, kRing).empty());
    CHECK(d.main().list.empty());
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

TEST_CASE("saw filter embedded: pixels/2 redraws only what changed")
{
    constexpr uint32_t W = 640, H = 480;
    constexpr uint32_t kJunk = 0xdeadbeef;
    Device d;
    REQUIRE(d.openScreen());
    std::vector<uint32_t> buf(W * H, kJunk);
    clap_embedded_hardware_pixels_surface_t surface{};
    surface.data = buf.data();
    surface.stride_bytes = W * 4;
    surface.color_format = CLAP_EMBEDDED_HARDWARE_DISPLAY_COLOR_FORMAT_XRGB8888;
    clap_embedded_hardware_rect_t damage[8]{};
    surface.damage_capacity = 8;
    surface.damage = damage;
    clap_embedded_hardware_frame_t frame{};
    frame.api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
    frame.surface.pixels = &surface;
    frame.width = W;
    frame.height = H;
    auto render = [&](uint32_t age) {
        surface.buffer_age = age;
        surface.damage_count = 99;
        return d.eh->display_render(d.plugin, kScreen, &frame);
    };
    auto junkLeft = [&] { return std::count(buf.begin(), buf.end(), kJunk); };
    auto rowRect = [](int row) { return displayRegion(W, H, kRegionFirstRow + row, false); };
    auto listed = [&](uint32_t i, const deh::Rect &r) {
        return damage[i].x == (uint32_t)r.x && damage[i].y == (uint32_t)r.y &&
               damage[i].width == (uint32_t)r.w && damage[i].height == (uint32_t)r.h;
    };

    // the first frame draws everything, whatever the buffer claims to hold
    REQUIRE(render(1) == CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED);
    CHECK(surface.damage_count == 0);
    CHECK(junkLeft() == 0);

    CHECK(render(1) == CLAP_EMBEDDED_HARDWARE_RENDER_UNCHANGED);
    CHECK(render(0) == CLAP_EMBEDDED_HARDWARE_RENDER_UNCHANGED);

    // a param's value changes its row and nothing else
    d.impl->editOnce(3, -20.0);
    auto before = buf;
    REQUIRE(render(1) == CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED);
    REQUIRE(surface.damage_count == 1);
    auto row = rowRect(3);
    CHECK(listed(0, row));
    DisplayState s;
    s.values = d.impl->values();
    deh::Canvas full((int)W, (int)H);
    renderDisplay(full, s);
    int outside = 0, wrong = 0;
    for (uint32_t y = 0; y < H; ++y)
        for (uint32_t x = 0; x < W; ++x) {
            auto at = y * W + x;
            outside += !row.contains((int)x, (int)y) && buf[at] != before[at];
            wrong += buf[at] != full.pixel((int)x, (int)y);
        }
    CHECK(outside == 0);
    CHECK(wrong == 0);

    // moving the selection changes the two rows it leaves and lands on
    d.main(button(kDown, true));
    REQUIRE(render(1) == CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED);
    REQUIRE(surface.damage_count == 2);
    CHECK(listed(0, rowRect(0)));
    CHECK(listed(1, rowRect(1)));

    // a buffer of no known age is drawn whole and lists nothing
    d.impl->editOnce(3, -10.0);
    std::fill(buf.begin(), buf.end(), kJunk);
    REQUIRE(render(0) == CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED);
    CHECK(surface.damage_count == 0);
    CHECK(junkLeft() == 0);

    // as is one where the changes outnumber the room for them
    surface.damage_capacity = 1;
    d.main(button(kDown, true));
    std::fill(buf.begin(), buf.end(), kJunk);
    REQUIRE(render(1) == CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED);
    CHECK(surface.damage_count == 0);
    CHECK(junkLeft() == 0);

    // closing forgets the last frame
    d.eh->display_close(d.plugin, kScreen);
    REQUIRE(d.openScreen());
    std::fill(buf.begin(), buf.end(), kJunk);
    REQUIRE(render(1) == CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED);
    CHECK(junkLeft() == 0);
}
