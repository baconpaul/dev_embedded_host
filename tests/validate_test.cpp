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
    CHECK(r.has(", 0 fail"));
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
