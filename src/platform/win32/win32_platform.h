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

#ifndef DEH_PLATFORM_WIN32_WIN32_PLATFORM_H
#define DEH_PLATFORM_WIN32_WIN32_PLATFORM_H

#include "core/audio_backend.h"
#include "core/midi_input.h"
#include "core/platform.h"

#include <memory>

namespace deh
{

// win32 windows on the thread's message loop; call with com initialised on the main thread
std::unique_ptr<Platform> makeWin32Platform();
// shared mode wasapi on the default output, which windows converts to our rate
std::unique_ptr<AudioBackend> makeWasapiBackend();
std::unique_ptr<MidiInput> makeWinMmMidiInput();

} // namespace deh

#endif // DEH_PLATFORM_WIN32_WIN32_PLATFORM_H
