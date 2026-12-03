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
#include "core/plugin_instance.h"
#include "core/plugin_library.h"
#include "core/poll_main_loop.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace deh;
using namespace deh::embedded;
using Catch::Approx;

namespace
{
constexpr uint64_t kBlockNs = 256ull * 1000000000ull / 48000;
uint64_t fakeNs = 1000000000ull;
uint64_t fakeClock()
{
    return fakeNs;
}

class HeadlessWindow : public CanvasWindow
{
  public:
    void setTitle(const std::string &t) override { title = t; }
    void setContentSize(uint32_t, uint32_t) override {}
    void contentSize(uint32_t &w, uint32_t &h) const override { w = h = 0; }
    void show() override {}
    void hide() override { hidden = true; }
    void invalidate() override { ++invalidations; }

    std::string title;
    bool hidden{false};
    int invalidations{0};
};

class HeadlessPlatform : public Platform
{
  public:
    MainLoop &loop() override { return loop_; }
    const char *clapWindowApi() const override { return "none"; }
    bool usesPhysicalPixels() const override { return true; }
    std::unique_ptr<Window> createWindow(const WindowSpec &, WindowListener *) override
    {
        return nullptr;
    }
    std::unique_ptr<CanvasWindow> createCanvasWindow(const WindowSpec &spec,
                                                     CanvasWindowListener *) override
    {
        auto w = std::make_unique<HeadlessWindow>();
        w->title = spec.title;
        width = spec.width;
        height = spec.height;
        last = w.get();
        return w;
    }
    void setQuitHandler(std::function<void()>) override {}

    HeadlessWindow *last{nullptr};
    uint32_t width{0}, height{0};

  private:
    PollMainLoop loop_;
};

// the saw filter behind the handheld view, audio, main thread and time driven by hand
struct Rig
{
    HeadlessPlatform platform;
    std::unique_ptr<PluginLibrary> library;
    std::unique_ptr<PluginInstance> instance;
    std::unique_ptr<HandheldView> view;
    std::vector<float> left, right;
    int quits{0};

    Rig()
    {
        std::string err;
        library = PluginLibrary::open(DEH_SAW_FILTER_PATH, err);
        REQUIRE(library);
        instance = std::make_unique<PluginInstance>(platform.loop());
        instance->embedded().setClockForTest(&fakeClock);
        REQUIRE(instance->create(*library, library->find(""), err));
        AudioConfig c;
        c.sampleRate = 48000;
        c.maxFrames = 256;
        REQUIRE(instance->activate(c, err));
        view = std::make_unique<HandheldView>(platform, *instance, nullptr, [this] { ++quits; });
        REQUIRE(view->open(err));
    }
    ~Rig()
    {
        view.reset();
        instance->requestStopProcessing();
        process();
        instance->destroy();
    }

    EmbeddedHost &host() { return instance->embedded(); }

    void process()
    {
        left.assign(256, 0.f);
        right.assign(256, 0.f);
        float *outs[2] = {left.data(), right.data()};
        AudioBlock b;
        b.outputs = outs;
        b.outputChannels = 2;
        b.frames = 256;
        instance->process(b);
    }
    void step(int n = 1)
    {
        for (int i = 0; i < n; ++i) {
            fakeNs += kBlockNs;
            process();
            instance->idle();
            host().tick();
        }
    }
    void key(KeyCode k)
    {
        view->onKey(k, true, false, 0);
        view->onKey(k, false, false, 0);
    }
    double rms() const
    {
        double sum = 0;
        for (auto v : left)
            sum += (double)v * v;
        return std::sqrt(sum / (double)left.size());
    }
    // rms of the first difference, which follows the brightness
    double edge() const
    {
        double sum = 0;
        for (size_t i = 1; i < left.size(); ++i)
            sum += (double)(left[i] - left[i - 1]) * (left[i] - left[i - 1]);
        return std::sqrt(sum / (double)left.size());
    }
    double param(clap_id id)
    {
        double v = 0;
        instance->params()->get_value(instance->plugin(), id, &v);
        return v;
    }
    bool statusLit()
    {
        std::vector<clap_color_t> led;
        return host().shownPixels(ids::kStatusLed, led) && led[0].alpha > 0;
    }
    Rect centreOf(clap_id id)
    {
        return view->layout().elements[(size_t)host().device().elementIndex(id)];
    }
};

constexpr clap_id kResonance = 2;
} // namespace

TEST_CASE("handheld on the saw filter: opens over the plugin's screen")
{
    Rig r;
    CHECK(r.platform.last->title == "Saw Filter \xE2\x80\x94 Handheld");
    CHECK((int)r.platform.width == r.view->layout().width);
    CHECK((int)r.platform.height == r.view->layout().height);
    CHECK(r.host().shown());
    r.step(2);
    auto m = r.view->model();
    REQUIRE(m.screen == HandheldScreen::Frame);
    REQUIRE(m.frame);
    CHECK(m.frameWidth == 640);
    CHECK(m.pluginName == "Saw Filter");

    // the plugin's frame is what the view paints into the screen
    Canvas c(r.view->layout().width, r.view->layout().height);
    r.view->paint(c, 1.0);
    auto s = r.view->layout().screen;
    for (int y : {0, 100, 479})
        for (int x : {0, 320, 639})
            CHECK(c.pixel(s.x + x, s.y + y) == m.frame[y * 640 + x]);

    r.view->close();
    CHECK_FALSE(r.host().shown());
}

TEST_CASE("handheld on the saw filter: X plays and lights the status LED")
{
    Rig r;
    r.step(4);
    CHECK(r.rms() < 1e-6);
    CHECK_FALSE(r.statusLit());
    r.view->onKey(KeyCode::X, true, false, 0);
    // repeats are not new presses
    r.view->onKey(KeyCode::X, true, true, 0);
    r.step(8);
    CHECK(r.rms() > 0.01);
    CHECK(r.statusLit());
    CHECK(r.view->model().pressed[(size_t)r.host().device().elementIndex(ids::kFaceEast)]);
    r.view->onKey(KeyCode::X, false, false, 0);
    r.step(400);
    CHECK(r.rms() < 1e-4);
    CHECK_FALSE(r.statusLit());
    CHECK(r.host().diagnostics().problems.empty());
}

TEST_CASE("handheld on the saw filter: the right stick edits the selected param")
{
    Rig r;
    r.step(2);
    auto before = r.param(kResonance);
    r.key(KeyCode::Down);
    r.step(2);
    SECTION("a flick right then left")
    {
        r.key(KeyCode::L);
        r.step(4);
        CHECK(r.param(kResonance) == Approx(before + 0.1));
        r.key(KeyCode::J);
        r.step(4);
        CHECK(r.param(kResonance) == Approx(before));
    }
    SECTION("a click by right click resets it")
    {
        r.key(KeyCode::L);
        r.step(2);
        REQUIRE(r.param(kResonance) != Approx(before));
        auto stick = r.centreOf(ids::kStickR);
        int x = stick.x + stick.w / 2, y = stick.y + stick.h / 2;
        r.view->onMouseDown(x, y, MouseButton::Right, 0, 1);
        CHECK(r.host().inputState(ids::kStickRClick)->pressed);
        r.view->onMouseUp(x, y, MouseButton::Right, 0);
        r.step(2);
        CHECK(r.param(kResonance) == Approx(before));
    }
}

TEST_CASE("handheld on the saw filter: a click presses the button under the pointer")
{
    Rig r;
    r.step(4);
    auto b = r.centreOf(ids::kFaceSouth);
    r.view->onMouseDown(b.x + b.w / 2, b.y + b.h / 2, MouseButton::Left, 0, 1);
    r.step(8);
    CHECK(r.host().inputState(ids::kFaceSouth)->pressed);
    CHECK(r.rms() > 0.01);
    // the key for the same button does not release what the mouse holds
    r.view->onKey(KeyCode::Z, true, false, 0);
    r.view->onKey(KeyCode::Z, false, false, 0);
    CHECK(r.host().inputState(ids::kFaceSouth)->pressed);
    r.view->onMouseUp(b.x + b.w / 2, b.y + b.h / 2, MouseButton::Left, 0);
    CHECK_FALSE(r.host().inputState(ids::kFaceSouth)->pressed);
}

TEST_CASE("handheld on the saw filter: Escape takes the panel for the host menu")
{
    Rig r;
    r.step(4);
    auto resets = r.host().resetsSent(Thread::Main);
    REQUIRE(r.host().panelFocused(ids::kPanelMain));
    r.key(KeyCode::Escape);
    r.step(2);
    CHECK(r.host().menuIsOpen());
    CHECK(r.view->model().menuOpen);
    CHECK_FALSE(r.host().panelFocused(ids::kPanelMain));
    CHECK(r.host().resetsSent(Thread::Main) == resets + 1);
    // the shoulders keep theirs
    CHECK(r.host().panelFocused(ids::kPanelShoulders));

    // the d-pad and face buttons drive the menu, not the plugin
    auto before = r.param(kResonance);
    r.key(KeyCode::Down);
    CHECK(r.view->menuSelected() == 1);
    r.key(KeyCode::Up);
    CHECK(r.view->menuSelected() == 0);
    r.step(4);
    CHECK(r.rms() < 1e-6);
    CHECK(r.param(kResonance) == Approx(before));

    SECTION("Escape again gives it back")
    {
        r.key(KeyCode::Escape);
    }
    SECTION("Resume gives it back")
    {
        r.key(KeyCode::Z);
        // the key that chose Resume does not then play
        r.step(4);
        CHECK(r.rms() < 1e-6);
    }
    r.step(2);
    CHECK_FALSE(r.host().menuIsOpen());
    CHECK(r.host().panelFocused(ids::kPanelMain));
    CHECK(r.host().resetsSent(Thread::Main) == resets + 2);
    CHECK(r.host().diagnostics().problems.empty());
}

TEST_CASE("handheld on the saw filter: menu items suspend and quit")
{
    Rig r;
    r.step(2);
    r.key(KeyCode::Escape);
    r.key(KeyCode::Down);
    r.key(KeyCode::Return);
    CHECK_FALSE(r.host().menuIsOpen());
    CHECK(r.host().suspended());
    CHECK(r.view->model().screen == HandheldScreen::Suspended);
    r.key(KeyCode::F5);
    CHECK_FALSE(r.host().suspended());
    r.step(2);
    CHECK(r.view->model().screen == HandheldScreen::Frame);

    r.key(KeyCode::Escape);
    r.key(KeyCode::Up);
    CHECK(r.view->menuSelected() == 2);
    CHECK(r.quits == 0);
    r.key(KeyCode::X);
    CHECK(r.quits == 1);
}

TEST_CASE("handheld on the saw filter: F5 suspends and wakes the device")
{
    Rig r;
    r.step(4);
    r.view->onKey(KeyCode::X, true, false, 0);
    r.step(4);
    CHECK(r.rms() > 0.01);
    r.view->onKey(KeyCode::F5, true, false, 0);
    r.view->onKey(KeyCode::F5, false, false, 0);
    CHECK(r.host().suspended());
    CHECK(r.view->model().screen == HandheldScreen::Suspended);
    CHECK_FALSE(r.statusLit());
    r.step(2);
    CHECK(r.rms() == 0);
    r.view->onKey(KeyCode::X, false, false, 0);
    r.key(KeyCode::F5);
    CHECK_FALSE(r.host().suspended());
    r.step(400);
    CHECK(r.rms() < 1e-4);
    CHECK(r.host().diagnostics().problems.empty());
}

TEST_CASE("handheld on the saw filter: START rumbles, shaking the case until it stops")
{
    Rig r;
    r.step(2);
    r.view->onKey(KeyCode::Return, true, false, 0);
    r.step(3);
    REQUIRE(r.host().rumbleIntensity(ids::kRumble) > 0);
    auto m = r.view->model();
    CHECK((m.shakeX != 0 || m.shakeY != 0));
    r.view->onKey(KeyCode::Return, false, false, 0);
    // the motor runs 120 ms
    fakeNs += 90000000ull;
    r.step();
    CHECK(r.host().rumbleIntensity(ids::kRumble) > 0);
    fakeNs += 40000000ull;
    r.step();
    CHECK(r.host().rumbleIntensity(ids::kRumble) == 0);
    m = r.view->model();
    CHECK(m.shakeX == 0);
    CHECK(m.shakeY == 0);
}

TEST_CASE("handheld on the saw filter: the left stick bends and sweeps what plays")
{
    Rig r;
    r.step(4);
    r.view->onKey(KeyCode::X, true, false, 0);
    r.step(20);
    REQUIRE(r.rms() > 0.01);
    double open = r.edge();
    // down closes the filter two octaves
    r.view->onKey(KeyCode::G, true, false, 0);
    auto i = (size_t)r.host().device().elementIndex(ids::kStickL);
    CHECK(r.view->model().axes[i][1] == -1.0);
    CHECK(r.host().inputState(ids::kStickL)->axes[1] == -1.0);
    r.step(20);
    CHECK(r.edge() < open * 0.6);
    // diagonals sit on the gate's circle
    r.view->onKey(KeyCode::H, true, false, 0);
    CHECK(r.view->model().axes[i][0] == Approx(std::sqrt(0.5)));
    CHECK(r.view->model().axes[i][1] == Approx(-std::sqrt(0.5)));
    r.view->onKey(KeyCode::G, false, false, 0);
    r.view->onKey(KeyCode::H, false, false, 0);
    CHECK(r.view->model().axes[i][0] == 0);
    CHECK(r.view->model().axes[i][1] == 0);
    r.step(20);
    CHECK(r.edge() == Approx(open).epsilon(0.2));
    r.view->onKey(KeyCode::X, false, false, 0);
    CHECK(r.host().diagnostics().problems.empty());
}

TEST_CASE("handheld on the saw filter: the right stick flicks through the params")
{
    Rig r;
    r.step(2);
    auto before = r.param(kResonance);
    // down selects the next param, once per flick
    r.view->onKey(KeyCode::K, true, false, 0);
    r.view->onKey(KeyCode::K, true, true, 0);
    r.view->onKey(KeyCode::K, false, false, 0);
    r.step(2);
    // right nudges it up a tenth
    r.key(KeyCode::L);
    r.step(2);
    CHECK(r.param(kResonance) == Approx(before + 0.1));
    // R3 sets it back
    r.key(KeyCode::M);
    r.step(2);
    CHECK(r.param(kResonance) == Approx(before));
    CHECK(r.host().diagnostics().problems.empty());
}

TEST_CASE("handheld on the saw filter: a stick follows a drag and springs back")
{
    Rig r;
    r.step(2);
    auto s = r.centreOf(ids::kStickL);
    int cx = s.x + s.w / 2, cy = s.y + s.h / 2;
    r.view->onMouseDown(cx, cy, MouseButton::Left, 0, 1);
    r.view->onMouseMove(cx + s.w, cy, 0);
    auto *state = r.host().inputState(ids::kStickL);
    CHECK(state->axes[0] == Approx(1.0).margin(0.01));
    CHECK(state->axes[1] == Approx(0.0).margin(0.05));
    r.view->onMouseMove(cx, cy - s.h / 4, 0);
    CHECK(state->axes[1] == Approx(0.5).margin(0.05));
    r.view->onMouseUp(cx, cy - s.h / 4, MouseButton::Left, 0);
    CHECK(state->axes[0] == 0);
    CHECK(state->axes[1] == 0);
    // right click is L3
    r.view->onMouseDown(cx, cy, MouseButton::Right, 0, 1);
    CHECK(r.host().inputState(ids::kStickLClick)->pressed);
    r.view->onMouseUp(cx, cy, MouseButton::Right, 0);
    CHECK_FALSE(r.host().inputState(ids::kStickLClick)->pressed);
}

TEST_CASE("handheld on the saw filter: losing focus lets go of keys, buttons and sticks")
{
    Rig r;
    r.step(2);
    r.view->onKey(KeyCode::X, true, false, 0);
    r.view->onKey(KeyCode::G, true, false, 0);
    auto b = r.centreOf(ids::kFaceSouth);
    r.view->onMouseDown(b.x + b.w / 2, b.y + b.h / 2, MouseButton::Left, 0, 1);
    REQUIRE(r.host().inputState(ids::kFaceEast)->pressed);
    REQUIRE(r.host().inputState(ids::kFaceSouth)->pressed);
    REQUIRE(r.host().inputState(ids::kStickL)->axes[1] == -1.0);

    // the releases happen in another app, so only the focus change arrives
    r.view->onFocus(false);
    CHECK_FALSE(r.host().inputState(ids::kFaceEast)->pressed);
    CHECK_FALSE(r.host().inputState(ids::kFaceSouth)->pressed);
    CHECK(r.host().inputState(ids::kStickL)->axes[1] == 0);
    r.view->onFocus(true);
    CHECK_FALSE(r.host().inputState(ids::kFaceEast)->pressed);
}
