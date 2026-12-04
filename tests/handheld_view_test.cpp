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

#include "app/handheld_view.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>
#include <vector>

using namespace deh;
namespace ids = deh::embedded::ids;

namespace
{
int indexOf(const HandheldModel &m, clap_id id)
{
    return m.device->elementIndex(id);
}

Rect rectOf(const HandheldLayout &l, const HandheldModel &m, clap_id id)
{
    return l.elements[(size_t)indexOf(m, id)];
}

// share of the rect's pixels equal to c
double share(const Canvas &c, const Rect &r, Color col)
{
    long n = 0;
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x)
            n += c.pixel(x, y) == col;
    return (double)n / ((double)r.w * r.h);
}

struct Rendered
{
    embedded::Device d{embedded::makeHandheld()};
    HandheldModel m{d};
    HandheldLayout l;
    Canvas c;

    Rendered()
    {
        m.pluginName = "Test";
        l = handheldLayout(d);
        c.resize(l.width, l.height);
    }
    void render() { renderHandheld(c, m, l); }
};
} // namespace

TEST_CASE("handheld layout: the screen is 1:1 and the case fits around it")
{
    auto d = embedded::makeHandheld();
    auto l = handheldLayout(d);
    CHECK(l.screen.w == 640);
    CHECK(l.screen.h == 480);
    // one scale throughout, set by the screen's pixels per millimetre
    CHECK(l.scale == 8.0);
    CHECK(l.caseRect.w == 152 * 8);
    CHECK(l.caseRect.h == 73 * 8);
    CHECK(l.width <= 1280);
    CHECK(l.height <= 780);
    CHECK(l.caseRect.x < l.screen.x);
    CHECK(l.caseRect.right() > l.screen.right());
    CHECK(l.topStrip.bottom() <= l.caseRect.y);
    CHECK(l.footer.y >= l.caseRect.bottom());
    // left of the screen, right of it, and on the top strip
    CHECK(l.elements[(size_t)d.elementIndex(ids::kDpadUp)].right() <= l.screen.x);
    CHECK(l.elements[(size_t)d.elementIndex(ids::kStickLRing)].right() <= l.screen.x);
    CHECK(l.elements[(size_t)d.elementIndex(ids::kFaceEast)].x >= l.screen.right());
    CHECK(l.elements[(size_t)d.elementIndex(ids::kStart)].x >= l.screen.right());
    CHECK(l.topStrip.contains(l.elements[(size_t)d.elementIndex(ids::kL1)].x + 2,
                              l.elements[(size_t)d.elementIndex(ids::kL1)].y + 2));
    // everything drawn stays on the case or the strip
    for (size_t i = 0; i < d.elements.size(); ++i) {
        auto &r = l.elements[i];
        if (r.empty())
            continue;
        bool inside = r.intersect(l.caseRect).w == r.w || r.intersect(l.topStrip).w == r.w;
        CHECK(inside);
    }
}

TEST_CASE("handheld layout: resolution sets the screen's pixels, not the window's size")
{
    auto base = handheldLayout(embedded::makeHandheld());
    auto small = handheldLayout(embedded::makeHandheld(320, 240));
    auto big = handheldLayout(embedded::makeHandheld(1024, 768));
    // the same 4:3 case, so the same window, with the screen scaled into it
    for (auto *l : {&small, &big}) {
        CHECK(l->width == base.width);
        CHECK(l->height == base.height);
        CHECK(l->screen.x == base.screen.x);
        CHECK(l->screen.w == base.screen.w);
        CHECK(l->screen.h == base.screen.h);
    }
    CHECK(small.screenPixelWidth == 320);
    CHECK(small.zoom == 2.0);
    CHECK(big.screenPixelWidth == 1024);
    CHECK(big.screenPixelHeight == 768);
    CHECK(big.zoom == 0.625);

    // a wider screen widens the screen's rect in the same case
    auto wide = handheldLayout(embedded::makeHandheld(1280, 720));
    CHECK(wide.width == base.width);
    CHECK(wide.screen.w == 640);
    CHECK(wide.screen.h == 360);

    // the menu is laid out in the screen's pixels and hit at zoom
    auto m = big.menuItemOnScreen(1);
    auto hit = big.menuItem(1);
    CHECK(hit.x == big.screen.x + (int)std::lround(m.x * 0.625));
    CHECK(hit.w == (int)std::lround(m.w * 0.625));
    CHECK(m.right() <= big.screenPixelWidth);
    auto narrow = handheldLayout(embedded::makeHandheld(160, 480));
    CHECK(narrow.menuItemOnScreen(0).w <= 120);
}

TEST_CASE("handheld layout: the vertical form puts the controls under the screen")
{
    auto d = embedded::makeHandheld(640, 480, embedded::HandheldForm::Vertical);
    auto l = handheldLayout(d);
    CHECK(l.height > l.width);
    CHECK(l.width <= kHandheldMaxWidth);
    CHECK(l.height <= kHandheldMaxHeight);
    CHECK(l.screenPixelWidth == 640);
    CHECK(l.narrowFooter);
    for (auto id : {ids::kDpadUp, ids::kFaceNorth, ids::kMenu, ids::kStickL, ids::kStickR})
        CHECK(l.elements[(size_t)d.elementIndex(id)].y >= l.screen.bottom());
    CHECK(l.elements[(size_t)d.elementIndex(ids::kDpadLeft)].right() <
          l.elements[(size_t)d.elementIndex(ids::kFaceWest)].x);
    for (size_t i = 0; i < d.elements.size(); ++i) {
        auto &r = l.elements[i];
        if (r.empty())
            continue;
        INFO("element " << d.elements[i].id);
        bool inside = r.intersect(l.caseRect).w == r.w || r.intersect(l.topStrip).w == r.w;
        CHECK(inside);
        auto want = d.elements[i].parent_id == CLAP_INVALID_ID
                        ? (int)i
                        : d.elementIndex(d.elements[i].parent_id);
        CHECK(l.elementAt(d, r.x + r.w / 2, r.y + r.h / 2) == want);
    }
    auto footer = handheldFooter(true);
    for (auto *k : {"arrow keys: d-pad", "keys X Z S A: buttons A B X Y", "Esc: MENU", "F5",
                    "T F G H", "I J K L"})
        CHECK(footer.find(k) != std::string::npos);
}

TEST_CASE("handheld render: a scaled screen shows the whole frame")
{
    auto d = embedded::makeHandheld(1280, 720);
    HandheldModel m(d);
    auto l = handheldLayout(d);
    REQUIRE(l.zoom == 0.5);
    std::vector<uint32_t> frame(1280 * 720);
    for (int y = 0; y < 720; ++y)
        for (int x = 0; x < 1280; ++x)
            frame[(size_t)y * 1280 + x] = x < 640 ? 0xff0000u : 0x0000ffu;
    m.screen = HandheldScreen::Frame;
    m.frame = frame.data();
    m.frameWidth = 1280;
    m.frameHeight = 720;
    Canvas c(l.width, l.height);
    renderHandheld(c, m, l);
    auto s = l.screen;
    CHECK(share(c, Rect{s.x + 4, s.y + 4, s.w / 2 - 8, s.h - 8}, 0xff0000u) > 0.99);
    CHECK(share(c, Rect{s.x + s.w / 2 + 4, s.y + 4, s.w / 2 - 8, s.h - 8}, 0x0000ffu) > 0.99);
}

TEST_CASE("handheld render: the vertical form's clear case differs from a solid one")
{
    auto clear = embedded::makeHandheld(320, 240, embedded::HandheldForm::Vertical);
    auto solid = clear;
    solid.translucentHousing = false;
    HandheldModel mc(clear), ms(solid);
    auto l = handheldLayout(clear);
    Canvas a(l.width, l.height), b(l.width, l.height);
    renderHandheld(a, mc, l);
    renderHandheld(b, ms, l);
    // the board and screws show through between the controls
    long differ = 0;
    for (int y = l.caseRect.y; y < l.caseRect.bottom(); ++y)
        for (int x = l.caseRect.x; x < l.caseRect.right(); ++x)
            differ += a.pixel(x, y) != b.pixel(x, y);
    CHECK(differ > (long)l.caseRect.w * l.caseRect.h / 4);
}

TEST_CASE("handheld layout: each element's centre hits it")
{
    auto d = embedded::makeHandheld();
    auto l = handheldLayout(d);
    for (size_t i = 0; i < d.elements.size(); ++i) {
        auto &e = d.elements[i];
        auto &r = l.elements[i];
        if (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_NO_GEOMETRY) {
            CHECK(r.empty());
            continue;
        }
        REQUIRE_FALSE(r.empty());
        int hit = l.elementAt(d, r.x + r.w / 2, r.y + r.h / 2);
        // parts answer for their parent
        auto want = e.parent_id == CLAP_INVALID_ID ? (int)i : d.elementIndex(e.parent_id);
        INFO("element " << e.id);
        CHECK(hit == want);
    }
    // a round button's corner is outside it, and the background is nothing
    auto face = l.elements[(size_t)d.elementIndex(ids::kFaceSouth)];
    CHECK(l.elementAt(d, face.x, face.y) != d.elementIndex(ids::kFaceSouth));
    CHECK(l.elementAt(d, 2, 2) == -1);
}

TEST_CASE("handheld keys follow D8")
{
    struct Row
    {
        KeyCode key;
        HandheldKey::Action action;
        clap_id element;
    };
    using A = HandheldKey;
    const Row rows[] = {
        {KeyCode::Up, A::Button, ids::kDpadUp},
        {KeyCode::Down, A::Button, ids::kDpadDown},
        {KeyCode::Left, A::Button, ids::kDpadLeft},
        {KeyCode::Right, A::Button, ids::kDpadRight},
        {KeyCode::X, A::Button, ids::kFaceEast},
        {KeyCode::Z, A::Button, ids::kFaceSouth},
        {KeyCode::S, A::Button, ids::kFaceNorth},
        {KeyCode::A, A::Button, ids::kFaceWest},
        {KeyCode::Return, A::Button, ids::kStart},
        {KeyCode::RightShift, A::Button, ids::kSelect},
        {KeyCode::Escape, A::Button, ids::kMenu},
        {KeyCode::Q, A::Button, ids::kL1},
        {KeyCode::W, A::Button, ids::kR1},
        {KeyCode::Digit1, A::Button, ids::kL2},
        {KeyCode::Digit2, A::Button, ids::kR2},
        {KeyCode::LeftBracket, A::None, CLAP_INVALID_ID},
        {KeyCode::Backslash, A::None, CLAP_INVALID_ID},
        {KeyCode::V, A::Button, ids::kStickLClick},
        {KeyCode::M, A::Button, ids::kStickRClick},
        {KeyCode::F5, A::ToggleSuspend, CLAP_INVALID_ID},
        {KeyCode::LeftShift, A::None, CLAP_INVALID_ID},
        {KeyCode::B, A::None, CLAP_INVALID_ID},
    };
    for (auto &r : rows) {
        INFO(keyName(r.key));
        auto k = handheldKeyBinding(r.key);
        CHECK(k.action == r.action);
        CHECK(k.element == r.element);
    }
    struct StickRow
    {
        KeyCode key;
        clap_id stick;
        int dx, dy;
    };
    const StickRow sticks[] = {
        {KeyCode::T, ids::kStickL, 0, 1},  {KeyCode::G, ids::kStickL, 0, -1},
        {KeyCode::F, ids::kStickL, -1, 0}, {KeyCode::H, ids::kStickL, 1, 0},
        {KeyCode::I, ids::kStickR, 0, 1},  {KeyCode::K, ids::kStickR, 0, -1},
        {KeyCode::J, ids::kStickR, -1, 0}, {KeyCode::L, ids::kStickR, 1, 0},
    };
    for (auto &r : sticks) {
        INFO(keyName(r.key));
        auto k = handheldKeyBinding(r.key);
        CHECK(k.action == HandheldKey::Stick);
        CHECK(k.element == r.stick);
        CHECK(k.dx == r.dx);
        CHECK(k.dy == r.dy);
    }
    auto footer = handheldFooter();
    for (auto *s : {"arrow keys: d-pad", "keys X Z S A: buttons A B X Y", "Return: START",
                    "Right Shift: SELECT", "Esc: MENU", "Q W: L1 R1", "F5", "T F G H", "I J K L",
                    "1 2: L2 R2"})
        CHECK(footer.find(s) != std::string::npos);
}

TEST_CASE("handheld render: a stick's cap follows its axes")
{
    Rendered centre, pushed;
    pushed.m.axes[(size_t)indexOf(pushed.m, ids::kStickL)] = {1.0, 0.0};
    centre.render();
    pushed.render();
    auto r = rectOf(centre.l, centre.m, ids::kStickL);
    int y = r.y + r.h / 2;
    // the cap's left edge leaves the well's left side and covers its right side
    long left = 0, right = 0;
    for (int x = r.x; x < r.x + r.w / 4; ++x)
        left += centre.c.pixel(x, y) != pushed.c.pixel(x, y);
    for (int x = r.right() - r.w / 4; x < r.right(); ++x)
        right += centre.c.pixel(x, y) != pushed.c.pixel(x, y);
    CHECK(left > 0);
    CHECK(right > 0);
    // the other stick is untouched
    auto other = rectOf(centre.l, centre.m, ids::kStickR);
    for (int x = other.x; x < other.right(); ++x)
        REQUIRE(centre.c.pixel(x, other.y + other.h / 2) ==
                pushed.c.pixel(x, other.y + other.h / 2));
}

TEST_CASE("handheld render: at scale 2 the screen keeps its blocks and the case is smooth")
{
    auto d = embedded::makeHandheld();
    HandheldModel m(d);
    auto l = handheldLayout(d);
    std::vector<uint32_t> frame(640 * 480);
    for (uint32_t y = 0; y < 480; ++y)
        for (uint32_t x = 0; x < 640; ++x)
            frame[y * 640 + x] = rgb(x & 0xff, y & 0xff, (x ^ y) & 0xff);
    m.screen = HandheldScreen::Frame;
    m.frame = frame.data();
    m.frameWidth = 640;
    m.frameHeight = 480;
    Canvas c(l.width * 2, l.height * 2);
    renderHandheld(c, m, l, 2.0);
    auto s = l.screen;
    for (int y : {0, 1, 100, 479})
        for (int x : {0, 1, 255, 639}) {
            INFO(x << "," << y);
            auto want = frame[(size_t)(y * 640 + x)];
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx)
                    CHECK(c.pixel(2 * (s.x + x) + dx, 2 * (s.y + y) + dy) == want);
        }
    // a round button's edge blends into the case rather than stepping
    auto b = rectOf(l, m, ids::kFaceSouth);
    int y = 2 * (b.y + b.h / 2);
    std::set<Color> edge;
    for (int x = 2 * b.x - 4; x < 2 * b.x + 8; ++x)
        edge.insert(c.pixel(x, y));
    CHECK(edge.size() >= 4);
}

TEST_CASE("handheld render: the plugin's frame fills the screen 1:1")
{
    Rendered r;
    std::vector<uint32_t> frame(640 * 480);
    for (uint32_t y = 0; y < 480; ++y)
        for (uint32_t x = 0; x < 640; ++x)
            frame[y * 640 + x] = rgb(x & 0xff, y & 0xff, (x ^ y) & 0xff);
    r.m.screen = HandheldScreen::Frame;
    r.m.frame = frame.data();
    r.m.frameWidth = 640;
    r.m.frameHeight = 480;
    r.render();
    auto s = r.l.screen;
    for (int y : {0, 1, 100, 239, 479})
        for (int x : {0, 1, 255, 320, 639}) {
            INFO(x << "," << y);
            CHECK(r.c.pixel(s.x + x, s.y + y) == frame[(size_t)(y * 640 + x)]);
        }
}

TEST_CASE("handheld render: a 320x240 frame is doubled")
{
    Rendered r;
    std::vector<uint32_t> frame(320 * 240);
    for (uint32_t y = 0; y < 240; ++y)
        for (uint32_t x = 0; x < 320; ++x)
            frame[y * 320 + x] = rgb(x & 0xff, y & 0xff, 0x80);
    r.m.screen = HandheldScreen::Frame;
    r.m.frame = frame.data();
    r.m.frameWidth = 320;
    r.m.frameHeight = 240;
    r.render();
    auto s = r.l.screen;
    for (int y : {0, 17, 239})
        for (int x : {0, 33, 319}) {
            auto want = frame[(size_t)(y * 320 + x)];
            INFO(x << "," << y);
            CHECK(r.c.pixel(s.x + 2 * x, s.y + 2 * y) == want);
            CHECK(r.c.pixel(s.x + 2 * x + 1, s.y + 2 * y + 1) == want);
        }
}

TEST_CASE("handheld render: pressed buttons look pressed")
{
    Rendered up, down;
    for (auto id : {ids::kFaceEast, ids::kDpadLeft, ids::kStart, ids::kL1, ids::kR2, ids::kMenu})
        down.m.pressed[(size_t)indexOf(down.m, id)] = 1;
    up.render();
    down.render();
    for (auto id : {ids::kFaceEast, ids::kDpadLeft, ids::kStart, ids::kL1, ids::kR2, ids::kMenu}) {
        auto rect = rectOf(up.l, up.m, id);
        long changed = 0;
        for (int y = rect.y; y < rect.bottom(); ++y)
            for (int x = rect.x; x < rect.right(); ++x)
                changed += up.c.pixel(x, y) != down.c.pixel(x, y);
        INFO("element " << id);
        CHECK(changed > (long)rect.w * rect.h / 4);
    }
    // a released one is unchanged
    auto south = rectOf(up.l, up.m, ids::kFaceSouth);
    CHECK(up.c.pixel(south.x + south.w / 2, south.y + 4) ==
          down.c.pixel(south.x + south.w / 2, south.y + 4));
}

TEST_CASE("handheld render: the LED rings and status LED show their pixels")
{
    Rendered r;
    auto ring = indexOf(r.m, ids::kStickRRing);
    auto other = indexOf(r.m, ids::kStickLRing);
    auto &px = r.m.pixels[(size_t)ring];
    REQUIRE(px.size() == 1);
    px[0] = {255, 255, 0, 0};
    r.m.pixels[(size_t)indexOf(r.m, ids::kStatusLed)] = {{255, 255, 196, 60}};
    r.render();

    auto rect = r.l.elements[(size_t)ring];
    // near the outer edge, clear of the hot core along the middle: one colour all round
    auto at = [&](const Rect &rc, int deg) {
        int x, y;
        Canvas::polar(rc.x + rc.w / 2, rc.y + rc.h / 2, rc.w / 2 - 3, deg, x, y);
        return r.c.pixel(x, y);
    };
    for (int deg : {0, 90, 180, 270, 359})
        CHECK(at(rect, deg) == rgb(255, 0, 0));
    // the unlit one is the same all round, and not red
    auto off = r.l.elements[(size_t)other];
    CHECK(at(off, 0) != rgb(255, 0, 0));
    CHECK(at(off, 0) == at(off, 180));

    auto led = rectOf(r.l, r.m, ids::kStatusLed);
    CHECK(r.c.pixel(led.x + led.w / 2, led.y + led.h / 2) == rgb(255, 196, 60));
}

TEST_CASE("handheld render: the menu overlay covers the screen while open")
{
    Rendered closed, open;
    open.m.menuOpen = true;
    open.m.menuSelected = 1;
    closed.render();
    open.render();
    auto item = open.l.menuItem(1);
    int x = item.x + 4, y = item.y + item.h / 2;
    CHECK(open.c.pixel(x, y) != closed.c.pixel(x, y));
    // the unselected item's background is not the selected one's
    auto other = open.l.menuItem(0);
    CHECK(open.c.pixel(other.x + 4, other.y + other.h / 2) != open.c.pixel(x, y));
    CHECK(std::string(handheldMenuLabel(1, false)) == "Suspend device");
    CHECK(std::string(handheldMenuLabel(1, true)) == "Wake device");
}

TEST_CASE("handheld render: screens without a frame")
{
    Rendered r;
    auto s = r.l.screen;
    r.m.screen = HandheldScreen::Suspended;
    r.render();
    CHECK(share(r.c, s, rgb(0, 0, 0)) > 0.95);

    r.m.screen = HandheldScreen::NoExtension;
    r.render();
    auto bg = r.c.pixel(s.x + 2, s.y + 2);
    CHECK(bg != rgb(0, 0, 0));
    CHECK(share(r.c, s, bg) > 0.9);
    CHECK(share(r.c, s, bg) < 1.0);

    r.m.screen = HandheldScreen::Text;
    r.m.textLines = {"HELLO", "", "WORLD"};
    r.render();
    // 16 pixel cells, so line 2 starts 32 pixels down
    CHECK(share(r.c, Rect{s.x, s.y, 80, 16}, rgb(0, 0, 0)) < 0.95);
    CHECK(share(r.c, Rect{s.x, s.y + 16, 80, 16}, rgb(0, 0, 0)) == 1.0);
    CHECK(share(r.c, Rect{s.x, s.y + 32, 80, 16}, rgb(0, 0, 0)) < 0.95);
}

TEST_CASE("handheld render: rumble shakes the case, not the footer")
{
    Rendered still, shaking;
    shaking.m.shakeX = 3;
    shaking.m.shakeY = 1;
    still.render();
    shaking.render();
    auto c = still.l.caseRect;
    int y = c.y + c.h / 2;
    CHECK(still.c.pixel(c.x + 1, y) != shaking.c.pixel(c.x + 1, y));
    auto f = still.l.footer;
    for (int yy = f.y; yy < f.bottom(); ++yy)
        for (int xx = f.x; xx < f.right(); xx += 7)
            REQUIRE(still.c.pixel(xx, yy) == shaking.c.pixel(xx, yy));
}
