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

#ifndef SAW_FILTER_RENDER_H
#define SAW_FILTER_RENDER_H

#include "params.h"

#include "canvas/canvas.h"

#include <array>
#include <cstdint>

namespace sawfilter
{

inline constexpr int kScopeSamples = 256;

// what the hardware screen shows; a plain copy so it renders without the plugin
struct DisplayState
{
    Values values{defaultValues()};
    int selected{0};
    int octave{0};
    std::array<uint64_t, 2> held{};
    float level{0};
    std::array<float, kScopeSamples> scope{};
    // x right, y up, -1..1; drawn only on a device with sticks
    bool sticks{false};
    std::array<float, 2> stickL{}, stickR{};
};

// the parts of the screen, each redrawn on its own when it changes
enum DisplayRegion
{
    kRegionHeader,
    kRegionFirstRow,
    kRegionScope = kRegionFirstRow + kNumParams,
    kRegionSticks,
    kRegionMeter,
    kRegionKeys,
    kRegionCount
};
inline constexpr uint32_t kAllRegions = (1u << kRegionCount) - 1;

// any size; laid out on a 320x240 grid scaled by whole steps
deh::Rect displayRegion(int width, int height, int region, bool sticks);
// the regions which differ between two states
uint32_t changedRegions(const DisplayState &a, const DisplayState &b);
// all of it, or just the regions given, each over its own background
void renderDisplay(deh::Canvas &c, const DisplayState &s, uint32_t regions = kAllRegions);

inline constexpr int kGuiWidth = 480;
inline constexpr int kGuiHeight = 240;

struct GuiState
{
    Values values{defaultValues()};
    // the knob being dragged, -1 for none
    int active{-1};
    float level{0};
};

void renderGui(deh::Canvas &c, const GuiState &s);
// where a knob takes the mouse
deh::Rect guiKnobRect(int index);

deh::Color paramColour(int index);
// "C4" for 60
const char *noteName(int key, char *buf, size_t size);

} // namespace sawfilter

#endif // SAW_FILTER_RENDER_H
