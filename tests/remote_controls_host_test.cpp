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
#include "core/plugin_instance.h"
#include "core/plugin_library.h"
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
class HeadlessCanvasWindow : public CanvasWindow
{
  public:
    void setTitle(const std::string &t) override { title = t; }
    void setContentSize(uint32_t, uint32_t) override {}
    void contentSize(uint32_t &w, uint32_t &h) const override
    {
        w = remote_layout::kWidth;
        h = remote_layout::kHeight;
    }
    void show() override {}
    void hide() override {}
    void invalidate() override { ++invalidations; }

    std::string title;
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

    double value(clap_id id)
    {
        double v = -1;
        instance->params()->get_value(instance->plugin(), id, &v);
        return v;
    }
};

// the saw filter's params, as its remote page lists them
struct Spec
{
    clap_id id;
    double min, max, def;
};
constexpr Spec kResonance{2, 0.0, 1.0, 0.3};
constexpr Spec kVolume{4, -60.0, 6.0, -6.0};

struct MemoryStream
{
    std::vector<uint8_t> bytes;
    size_t at{0};
    clap_istream_t in{this, [](const clap_istream_t *s, void *buf, uint64_t size) -> int64_t {
                          auto *self = static_cast<MemoryStream *>(s->ctx);
                          size_t n = std::min<size_t>(size, self->bytes.size() - self->at);
                          std::memcpy(buf, self->bytes.data() + self->at, n);
                          self->at += n;
                          return (int64_t)n;
                      }};
    clap_ostream_t out{this,
                       [](const clap_ostream_t *s, const void *buf, uint64_t size) -> int64_t {
                           auto *self = static_cast<MemoryStream *>(s->ctx);
                           auto *b = static_cast<const uint8_t *>(buf);
                           self->bytes.insert(self->bytes.end(), b, b + size);
                           return (int64_t)size;
                       }};
};

void centre(int slot, int &x, int &y)
{
    auto r = remote_layout::slot(slot);
    x = r.x + r.w / 2;
    y = r.y + r.h / 2;
}
} // namespace

TEST_CASE("remote view shows the saw filter's page")
{
    Hosted h;
    RemoteControlsView view(h.platform, *h.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    REQUIRE(h.platform.last);
    CHECK(h.platform.last->title == "Saw Filter \xE2\x80\x94 Remote Controls");

    auto m = view.model();
    CHECK(view.remotePageCount() == 1);
    CHECK(remotePageLabel(m) == "Saw Filter / Main (1 of 1)");
    CHECK(m.notice.empty());
    CHECK(m.slots[0].name == "Cutoff");
    CHECK(m.slots[3].name == "Volume");
    char text[64] = {};
    h.instance->params()->value_to_text(h.instance->plugin(), kVolume.id, kVolume.def, text,
                                        sizeof(text));
    CHECK(m.slots[3].value == text);
    for (int i = 0; i < 4; ++i)
        CHECK(m.slots[(size_t)i].present);
    for (int i = 4; i < kRemoteSlots; ++i)
        CHECK_FALSE(m.slots[(size_t)i].present);
    view.close();
}

TEST_CASE("remote view edits reach the plugin and plugin changes reach the view")
{
    Hosted h;
    RemoteControlsView view(h.platform, *h.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    auto &spec = kResonance;
    REQUIRE(h.value(spec.id) == Approx(spec.def));

    SECTION("a drag moves the param by its range over 200 pixels")
    {
        int x, y;
        centre(1, x, y);
        view.onMouseDown(x, y, MouseButton::Left, 0, 1);
        view.onMouseMove(x, y - 20, 0);
        view.onMouseMove(x, y - 40, 0);
        view.onMouseUp(x, y - 40, MouseButton::Left, 0);
        CHECK(view.model().selected == 1);
        CHECK(view.model().slots[1].normalised == Approx(spec.def + 0.2));
        // inactive, so the next idle flushes on the main thread
        h.instance->idle();
        CHECK(h.value(spec.id) == Approx(spec.def + 0.2));

        // double click goes back to the default
        view.onMouseDown(x, y, MouseButton::Left, 0, 2);
        view.onMouseUp(x, y, MouseButton::Left, 0);
        h.instance->idle();
        CHECK(h.value(spec.id) == Approx(spec.def));
    }

    SECTION("keys select a slot and nudge it")
    {
        view.onKey(KeyCode::Digit2, true, false, 0);
        view.onKey(KeyCode::Up, true, false, 0);
        view.onKey(KeyCode::Up, true, true, 0);
        view.onKey(KeyCode::Down, true, false, kModShift);
        h.instance->idle();
        CHECK(h.value(spec.id) == Approx(spec.def + 0.02 - 0.001));
    }

    SECTION("wheel steps the slot under the pointer")
    {
        int x, y;
        centre(3, x, y);
        auto &vol = kVolume;
        view.onWheel(x, y, 2, 0);
        h.instance->idle();
        CHECK(h.value(vol.id) == Approx(vol.def + 2 * (vol.max - vol.min) / 100));
    }

    SECTION("a state load rescans values into the view")
    {
        view.onKey(KeyCode::Digit2, true, false, 0);
        for (int i = 0; i < 10; ++i)
            view.onKey(KeyCode::Up, true, i > 0, 0);
        h.instance->idle();
        MemoryStream s;
        REQUIRE(h.instance->state()->save(h.instance->plugin(), &s.out));
        view.onKey(KeyCode::Down, true, false, 0);
        h.instance->idle();
        REQUIRE(h.value(spec.id) == Approx(spec.def + 0.09));

        int before = h.platform.last->invalidations;
        REQUIRE(h.instance->state()->load(h.instance->plugin(), &s.in));
        CHECK(view.model().slots[1].normalised == Approx(spec.def + 0.1));
        CHECK(h.platform.last->invalidations > before);
    }
    view.close();
}
