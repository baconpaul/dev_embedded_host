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

    enum class Audio
    {
        Native,
        Null
    };
    Audio audio{Audio::Native};
    double sampleRate{48000.0};
    uint32_t blockSize{256};
    // empty opens every input
    std::string midiIn;

    uint32_t screenWidth{640};
    uint32_t screenHeight{480};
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

} // namespace deh

#endif // DEH_APP_OPTIONS_H
