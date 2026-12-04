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

#include "core/embedded/device.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstring>
#include <set>
#include <string>
#include <utility>

using namespace deh::embedded;
using Catch::Approx;

namespace
{
template <typename T> bool zeroed(const T &v)
{
    auto *b = reinterpret_cast<const uint8_t *>(&v);
    for (size_t i = 0; i < sizeof(T); ++i)
        if (b[i])
            return false;
    return true;
}

bool hasChildButton(const Device &d, clap_id parent)
{
    for (auto &e : d.elements)
        if (e.parent_id == parent && e.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
            return true;
    return false;
}
} // namespace

TEST_CASE("handheld: one id space for the device, its panels and elements")
{
    auto d = makeHandheld();
    std::set<clap_id> ids;
    CHECK(d.info.id == ids::kDevice);
    CHECK(d.info.flags == CLAP_EMBEDDED_HARDWARE_DEVICE_HOST);
    CHECK(ids.insert(d.info.id).second);
    for (auto &p : d.panels) {
        CHECK(p.device_id == d.info.id);
        CHECK(p.id != CLAP_INVALID_ID);
        CHECK(ids.insert(p.id).second);
    }
    for (auto &e : d.elements) {
        CHECK(e.id != CLAP_INVALID_ID);
        CHECK(ids.insert(e.id).second);
    }
    CHECK(d.panels.size() == 2);
    CHECK(d.elements.size() == 24);
}

TEST_CASE("handheld: two sticks, each with a click")
{
    auto d = makeHandheld();
    struct Row
    {
        clap_id stick, click;
        uint32_t role, clickRole;
    };
    for (auto r : {Row{ids::kStickL, ids::kStickLClick, CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L,
                       CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L_CLICK},
                   Row{ids::kStickR, ids::kStickRClick, CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R,
                       CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R_CLICK}}) {
        INFO("stick " << r.stick);
        auto *s = d.element(r.stick);
        REQUIRE(s);
        CHECK(s->kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK);
        CHECK(s->role == r.role);
        CHECK(d.axisCount((size_t)d.elementIndex(r.stick)) == 2);
        CHECK(s->flags & CLAP_EMBEDDED_HARDWARE_FLAG_PUSHABLE);
        CHECK(inputEventTypes(*s) == std::vector<uint16_t>{CLAP_EMBEDDED_HARDWARE_EVENT_AXIS});
        auto *c = d.element(r.click);
        REQUIRE(c);
        CHECK(c->kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON);
        CHECK(c->role == r.clickRole);
        CHECK(c->parent_id == r.stick);
    }
}

TEST_CASE("handheld: roles are in the range for inputs or outputs")
{
    auto d = makeHandheld();
    for (auto &e : d.elements) {
        INFO("element " << e.id);
        CHECK((isInputKind(e.kind) || isOutputKind(e.kind)));
        if (e.role == CLAP_EMBEDDED_HARDWARE_NO_ROLE)
            continue;
        if (isInputKind(e.kind))
            CHECK(e.role < 1024);
        else
            CHECK(e.role >= 1024);
    }
    auto role = [&](uint32_t r) {
        auto *e = d.byRole(r);
        return e ? e->id : CLAP_INVALID_ID;
    };
    CHECK(role(CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH) == ids::kFaceSouth);
    CHECK(role(CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST) == ids::kFaceEast);
    CHECK(role(CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN) == ids::kScreen);
    CHECK(role(CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STATUS) == ids::kStatusLed);
    CHECK(role(CLAP_EMBEDDED_HARDWARE_OUTPUT_RUMBLE) == ids::kRumble);
    CHECK(std::string(d.element(ids::kFaceSouth)->label) == "B");
    CHECK(std::string(d.element(ids::kFaceEast)->label) == "A");
}

TEST_CASE("handheld: parents exist and PUSHABLE matches a child button")
{
    auto d = makeHandheld();
    for (auto &e : d.elements) {
        INFO("element " << e.id);
        CHECK(d.panel(e.panel_id) != nullptr);
        if (e.parent_id != CLAP_INVALID_ID) {
            auto *parent = d.element(e.parent_id);
            REQUIRE(parent);
            CHECK(parent->panel_id == e.panel_id);
        }
        bool pushable = e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_PUSHABLE;
        CHECK(pushable == hasChildButton(d, e.id));
    }
    struct Ring
    {
        clap_id stick, ring;
        uint32_t role;
    };
    for (auto [stick, ringId, role] :
         {Ring{ids::kStickL, ids::kStickLRing, CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_L},
          Ring{ids::kStickR, ids::kStickRRing, CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_R}}) {
        auto *ring = d.element(ringId);
        REQUIRE(ring);
        CHECK(ring->kind == CLAP_EMBEDDED_HARDWARE_KIND_LED_RING);
        CHECK(ring->parent_id == stick);
        CHECK(ring->role == role);
        CHECK(d.byRole(role) == ring);
        auto *light = d.light((size_t)d.elementIndex(ringId));
        REQUIRE(light);
        CHECK(light->pixel_count == 1);
        CHECK(light->arc_start_deg == 0);
        // a full ring of n pixels sweeps 360 * (n - 1) / n to its last pixel's centre
        CHECK(light->arc_sweep_deg == 0);
    }
    CHECK(d.element(ids::kMenu)->flags & CLAP_EMBEDDED_HARDWARE_FLAG_HOST_SHARED);
}

TEST_CASE("handheld: elements sit on their panels")
{
    auto d = makeHandheld();
    for (auto &e : d.elements) {
        INFO("element " << e.id);
        if (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_NO_GEOMETRY) {
            CHECK(e.x_mm == 0);
            CHECK(e.width_mm == 0);
            continue;
        }
        auto *p = d.panel(e.panel_id);
        CHECK(e.x_mm - e.width_mm / 2 >= 0);
        CHECK(e.y_mm - e.height_mm / 2 >= 0);
        CHECK(e.x_mm + e.width_mm / 2 <= p->width_mm);
        CHECK(e.y_mm + e.height_mm / 2 <= p->height_mm);
    }
    auto *screen = d.display((size_t)d.elementIndex(ids::kScreen));
    REQUIRE(screen);
    CHECK(screen->display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC);
    CHECK(screen->width == 640);
    CHECK(screen->height == 480);
    CHECK(screen->color_format == CLAP_EMBEDDED_HARDWARE_DISPLAY_COLOR_FORMAT_XRGB8888);
}

TEST_CASE("handheld: every form and resolution keeps elements on their panels")
{
    for (auto form : {HandheldForm::Landscape, HandheldForm::Vertical})
        for (auto [w, h] : {std::pair{640u, 480u},
                            {320u, 240u},
                            {1280u, 720u},
                            {480u, 640u},
                            {128u, 4096u},
                            {4096u, 128u}}) {
            auto d = makeHandheld(w, h, form);
            INFO((form == HandheldForm::Vertical ? "vertical " : "landscape ") << w << "x" << h);
            for (auto &e : d.elements) {
                if (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_NO_GEOMETRY)
                    continue;
                INFO("element " << e.id);
                auto *p = d.panel(e.panel_id);
                CHECK(e.x_mm - e.width_mm / 2 >= 0);
                CHECK(e.y_mm - e.height_mm / 2 >= 0);
                CHECK(e.x_mm + e.width_mm / 2 <= p->width_mm + 1e-9);
                CHECK(e.y_mm + e.height_mm / 2 <= p->height_mm + 1e-9);
            }
            auto *screen = d.element(ids::kScreen);
            auto *dd = d.display((size_t)d.elementIndex(ids::kScreen));
            REQUIRE(dd);
            CHECK(dd->width == w);
            CHECK(dd->height == h);
            // the screen keeps its aspect and fills its box one way
            CHECK(screen->width_mm / screen->height_mm == Approx((double)w / h));
            CHECK(screen->width_mm <= kScreenBoxWidthMm + 1e-9);
            CHECK(screen->height_mm <= kScreenBoxHeightMm + 1e-9);
            CHECK((screen->width_mm == Approx(kScreenBoxWidthMm) ||
                   screen->height_mm == Approx(kScreenBoxHeightMm)));
        }
}

TEST_CASE("handheld: the vertical form has the same controls, no stick lights and a clear case")
{
    auto wide = makeHandheld();
    auto tall = makeHandheld(640, 480, HandheldForm::Vertical);
    CHECK(std::string(tall.info.product) == "Emu Handheld Vertical");
    CHECK(std::string(tall.info.model_id) != std::string(wide.info.model_id));
    CHECK(tall.translucentHousing);
    CHECK_FALSE(wide.translucentHousing);
    CHECK(tall.housingColor == kDefaultVerticalHousingColor);
    CHECK(tall.elementIndex(ids::kStickLRing) < 0);
    CHECK(tall.elementIndex(ids::kStickRRing) < 0);
    CHECK(tall.byRole(CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_L) == nullptr);
    CHECK(tall.elements.size() == wide.elements.size() - 2);
    for (auto &e : tall.elements)
        CHECK(wide.element(e.id) != nullptr);

    // portrait: taller than wide, the screen above every control on the main panel
    auto *main = tall.panel(ids::kPanelMain);
    CHECK(main->height_mm > main->width_mm);
    auto *screen = tall.element(ids::kScreen);
    double screenBottom = screen->y_mm + screen->height_mm / 2;
    for (auto &e : tall.elements)
        if (e.panel_id == ids::kPanelMain && e.id != ids::kScreen &&
            !(e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_NO_GEOMETRY))
            CHECK(e.y_mm - e.height_mm / 2 > screenBottom);
    // coloured letters on the face buttons
    CHECK(tall.element(ids::kFaceNorth)->label_color.blue > 200);
    CHECK(tall.element(ids::kFaceEast)->label_color.red > 200);
}

TEST_CASE("handheld: each element has exactly the details its kind names")
{
    auto d = makeHandheld();
    REQUIRE(d.details.size() == d.elements.size());
    const uint32_t all[] = {
        CLAP_EMBEDDED_HARDWARE_DETAIL_SWITCH,        CLAP_EMBEDDED_HARDWARE_DETAIL_CONTINUOUS,
        CLAP_EMBEDDED_HARDWARE_DETAIL_ENCODER,       CLAP_EMBEDDED_HARDWARE_DETAIL_AXES,
        CLAP_EMBEDDED_HARDWARE_DETAIL_TOUCH_SURFACE, CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT,
        CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY,       CLAP_EMBEDDED_HARDWARE_DETAIL_RUMBLE};
    for (size_t i = 0; i < d.elements.size(); ++i) {
        auto &e = d.elements[i];
        INFO("element " << e.id);
        auto want = detailTypes(e);
        for (auto t : all) {
            auto *h = d.details[i].get(t);
            bool expected = std::find(want.begin(), want.end(), t) != want.end();
            CHECK((h != nullptr) == expected);
            if (h)
                CHECK(h->type == t);
        }
    }
    CHECK(d.pixelCount((size_t)d.elementIndex(ids::kStickLRing)) == 1);
    CHECK(d.pixelCount((size_t)d.elementIndex(ids::kStatusLed)) == 1);
}

TEST_CASE("handheld: padding and reserved fields are zero")
{
    auto d = makeHandheld();
    for (auto &p : d.panels)
        CHECK(zeroed(p.reserved));
    for (auto &e : d.elements)
        CHECK(zeroed(e.reserved));
    for (auto &x : d.details) {
        CHECK(zeroed(x.light.reserved));
        CHECK(zeroed(x.display.reserved));
        CHECK(zeroed(x.axes.reserved));
    }
    CHECK(zeroed(d.info.reserved));
    CHECK(isHexColor(d.housingColor));
}

TEST_CASE("event types per kind follow the header")
{
    clap_embedded_hardware_element_info_t e{};
    e.kind = CLAP_EMBEDDED_HARDWARE_KIND_BUTTON;
    CHECK(inputEventTypes(e) == std::vector<uint16_t>{CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON});
    e.flags = CLAP_EMBEDDED_HARDWARE_FLAG_ANALOG | CLAP_EMBEDDED_HARDWARE_FLAG_TOUCH_SENSE;
    CHECK(inputEventTypes(e) == std::vector<uint16_t>{CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON,
                                                      CLAP_EMBEDDED_HARDWARE_EVENT_VALUE,
                                                      CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH});
    e.flags = 0;
    e.kind = CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP;
    CHECK(inputEventTypes(e) == std::vector<uint16_t>{CLAP_EMBEDDED_HARDWARE_EVENT_VALUE,
                                                      CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH});
    e.kind = CLAP_EMBEDDED_HARDWARE_KIND_ENCODER;
    CHECK(inputEventTypes(e) == std::vector<uint16_t>{CLAP_EMBEDDED_HARDWARE_EVENT_DELTA});
    e.kind = CLAP_EMBEDDED_HARDWARE_KIND_LED_RING;
    CHECK(inputEventTypes(e).empty());
    CHECK(outputEventTypes(e) == std::vector<uint16_t>{CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS});
    e.kind = CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY;
    CHECK(outputEventTypes(e) == std::vector<uint16_t>{CLAP_EMBEDDED_HARDWARE_EVENT_TEXT});
    CHECK(fullRingSweep(1) == 0);
    CHECK(fullRingSweep(4) == 270);
    CHECK(fullRingSweep(24) == 345);
    CHECK(isHexColor("#A0b1C2"));
    CHECK_FALSE(isHexColor("a0b1c2"));
    CHECK_FALSE(isHexColor("#a0b1cg"));
}
