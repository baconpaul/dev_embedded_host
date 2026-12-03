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
