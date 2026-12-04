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

#ifndef DEH_APP_HANDHELD_LAYOUT_H
#define DEH_APP_HANDHELD_LAYOUT_H

#include "canvas/canvas.h"
#include "core/embedded/device.h"
#include "core/keys.h"

#include <string>
#include <vector>

namespace deh
{

constexpr int kHandheldMenuItems = 3;
constexpr int kHandheldFooterLine = 16;
// logical units per millimetre of case, which shows a 640x480 screen 1:1
constexpr double kHandheldScale = 8.0;
// the largest window the handheld opens at before it draws smaller
constexpr int kHandheldMaxWidth = 1440;
constexpr int kHandheldMaxHeight = 900;

// where everything is drawn, in logical units, from the device's millimetre geometry
struct HandheldLayout
{
    // logical units per millimetre: kHandheldScale, less when that would not fit kHandheldMax*
    double scale{kHandheldScale};
    // the screen rect's width over the screen's own; 1 shows it 1:1
    double zoom{1.0};
    // the screen's own pixels, which the screen rect shows scaled
    int screenPixelWidth{0}, screenPixelHeight{0};
    // the footer's key help broken into short lines for a narrow window
    bool narrowFooter{false};
    int width{0}, height{0};
    // the main panel and the top panel's strip above it
    Rect caseRect;
    Rect topStrip;
    // where the screen is drawn
    Rect screen;
    Rect footer;
    int screenIndex{-1};
    // by element index; empty when not drawn
    std::vector<Rect> elements;

    // the input or output under the point, or -1; a push switch yields to its parent
    int elementAt(const embedded::Device &d, int x, int y) const;
    // in window units, to hit
    Rect menuItem(int index) const;
    // in the screen's own pixels, to draw
    Rect menuItemOnScreen(int index) const;
};

HandheldLayout handheldLayout(const embedded::Device &d);
const char *handheldMenuLabel(int index, bool suspended);
bool handheldIsRound(const clap_embedded_hardware_element_info_t &e);

// what a key does to the device (D8)
struct HandheldKey
{
    enum Action
    {
        None,
        Button,
        // pushes a stick one way while held: dx right, dy up
        Stick,
        ToggleSuspend
    };
    Action action{None};
    clap_id element{CLAP_INVALID_ID};
    int dx{0}, dy{0};
};
HandheldKey handheldKeyBinding(KeyCode k);
std::string handheldFooter(bool narrow = false);

} // namespace deh

#endif // DEH_APP_HANDHELD_LAYOUT_H
