#include "jack_ports.h"

#include <algorithm>

namespace deh
{

std::vector<size_t> selectJackMidiSources(const MidiSelection &selection,
                                          const std::vector<JackPortNames> &sources)
{
    std::vector<size_t> picked;
    for (size_t i = 0; i < sources.size(); ++i) {
        auto &s = sources[i];
        bool match = selection.matches(i, s.name);
        if (!match && selection.mode == MidiSelection::Mode::Name)
            match = std::any_of(s.aliases.begin(), s.aliases.end(),
                                [&](const std::string &a) { return selection.matches(i, a); });
        if (match)
            picked.push_back(i);
    }
    return picked;
}

std::vector<std::string> pickPlaybackPorts(const std::vector<std::string> &physical,
                                           uint32_t outputs)
{
    std::vector<std::string> r;
    if (physical.empty())
        return r;
    for (uint32_t i = 0; i < outputs; ++i)
        r.push_back(physical[std::min<size_t>(i, physical.size() - 1)]);
    return r;
}

} // namespace deh
