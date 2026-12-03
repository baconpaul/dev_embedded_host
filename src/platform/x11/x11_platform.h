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

#ifndef DEH_PLATFORM_X11_X11_PLATFORM_H
#define DEH_PLATFORM_X11_X11_PLATFORM_H

#include "core/platform.h"

#include <memory>

namespace deh
{

// xlib windows on a poll loop over the x connection; null when there is no display
std::unique_ptr<Platform> makeX11Platform();

} // namespace deh

#endif // DEH_PLATFORM_X11_X11_PLATFORM_H
