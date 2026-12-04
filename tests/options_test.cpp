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

#include "app/options.h"

#include <catch2/catch_test_macros.hpp>

using namespace deh;

namespace
{
Options ok(std::vector<std::string> args)
{
    Options o;
    std::string err;
    if (!parseOptions(args, o, err))
        FAIL(err);
    return o;
}

std::string fails(std::vector<std::string> args)
{
    Options o;
    std::string err;
    REQUIRE_FALSE(parseOptions(args, o, err));
    REQUIRE_FALSE(err.empty());
    return err;
}
} // namespace

TEST_CASE("a bare path defaults to the clap gui with native audio")
{
    auto o = ok({"Six Sines.clap"});
    REQUIRE(o.pluginPath == "Six Sines.clap");
    REQUIRE(o.clapGui);
    REQUIRE_FALSE(o.embeddedGui);
    REQUIRE_FALSE(o.remoteControls);
    REQUIRE_FALSE(o.list);
    REQUIRE_FALSE(o.print);
    REQUIRE(o.audio == Options::Audio::Native);
    REQUIRE(o.sampleRate == 48000.0);
    REQUIRE(o.blockSize == 256);
    REQUIRE(o.midiIn.empty());
    REQUIRE(o.runForSeconds == 0);
}

TEST_CASE("view flags combine and --all turns on all five")
{
    auto o = ok({"--embeddedgui", "p.clap", "--remotecontrols"});
    REQUIRE_FALSE(o.clapGui);
    REQUIRE(o.embeddedGui);
    REQUIRE(o.remoteControls);
    REQUIRE_FALSE(o.presets);
    REQUIRE_FALSE(o.params);

    auto a = ok({"--all", "p.clap"});
    REQUIRE(a.clapGui);
    REQUIRE(a.embeddedGui);
    REQUIRE(a.remoteControls);
    REQUIRE(a.presets);
    REQUIRE(a.params);

    auto pr = ok({"--presets", "p.clap"});
    REQUIRE(pr.presets);
    REQUIRE_FALSE(pr.clapGui);

    auto pa = ok({"--params", "p.clap"});
    REQUIRE(pa.params);
    REQUIRE_FALSE(pa.clapGui);

    auto pp = ok({"--print-presets", "p.clap"});
    REQUIRE(pp.printPresets);
    REQUIRE_FALSE(pp.clapGui);

    auto c = ok({"--clapgui", "--remotecontrols", "p.clap"});
    REQUIRE(c.clapGui);
    REQUIRE_FALSE(c.embeddedGui);
    REQUIRE(c.remoteControls);
}

TEST_CASE("list, print and validate do not open a default view")
{
    auto l = ok({"--list", "p.clap"});
    REQUIRE(l.list);
    REQUIRE_FALSE(l.clapGui);

    auto p = ok({"--print", "p.clap"});
    REQUIRE(p.print);
    REQUIRE_FALSE(p.clapGui);

    auto v = ok({"--validate", "p.clap"});
    REQUIRE(v.validate);
    REQUIRE(v.print);
    REQUIRE_FALSE(v.clapGui);
}

TEST_CASE("valued options accept a separate or an inline value")
{
    auto o = ok({"--plugin-id", "org.surge-synth-team.six-sines", "--audio=null", "--sample-rate",
                 "44100", "--block-size=512", "--midi-in", "Keystation", "--resolution", "800x600",
                 "--run-for", "2.5", "p.clap"});
    REQUIRE(o.pluginId == "org.surge-synth-team.six-sines");
    REQUIRE(o.audio == Options::Audio::Null);
    REQUIRE(o.sampleRate == 44100.0);
    REQUIRE(o.blockSize == 512);
    REQUIRE(o.midiIn == "Keystation");
    REQUIRE(o.screenWidth == 800);
    REQUIRE(o.screenHeight == 600);
    REQUIRE_FALSE(o.verticalHandheld);
    REQUIRE(o.runForSeconds == 2.5);
    auto r = ok({"--resolution=320X240", "--vertical-handheld", "p.clap"});
    REQUIRE(r.screenWidth == 320);
    REQUIRE(r.screenHeight == 240);
    REQUIRE(r.verticalHandheld);
    auto d = ok({"p.clap"});
    REQUIRE(d.screenWidth == 640);
    REQUIRE(d.screenHeight == 480);
    REQUIRE(ok({"--midi-in", "none", "p.clap"}).midiIn == "none");
    REQUIRE(ok({"--audio", "native", "p.clap"}).audio == Options::Audio::Native);
}

TEST_CASE("help needs no path")
{
    REQUIRE(ok({"--help"}).help);
    REQUIRE(ok({"-h"}).help);
    REQUIRE(usageText().find("--remotecontrols") != std::string::npos);
}

TEST_CASE("bad command lines are refused with a reason")
{
    fails({});
    fails({"--print"});
    fails({"a.clap", "b.clap"});
    fails({"--bogus", "p.clap"});
    fails({"-x", "p.clap"});
    fails({"p.clap", "--plugin-id"});
    fails({"--audio", "jack", "p.clap"});
    fails({"--sample-rate", "fast", "p.clap"});
    fails({"--sample-rate", "100", "p.clap"});
    fails({"--block-size", "0", "p.clap"});
    fails({"--block-size", "-5", "p.clap"});
    fails({"--block-size", "12a", "p.clap"});
    fails({"--screen", "640x480", "p.clap"});
    fails({"--resolution", "big", "p.clap"});
    fails({"--resolution", "640x", "p.clap"});
    fails({"--resolution", "100x480", "p.clap"});
    fails({"--resolution", "640x5000", "p.clap"});
    fails({"--vertical-handheld=yes", "p.clap"});
    fails({"--run-for", "0", "p.clap"});
    fails({"--run-for", "-1", "p.clap"});
    fails({"--list=yes", "p.clap"});
    fails({"--midi-in=", "p.clap"});
    REQUIRE(fails({"--wat", "p.clap"}).find("--wat") != std::string::npos);
}

TEST_CASE("a leading tilde expands to home")
{
    REQUIRE(expandHome("~/x.clap", "/home/me") == "/home/me/x.clap");
    REQUIRE(expandHome("~", "/home/me") == "/home/me");
    REQUIRE(expandHome("/abs/x.clap", "/home/me") == "/abs/x.clap");
    REQUIRE(expandHome("~other/x.clap", "/home/me") == "~other/x.clap");
    REQUIRE(expandHome("~/x.clap", nullptr) == "~/x.clap");
}

TEST_CASE("the --housing-color option takes a #rrggbb colour")
{
    REQUIRE(ok({"--housing-color", "#102030", "p.clap"}).housingColor == "#102030");
    REQUIRE(ok({"p.clap"}).housingColor.empty());
    REQUIRE(fails({"--housing-color", "red", "p.clap"}).find("#") != std::string::npos);
    fails({"--housing-color", "#12345", "p.clap"});
}

TEST_CASE("numbers must be finite and the run time must fit the loop's timer")
{
    for (auto *bad : {"nan", "inf", "-inf", "infinity", "NAN"}) {
        INFO(bad);
        fails({"--sample-rate", bad, "p.clap"});
        fails({"--run-for", bad, "p.clap"});
    }
    fails({"--run-for", "5e6", "p.clap"});
    fails({"--run-for", "0.0001", "p.clap"});
    REQUIRE(ok({"--run-for", "0.001", "p.clap"}).runForSeconds == 0.001);
    REQUIRE(ok({"--run-for", "4294967", "p.clap"}).runForSeconds == 4294967.0);
}

TEST_CASE("print modes combine with each other but not with views")
{
    auto o = ok({"--list", "--print", "--print-presets", "p.clap"});
    REQUIRE(o.list);
    REQUIRE(o.print);
    REQUIRE(o.printPresets);
    REQUIRE_FALSE(o.clapGui);

    REQUIRE(fails({"--validate", "--clapgui", "p.clap"}).find("--clapgui") != std::string::npos);
    REQUIRE(fails({"--print", "--embeddedgui", "p.clap"}).find("--print") != std::string::npos);
    fails({"--remotecontrols", "--list", "p.clap"});
    fails({"--print-presets", "--presets", "p.clap"});
    fails({"--print", "--params", "p.clap"});
    REQUIRE(fails({"--all", "--print", "p.clap"}).find("--all") != std::string::npos);
}

TEST_CASE("the audio note names only what was asked for and not got")
{
    auto plain = ok({"p.clap"});
    REQUIRE_FALSE(plain.sampleRateGiven);
    REQUIRE_FALSE(plain.blockSizeGiven);
    REQUIRE(audioRequestNote(plain, 44100, 512).empty());

    auto rate = ok({"--sample-rate", "96000", "p.clap"});
    REQUIRE(rate.sampleRateGiven);
    REQUIRE(audioRequestNote(rate, 96000, 512).empty());
    REQUIRE(audioRequestNote(rate, 48000, 512) == "asked for 96000 Hz");

    auto both = ok({"--sample-rate", "96000", "--block-size", "64", "p.clap"});
    REQUIRE(audioRequestNote(both, 48000, 512) == "asked for 96000 Hz, block 64");
    REQUIRE(audioRequestNote(both, 96000, 512) == "asked for block 64");
}
