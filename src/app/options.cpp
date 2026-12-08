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

#include "options.h"

#include "core/embedded/device.h"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace deh
{

namespace
{
bool parseDouble(const std::string &s, double &out)
{
    if (s.empty())
        return false;
    char *end = nullptr;
    errno = 0;
    double v = std::strtod(s.c_str(), &end);
    if (errno || !end || *end || !std::isfinite(v))
        return false;
    out = v;
    return true;
}

bool parseUint(const std::string &s, uint32_t &out)
{
    if (s.empty() || s[0] == '-' || s[0] == '+')
        return false;
    char *end = nullptr;
    errno = 0;
    unsigned long v = std::strtoul(s.c_str(), &end, 10);
    if (errno || !end || *end || v > 0xFFFFFFFFul)
        return false;
    out = (uint32_t)v;
    return true;
}
// the loop's timer takes whole milliseconds in a uint32_t
constexpr double kMaxRunFor = UINT32_MAX / 1000.0;
constexpr double kMinRunFor = 0.001;
} // namespace

std::string usageText()
{
    return "usage: dev_embedded_host [options] <path.clap>\n"
           "  --plugin-id <id>       which plugin in a multi-plugin bundle (default: first)\n"
           "  --list                 list the plugins in the bundle and exit\n"
           "  --print                print descriptor, extensions, ports, params, remote pages,\n"
           "                         embedded info; then exit\n"
           "  --validate             run the embedded hardware checks headless (implies --print)\n"
           "  --print-presets        scan the bundle's preset providers, print what they find\n"
           "  --clapgui              show the plugin's own gui (default when no view is given)\n"
           "  --embeddedgui          show the emulated handheld\n"
           "  --remotecontrols       show the remote control pages\n"
           "  --presets              show the preset browser\n"
           "  --params               show every param, by module, to inspect and edit\n"
           "  --all                  all five views\n"
           "  --audio <native|null>  audio output, null runs a timer with no device\n"
           "  --sample-rate <hz>     requested sample rate (default 48000)\n"
           "  --block-size <n>       requested block size (default 256)\n"
           "  --midi-in <name|index|none>  midi inputs to open (default: all)\n"
           "  --resolution <WxH>     the handheld's screen in pixels (default 640x480)\n"
           "  --vertical-handheld    a portrait handheld, screen above the controls\n"
           "  --housing-color <#rrggbb>  the handheld's case colour\n"
           "  --run-for <seconds>    quit after this long\n"
           "  -h, --help             this text\n";
}

std::string expandHome(const std::string &path, const char *home)
{
    if (!home || path.empty() || path[0] != '~')
        return path;
    if (path.size() == 1 || path[1] == '/' || path[1] == '\\')
        return std::string(home) + path.substr(1);
    return path;
}

std::string audioRequestNote(const Options &o, double sampleRate, uint32_t blockSize)
{
    std::string asked;
    char buf[64];
    if (o.sampleRateGiven && sampleRate != o.sampleRate) {
        std::snprintf(buf, sizeof(buf), "%g Hz", o.sampleRate);
        asked = buf;
    }
    if (o.blockSizeGiven && blockSize != o.blockSize)
        asked += (asked.empty() ? "block " : ", block ") + std::to_string(o.blockSize);
    return asked.empty() ? asked : "asked for " + asked;
}

bool parseOptions(const std::vector<std::string> &args, Options &o, std::string &err)
{
    o = Options{};
    std::vector<std::string> positional;
    // the last of each kind given, to name in a conflict
    std::string printFlag, viewFlag;

    for (size_t i = 0; i < args.size(); ++i) {
        std::string a = args[i];
        std::string value;
        bool hasInlineValue = false;
        if (a.rfind("--", 0) == 0) {
            auto eq = a.find('=');
            if (eq != std::string::npos) {
                value = a.substr(eq + 1);
                a = a.substr(0, eq);
                hasInlineValue = true;
            }
        }
        auto takeValue = [&](std::string &v) {
            if (hasInlineValue) {
                v = value;
                return true;
            }
            if (i + 1 >= args.size()) {
                err = a + " needs a value";
                return false;
            }
            v = args[++i];
            return true;
        };
        auto noValue = [&]() {
            if (hasInlineValue) {
                err = a + " takes no value";
                return false;
            }
            return true;
        };

        if (a == "-h" || a == "--help") {
            if (!noValue())
                return false;
            o.help = true;
        } else if (a == "--list") {
            if (!noValue())
                return false;
            o.list = true;
            printFlag = a;
        } else if (a == "--print") {
            if (!noValue())
                return false;
            o.print = true;
            printFlag = a;
        } else if (a == "--validate") {
            if (!noValue())
                return false;
            o.validate = true;
            o.print = true;
            printFlag = a;
        } else if (a == "--clapgui") {
            if (!noValue())
                return false;
            o.clapGui = true;
            viewFlag = a;
        } else if (a == "--embeddedgui") {
            if (!noValue())
                return false;
            o.embeddedGui = true;
            viewFlag = a;
        } else if (a == "--remotecontrols") {
            if (!noValue())
                return false;
            o.remoteControls = true;
            viewFlag = a;
        } else if (a == "--print-presets") {
            if (!noValue())
                return false;
            o.printPresets = true;
            printFlag = a;
        } else if (a == "--presets") {
            if (!noValue())
                return false;
            o.presets = true;
            viewFlag = a;
        } else if (a == "--params") {
            if (!noValue())
                return false;
            o.params = true;
            viewFlag = a;
        } else if (a == "--all") {
            if (!noValue())
                return false;
            o.clapGui = o.embeddedGui = o.remoteControls = o.presets = o.params = true;
            viewFlag = a;
        } else if (a == "--plugin-id") {
            if (!takeValue(o.pluginId))
                return false;
            if (o.pluginId.empty()) {
                err = "--plugin-id needs a non-empty id";
                return false;
            }
        } else if (a == "--audio") {
            std::string v;
            if (!takeValue(v))
                return false;
            if (v == "native")
                o.audio = Options::Audio::Native;
            else if (v == "null")
                o.audio = Options::Audio::Null;
            else {
                err = "--audio must be native or null, not '" + v + "'";
                return false;
            }
        } else if (a == "--sample-rate") {
            std::string v;
            if (!takeValue(v))
                return false;
            if (!parseDouble(v, o.sampleRate) || o.sampleRate < 8000 || o.sampleRate > 384000) {
                err = "--sample-rate must be a number from 8000 to 384000";
                return false;
            }
            o.sampleRateGiven = true;
        } else if (a == "--block-size") {
            std::string v;
            if (!takeValue(v))
                return false;
            if (!parseUint(v, o.blockSize) || o.blockSize < 1 || o.blockSize > 8192) {
                err = "--block-size must be an integer from 1 to 8192";
                return false;
            }
            o.blockSizeGiven = true;
        } else if (a == "--midi-in") {
            if (!takeValue(o.midiIn))
                return false;
            if (o.midiIn.empty()) {
                err = "--midi-in needs a name, an index or none";
                return false;
            }
        } else if (a == "--resolution") {
            std::string v;
            if (!takeValue(v))
                return false;
            auto x = v.find_first_of("xX");
            if (x == std::string::npos || !parseUint(v.substr(0, x), o.screenWidth) ||
                !parseUint(v.substr(x + 1), o.screenHeight)) {
                err = "--resolution must look like 640x480";
                return false;
            }
            auto fits = [](uint32_t s) {
                return s >= embedded::kMinScreenSide && s <= embedded::kMaxScreenSide;
            };
            if (!fits(o.screenWidth) || !fits(o.screenHeight)) {
                err = "--resolution sides must be from " +
                      std::to_string(embedded::kMinScreenSide) + " to " +
                      std::to_string(embedded::kMaxScreenSide);
                return false;
            }
        } else if (a == "--vertical-handheld") {
            if (!noValue())
                return false;
            o.verticalHandheld = true;
        } else if (a == "--housing-color") {
            if (!takeValue(o.housingColor))
                return false;
            if (!embedded::isHexColor(o.housingColor)) {
                err = "--housing-color must look like #c9cbd1";
                return false;
            }
        } else if (a == "--run-for") {
            std::string v;
            if (!takeValue(v))
                return false;
            if (!parseDouble(v, o.runForSeconds) || o.runForSeconds < kMinRunFor ||
                o.runForSeconds > kMaxRunFor) {
                err = "--run-for must be a number of seconds from 0.001 to 4294967";
                return false;
            }
        } else if (a.size() > 1 && a[0] == '-') {
            err = "unknown option " + a;
            return false;
        } else {
            positional.push_back(args[i]);
        }
    }

    if (o.help)
        return true;
    if (positional.empty()) {
        err = "no plugin path given";
        return false;
    }
    if (positional.size() > 1) {
        err = "only one plugin path, got '" + positional[0] + "' and '" + positional[1] + "'";
        return false;
    }
    o.pluginPath = positional[0];
    if (!printFlag.empty() && !viewFlag.empty()) {
        err = printFlag + " prints and exits, so it cannot open " + viewFlag;
        return false;
    }
    if (!o.list && !o.print && !o.printPresets && !o.clapGui && !o.embeddedGui &&
        !o.remoteControls && !o.presets && !o.params)
        o.clapGui = true;
    return true;
}

} // namespace deh
