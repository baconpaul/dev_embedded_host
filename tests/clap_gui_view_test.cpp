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

#include "app/clap_gui_view.h"
#include "core/poll_main_loop.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>

using namespace deh;

namespace
{
class HeadlessWindow : public Window
{
  public:
    void setTitle(const std::string &) override {}
    void setContentSize(uint32_t, uint32_t) override {}
    void contentSize(uint32_t &w, uint32_t &h) const override { w = h = 0; }
    void setResizable(bool) override {}
    void show() override { hidden = false; }
    void hide() override { hidden = true; }
    clap_window_t clapWindow() const override { return {"none", {nullptr}}; }

    bool hidden{true};
};

class HeadlessPlatform : public Platform
{
  public:
    MainLoop &loop() override { return loop_; }
    const char *clapWindowApi() const override { return "none"; }
    bool usesPhysicalPixels() const override { return false; }
    std::unique_ptr<Window> createWindow(const WindowSpec &, WindowListener *) override
    {
        auto w = std::make_unique<HeadlessWindow>();
        window = w.get();
        return w;
    }
    std::unique_ptr<CanvasWindow> createCanvasWindow(const WindowSpec &,
                                                     CanvasWindowListener *) override
    {
        return nullptr;
    }
    void setQuitHandler(std::function<void()>) override {}

    PollMainLoop loop_;
    HeadlessWindow *window{nullptr};
};

struct FakePlugin
{
    clap_plugin_t plugin{};
    bool floatingOnly{false};
    int guiCreates{0}, guiDestroys{0};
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
    CLAP_VERSION_INIT, "test.gui", "Gui Test", "Tester", "", "", "", "1.0", "", nullptr};

const clap_plugin_gui_t kGui{[](const clap_plugin_t *p, const char *, bool floating) {
                                 return floating == self(p).floatingOnly;
                             },
                             [](const clap_plugin_t *, const char **, bool *) { return false; },
                             [](const clap_plugin_t *p, const char *, bool) {
                                 ++self(p).guiCreates;
                                 return true;
                             },
                             [](const clap_plugin_t *p) { ++self(p).guiDestroys; },
                             [](const clap_plugin_t *, double) { return true; },
                             [](const clap_plugin_t *, uint32_t *w, uint32_t *h) {
                                 *w = *h = 100;
                                 return true;
                             },
                             [](const clap_plugin_t *) { return false; },
                             [](const clap_plugin_t *, clap_gui_resize_hints_t *) { return false; },
                             [](const clap_plugin_t *, uint32_t *, uint32_t *) { return false; },
                             [](const clap_plugin_t *, uint32_t, uint32_t) { return false; },
                             [](const clap_plugin_t *, const clap_window_t *) { return true; },
                             [](const clap_plugin_t *, const clap_window_t *) { return true; },
                             [](const clap_plugin_t *, const char *) {},
                             [](const clap_plugin_t *) { return true; },
                             [](const clap_plugin_t *) { return true; }};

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
        p.process = [](const clap_plugin_t *, const clap_process_t *) -> clap_process_status {
            return CLAP_PROCESS_CONTINUE;
        };
        p.get_extension = [](const clap_plugin_t *, const char *id) -> const void * {
            return std::strcmp(id, CLAP_EXT_GUI) ? nullptr : &kGui;
        };
        p.on_main_thread = [](const clap_plugin_t *) {};
        return &p;
    }};

struct FakeRig
{
    HeadlessPlatform platform;
    FakePlugin fake;
    PluginInstance instance{platform.loop()};

    FakeRig(bool floatingOnly = false)
    {
        fake.floatingOnly = floatingOnly;
        current() = &fake;
        std::string err;
        REQUIRE(instance.create(&kFactory, &kDesc, err));
        current() = nullptr;
    }
    ~FakeRig() { instance.destroy(); }
};
} // namespace

TEST_CASE("clap gui view tears the gui down after the plugin's closed callback returns")
{
    FakeRig r;
    int closes = 0;
    {
        ClapGuiView view(r.platform, r.instance, [&] { ++closes; });
        std::string err;
        REQUIRE(view.open(err));
        REQUIRE(r.fake.guiCreates == 1);
        // as PluginInstance delivers host_gui->closed, inline on the main thread
        view.closed(true);
        CHECK(r.fake.guiDestroys == 0);
        r.platform.loop_.iterate(0);
        CHECK(r.fake.guiDestroys == 1);
        CHECK(closes == 1);
        view.closed(true);
    }
    // the view went before its posted close ran
    r.platform.loop_.iterate(0);
    CHECK(r.fake.guiDestroys == 1);
    CHECK(closes == 1);
}

TEST_CASE("clap gui view hides the floating placeholder as it shows it")
{
    FakeRig r(true);
    ClapGuiView view(r.platform, r.instance, {});
    std::string err;
    REQUIRE(view.open(err));
    REQUIRE(view.floating());
    REQUIRE(r.platform.window);
    CHECK_FALSE(r.platform.window->hidden);
    CHECK(view.requestHide());
    CHECK(r.platform.window->hidden);
    CHECK(view.requestShow());
    CHECK_FALSE(r.platform.window->hidden);
    view.close();
}
