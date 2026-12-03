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

// any size; laid out on a 320x240 grid scaled by whole steps
void renderDisplay(deh::Canvas &c, const DisplayState &s);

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
