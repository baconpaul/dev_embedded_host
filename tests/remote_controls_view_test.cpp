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

#include "app/remote_controls_view.h"
#include "core/poll_main_loop.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstring>
#include <vector>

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

TEST_CASE("remote stepped params become switches or detented knobs")
{
    CHECK(remoteKind({0, 1, false}) == RemoteControlKind::Knob);
    CHECK(remoteKind({0, 1, true}) == RemoteControlKind::Switch);
    CHECK(remoteKind({0, 4, true}) == RemoteControlKind::Knob);

    CHECK(remoteDetents({0, 1, false}) == 0);
    CHECK(remoteDetents({0, 4, true}) == 5);
    CHECK(remoteDetents({-12, 12, true}) == 25);
    CHECK(remoteDetents({0, 127, true}) == 0);
}

TEST_CASE("remote view draws a switch in place of a knob")
{
    auto m = sample();
    auto knob = render(m);
    m.slots[0].kind = RemoteControlKind::Switch;
    m.slots[0].normalised = 0;
    auto off = render(m);
    m.slots[0].normalised = 1;
    auto on = render(m);

    auto s = remote_layout::slot(0).inset(4);
    int cx = s.x + s.w / 2, cy = s.y + 50;
    // the knob's lit arc at the lower left is gone
    int px, py;
    Canvas::polar(cx, cy, 28, 225 + 10, px, py);
    CHECK(saturated(knob.pixel(px, py)));
    CHECK_FALSE(saturated(off.pixel(px, py)));
    // on lights the track beside the thumb, off does not
    CHECK(saturated(on.pixel(cx - 12, cy)));
    CHECK_FALSE(saturated(off.pixel(cx - 12, cy)));

    bool whole = true;
    auto before = sample();
    auto after = before;
    after.slots[0].kind = RemoteControlKind::Switch;
    CHECK(remoteSlotsToPaint(before, after, whole)[0]);
}

TEST_CASE("remote view marks the detents of a stepped knob")
{
    auto m = sample();
    m.slots[0].normalised = 0.5;
    auto plain = render(m);
    m.slots[0].detents = 5;
    auto ticked = render(m);
    auto s = remote_layout::slot(0).inset(4);
    int cx = s.x + s.w / 2, cy = s.y + 50;
    // the middle of five sits at the top and carries the slot colour
    CHECK(plain.pixel(cx, cy - 37) != ticked.pixel(cx, cy - 37));
    CHECK(saturated(ticked.pixel(cx, cy - 37)));
    // the first is marked but not lit
    int px, py;
    Canvas::polar(cx, cy, 37, 225, px, py);
    CHECK(plain.pixel(px, py) != ticked.pixel(px, py));
    CHECK_FALSE(saturated(ticked.pixel(px, py)));
}

namespace
{
class HeadlessCanvasWindow : public CanvasWindow
{
  public:
    void setTitle(const std::string &) override {}
    void setContentSize(uint32_t, uint32_t) override {}
    void contentSize(uint32_t &w, uint32_t &h) const override { w = h = 0; }
    void show() override {}
    void hide() override {}
    void invalidate() override {}
};

class HeadlessPlatform : public Platform
{
  public:
    MainLoop &loop() override { return loop_; }
    const char *clapWindowApi() const override { return "none"; }
    bool usesPhysicalPixels() const override { return false; }
    std::unique_ptr<Window> createWindow(const WindowSpec &, WindowListener *) override
    {
        return nullptr;
    }
    std::unique_ptr<CanvasWindow> createCanvasWindow(const WindowSpec &,
                                                     CanvasWindowListener *) override
    {
        return std::make_unique<HeadlessCanvasWindow>();
    }
    void setQuitHandler(std::function<void()>) override {}

    PollMainLoop loop_;
};

// level, read-only with a name that fills its array, a stepped switch, a stepped mode
struct FakePlugin
{
    clap_plugin_t plugin{};
    std::vector<double> flushed;
    // sent for param 1 from the next process, when not negative
    double emit{-1};
};

FakePlugin *&current()
{
    static FakePlugin *f = nullptr;
    return f;
}

FakePlugin &self(const clap_plugin_t *p)
{
    return *static_cast<FakePlugin *>(p->plugin_data);
}

const clap_plugin_descriptor_t kDesc{
    CLAP_VERSION_INIT, "test.views", "View Test", "Tester", "", "", "", "1.0", "", nullptr};

const clap_plugin_params_t kParams{
    [](const clap_plugin_t *) -> uint32_t { return 4; },
    [](const clap_plugin_t *, uint32_t i, clap_param_info_t *info) {
        *info = {};
        info->id = i + 1;
        info->max_value = 1;
        if (i == 0) {
            std::strcpy(info->name, "Level");
        } else if (i == 1) {
            info->flags = CLAP_PARAM_IS_READONLY;
            std::memset(info->name, 'M', sizeof(info->name));
            std::strcpy(info->module, "spill");
        } else if (i == 2) {
            info->flags = CLAP_PARAM_IS_STEPPED;
            std::strcpy(info->name, "Switch");
        } else {
            info->flags = CLAP_PARAM_IS_STEPPED;
            info->max_value = 4;
            std::strcpy(info->name, "Mode");
        }
        return i < 4;
    },
    [](const clap_plugin_t *, clap_id id, double *v) {
        *v = id > 2 ? 0 : 0.25;
        return true;
    },
    [](const clap_plugin_t *, clap_id, double, char *, uint32_t) { return false; },
    [](const clap_plugin_t *, clap_id, const char *, double *) { return false; },
    [](const clap_plugin_t *p, const clap_input_events_t *in, const clap_output_events_t *) {
        for (uint32_t i = 0; i < in->size(in); ++i)
            if (auto *ev = in->get(in, i); ev->type == CLAP_EVENT_PARAM_VALUE)
                self(p).flushed.push_back(
                    reinterpret_cast<const clap_event_param_value_t *>(ev)->value);
    }};

const clap_plugin_factory_t kFactory{
    [](const clap_plugin_factory_t *) -> uint32_t { return 1; },
    [](const clap_plugin_factory_t *, uint32_t) { return &kDesc; },
    [](const clap_plugin_factory_t *, const clap_host_t *, const char *) -> const clap_plugin_t * {
        auto *f = current();
        auto &p = f->plugin;
        p.desc = &kDesc;
        p.plugin_data = f;
        p.init = [](const clap_plugin_t *) { return true; };
        p.destroy = [](const clap_plugin_t *) {};
        p.activate = [](const clap_plugin_t *, double, uint32_t, uint32_t) { return true; };
        p.deactivate = [](const clap_plugin_t *) {};
        p.start_processing = [](const clap_plugin_t *) { return true; };
        p.stop_processing = [](const clap_plugin_t *) {};
        p.reset = [](const clap_plugin_t *) {};
        p.process = [](const clap_plugin_t *p, const clap_process_t *proc) -> clap_process_status {
            auto &f = self(p);
            if (f.emit >= 0) {
                clap_event_param_value_t ev{};
                ev.header.size = sizeof(ev);
                ev.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
                ev.header.type = CLAP_EVENT_PARAM_VALUE;
                ev.param_id = 1;
                ev.note_id = -1;
                ev.port_index = ev.channel = ev.key = -1;
                ev.value = f.emit;
                proc->out_events->try_push(proc->out_events, &ev.header);
                f.emit = -1;
            }
            return CLAP_PROCESS_CONTINUE;
        };
        p.get_extension = [](const clap_plugin_t *, const char *id) -> const void * {
            return std::strcmp(id, CLAP_EXT_PARAMS) ? nullptr : &kParams;
        };
        p.on_main_thread = [](const clap_plugin_t *) {};
        return &p;
    }};

struct FakeRig
{
    HeadlessPlatform platform;
    FakePlugin fake;
    PluginInstance instance{platform.loop()};

    FakeRig()
    {
        current() = &fake;
        std::string err;
        REQUIRE(instance.create(&kFactory, &kDesc, err));
        current() = nullptr;
    }
    ~FakeRig() { instance.destroy(); }
};
} // namespace

TEST_CASE("remote view leaves read-only params alone")
{
    FakeRig r;
    RemoteControlsView view(r.platform, r.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    auto m = view.model();
    REQUIRE(m.slots[1].present);
    CHECK(m.slots[1].readOnly);
    CHECK_FALSE(m.slots[0].readOnly);
    // the name stops at the end of its array, not in the module after it
    CHECK(m.slots[1].name == std::string(CLAP_NAME_SIZE, 'M'));

    int x, y;
    auto r1 = remote_layout::slot(1);
    x = r1.x + r1.w / 2;
    y = r1.y + r1.h / 2;
    view.onMouseDown(x, y, MouseButton::Left, 0, 1);
    view.onMouseMove(x, y - 80, 0);
    view.onMouseUp(x, y - 80, MouseButton::Left, 0);
    view.onMouseDown(x, y, MouseButton::Left, 0, 2);
    view.onMouseUp(x, y, MouseButton::Left, 0);
    view.onWheel(x, y, 3, 0);
    view.onKey(KeyCode::Digit2, true, false, 0);
    view.onKey(KeyCode::Up, true, false, 0);
    r.instance.idle();
    CHECK(r.fake.flushed.empty());
    CHECK(view.model().slots[1].normalised == Approx(0.25));

    view.onKey(KeyCode::Digit1, true, false, 0);
    view.onKey(KeyCode::Up, true, false, 0);
    r.instance.idle();
    REQUIRE(r.fake.flushed.size() == 1);
    CHECK(r.fake.flushed[0] == Approx(0.26));
    view.close();
}

TEST_CASE("remote view keeps the old value when the plugin's queue is full")
{
    FakeRig r;
    RemoteControlsView view(r.platform, r.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    int sent = 0;
    while (sent < 4096 && r.instance.setParamValue(1, 0.5))
        ++sent;
    REQUIRE(sent < 4096);
    REQUIRE(view.model().slots[0].normalised == Approx(0.5));
    view.onKey(KeyCode::Digit1, true, false, 0);
    view.onKey(KeyCode::Up, true, false, 0);
    CHECK(view.model().slots[0].normalised == Approx(0.5));
    view.close();
}

TEST_CASE("remote view dims a read-only slot")
{
    auto m = sample();
    m.slots[0].normalised = 1.0;
    auto lit = render(m);
    m.slots[0].readOnly = true;
    auto dim = render(m);
    auto s = remote_layout::slot(0).inset(4);
    int px, py;
    Canvas::polar(s.x + s.w / 2, s.y + 50, 28, 225 + 270 - 10, px, py);
    CHECK(saturated(lit.pixel(px, py)));
    CHECK_FALSE(saturated(dim.pixel(px, py)));
    bool whole = true;
    auto before = sample();
    auto after = before;
    after.slots[0].readOnly = true;
    CHECK(remoteSlotsToPaint(before, after, whole)[0]);
}

TEST_CASE("remote view hears a value the plugin sends from process")
{
    FakeRig r;
    RemoteControlsView view(r.platform, r.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    REQUIRE(view.model().slots[0].normalised == Approx(0.25));
    AudioConfig c;
    c.sampleRate = 48000;
    c.maxFrames = 64;
    REQUIRE(r.instance.activate(c, err));
    std::vector<float> left(64), right(64);
    float *outs[2] = {left.data(), right.data()};
    AudioBlock b;
    b.outputs = outs;
    b.outputChannels = 2;
    b.frames = 64;
    r.fake.emit = 0.75;
    r.instance.process(b);
    // the audio thread only queues it; the view hears on the main thread
    CHECK(view.model().slots[0].normalised == Approx(0.25));
    r.instance.idle();
    CHECK(view.model().slots[0].normalised == Approx(0.75));
    view.close();
    r.instance.requestStopProcessing();
    r.instance.process(b);
    r.instance.deactivate();
}

TEST_CASE("remote view flips a switch on each click and snaps a stepped knob")
{
    FakeRig r;
    RemoteControlsView view(r.platform, r.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    auto m = view.model();
    CHECK(m.slots[0].kind == RemoteControlKind::Knob);
    CHECK(m.slots[0].detents == 0);
    CHECK(m.slots[2].kind == RemoteControlKind::Switch);
    CHECK(m.slots[3].kind == RemoteControlKind::Knob);
    CHECK(m.slots[3].detents == 5);

    auto sw = remote_layout::slot(2);
    int x = sw.x + sw.w / 2, y = sw.y + sw.h / 2;
    view.onMouseDown(x, y, MouseButton::Left, 0, 1);
    view.onMouseMove(x, y + 80, 0);
    view.onMouseUp(x, y + 80, MouseButton::Left, 0);
    CHECK(view.model().slots[2].normalised == 1);
    // a double click is two flips
    view.onMouseDown(x, y, MouseButton::Left, 0, 2);
    view.onMouseUp(x, y, MouseButton::Left, 0);
    CHECK(view.model().slots[2].normalised == 0);

    auto mode = remote_layout::slot(3);
    x = mode.x + mode.w / 2;
    y = mode.y + mode.h / 2;
    view.onMouseDown(x, y, MouseButton::Left, 0, 1);
    view.onMouseMove(x, y - 70, 0);
    CHECK(view.model().slots[3].normalised == Approx(0.25));
    view.onMouseMove(x, y - 140, 0);
    CHECK(view.model().slots[3].normalised == Approx(0.75));
    view.onMouseUp(x, y - 140, MouseButton::Left, 0);

    r.instance.idle();
    REQUIRE(r.fake.flushed.size() == 4);
    CHECK(r.fake.flushed[0] == 1);
    CHECK(r.fake.flushed[1] == 0);
    CHECK(r.fake.flushed[2] == 1);
    CHECK(r.fake.flushed[3] == 3);
    view.close();
}
