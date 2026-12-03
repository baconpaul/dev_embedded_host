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

#include "app/validate.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <string>

using namespace fake;
using namespace deh::embedded;

namespace
{
struct Result
{
    int code{-1};
    std::string text;
    bool has(const std::string &s) const { return text.find(s) != std::string::npos; }
    size_t count(const std::string &s) const
    {
        size_t n = 0;
        for (auto at = text.find(s); at != std::string::npos; at = text.find(s, at + 1))
            ++n;
        return n;
    }
};

Result validate(Plugin &p)
{
    Result r;
    FILE *f = std::tmpfile();
    REQUIRE(f);
    pending() = &p;
    r.code = deh::runValidation(factory(), Plugin::descriptor(), makeHandheld(), f);
    pending() = nullptr;
    std::rewind(f);
    char buf[1024];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        r.text.append(buf, n);
    std::fclose(f);
    return r;
}
} // namespace

TEST_CASE("validate: a well behaved plugin passes")
{
    Plugin p;
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 0);
    CHECK(r.has("PASS  opt in"));
    CHECK(r.has("PASS  display render"));
    CHECK(r.has("PASS  suspend/resume"));
    CHECK(r.has("PASS  destroy: 1 display closed"));
    CHECK(r.has(", 0 fail"));
    CHECK_FALSE(r.has("struct layout"));
    CHECK(p.called("close 70"));
}

TEST_CASE("validate: a plain plugin gets a short report and passes")
{
    Plugin p;
    p.queryInInit = false;
    p.pluginSide = false;
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 0);
    CHECK(r.has("PASS  no opt in"));
    CHECK_FALSE(r.has("routing"));
}

TEST_CASE("validate: a plugin side without the opt in fails")
{
    Plugin p;
    p.queryInInit = false;
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 1);
    CHECK(r.has("FAIL  opt in"));
}

TEST_CASE("validate: misbehaviour is found")
{
    Plugin p;
    p.inputRoute = [](clap_id, uint16_t) -> uint32_t { return 0x5; };
    p.outputRoute = [](clap_id id, uint16_t) -> uint32_t {
        return id == ids::kStatusLed ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD : 0;
    };
    p.overdraw = 3;
    p.mainCallFromAudio = true;
    // from process, which the led is not routed to; a short PIXELS; an unknown element
    p.audioOut.push_back(
        pixels(ids::kStatusLed, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {{255, 1, 2, 3}}));
    p.mainOut.push_back(
        pixels(ids::kStatusLed, 0, 4, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH, {{255, 1, 2, 3}}));
    p.mainOut.push_back(pixels(4242, 0, 1, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL, {{255, 1, 2, 3}}));
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 1);
    CHECK(r.has("FAIL  routing: 19 times, e.g. input_routing"));
    CHECK(r.has("FAIL  display render: 1 time, e.g. display_render(70) wrote 3 words"));
    CHECK(r.has("FAIL  output threads"));
    CHECK(r.has("FAIL  PIXELS size: 1 time, e.g. process_main_thread: PIXELS for 60"));
    CHECK(r.has("FAIL  element ids"));
    CHECK(r.has("FAIL  threads"));
}

TEST_CASE("validate: a null function in the plugin side fails, without a crash")
{
    Plugin p;
    p.editExtension = [](clap_plugin_embedded_hardware_t &e) { e.display_render = nullptr; };
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 1);
    CHECK(r.has("FAIL  plugin side: 1 time, e.g. clap_plugin_embedded_hardware.display_render "
                "is null"));
    CHECK_FALSE(p.called("open 70"));
}

TEST_CASE("validate: a failed activate stops at once")
{
    Plugin p;
    p.activateFails = true;
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 1);
    CHECK(r.has("FAIL  activate"));
    CHECK(r.count("FAIL") == 1);
    CHECK_FALSE(r.has("scripted inputs"));
}

TEST_CASE("validate: bad damage, results and writes are found")
{
    Plugin p;
    SECTION("a rect outside the canvas")
    {
        p.damage = {{600, 0, 100, 10}};
        auto r = validate(p);
        INFO(r.text);
        CHECK(r.has("FAIL  damage: "));
        CHECK(r.has("damage 600,0 100x10 is outside"));
    }
    SECTION("more rects than damage_capacity")
    {
        p.damage.assign(20, {0, 0, 1, 1});
        auto r = validate(p);
        INFO(r.text);
        CHECK(r.has("FAIL  damage: "));
        CHECK(r.has("listed 20 damage rects, capacity 16"));
    }
    SECTION("a result which is not one")
    {
        p.renderResult = 7;
        auto r = validate(p);
        INFO(r.text);
        CHECK(r.has("FAIL  render results: "));
        CHECK(r.has("returned 7, not a render result"));
    }
    SECTION("writes before the buffer")
    {
        p.underdraw = 2;
        auto r = validate(p);
        INFO(r.text);
        CHECK(r.has("FAIL  display render: 1 time, e.g. display_render(70) wrote 2 words"));
    }
}

TEST_CASE("validate: too small a detail struct is found")
{
    Plugin p;
    p.detailShortBy = 4;
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 1);
    CHECK(r.has("FAIL  queries: 1 time, e.g. get_element_detail(70, DISPLAY) with capacity"));
}

TEST_CASE("validate: routing_changed before the opt in asks nothing early")
{
    // a plugin cannot make the host ask routing early, so the gate holds and passes
    Plugin p;
    p.routingChangedInInit = true;
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 0);
    CHECK(r.has("PASS  host gating"));
    CHECK(p.asksDuringInit == 0);
}

TEST_CASE("validate: no main thread RESET is needed when nothing is routed there")
{
    Plugin p;
    p.inputRoute = [](clap_id, uint16_t) -> uint32_t {
        return CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS;
    };
    auto r = validate(p);
    INFO(r.text);
    CHECK(r.code == 0);
    CHECK_FALSE(r.has("reset on main"));
    CHECK(r.has("PASS  suspend/resume"));
}
