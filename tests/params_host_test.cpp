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

#include "app/params_view.h"
#include "core/embedded/embedded_host.h"
#include "core/plugin_instance.h"
#include "core/plugin_library.h"
#include "core/poll_main_loop.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace deh;
using Catch::Approx;

namespace
{
class HeadlessCanvasWindow : public CanvasWindow
{
  public:
    void setTitle(const std::string &t) override { title = t; }
    void setContentSize(uint32_t, uint32_t) override {}
    void contentSize(uint32_t &w, uint32_t &h) const override
    {
        w = param_layout::kWidth;
        h = param_layout::kHeight;
    }
    void show() override {}
    void hide() override {}
    void invalidate() override {}

    std::string title;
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
        auto w = std::make_unique<HeadlessCanvasWindow>();
        w->title = spec.title;
        last = w.get();
        return w;
    }
    void setQuitHandler(std::function<void()>) override {}

    HeadlessCanvasWindow *last{nullptr};

  private:
    PollMainLoop loop_;
};

struct Hosted
{
    HeadlessPlatform platform;
    std::unique_ptr<PluginLibrary> library;
    std::unique_ptr<PluginInstance> instance;

    Hosted()
    {
        std::string err;
        library = PluginLibrary::open(DEH_SAW_FILTER_PATH, err);
        REQUIRE(library);
        instance = std::make_unique<PluginInstance>(platform.loop());
        REQUIRE(instance->create(*library, library->find(""), err));
    }
    ~Hosted() { instance->destroy(); }
};

constexpr clap_id kVolume = 4;
constexpr int kVolumeIndex = 3;

void click(ParamsView &v, const Rect &r, uint32_t mods = 0, int clicks = 1)
{
    v.onMouseDown(r.x + r.w / 2, r.y + r.h / 2, MouseButton::Left, mods, clicks);
    v.onMouseUp(r.x + r.w / 2, r.y + r.h / 2, MouseButton::Left, mods);
}

void type(ParamsView &v, std::initializer_list<KeyCode> keys)
{
    for (auto k : keys) {
        v.onKey(k, true, false, 0);
        v.onKey(k, false, false, 0);
    }
}
} // namespace

TEST_CASE("params view lists the saw filter's params")
{
    Hosted h;
    ParamsView view(h.platform, *h.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    CHECK(h.platform.last->title.find("Params") != std::string::npos);
    CHECK(view.paramCount() == 4);
    CHECK(view.moduleCount() == 0);

    auto m = view.model();
    CHECK(m.status == "4 params in 0 modules");
    REQUIRE(m.rows.size() == 4);
    CHECK(m.rows[0].row.label == "Cutoff");
    CHECK(m.rows[3].row.label == "Volume");
    CHECK(m.rows[3].value == "-6.0 dB");
    CHECK(m.title.empty());

    Canvas c(param_layout::kWidth, param_layout::kHeight);
    view.paint(c, 1.0);
}

TEST_CASE("params view selects a row and shows its details")
{
    Hosted h;
    ParamsView view(h.platform, *h.instance, {});
    std::string err;
    REQUIRE(view.open(err));

    auto body = param_layout::listBody();
    view.onMouseDown(body.x + 40, body.y + kVolumeIndex * param_layout::kRowHeight + 5,
                     MouseButton::Left, 0, 1);
    CHECK(view.selected() == kVolumeIndex);
    auto m = view.model();
    CHECK(m.title == "Volume");
    CHECK(m.subtitle == "no module");
    CHECK(m.value == "-6.0 dB");
    CHECK(m.editable);
    CHECK(m.canType);
    CHECK(m.normalised == Approx(54.0 / 66.0));
    REQUIRE(m.fields.size() >= 4);
    CHECK(m.fields[0].value == "4");
    CHECK(m.fields[1].value == "-60.0 dB  (-60)");

    // up and down walk the rows
    view.onKey(KeyCode::Up, true, false, 0);
    CHECK(view.selected() == 2);
    view.onKey(KeyCode::Down, true, false, 0);
    view.onKey(KeyCode::Down, true, false, 0);
    CHECK(view.selected() == kVolumeIndex);
}

TEST_CASE("params view edits with the slider, the default button and typing")
{
    Hosted h;
    ParamsView view(h.platform, *h.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    view.select(kVolumeIndex);

    struct Seen : PluginInstance::Observer
    {
        double last{0};
        int count{0};
        void paramValueChanged(clap_id id, double v) override
        {
            if (id == kVolume) {
                last = v;
                ++count;
            }
        }
    } seen;
    h.instance->addObserver(&seen);

    // the slider's right end is the top of the range
    auto t = param_layout::sliderTrack();
    view.onMouseDown(t.right(), t.y + t.h / 2, MouseButton::Left, 0, 1);
    CHECK(seen.last == Approx(6));
    view.onMouseMove(t.x, t.y + t.h / 2, 0);
    CHECK(seen.last == Approx(-60));
    view.onMouseUp(t.x, t.y + t.h / 2, MouseButton::Left, 0);
    CHECK_FALSE(view.model().dragging);

    click(view, param_layout::defaultButton());
    CHECK(seen.last == Approx(-6));

    // typing replaces the selected text and the plugin reads it
    click(view, param_layout::textField());
    auto m = view.model();
    CHECK(m.typing);
    CHECK(m.typed == "-6.0 dB");
    CHECK(m.typedSelected);
    type(view, {KeyCode::Minus, KeyCode::Digit1, KeyCode::Digit2, KeyCode::Space, KeyCode::D,
                KeyCode::B});
    CHECK(view.model().typed == "-12 db");
    type(view, {KeyCode::Backspace, KeyCode::Backspace, KeyCode::Return});
    CHECK_FALSE(view.model().typing);
    CHECK(seen.last == Approx(-12));
    CHECK(view.model().value == "-12.0 dB");

    // text the plugin cannot read leaves the value and keeps typing
    int before = seen.count;
    view.onKey(KeyCode::Return, true, false, 0);
    type(view, {KeyCode::X, KeyCode::Return});
    m = view.model();
    CHECK(m.typing);
    CHECK(m.messageIsError);
    CHECK(seen.count == before);
    type(view, {KeyCode::Escape});
    CHECK_FALSE(view.model().typing);

    // out of range text is held to the range
    CHECK(view.setValueFromText("100"));
    CHECK(seen.last == Approx(6));

    h.instance->removeObserver(&seen);
}

TEST_CASE("params view jumps to the param the plugin begins editing")
{
    Hosted h;
    AudioConfig c;
    c.sampleRate = 48000;
    c.maxFrames = 256;
    std::string err;
    REQUIRE(h.instance->activate(c, err));
    ParamsView view(h.platform, *h.instance, {});
    REQUIRE(view.open(err));
    view.select(kVolumeIndex);

    std::vector<float> left(256), right(256);
    float *outs[2] = {left.data(), right.data()};
    AudioBlock b;
    b.outputs = outs;
    b.outputChannels = 2;
    b.frames = 256;
    auto step = [&](int n) {
        for (int i = 0; i < n; ++i) {
            h.instance->process(b);
            h.instance->idle();
        }
    };
    // the saw filter's d-pad picks resonance, then nudges it as a gesture
    auto nudge = [&] {
        h.instance->embedded().press(embedded::ids::kDpadRight, true);
        h.instance->embedded().press(embedded::ids::kDpadRight, false);
        step(4);
    };
    step(2);
    h.instance->embedded().press(embedded::ids::kDpadDown, true);
    h.instance->embedded().press(embedded::ids::kDpadDown, false);
    step(2);
    CHECK(view.selected() == kVolumeIndex);
    nudge();
    CHECK(view.selected() == 1);
    CHECK(view.model().title == "Resonance");

    // typing here is not taken away
    view.select(kVolumeIndex);
    view.onKey(KeyCode::Return, true, false, 0);
    REQUIRE(view.model().typing);
    nudge();
    CHECK(view.selected() == kVolumeIndex);
    CHECK(view.model().typing);

    view.close();
    h.instance->requestStopProcessing();
    step(1);
}
