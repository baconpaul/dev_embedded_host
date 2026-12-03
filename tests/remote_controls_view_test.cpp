#include "app/remote_controls_view.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace deh;
using Catch::Approx;

namespace
{
RemoteViewModel sample()
{
    RemoteViewModel m;
    m.pluginName = "Test Synth";
    m.section = "Osc";
    m.pageName = "Osc 1";
    m.page = 1;
    m.pageCount = 3;
    m.pageTabs = {"Main", "Osc 1", "Filter"};
    for (int i = 0; i < kRemoteSlots; ++i) {
        auto &s = m.slots[(size_t)i];
        s.present = i != 5;
        s.name = "Param " + std::to_string(i + 1);
        s.value = "0.50";
        s.normalised = 0.5;
    }
    m.selected = 2;
    return m;
}

Canvas render(const RemoteViewModel &m)
{
    Canvas c(remote_layout::kWidth, remote_layout::kHeight);
    renderRemoteControls(c, m);
    return c;
}

int brightness(Color c)
{
    return (int)(red(c) + green(c) + blue(c));
}

int maxBrightness(const Canvas &c, const Rect &r)
{
    int best = 0;
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x)
            best = std::max(best, brightness(c.pixel(x, y)));
    return best;
}

int differing(const Canvas &c, const Rect &r, Color from)
{
    int n = 0;
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x)
            n += c.pixel(x, y) != from;
    return n;
}

bool saturated(Color c)
{
    int hi = (int)std::max({red(c), green(c), blue(c)});
    int lo = (int)std::min({red(c), green(c), blue(c)});
    return hi - lo > 60;
}
} // namespace

TEST_CASE("remote view layout puts eight slots inside the window without overlap")
{
    Rect window{0, 0, remote_layout::kWidth, remote_layout::kHeight};
    for (int i = 0; i < kRemoteSlots; ++i) {
        auto r = remote_layout::slot(i);
        CHECK(r.intersect(window).w == r.w);
        CHECK(r.intersect(window).h == r.h);
        for (int j = i + 1; j < kRemoteSlots; ++j)
            CHECK(r.intersect(remote_layout::slot(j)).empty());
    }
    CHECK(remote_layout::tab(0, remote_layout::kMaxTabs + 1).empty());
    CHECK_FALSE(remote_layout::tab(7, 8).empty());
    CHECK(remote_layout::tab(7, 8).right() <= remote_layout::kWidth - 16);
}

TEST_CASE("remote page label")
{
    auto m = sample();
    CHECK(remotePageLabel(m) == "Osc / Osc 1 (2 of 3)");
    m.section.clear();
    CHECK(remotePageLabel(m) == "Osc 1 (2 of 3)");
}

TEST_CASE("remote view renders slots, the empty slot dimmed and the selection")
{
    auto m = sample();
    auto c = render(m);
    auto bg = c.pixel(2, 2);

    for (int i = 0; i < kRemoteSlots; ++i) {
        auto r = remote_layout::slot(i);
        INFO("slot " << i);
        CHECK(differing(c, r, bg) > 500);
    }

    // the empty slot is drawn, but nothing in it is bright
    int empty = maxBrightness(c, remote_layout::slot(5));
    int full = maxBrightness(c, remote_layout::slot(4));
    CHECK(empty > 0);
    CHECK(empty < 300);
    CHECK(full > 500);

    // the selected slot's frame carries its colour; an unselected one has none there
    auto sel = remote_layout::slot(2).inset(4);
    auto other = remote_layout::slot(3).inset(4);
    int mid = sel.y + sel.h / 2;
    CHECK(saturated(c.pixel(sel.x, mid)));
    CHECK_FALSE(saturated(c.pixel(other.x, mid)));

    // the page label and every tab hold text
    CHECK(differing(c, remote_layout::pageLabel(), bg) > 100);
    for (int i = 0; i < 3; ++i) {
        INFO("tab " << i);
        CHECK(differing(c, remote_layout::tab(i, 3), bg) > 50);
    }
}

TEST_CASE("remote view selection and value move the pixels")
{
    auto m = sample();
    auto a = render(m);
    m.selected = 4;
    auto b = render(m);
    CHECK(differing(b, remote_layout::slot(2), 0) > 0);
    int changed = 0;
    auto r = remote_layout::slot(2);
    for (int y = r.y; y < r.bottom(); ++y)
        for (int x = r.x; x < r.right(); ++x)
            changed += a.pixel(x, y) != b.pixel(x, y);
    CHECK(changed > 100);

    m.slots[0].normalised = 1.0;
    auto full = render(m);
    m.slots[0].normalised = 0.0;
    auto none = render(m);
    // the value arc sits on the knob's lower right at full and is track coloured at zero
    auto s = remote_layout::slot(0).inset(4);
    int cx = s.x + s.w / 2, cy = s.y + 50;
    int px, py;
    Canvas::polar(cx, cy, 28, 225 + 270 - 10, px, py);
    CHECK(saturated(full.pixel(px, py)));
    CHECK_FALSE(saturated(none.pixel(px, py)));
}

TEST_CASE("remote view at scale 2 draws the same layout at twice the pixels")
{
    auto m = sample();
    m.slots[0].name = "A name far too long to fit in one slot of the remote controls";
    auto one = render(m);
    Canvas two(remote_layout::kWidth * 2, remote_layout::kHeight * 2);
    renderRemoteControls(two, m, 2.0);
    auto bg = two.pixel(2, 2);
    CHECK(bg == one.pixel(2, 2));
    for (int i = 0; i < kRemoteSlots; ++i) {
        auto r = remote_layout::slot(i);
        INFO("slot " << i);
        CHECK(differing(two, Rect{r.x * 2, r.y * 2, r.w * 2, r.h * 2}, bg) > 2000);
    }
    // the long name is cut inside its slot, so the gap to the next slot stays clear
    auto s0 = remote_layout::slot(0);
    CHECK(differing(one, Rect{s0.right() - 4, s0.y + 92, 8, 14}, bg) == 0);
}

TEST_CASE("remote view repaints one slot to the same pixels as the whole frame")
{
    for (double scale : {1.0, 2.0}) {
        INFO("scale " << scale);
        int w = (int)(remote_layout::kWidth * scale), h = (int)(remote_layout::kHeight * scale);
        auto before = sample();
        auto after = before;
        after.slots[3].normalised = 0.9;
        after.slots[3].value = "0.90";
        after.selected = 3;
        after.active = 3;

        bool whole = true;
        auto dirty = remoteSlotsToPaint(before, after, whole);
        CHECK_FALSE(whole);
        // 2 loses the selection, 3 gains it and moves
        for (int i = 0; i < kRemoteSlots; ++i)
            CHECK(dirty[(size_t)i] == (i == 2 || i == 3));

        Canvas partial(w, h), full(w, h);
        renderRemoteControls(partial, before, scale);
        for (int i = 0; i < kRemoteSlots; ++i)
            if (dirty[(size_t)i])
                renderRemoteSlot(partial, after, i, scale);
        renderRemoteControls(full, after, scale);
        int mismatched = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                mismatched += partial.pixel(x, y) != full.pixel(x, y);
        CHECK(mismatched == 0);
    }

    auto a = sample();
    auto b = a;
    b.page = 2;
    bool whole = false;
    remoteSlotsToPaint(a, b, whole);
    CHECK(whole);
}

TEST_CASE("remote view without slots shows its notice")
{
    RemoteViewModel m;
    m.pluginName = "Bare";
    m.hasSlots = false;
    m.pageName = "no pages";
    m.notice = "this plugin has no remote controls and no params";
    auto c = render(m);
    auto bg = c.pixel(2, 2);
    CHECK(differing(c, remote_layout::pageLabel(), bg) > 50);
    // no knob arcs, only the notice in the body
    for (int i = 0; i < kRemoteSlots; ++i) {
        auto r = remote_layout::slot(i);
        auto s = r.inset(4);
        int px, py;
        Canvas::polar(s.x + s.w / 2, s.y + 50, 28, 225, px, py);
        CHECK_FALSE(saturated(c.pixel(px, py)));
    }
    Rect body{16, 108, remote_layout::kWidth - 32, 272};
    CHECK(maxBrightness(c, body) > 300);
}

TEST_CASE("remote drag maps pixels onto the range")
{
    ParamRange unit{0, 1, false};
    CHECK(remoteDragValue(unit, 0.25, 100, false) == Approx(0.75));
    CHECK(remoteDragValue(unit, 0.25, -100, false) == Approx(0.0));
    CHECK(remoteDragValue(unit, 0.9, 1000, false) == Approx(1.0));
    CHECK(remoteDragValue(unit, 0.5, 100, true) == Approx(0.55));

    ParamRange hz{20, 20020, false};
    CHECK(remoteDragValue(hz, 20, 200, false) == Approx(20020));
    CHECK(remoteDragValue(hz, 10020, -50, false) == Approx(5020));

    // a few steps still take the whole drag distance
    ParamRange mode{0, 4, true};
    CHECK(remoteDragValue(mode, 0, 100, false) == 2);
    CHECK(remoteDragValue(mode, 0, 20, false) == 0);
    CHECK(remoteDragValue(mode, 0, 30, false) == 1);
    CHECK(remoteDragValue(mode, 4, 30, false) == 4);
    CHECK(remoteDragValue(mode, 2, 100, true) == 2);
    CHECK(remoteDragValue(mode, 2, 500, true) == 3);

    // many steps get at least a few pixels each
    ParamRange notes{0, 127, true};
    CHECK(remoteDragValue(notes, 60, 12, false) == 61);
    CHECK(remoteDragValue(notes, 60, -24, false) == 58);

    ParamRange flat{1, 1, false};
    CHECK(remoteDragValue(flat, 1, 50, false) == 1);
}

TEST_CASE("remote wheel and arrow steps")
{
    ParamRange unit{0, 1, false};
    CHECK(remoteStepValue(unit, 0.5, 1, false) == Approx(0.51));
    CHECK(remoteStepValue(unit, 0.5, -2, false) == Approx(0.48));
    CHECK(remoteStepValue(unit, 0.5, 1, true) == Approx(0.501));
    CHECK(remoteStepValue(unit, 0.999, 3, false) == Approx(1.0));

    ParamRange mode{0, 4, true};
    CHECK(remoteStepValue(mode, 2, 1, false) == 3);
    CHECK(remoteStepValue(mode, 2, 0.2, false) == 3);
    CHECK(remoteStepValue(mode, 2, -0.2, true) == 1);
    CHECK(remoteStepValue(mode, 4, 1, false) == 4);
    CHECK(remoteStepValue(mode, 0, -3, false) == 0);
    CHECK(remoteStepValue(mode, 1, 0, false) == 1);

    CHECK(remoteNormalised(unit, 0.25) == Approx(0.25));
    CHECK(remoteNormalised(mode, 1) == Approx(0.25));
    CHECK(remoteNormalised(mode, 9) == Approx(1.0));
}
