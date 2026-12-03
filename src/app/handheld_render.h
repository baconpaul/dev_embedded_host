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

#ifndef DEH_APP_HANDHELD_RENDER_H
#define DEH_APP_HANDHELD_RENDER_H

#include "handheld_layout.h"

#include "canvas/canvas.h"
#include "canvas/painter.h"
#include "core/embedded/device.h"

#include <array>
#include <string>
#include <vector>

namespace deh
{

enum class HandheldScreen
{
    // the plugin's presented frame
    Frame,
    // the host draws the plugin's TEXT lines
    Text,
    // nothing claimed it
    Idle,
    NoExtension,
    Suspended
};

const char *handheldScreenName(HandheldScreen s);

// the case colour from the device's "#rrggbb", or the default when it is not one
Color handheldHousing(const embedded::Device &d);

// everything the handheld view draws, so it renders without a plugin
struct HandheldModel
{
    // sized for the device, all released and dark
    explicit HandheldModel(const embedded::Device &d);

    // not owned; must outlive the model
    const embedded::Device *device;
    Color housing;
    std::string pluginName;
    HandheldScreen screen{HandheldScreen::Idle};
    // by element index
    std::vector<uint8_t> pressed;
    std::vector<std::vector<clap_color_t>> pixels;
    // sticks: x right, y up, -1..1
    std::vector<std::array<double, 2>> axes;
    // tight XRGB8888, valid while drawing
    const uint32_t *frame{nullptr};
    uint32_t frameWidth{0}, frameHeight{0};
    std::vector<std::string> textLines;
    bool menuOpen{false};
    int menuSelected{0};
    bool suspended{false};
    // the case's offset while rumbling
    int shakeX{0}, shakeY{0};
};

constexpr Color kHandheldBackground = rgb(22, 24, 28);
// what stays put while the device runs: the background, the case and its prints
void renderHandheldCase(Painter &p, const HandheldModel &m, const HandheldLayout &l);
// the controls, lights, screen and footer, over the case
void renderHandheldParts(Painter &p, const HandheldModel &m, const HandheldLayout &l);
// both; the canvas is the layout's size times scale
void renderHandheld(Canvas &c, const HandheldModel &m, const HandheldLayout &l, double scale = 1.0);

} // namespace deh

#endif // DEH_APP_HANDHELD_RENDER_H
