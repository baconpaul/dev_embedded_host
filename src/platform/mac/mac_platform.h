#ifndef DEH_PLATFORM_MAC_MAC_PLATFORM_H
#define DEH_PLATFORM_MAC_MAC_PLATFORM_H

#include "core/audio_backend.h"
#include "core/midi_input.h"
#include "core/platform.h"

#include <memory>

namespace deh
{

std::unique_ptr<Platform> makeMacPlatform();
std::unique_ptr<AudioBackend> makeCoreAudioBackend();
std::unique_ptr<MidiInput> makeCoreMidiInput();

} // namespace deh

#endif // DEH_PLATFORM_MAC_MAC_PLATFORM_H
