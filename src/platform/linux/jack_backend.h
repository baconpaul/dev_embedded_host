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

#ifndef DEH_PLATFORM_LINUX_JACK_BACKEND_H
#define DEH_PLATFORM_LINUX_JACK_BACKEND_H

#include "core/audio_backend.h"

#include <memory>

namespace deh
{

// one jack client with two audio outs and a midi in, read sample accurately in process
std::unique_ptr<AudioBackend> makeJackBackend();

} // namespace deh

#endif // DEH_PLATFORM_LINUX_JACK_BACKEND_H
