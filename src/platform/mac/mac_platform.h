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

#ifndef DEH_PLATFORM_MAC_MAC_PLATFORM_H
#define DEH_PLATFORM_MAC_MAC_PLATFORM_H

#include "core/audio_backend.h"
#include "core/midi_input.h"
#include "core/platform.h"

#include <memory>

namespace deh
{

// false outside a login session's window server, as over ssh; check before makeMacPlatform
bool macWindowServerAvailable();
std::unique_ptr<Platform> makeMacPlatform();
std::unique_ptr<AudioBackend> makeCoreAudioBackend();
std::unique_ptr<MidiInput> makeCoreMidiInput();

} // namespace deh

#endif // DEH_PLATFORM_MAC_MAC_PLATFORM_H
