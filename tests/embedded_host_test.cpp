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

#include "fake_embedded_plugin.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <set>
#include <thread>

using namespace fake;
using namespace deh::embedded;

namespace
{
constexpr uint32_t P = CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS;
constexpr uint32_t M = CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD;
constexpr uint16_t kButton = CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON;
constexpr uint16_t kReset = CLAP_EMBEDDED_HARDWARE_EVENT_RESET;
constexpr uint16_t kFocus = CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS;
constexpr uint16_t kPixels = CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS;

using Button = clap_embedded_hardware_event_button_t;
using Reset = clap_embedded_hardware_event_reset_t;
using Focus = clap_embedded_hardware_event_focus_t;

// the types of what arrived, for comparing sequences
std::vector<uint16_t> types(const std::vector<Received> &events)
{
    std::vector<uint16_t> r;
    for (auto &e : events)
        r.push_back(e.type());
    return r;
}

clap_color_t colour(uint8_t i)
{
    return {255, i, (uint8_t)(i * 2), (uint8_t)(i * 3)};
}
} // namespace

TEST_CASE("embedded host: offers the registry and the extension")
{
    Rig r;
    REQUIRE(r.created);
    CHECK(r.fake.hw);
    CHECK(r.fake.registry);
    CHECK(r.fake.queried);
    CHECK(r.fake.space == kSpaceId);
    uint16_t other = 7;
    CHECK_FALSE(r.fake.registry->query(r.fake.host, "com.example.other", &other));
    CHECK(other == UINT16_MAX);

    auto *hw = r.fake.hw;
    auto *h = r.fake.host;
    REQUIRE(hw->count_devices(h) == 1);
    clap_embedded_hardware_device_info_t info{};
    REQUIRE(hw->get_device(h, 0, &info));
    CHECK_FALSE(hw->get_device(h, 1, &info));
    CHECK(info.id == ids::kDevice);
    CHECK(info.flags == CLAP_EMBEDDED_HARDWARE_DEVICE_HOST);
    CHECK(std::string(info.model_id) == "org.example.dev-embedded-host.handheld");
    CHECK(hw->count_panels(h, ids::kDevice) == 2);
    CHECK(hw->count_panels(h, 999) == 0);
    uint32_t elements = 0;
    std::set<clap_id> seen;
    for (uint32_t p = 0; p < 2; ++p) {
        clap_embedded_hardware_panel_info_t panel{};
        REQUIRE(hw->get_panel(h, ids::kDevice, p, &panel));
        CHECK(panel.device_id == ids::kDevice);
        uint32_t n = hw->count_elements(h, panel.id);
        for (uint32_t i = 0; i < n; ++i) {
            clap_embedded_hardware_element_info_t e{};
            REQUIRE(hw->get_element(h, panel.id, i, &e));
            CHECK(e.panel_id == panel.id);
            CHECK(seen.insert(e.id).second);
        }
        clap_embedded_hardware_element_info_t past{};
        CHECK_FALSE(hw->get_element(h, panel.id, n, &past));
        elements += n;
    }
    CHECK(elements == 24);
    CHECK(hw->count_elements(h, ids::kDevice) == 0);

    char colour[16];
    CHECK(hw->get_property(h, ids::kDevice, "housing_color", colour, sizeof(colour)) == 7);
    CHECK(std::string(colour) == kDefaultHousingColor);
    char tiny[4];
    CHECK(hw->get_property(h, ids::kPanelShoulders, "housing_color", tiny, sizeof(tiny)) == 7);
    CHECK(std::string(tiny) == "#1e");
    CHECK(hw->get_property(h, 99, "housing_color", colour, sizeof(colour)) == -1);
    CHECK(hw->get_property(h, ids::kDevice, "nope", colour, sizeof(colour)) == -1);
    CHECK(colour[0] == 0);
    CHECK(hw->display_is_api_supported(h, ids::kScreen, "pixels/2"));
    CHECK_FALSE(hw->display_is_api_supported(h, ids::kScreen, "pixels/1"));
    CHECK_FALSE(hw->display_is_api_supported(h, ids::kScreen, "gles/3"));
    CHECK_FALSE(hw->display_is_api_supported(h, ids::kStatusLed, "pixels/2"));
    auto t0 = hw->get_time_ns(h);
    CHECK(hw->get_time_ns(h) >= t0);
}

TEST_CASE("embedded host: details are read by type, with room for the struct")
{
    Rig r;
    auto *hw = r.fake.hw;
    auto *h = r.fake.host;
    clap_embedded_hardware_detail_light_t light;
    std::memset(&light, 0xee, sizeof(light));
    REQUIRE(hw->get_element_detail(h, ids::kStickRRing, CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT,
                                   &light.header, sizeof(light)));
    CHECK(light.header.type == CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT);
    CHECK(light.header.size == sizeof(light));
    CHECK(light.pixel_count == 1);
    CHECK(light.arc_sweep_deg == 0);

    // a newer plugin's bigger struct gets the rest zeroed
    struct
    {
        clap_embedded_hardware_detail_display_t d;
        uint32_t later[4];
    } big;
    std::memset(&big, 0xee, sizeof(big));
    REQUIRE(hw->get_element_detail(h, ids::kScreen, CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY,
                                   &big.d.header, sizeof(big)));
    CHECK(big.d.width == 640);
    CHECK(big.later[0] == 0);
    CHECK(big.later[3] == 0);

    clap_embedded_hardware_detail_axes_t axes{};
    CHECK(hw->get_element_detail(h, ids::kStickL, CLAP_EMBEDDED_HARDWARE_DETAIL_AXES, &axes.header,
                                 sizeof(axes)));
    CHECK(axes.axis_count == 2);
    // a detail the element does not have, an unknown id, too little room
    CHECK_FALSE(hw->get_element_detail(h, ids::kStickL, CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT,
                                       &light.header, sizeof(light)));
    CHECK_FALSE(hw->get_element_detail(h, 999, CLAP_EMBEDDED_HARDWARE_DETAIL_AXES, &axes.header,
                                       sizeof(axes)));
    CHECK(r.host().diagnostics().badQueries == 0);
    CHECK_FALSE(hw->get_element_detail(h, ids::kStickL, CLAP_EMBEDDED_HARDWARE_DETAIL_AXES,
                                       &axes.header, sizeof(axes) - 4));
    CHECK(r.host().diagnostics().badQueries == 1);
}

TEST_CASE("embedded host: get_input_state answers with the event a RESET would replay")
{
    Rig r;
    auto *hw = r.fake.hw;
    auto *h = r.fake.host;
    clap_embedded_hardware_event_button_t b{};
    REQUIRE(hw->get_input_state(h, ids::kFaceSouth, kButton, &b.header, sizeof(b)));
    CHECK(b.header.size == sizeof(b));
    CHECK(b.header.space_id == kSpaceId);
    CHECK(b.header.type == kButton);
    CHECK_FALSE(b.header.flags & CLAP_EVENT_IS_LIVE);
    CHECK(b.element_id == ids::kFaceSouth);
    CHECK(b.pressed == 0);
    r.host().press(ids::kFaceSouth, true);
    REQUIRE(hw->get_input_state(h, ids::kFaceSouth, kButton, &b.header, sizeof(b)));
    CHECK(b.pressed == 1);

    r.host().setAxes(ids::kStickL, 0.25, -0.5);
    clap_embedded_hardware_event_axis_t a{};
    REQUIRE(hw->get_input_state(h, ids::kStickL, CLAP_EMBEDDED_HARDWARE_EVENT_AXIS, &a.header,
                                sizeof(a)));
    CHECK(a.axis_count == 2);
    CHECK(a.values[0] == 0.25);
    CHECK(a.values[1] == -0.5);

    // outputs, types the element does not send, unknown ids, too little room
    CHECK_FALSE(hw->get_input_state(h, ids::kStatusLed, kButton, &b.header, sizeof(b)));
    CHECK_FALSE(hw->get_input_state(h, ids::kFaceSouth, CLAP_EMBEDDED_HARDWARE_EVENT_AXIS,
                                    &a.header, sizeof(a)));
    CHECK_FALSE(hw->get_input_state(h, 999, kButton, &b.header, sizeof(b)));
    CHECK_FALSE(hw->get_input_state(h, ids::kFaceSouth, kButton, &b.header, sizeof(b) - 8));
    CHECK(r.host().diagnostics().badQueries == 1);
}

TEST_CASE("embedded host: nothing before the opt in, and routing only after init")
{
    SECTION("a plugin which never asks gets nothing")
    {
        Rig r([](Plugin &p) { p.queryInInit = false; });
        r.activate();
        r.host().press(ids::kFaceSouth, true);
        r.process();
        r.idle();
        CHECK(r.fake.inputAsks.empty());
        CHECK(r.fake.outputAsks.empty());
        CHECK(r.fake.audioIn.empty());
        CHECK(r.fake.mainIn.empty());
        CHECK_FALSE(r.fake.called("process_main_thread"));
        CHECK_FALSE(r.host().optedIn());
        CHECK(r.host().diagnostics().eventsBeforeOptIn == 0);
        // and the host keeps its own lights
        std::vector<clap_color_t> c;
        REQUIRE(r.host().shownPixels(ids::kStatusLed, c));
        CHECK(c[0].alpha > 0);
    }

    SECTION("asking in init: routing waits for init to return")
    {
        Rig r;
        CHECK(r.fake.asksDuringInit == 0);
        CHECK_FALSE(r.fake.inputAsks.empty());
        CHECK(r.host().optedIn());
    }

    SECTION("asking later starts delivery on the next idle, outside the plugin's call")
    {
        Rig r([](Plugin &p) { p.queryInInit = false; });
        r.activate();
        r.process();
        r.fake.query();
        CHECK(r.fake.inputAsks.empty());
        r.idle();
        CHECK_FALSE(r.fake.inputAsks.empty());
        // already processing, so the audio thread gets its reset now
        r.process();
        REQUIRE_FALSE(r.fake.audioIn.empty());
        CHECK(r.fake.audioIn[0].type() == kReset);
        REQUIRE_FALSE(r.fake.mainIn.empty());
        CHECK(r.fake.mainIn[0].type() == kReset);
    }
}

TEST_CASE("embedded host: routing is asked once per element and type, and followed")
{
    Rig r([](Plugin &p) {
        p.inputRoute = [](clap_id id, uint16_t) -> uint32_t {
            if (id == ids::kFaceSouth)
                return P;
            if (id == ids::kFaceEast)
                return M;
            if (id == ids::kFaceWest)
                return P | M;
            return 0;
        };
    });
    std::set<std::pair<clap_id, uint16_t>> asked(r.fake.inputAsks.begin(), r.fake.inputAsks.end());
    CHECK(asked.size() == r.fake.inputAsks.size());
    // 17 buttons and two sticks, one type each
    CHECK(asked.size() == 19);
    CHECK(asked.count({ids::kStickL, CLAP_EMBEDDED_HARDWARE_EVENT_AXIS}));
    CHECK(asked.count({ids::kStickRClick, kButton}));
    std::set<std::pair<clap_id, uint16_t>> outs(r.fake.outputAsks.begin(), r.fake.outputAsks.end());
    CHECK(outs.size() == 5);
    CHECK(outs.count({ids::kScreen, CLAP_EMBEDDED_HARDWARE_EVENT_TEXT}));
    CHECK(outs.count({ids::kRumble, CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE}));
    CHECK(outs.count({ids::kStickLRing, kPixels}));
    CHECK(outs.count({ids::kStickRRing, kPixels}));

    r.activate();
    r.process();
    r.idle();
    r.fake.audioIn.clear();
    r.fake.mainIn.clear();

    for (auto id : {ids::kFaceSouth, ids::kFaceEast, ids::kFaceWest, ids::kFaceNorth})
        r.host().press(id, true);
    r.process();
    r.idle();
    auto audio = r.fake.of(r.fake.audioIn, kButton);
    auto main = r.fake.of(r.fake.mainIn, kButton);
    REQUIRE(audio.size() == 2);
    REQUIRE(main.size() == 2);
    CHECK(audio[0]->as<Button>().element_id == ids::kFaceSouth);
    CHECK(audio[1]->as<Button>().element_id == ids::kFaceWest);
    CHECK(main[0]->as<Button>().element_id == ids::kFaceEast);
    CHECK(main[1]->as<Button>().element_id == ids::kFaceWest);
    for (auto *e : {audio[0], audio[1], main[0], main[1]}) {
        CHECK(e->header()->flags & CLAP_EVENT_IS_LIVE);
        CHECK(e->as<Button>().pressed == 1);
        CHECK(e->as<Button>().timestamp_ns > 0);
        CHECK(e->header()->size == sizeof(Button));
        CHECK(e->header()->time == 0);
    }
    // the same press carries the same timestamp on both threads
    CHECK(audio[1]->as<Button>().timestamp_ns == main[1]->as<Button>().timestamp_ns);
    // a second press of a held button is not a press
    r.host().press(ids::kFaceSouth, true);
    r.process();
    CHECK(r.fake.of(r.fake.audioIn, kButton).size() == 2);
}

TEST_CASE("embedded host: flags outside the two route bits are a problem")
{
    Rig r([](Plugin &p) { p.inputRoute = [](clap_id, uint16_t) -> uint32_t { return 0x7; }; });
    CHECK(r.host().diagnostics().routingBadFlags == 19);
    CHECK(r.host().inputRouting(ids::kFaceSouth, kButton) == (P | M));
}

TEST_CASE("embedded host: RESET and replay per thread")
{
    Rig r([](Plugin &p) {
        p.inputRoute = [](clap_id id, uint16_t) -> uint32_t {
            if (id == ids::kFaceSouth)
                return P | M;
            if (id == ids::kDpadUp)
                return M;
            if (id == ids::kL1)
                return P;
            return 0;
        };
    });
    // the main thread's reset came when routing was first asked
    r.idle();
    REQUIRE(types(r.fake.mainIn) == std::vector<uint16_t>{kReset});
    CHECK(r.fake.mainIn[0].as<Reset>().panel_id == CLAP_INVALID_ID);
    CHECK_FALSE(r.fake.mainIn[0].header()->flags & CLAP_EVENT_IS_LIVE);
    r.fake.mainIn.clear();

    // held before processing starts: the first block replays them after its reset
    r.host().press(ids::kFaceSouth, true);
    r.host().press(ids::kDpadUp, true);
    r.host().press(ids::kL1, true);
    r.activate();
    r.process();
    REQUIRE(types(r.fake.audioIn) == std::vector<uint16_t>{kReset, kButton, kButton});
    std::set<clap_id> replayed;
    for (size_t i = 1; i < 3; ++i) {
        auto &b = r.fake.audioIn[i].as<Button>();
        CHECK(b.pressed == 1);
        CHECK_FALSE(b.header.flags & CLAP_EVENT_IS_LIVE);
        replayed.insert(b.element_id);
    }
    CHECK(replayed == std::set<clap_id>{ids::kFaceSouth, ids::kL1});
    // presses made before the start are not delivered again as live ones
    r.process();
    CHECK(r.fake.audioIn.size() == 3);

    // a restart resets again
    r.fake.audioIn.clear();
    r.instance.requestStopProcessing();
    r.process();
    r.host().press(ids::kL1, false);
    r.instance.requestStartProcessing();
    r.process();
    REQUIRE(types(r.fake.audioIn) == std::vector<uint16_t>{kReset, kButton});
    CHECK(r.fake.audioIn[1].as<Button>().element_id == ids::kFaceSouth);

    // routed away from the main thread: a reset there with what is still routed to it
    r.fake.audioIn.clear();
    r.idle();
    r.fake.mainIn.clear();
    r.fake.inputRoute = [](clap_id id, uint16_t) -> uint32_t {
        if (id == ids::kFaceSouth)
            return P | M;
        return id == ids::kL1 ? P : 0;
    };
    r.fake.hw->routing_changed(r.fake.host);
    CHECK(r.fake.mainIn.empty());
    r.idle();
    REQUIRE(types(r.fake.mainIn) == std::vector<uint16_t>{kReset, kButton});
    CHECK(r.fake.mainIn[1].as<Button>().element_id == ids::kFaceSouth);
    r.process();
    CHECK(r.fake.audioIn.empty());

    // and from the audio thread
    r.fake.inputRoute = [](clap_id id, uint16_t) -> uint32_t {
        return id == ids::kFaceSouth ? M : 0;
    };
    r.fake.hw->routing_changed(r.fake.host);
    r.idle();
    r.process();
    CHECK(types(r.fake.audioIn) == std::vector<uint16_t>{kReset});
}

TEST_CASE("embedded host: every press is followed by one release between resets")
{
    Rig r;
    r.activate();
    r.process();
    r.idle();
    r.fake.audioIn.clear();
    r.fake.mainIn.clear();
    for (int i = 0; i < 3; ++i) {
        r.host().press(ids::kStart, true);
        r.host().press(ids::kStart, true);
        r.host().press(ids::kStart, false);
        r.host().press(ids::kStart, false);
    }
    r.process();
    r.idle();
    for (auto *events : {&r.fake.audioIn, &r.fake.mainIn}) {
        auto b = r.fake.of(*events, kButton);
        REQUIRE(b.size() == 6);
        for (size_t i = 0; i < b.size(); ++i)
            CHECK(b[i]->as<Button>().pressed == (i % 2 == 0 ? 1u : 0u));
    }
}

TEST_CASE("embedded host: the menu takes the main panel's inputs and focus")
{
    Rig r;
    r.activate();
    r.process();
    r.idle();
    r.host().press(ids::kFaceSouth, true);
    r.process();
    r.idle();
    r.fake.audioIn.clear();
    r.fake.mainIn.clear();

    r.host().menuOpen(true);
    CHECK_FALSE(r.host().panelFocused(ids::kPanelMain));
    CHECK(r.host().panelFocused(ids::kPanelShoulders));
    r.host().press(ids::kDpadUp, true);
    r.host().press(ids::kL1, true);
    r.process();
    r.idle();
    for (auto *events : {&r.fake.audioIn, &r.fake.mainIn}) {
        REQUIRE(types(*events) == std::vector<uint16_t>{kReset, kFocus, kButton});
        CHECK((*events)[0].as<Reset>().panel_id == ids::kPanelMain);
        CHECK((*events)[1].as<Focus>().panel_id == ids::kPanelMain);
        CHECK((*events)[1].as<Focus>().focused == 0);
        CHECK((*events)[2].as<Button>().element_id == ids::kL1);
    }

    // a restart while the menu is up: everything resets, the main panel stays unfocused
    r.fake.audioIn.clear();
    r.instance.requestStopProcessing();
    r.process();
    r.instance.requestStartProcessing();
    r.process();
    REQUIRE(types(r.fake.audioIn) == std::vector<uint16_t>{kReset, kButton, kFocus});
    CHECK(r.fake.audioIn[0].as<Reset>().panel_id == CLAP_INVALID_ID);
    CHECK(r.fake.audioIn[1].as<Button>().element_id == ids::kL1);
    CHECK(r.fake.audioIn[2].as<Focus>().focused == 0);

    r.fake.audioIn.clear();
    r.fake.mainIn.clear();
    r.host().menuOpen(false);
    r.process();
    r.idle();
    for (auto *events : {&r.fake.audioIn, &r.fake.mainIn}) {
        // the face button and the d-pad are still held
        REQUIRE(types(*events) == std::vector<uint16_t>{kReset, kButton, kButton, kFocus});
        CHECK((*events)[0].as<Reset>().panel_id == ids::kPanelMain);
        std::set<clap_id> held = {(*events)[1].as<Button>().element_id,
                                  (*events)[2].as<Button>().element_id};
        CHECK(held == std::set<clap_id>{ids::kFaceSouth, ids::kDpadUp});
        CHECK((*events)[3].as<Focus>().focused == 1);
    }
    CHECK(r.host().panelFocused(ids::kPanelMain));
}

TEST_CASE("embedded host: outputs from a thread the plugin did not route are ignored")
{
    Rig r([](Plugin &p) {
        p.outputRoute = [](clap_id id, uint16_t) -> uint32_t {
            return id == ids::kStickRRing ? M : 0;
        };
    });
    r.activate();
    r.process();
    r.idle();
    std::vector<clap_color_t> shown;
    r.fake.audioOut.push_back(
        pixels(ids::kStickRRing, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(9)}));
    r.process();
    r.idle();
    CHECK(r.host().diagnostics().unroutedOutputs == 1);
    REQUIRE(r.host().shownPixels(ids::kStickRRing, shown));
    CHECK(shown[0].alpha == 0);

    r.fake.mainOut.push_back(
        pixels(ids::kStickRRing, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(9)}));
    r.fake.hw->request_process_main_thread(r.fake.host);
    r.idle();
    REQUIRE(r.host().shownPixels(ids::kStickRRing, shown));
    CHECK(shown[0].red == 9);

    // the status led is left to the host, which keeps it dim white
    r.fake.mainOut.push_back(
        pixels(ids::kStatusLed, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH, {colour(1)}));
    r.fake.hw->request_process_main_thread(r.fake.host);
    r.idle();
    CHECK(r.host().diagnostics().unroutedOutputs == 2);
    REQUIRE(r.host().shownPixels(ids::kStatusLed, shown));
    CHECK(shown[0].red == 255);
    CHECK_FALSE(r.host().pluginOwns(ids::kStatusLed));
}

TEST_CASE("embedded host: PIXELS of any length come through the audio queue")
{
    // the handheld's rings are one light each, so give one of them 24
    auto device = makeHandheld();
    device.details[(size_t)device.elementIndex(ids::kStickRRing)].light.pixel_count = 24;
    Rig r([](Plugin &p) { p.outputRoute = [](clap_id, uint16_t) -> uint32_t { return P; }; },
          device);
    r.activate();
    r.process();
    r.idle();
    std::vector<clap_color_t> ring;
    for (uint8_t i = 0; i < 24; ++i)
        ring.push_back(colour(i + 1));
    r.fake.audioOut.push_back(
        pixels(ids::kStickRRing, 0, 24, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH, ring));
    r.process();
    r.idle();
    std::vector<clap_color_t> shown;
    REQUIRE(r.host().shownPixels(ids::kStickRRing, shown));
    REQUIRE(shown.size() == 24);
    for (uint8_t i = 0; i < 24; ++i)
        CHECK(shown[i].red == i + 1);

    // a fill of every pixel, then a run in the middle which keeps the rest
    r.fake.audioOut.push_back(
        pixels(ids::kStickRRing, 0, UINT32_MAX, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(50)}));
    r.fake.audioOut.push_back(pixels(ids::kStickRRing, 4, 3, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH,
                                     {colour(60), colour(61), colour(62)}));
    r.process();
    r.idle();
    REQUIRE(r.host().shownPixels(ids::kStickRRing, shown));
    CHECK(shown[0].red == 50);
    CHECK(shown[4].red == 60);
    CHECK(shown[6].red == 62);
    CHECK(shown[7].red == 50);
    CHECK(shown[23].red == 50);

    // past the end is ignored, not wrong
    r.fake.audioOut.push_back(pixels(ids::kStickRRing, 23, 2, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH,
                                     {colour(70), colour(71)}));
    r.process();
    r.idle();
    REQUIRE(r.host().shownPixels(ids::kStickRRing, shown));
    CHECK(shown[23].red == 70);
    CHECK(r.host().diagnostics().invalidOutputs == 0);
    CHECK(r.host().diagnostics().pixelsSizeMismatch == 0);

    // a size that does not match the count is dropped
    r.fake.audioOut.push_back(
        pixels(ids::kStickRRing, 0, 16, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH, {colour(80)}));
    r.fake.audioOut.push_back(
        pixels(ids::kStickRRing, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(81)}, 4));
    r.process();
    r.idle();
    CHECK(r.host().diagnostics().pixelsSizeMismatch == 2);
    REQUIRE(r.host().shownPixels(ids::kStickRRing, shown));
    CHECK(shown[0].red == 50);

    // unknown ids, wrong kinds, wrong spaces
    r.fake.audioOut.push_back(pixels(999, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(1)}));
    r.fake.audioOut.push_back(
        pixels(ids::kScreen, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(1)}));
    auto rumble = event<clap_embedded_hardware_event_rumble_t>(CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE);
    rumble.element_id = ids::kRumble;
    rumble.intensity = 2.0;
    rumble.duration_ms = 100;
    r.fake.audioOut.push_back(bytesOf(rumble));
    r.process();
    r.idle();
    CHECK(r.host().diagnostics().unknownElements == 1);
    CHECK(r.host().diagnostics().invalidOutputs == 2);
}

TEST_CASE("embedded host: set_pixels follows the main thread route")
{
    Rig r([](Plugin &p) {
        p.outputRoute = [](clap_id id, uint16_t) -> uint32_t {
            return id == ids::kStatusLed ? M : P;
        };
    });
    auto *hw = r.fake.hw;
    clap_color_t c = colour(33);
    CHECK(hw->set_pixels(r.fake.host, ids::kStatusLed, 0, 1, &c));
    CHECK_FALSE(hw->set_pixels(r.fake.host, ids::kStickRRing, 0, 1, &c));
    CHECK_FALSE(hw->set_pixels(r.fake.host, ids::kScreen, 0, 1, &c));
    CHECK_FALSE(hw->set_pixels(r.fake.host, 999, 0, 1, &c));
    std::vector<clap_color_t> shown;
    REQUIRE(r.host().shownPixels(ids::kStatusLed, shown));
    CHECK(shown[0].red == 33);
    CHECK(r.host().diagnostics().setPixelsRejected == 3);
}

TEST_CASE("embedded host: frames are rendered on request, coalesced, once per refresh")
{
    Rig r;
    CHECK(r.fake.called("open 70"));
    CHECK(r.fake.called("visible 70 1"));
    // pixels/2 draws at the display's own size
    CHECK(r.fake.lastCanvasWidth == 640);
    CHECK(r.fake.lastCanvasHeight == 480);
    // one render after becoming visible, without a request
    CHECK(r.fake.renders == 0);
    r.host().tick();
    CHECK(r.fake.renders == 1);
    r.host().tick();
    CHECK(r.fake.renders == 1);

    for (int i = 0; i < 5; ++i)
        r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    r.host().tick();
    CHECK(r.fake.renders == 2);
    CHECK(r.fake.ages == std::vector<uint32_t>{0, 1});

    EmbeddedHost::DisplayView v;
    REQUIRE(r.host().display(ids::kScreen, v));
    CHECK(v.claimed);
    CHECK(v.width == 640);
    REQUIRE(v.pixels);
    CHECK(v.pixels[0] == 0x00102032u);
    CHECK(v.pixels[640 * 480 - 1] == 0x00102032u);

    // UNCHANGED presents nothing and keeps the buffer's age
    r.fake.renderResult = CLAP_EMBEDDED_HARDWARE_RENDER_UNCHANGED;
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    REQUIRE(r.host().display(ids::kScreen, v));
    CHECK(v.frames == 2);
    CHECK(v.pixels[0] == 0x00102032u);

    // FAILED keeps the previous frame and leaves the buffer unknown
    r.fake.renderResult = CLAP_EMBEDDED_HARDWARE_RENDER_FAILED;
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    r.fake.renderResult = CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED;
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    CHECK(r.fake.ages == std::vector<uint32_t>{0, 1, 1, 1, 0});
    REQUIRE(r.host().display(ids::kScreen, v));
    CHECK(v.frames == 3);
    auto d = r.host().diagnostics();
    CHECK(d.rendersUnchanged == 1);
    CHECK(d.rendersKept == 1);
    CHECK(d.badRenderResult == 0);

    // animation from inside render asks for the next refresh, not another render now
    r.fake.animate = true;
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    CHECK(r.fake.renders == 6);
    r.host().tick();
    CHECK(r.fake.renders == 7);

    r.fake.hw->display_request_frame(r.fake.host, ids::kStatusLed);
    r.idle();
    CHECK(r.host().diagnostics().badFrameRequests == 1);
    CHECK(r.host().diagnostics().guardViolations == 0);
}

TEST_CASE("embedded host: only the damage listed reaches the screen")
{
    Rig r;
    r.host().tick();
    EmbeddedHost::DisplayView v;
    REQUIRE(r.host().display(ids::kScreen, v));
    REQUIRE(v.pixels[0] == 0x00102031u);

    // the second render repaints everything but lists one rect
    r.fake.damage = {{10, 20, 30, 40}};
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    REQUIRE(r.host().display(ids::kScreen, v));
    CHECK(v.pixels[20 * 640 + 10] == 0x00102032u);
    CHECK(v.pixels[59 * 640 + 39] == 0x00102032u);
    CHECK(v.pixels[0] == 0x00102031u);
    CHECK(v.pixels[60 * 640 + 40] == 0x00102031u);
    CHECK(r.host().diagnostics().rendersDamaged == 1);

    // a rect outside the canvas is a problem, and the whole canvas goes up instead
    r.fake.damage = {{600, 0, 100, 10}};
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    REQUIRE(r.host().display(ids::kScreen, v));
    CHECK(v.pixels[0] == 0x00102033u);
    CHECK(r.host().diagnostics().badDamage == 1);

    // so is a result which is not one
    r.fake.damage.clear();
    r.fake.renderResult = 7;
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    CHECK(r.host().diagnostics().badRenderResult == 1);
}

TEST_CASE("embedded host: displays nobody shows are hidden and not rendered")
{
    Rig r;
    r.host().tick();
    CHECK(r.fake.renders == 1);
    r.fake.calls.clear();
    r.host().setShown(false);
    CHECK(r.fake.calls == std::vector<std::string>{"visible 70 0"});
    r.fake.hw->display_request_frame(r.fake.host, ids::kScreen);
    r.host().tick();
    CHECK(r.fake.renders == 1);

    // a suspend and resume while hidden keeps it hidden
    r.instance.suspendDevice();
    r.instance.resumeDevice();
    r.host().tick();
    CHECK_FALSE(r.fake.called("visible 70 1"));

    r.host().setShown(true);
    CHECK(r.fake.called("visible 70 1"));
    r.host().tick();
    CHECK(r.fake.renders == 2);
}

TEST_CASE("embedded host: writes outside the display buffer are caught")
{
    Rig r([](Plugin &p) { p.overdraw = 20; });
    r.host().tick();
    CHECK(r.fake.renders == 1);
    CHECK(r.host().diagnostics().guardViolations == 1);
}

TEST_CASE("embedded host: suspend turns lights off and resume restores them, not rumble")
{
    Rig r([](Plugin &p) { p.outputRoute = [](clap_id, uint16_t) -> uint32_t { return P | M; }; });
    r.activate();
    r.process();
    r.idle();
    r.host().tick();
    auto rumble = event<clap_embedded_hardware_event_rumble_t>(CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE);
    rumble.element_id = ids::kRumble;
    rumble.intensity = 0.5;
    rumble.duration_ms = 4000;
    r.fake.audioOut.push_back(bytesOf(rumble));
    r.fake.audioOut.push_back(
        pixels(ids::kStatusLed, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(40)}));
    r.process();
    r.idle();
    CHECK(r.host().rumbleIntensity(ids::kRumble) == 0.5);
    std::vector<clap_color_t> shown;
    r.host().shownPixels(ids::kStatusLed, shown);
    CHECK(shown[0].red == 40);

    r.fake.calls.clear();
    r.fake.audioIn.clear();
    r.fake.mainIn.clear();
    auto before = r.host().nowNs();
    r.instance.suspendDevice([&] { r.process(); });
    CHECK(r.fake.calls == std::vector<std::string>{"suspend", "stop_processing", "visible 70 0"});
    CHECK(r.host().rumbleIntensity(ids::kRumble) == 0);
    r.host().shownPixels(ids::kStatusLed, shown);
    CHECK(shown[0].alpha == 0);
    // the clock stands still while asleep
    auto asleep = r.host().nowNs();
    CHECK(r.host().nowNs() == asleep);
    CHECK(asleep >= before);
    // inputs while asleep are not delivered, but their state is replayed after
    r.host().press(ids::kFaceSouth, true);
    r.process();
    r.host().tick();
    CHECK(r.fake.audioIn.empty());
    CHECK(r.fake.renders == 1);

    r.instance.resumeDevice();
    r.process();
    r.idle();
    r.host().tick();
    CHECK(r.host().nowNs() >= asleep);
    CHECK(r.fake.calls == std::vector<std::string>{"suspend", "stop_processing", "visible 70 0",
                                                   "resume", "visible 70 1", "start_processing",
                                                   "process_main_thread"});
    CHECK(r.fake.renders == 2);
    r.host().shownPixels(ids::kStatusLed, shown);
    CHECK(shown[0].red == 40);
    CHECK(r.host().rumbleIntensity(ids::kRumble) == 0);
    for (auto *events : {&r.fake.audioIn, &r.fake.mainIn}) {
        REQUIRE(types(*events) == std::vector<uint16_t>{kReset, kButton});
        CHECK_FALSE((*events)[1].header()->flags & CLAP_EVENT_IS_LIVE);
    }
}

TEST_CASE("embedded host: destroy closes displays and gives the lights back")
{
    auto r = std::make_unique<Rig>();
    std::vector<clap_color_t> shown;
    r->fake.mainOut.push_back(
        pixels(ids::kStatusLed, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(40)}));
    r->fake.hw->request_process_main_thread(r->fake.host);
    r->idle();
    r->host().shownPixels(ids::kStatusLed, shown);
    CHECK(shown[0].red == 40);
    r->instance.destroy();
    CHECK(r->fake.calls.size() >= 2);
    CHECK(r->fake.calls[r->fake.calls.size() - 2] == "close 70");
    CHECK(r->fake.calls.back() == "destroy");
    r->host().shownPixels(ids::kStatusLed, shown);
    CHECK(shown[0].red == 255);
}

TEST_CASE("embedded host: a plugin without the plugin side gets the defaults")
{
    Rig r([](Plugin &p) { p.pluginSide = false; });
    REQUIRE(r.host().optedIn());
    CHECK_FALSE(r.host().hasPluginSide());
    CHECK(r.host().inputRouting(ids::kFaceSouth, kButton) == P);
    // high rate kinds are left out unless asked for
    CHECK(r.host().inputRouting(ids::kStickL, CLAP_EMBEDDED_HARDWARE_EVENT_AXIS) == 0);
    CHECK(r.host().outputRouting(ids::kStickRRing, kPixels) == (P | M));
    r.activate();
    r.process();
    r.host().press(ids::kStart, true);
    r.host().setAxes(ids::kStickL, 0.5, -0.25);
    r.process();
    r.idle();
    REQUIRE(types(r.fake.audioIn) == std::vector<uint16_t>{kReset, kButton});
    CHECK(r.fake.mainIn.empty());
    EmbeddedHost::DisplayView v;
    REQUIRE(r.host().display(ids::kScreen, v));
    CHECK_FALSE(v.claimed);
    // it may write text to the screen it cannot claim
    auto text = event<clap_embedded_hardware_event_text_t>(CLAP_EMBEDDED_HARDWARE_EVENT_TEXT);
    text.element_id = ids::kScreen;
    text.line = 2;
    std::snprintf(text.text, sizeof(text.text), "hello");
    r.fake.audioOut.push_back(bytesOf(text));
    r.process();
    r.idle();
    auto lines = r.host().textLines(ids::kScreen);
    REQUIRE(lines.size() == 30);
    CHECK(lines[2] == "hello");
}

TEST_CASE("embedded host: the plugin's request_quit reaches the listener")
{
    struct L : EmbeddedHost::Listener
    {
        std::string reason;
        int outputs{0};
        void quitRequested(const std::string &r) override { reason = r; }
        void outputsChanged() override { ++outputs; }
    } l;
    Rig r;
    r.host().addListener(&l);
    r.fake.hw->request_quit(r.fake.host, "bye");
    CHECK(l.reason.empty());
    r.idle();
    CHECK(l.reason == "bye");
    r.host().removeListener(&l);
}

namespace
{
// the embedded events in a process list, in order
std::vector<Received> embeddedIn(const deh::InputEventList &list)
{
    std::vector<Received> r;
    for (uint32_t i = 0; i < list.size(); ++i) {
        auto *ev = list.get(i);
        if (ev->space_id != kSpaceId)
            continue;
        auto *b = reinterpret_cast<const uint8_t *>(ev);
        r.push_back({{b, b + ev->size}});
    }
    return r;
}

// fills the list with core events, leaving room for this many more
void fillLeaving(deh::InputEventList &list, uint32_t room)
{
    list.clear();
    clap_event_param_value_t pv{};
    pv.header.size = sizeof(pv);
    pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    pv.header.type = CLAP_EVENT_PARAM_VALUE;
    while (list.size() < deh::InputEventList::kCapacity - room)
        list.push(&pv.header);
}
} // namespace

TEST_CASE("embedded host: a null function in the plugin side leaves it out, without a crash")
{
    Rig r([](Plugin &p) {
        p.editExtension = [](clap_plugin_embedded_hardware_t &e) { e.suspend = nullptr; };
    });
    REQUIRE(r.created);
    CHECK_FALSE(r.host().hasPluginSide());
    CHECK(r.host().optedIn());
    CHECK(r.host().diagnostics().incompleteExtension == 1);
    REQUIRE_FALSE(r.host().diagnostics().problems.empty());
    CHECK(r.host().diagnostics().problems[0].find("suspend is null") != std::string::npos);
    CHECK(r.fake.inputAsks.empty());
    CHECK(r.host().inputRouting(ids::kFaceSouth, kButton) == P);
    r.instance.suspendDevice();
    r.instance.resumeDevice();
    CHECK_FALSE(r.fake.called("suspend"));
}

TEST_CASE("embedded host: without the plugin side an output stays the host's until written")
{
    Rig r([](Plugin &p) { p.pluginSide = false; });
    r.activate();
    r.process();
    r.idle();
    std::vector<clap_color_t> shown;
    REQUIRE(r.host().shownPixels(ids::kStatusLed, shown));
    CHECK(shown[0].red == 255);
    CHECK_FALSE(r.host().pluginOwns(ids::kStatusLed));
    CHECK_FALSE(r.host().pluginOwns(ids::kScreen));
    CHECK(r.host().textLines(ids::kScreen).empty());

    r.fake.audioOut.push_back(
        pixels(ids::kStatusLed, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {colour(12)}));
    r.process();
    r.idle();
    CHECK(r.host().pluginOwns(ids::kStatusLed));
    REQUIRE(r.host().shownPixels(ids::kStatusLed, shown));
    CHECK(shown[0].red == 12);
    CHECK_FALSE(r.host().pluginOwns(ids::kStickLRing));

    // set_pixels from the main thread hands an output over as well
    clap_color_t c = colour(7);
    CHECK(r.fake.hw->set_pixels(r.fake.host, ids::kStickLRing, 0, 1, &c));
    CHECK(r.host().pluginOwns(ids::kStickLRing));
    REQUIRE(r.host().shownPixels(ids::kStickLRing, shown));
    CHECK(shown[0].red == 7);
    CHECK(r.host().diagnostics().unroutedOutputs == 0);
}

TEST_CASE("embedded host: the clock reads whole from any thread across suspend and resume")
{
    Rig r;
    std::atomic<bool> stop{false};
    std::atomic<uint32_t> backwards{0}, reads{0};
    std::thread reader([&] {
        uint64_t last = 0;
        while (!stop.load()) {
            auto t = r.fake.hw->get_time_ns(r.fake.host);
            if (t < last)
                backwards.fetch_add(1);
            last = t;
            reads.fetch_add(1);
        }
    });
    for (int i = 0; i < 200; ++i) {
        r.host().suspendBegin();
        r.host().suspendEnd();
        auto frozen = r.host().nowNs();
        CHECK(r.host().nowNs() == frozen);
        r.host().resumeBegin();
        r.host().resumeEnd();
        CHECK(r.host().nowNs() >= frozen);
    }
    while (reads.load() < 1000) {
    }
    stop = true;
    reader.join();
    CHECK(backwards == 0);
}

TEST_CASE("embedded host: a full process event list leaves the rest for the next block")
{
    Rig r;
    auto list = std::make_unique<deh::InputEventList>();
    r.host().audioBlockStart(*list, true);
    REQUIRE(types(embeddedIn(*list)) == std::vector<uint16_t>{kReset});

    for (auto id : {ids::kFaceSouth, ids::kFaceEast, ids::kFaceWest, ids::kFaceNorth}) {
        r.host().press(id, true);
        r.host().press(id, false);
    }
    fillLeaving(*list, 3);
    r.host().audioBlockStart(*list, false);
    auto first = embeddedIn(*list);
    CHECK(list->size() == deh::InputEventList::kCapacity);
    CHECK(first.size() == 3);
    list->clear();
    r.host().audioBlockStart(*list, false);
    auto rest = embeddedIn(*list);
    CHECK(rest.size() == 5);
    first.insert(first.end(), rest.begin(), rest.end());
    REQUIRE(types(first) == std::vector<uint16_t>(8, kButton));
    for (size_t i = 0; i < first.size(); ++i)
        CHECK(first[i].as<Button>().pressed == (i % 2 == 0 ? 1u : 0u));

    // a RESET and its replay wait whole for a block with room
    r.host().press(ids::kStart, true);
    fillLeaving(*list, 1);
    r.host().audioBlockStart(*list, true);
    CHECK(embeddedIn(*list).empty());
    list->clear();
    r.host().audioBlockStart(*list, false);
    auto reset = embeddedIn(*list);
    REQUIRE(types(reset) == std::vector<uint16_t>{kReset, kButton});
    CHECK(reset[1].as<Button>().element_id == ids::kStart);
    CHECK_FALSE(reset[1].header()->flags & CLAP_EVENT_IS_LIVE);
}

TEST_CASE("embedded host: an overflowing audio queue becomes a RESET with the latest state")
{
    Rig r;
    r.activate();
    r.process();
    r.idle();
    r.fake.audioIn.clear();
    for (int i = 0; i < 600; ++i) {
        r.host().press(ids::kStart, true);
        r.host().press(ids::kStart, false);
    }
    r.host().press(ids::kStart, true);
    r.process();
    REQUIRE(types(r.fake.audioIn) == std::vector<uint16_t>{kReset, kButton});
    CHECK(r.fake.audioIn[1].as<Button>().pressed == 1);
    CHECK_FALSE(r.fake.audioIn[1].header()->flags & CLAP_EVENT_IS_LIVE);
    r.host().press(ids::kStart, false);
    r.process();
    REQUIRE(types(r.fake.audioIn) == std::vector<uint16_t>{kReset, kButton, kButton});
    CHECK(r.fake.audioIn[2].as<Button>().pressed == 0);
}

TEST_CASE("embedded host: a device bigger than the audio snapshot is reported")
{
    auto device = makeHandheld();
    for (clap_id id = 1000; id < 1060; ++id) {
        clap_embedded_hardware_element_info_t e{};
        e.id = id;
        e.panel_id = ids::kPanelShoulders;
        e.parent_id = CLAP_INVALID_ID;
        e.kind = CLAP_EMBEDDED_HARDWARE_KIND_BUTTON;
        e.role = CLAP_EMBEDDED_HARDWARE_NO_ROLE;
        device.elements.push_back(e);
        device.details.emplace_back();
    }
    Rig r({}, device);
    CHECK(r.host().diagnostics().hostLimits == 1);
    Rig ok;
    CHECK(ok.host().diagnostics().hostLimits == 0);
}

TEST_CASE("embedded host: nothing reaches process_main_thread while suspended")
{
    Rig r([](Plugin &p) { p.inputRoute = [](clap_id, uint16_t) -> uint32_t { return M; }; });
    r.activate();
    r.process();
    r.idle();
    r.fake.mainIn.clear();
    r.fake.calls.clear();
    auto resets = r.host().resetsSent(Thread::Main);

    // queued just before the suspend, with a request too
    r.host().press(ids::kFaceSouth, true);
    r.fake.hw->request_process_main_thread(r.fake.host);
    r.instance.suspendDevice([&] { r.process(); });
    r.idle();
    // a RESET queued while asleep is not sent either
    r.fake.inputRoute = [](clap_id id, uint16_t) -> uint32_t { return id == ids::kStart ? 0 : M; };
    r.fake.hw->routing_changed(r.fake.host);
    r.idle();
    r.host().press(ids::kFaceSouth, false);
    r.host().press(ids::kFaceEast, true);
    r.idle();
    CHECK_FALSE(r.fake.called("process_main_thread"));
    CHECK(r.fake.mainIn.empty());
    CHECK(r.host().resetsSent(Thread::Main) == resets);

    r.instance.resumeDevice();
    r.idle();
    CHECK(r.fake.called("process_main_thread"));
    REQUIRE(types(r.fake.mainIn) == std::vector<uint16_t>{kReset, kButton});
    CHECK(r.fake.mainIn[1].as<Button>().element_id == ids::kFaceEast);
    CHECK(r.host().resetsSent(Thread::Main) == resets + 1);
}

TEST_CASE("embedded host: a thread gaining a route gets a RESET and the held state")
{
    Rig r([](Plugin &p) {
        p.inputRoute = [](clap_id id, uint16_t) -> uint32_t { return id == ids::kL1 ? P : 0; };
    });
    r.activate();
    r.process();
    r.idle();
    r.host().press(ids::kFaceSouth, true);
    r.process();
    r.idle();
    r.fake.audioIn.clear();
    r.fake.mainIn.clear();

    r.fake.inputRoute = [](clap_id id, uint16_t) -> uint32_t {
        return id == ids::kL1 ? P : id == ids::kFaceSouth ? P | M : 0;
    };
    r.fake.hw->routing_changed(r.fake.host);
    r.idle();
    r.process();
    for (auto *events : {&r.fake.audioIn, &r.fake.mainIn}) {
        REQUIRE(types(*events) == std::vector<uint16_t>{kReset, kButton});
        CHECK((*events)[1].as<Button>().element_id == ids::kFaceSouth);
        CHECK((*events)[1].as<Button>().pressed == 1);
    }
    // so the release which follows has its press
    r.host().press(ids::kFaceSouth, false);
    r.process();
    r.idle();
    for (auto *events : {&r.fake.audioIn, &r.fake.mainIn}) {
        REQUIRE(types(*events) == std::vector<uint16_t>{kReset, kButton, kButton});
        CHECK((*events)[2].as<Button>().pressed == 0);
    }
}

TEST_CASE("embedded host: the halves of suspend and resume need their first half")
{
    Rig r;
    r.fake.calls.clear();
    r.host().suspendEnd();
    CHECK(r.fake.calls.empty());
    r.host().suspendBegin();
    r.host().suspendEnd();
    CHECK(r.fake.calls == std::vector<std::string>{"suspend", "visible 70 0"});
    // still asleep, so this does nothing
    r.host().resumeEnd();
    CHECK(r.fake.calls.size() == 2);
    r.host().resumeBegin();
    r.host().resumeEnd();
    r.host().resumeEnd();
    CHECK(r.fake.calls ==
          std::vector<std::string>{"suspend", "visible 70 0", "resume", "visible 70 1"});
}

TEST_CASE("embedded host: [main-thread] calls from another thread are reported by name")
{
    Rig r;
    std::thread t([&] {
        r.fake.hw->count_elements(r.fake.host, ids::kPanelMain);
        r.fake.hw->count_elements(r.fake.host, ids::kPanelMain);
        clap_color_t c{};
        r.fake.hw->set_pixels(r.fake.host, ids::kStatusLed, 0, 1, &c);
    });
    t.join();
    r.idle();
    auto &d = r.host().diagnostics();
    CHECK(d.offMainThread == 3);
    auto has = [&](const std::string &s) {
        return std::any_of(d.problems.begin(), d.problems.end(),
                           [&](const std::string &p) { return p.find(s) != std::string::npos; });
    };
    CHECK(has("count_elements called from another thread 2 times"));
    CHECK(has("set_pixels called from another thread 1 times"));
}

TEST_CASE("embedded host: anything written past damage_capacity is caught")
{
    // only x and y, which a check of width and height alone would miss
    Rig r([](Plugin &p) { p.damagePastCapacity = true; });
    r.host().tick();
    CHECK(r.fake.renders == 1);
    CHECK(r.host().diagnostics().guardViolations == 1);
}

TEST_CASE("embedded host: replayed events carry their RESET's time")
{
    Rig r;
    r.activate();
    r.process();
    r.idle();
    r.host().press(ids::kFaceSouth, true);
    r.host().press(ids::kDpadUp, true);
    r.process();
    r.idle();
    r.host().menuOpen(true);
    r.process();
    r.idle();
    r.fake.audioIn.clear();
    r.fake.mainIn.clear();
    r.host().menuOpen(false);
    r.process();
    r.idle();
    for (auto *events : {&r.fake.audioIn, &r.fake.mainIn}) {
        REQUIRE(types(*events) == std::vector<uint16_t>{kReset, kButton, kButton, kFocus});
        auto at = (*events)[0].as<Reset>().timestamp_ns;
        CHECK((*events)[1].as<Button>().timestamp_ns == at);
        CHECK((*events)[2].as<Button>().timestamp_ns == at);
    }
}
