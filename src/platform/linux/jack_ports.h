#ifndef DEH_PLATFORM_LINUX_JACK_PORTS_H
#define DEH_PLATFORM_LINUX_JACK_PORTS_H

#include "core/midi_input.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace deh
{

struct JackPortNames
{
    std::string name;
    std::vector<std::string> aliases;
};

// indices of the midi sources a selection picks; a name matches the port name or any alias
std::vector<size_t> selectJackMidiSources(const MidiSelection &selection,
                                          const std::vector<JackPortNames> &sources);

// the playback port for each of our outputs; with one physical port every output goes there
std::vector<std::string> pickPlaybackPorts(const std::vector<std::string> &physical,
                                           uint32_t outputs);

} // namespace deh

#endif // DEH_PLATFORM_LINUX_JACK_PORTS_H
