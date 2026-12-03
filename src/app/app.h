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

#ifndef DEH_APP_APP_H
#define DEH_APP_APP_H

#include "core/audio_backend.h"
#include "core/midi_input.h"
#include "core/platform.h"

#include <functional>
#include <memory>

namespace deh
{

// what each platform's main provides; any of them may be empty
struct NativeServices
{
    std::function<std::unique_ptr<Platform>()> makePlatform;
    std::function<std::unique_ptr<AudioBackend>()> makeAudio;
    std::function<std::unique_ptr<MidiInput>()> makeMidi;
};

int runApp(int argc, char **argv, const NativeServices &services);

} // namespace deh

#endif // DEH_APP_APP_H
