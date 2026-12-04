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

#ifndef DEH_APP_OPTIONS_H
#define DEH_APP_OPTIONS_H

#include <cstdint>
#include <string>
#include <vector>

namespace deh
{

struct Options
{
    std::string pluginPath;
    std::string pluginId;

    bool help{false};
    bool list{false};
    bool print{false};
    bool validate{false};
    bool printPresets{false};

    bool clapGui{false};
    bool embeddedGui{false};
    bool remoteControls{false};
    bool presets{false};
    bool params{false};

    enum class Audio
    {
        Native,
        Null
    };
    Audio audio{Audio::Native};
    double sampleRate{48000.0};
    uint32_t blockSize{256};
    // given on the command line rather than defaulted
    bool sampleRateGiven{false};
    bool blockSizeGiven{false};
    // empty opens every input
    std::string midiIn;

    uint32_t screenWidth{640};
    uint32_t screenHeight{480};
    bool verticalHandheld{false};
    // "#rrggbb", empty for the device's own
    std::string housingColor;

    // 0 runs until the window closes
    double runForSeconds{0};
};

// args excludes argv[0]
bool parseOptions(const std::vector<std::string> &args, Options &out, std::string &err);
std::string usageText();
// a leading ~ or ~/ becomes home
std::string expandHome(const std::string &path, const char *home);
// "asked for 44100 Hz" and the like for what the user gave and did not get, else empty
std::string audioRequestNote(const Options &o, double sampleRate, uint32_t blockSize);

} // namespace deh

#endif // DEH_APP_OPTIONS_H
