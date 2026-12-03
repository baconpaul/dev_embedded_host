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

#ifndef DEH_APP_PALETTE_H
#define DEH_APP_PALETTE_H

#include "canvas/canvas.h"

namespace deh::palette
{

constexpr Color kBackground = rgb(14, 16, 20);
constexpr Color kPanel = rgb(26, 29, 36);
constexpr Color kPanelTop = rgb(31, 34, 42);
constexpr Color kButton = rgb(34, 38, 48);
constexpr Color kText = rgb(226, 228, 236);
constexpr Color kDim = rgb(130, 136, 150);

} // namespace deh::palette

#endif // DEH_APP_PALETTE_H
