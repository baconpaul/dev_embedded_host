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

#include "core/embedded/embedded_host.h"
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

// the real saw filter bundle on the host core, process and time driven by hand
struct SawFilter : PluginInstance::Observer
{
    PollMainLoop loop;
    std::unique_ptr<PluginLibrary> library;
    std::unique_ptr<PluginInstance> instance;
    std::vector<float> left, right;
    std::vector<std::pair<clap_id, double>> values;

    SawFilter()
    {
        std::string err;
        library = PluginLibrary::open(DEH_SAW_FILTER_PATH, err);
        REQUIRE(library);
        instance = std::make_unique<PluginInstance>(loop);
        instance->embedded().setClockForTest(&fakeClock);
        REQUIRE(instance->create(*library, library->find(""), err));
        instance->addObserver(this);
        AudioConfig c;
        c.sampleRate = 48000;
        c.maxFrames = 256;
        REQUIRE(instance->activate(c, err));
    }
    ~SawFilter()
    {
        instance->removeObserver(this);
        instance->requestStopProcessing();
        process();
        instance->destroy();
    }

    void paramValueChanged(clap_id id, double value) override { values.push_back({id, value}); }

    EmbeddedHost &host() { return instance->embedded(); }

    void process(int blocks = 1)
    {
        left.assign(256, 0.f);
        right.assign(256, 0.f);
        float *outs[2] = {left.data(), right.data()};
        AudioBlock b;
        b.outputs = outs;
        b.outputChannels = 2;
        b.frames = 256;
        for (int i = 0; i < blocks; ++i)
            instance->process(b);
    }

    // a block of audio and a main thread pass, as the running host interleaves them
    void step(int n = 1)
    {
        for (int i = 0; i < n; ++i) {
            fakeNs += kBlockNs;
            process();
            instance->idle();
        }
    }

    double rms() const
    {
        double sum = 0;
        for (auto v : left)
            sum += (double)v * v;
        return std::sqrt(sum / (double)left.size());
    }

    double param(clap_id id)
    {
        double v = 0;
        instance->params()->get_value(instance->plugin(), id, &v);
        return v;
    }
};
} // namespace

TEST_CASE("saw filter on the host: opts in and routes as it says")
{
    SawFilter s;
    auto &h = s.host();
    REQUIRE(h.optedIn());
    REQUIRE(h.hasPluginSide());
    CHECK(h.inputRouting(ids::kFaceSouth, CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON) ==
          CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS);
    CHECK(h.inputRouting(ids::kDpadDown, CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON) ==
          CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD);
    CHECK(h.outputRouting(ids::kRumble, CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE) ==
          CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD);
    CHECK(h.inputRouting(ids::kMenu, CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON) == 0);
    CHECK(h.pluginOwns(ids::kStickRRing));
    CHECK(h.pluginOwns(ids::kStickLRing));
    CHECK_FALSE(h.pluginOwns(ids::kScreen));
}

TEST_CASE("saw filter on the host: a face button plays a note")
{
    SawFilter s;
    s.step(4);
    CHECK(s.rms() < 1e-6);
    s.host().press(ids::kFaceSouth, true);
    s.step(8);
    CHECK(s.rms() > 0.01);
    // the status led lights while a note is held, from the main thread
    std::vector<clap_color_t> led;
    REQUIRE(s.host().shownPixels(ids::kStatusLed, led));
    CHECK(led[0].alpha == 255);
    s.host().press(ids::kFaceSouth, false);
    s.step(400);
    CHECK(s.rms() < 1e-4);
    REQUIRE(s.host().shownPixels(ids::kStatusLed, led));
    CHECK(led[0].alpha == 0);
    CHECK(s.host().diagnostics().problems.empty());
}

TEST_CASE("saw filter on the host: the d-pad edits params the host hears about")
{
    SawFilter s;
    s.step(2);
    auto before = s.param(2);
    s.host().press(ids::kDpadDown, true);
    s.host().press(ids::kDpadDown, false);
    s.step(2);
    s.host().press(ids::kDpadRight, true);
    s.host().press(ids::kDpadRight, false);
    s.step(4);
    CHECK(s.param(2) == Approx(before + 0.02));
    bool heard = false;
    for (auto &[id, v] : s.values)
        heard |= id == 2 && v == Approx(before + 0.02);
    CHECK(heard);
    // the right stick's ring is resonance's green now, as bright as its value
    std::vector<clap_color_t> ring;
    REQUIRE(s.host().shownPixels(ids::kStickRRing, ring));
    REQUIRE(ring.size() == 1);
    CHECK(ring[0].green > ring[0].red);
    CHECK(ring[0].alpha > 60);
    CHECK(ring[0].alpha < 255);
}

TEST_CASE("saw filter on the host: the left stick's ring takes the colour it points at")
{
    SawFilter s;
    s.step(2);
    std::vector<clap_color_t> ring;
    REQUIRE(s.host().shownPixels(ids::kStickLRing, ring));
    REQUIRE(ring.size() == 1);
    // dim white at rest
    CHECK(ring[0].alpha == 70);
    CHECK(ring[0].red == 255);
    CHECK(ring[0].green == 255);
    CHECK(ring[0].blue == 255);
    // up is red at full push; right, a quarter of the way round, is yellow green
    s.host().setAxes(ids::kStickL, 0, 1);
    s.step(2);
    REQUIRE(s.host().shownPixels(ids::kStickLRing, ring));
    CHECK(ring[0].alpha == 255);
    CHECK(ring[0].red == 255);
    CHECK(ring[0].green == 0);
    s.host().setAxes(ids::kStickL, 1, 0);
    s.step(2);
    REQUIRE(s.host().shownPixels(ids::kStickLRing, ring));
    CHECK(ring[0].green == 255);
    CHECK(ring[0].blue == 0);
    CHECK(s.host().diagnostics().problems.empty());
}

TEST_CASE("saw filter on the host: START rumbles and the screen renders")
{
    SawFilter s;
    s.step(2);
    s.host().press(ids::kStart, true);
    s.step(3);
    CHECK(s.host().rumbleIntensity(ids::kRumble) == Approx(0.6));
    // it lasts 120 ms
    fakeNs += 100000000ull;
    CHECK(s.host().rumbleIntensity(ids::kRumble) == Approx(0.6));
    fakeNs += 30000000ull;
    CHECK(s.host().rumbleIntensity(ids::kRumble) == 0);

    s.host().tick();
    EmbeddedHost::DisplayView v;
    REQUIRE(s.host().display(ids::kScreen, v));
    REQUIRE(v.claimed);
    REQUIRE(v.pixels);
    CHECK(v.width == 640);
    CHECK(v.height == 480);
    uint32_t lit = 0;
    for (uint32_t i = 0; i < v.width * v.height; ++i)
        lit += (v.pixels[i] & 0xffffff) != 0;
    CHECK(lit > v.width * v.height / 2);
    CHECK(s.host().diagnostics().guardViolations == 0);
}
