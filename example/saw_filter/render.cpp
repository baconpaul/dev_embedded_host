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

#include "render.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace sawfilter
{

using deh::Align;
using deh::Canvas;
using deh::Color;
using deh::Rect;
using deh::rgb;

namespace
{
constexpr Color kBackground = rgb(18, 20, 26);
constexpr Color kPanel = rgb(30, 33, 42);
constexpr Color kTrack = rgb(52, 56, 68);
constexpr Color kText = rgb(232, 234, 240);
constexpr Color kDim = rgb(140, 146, 160);
constexpr Color kSelected = rgb(44, 50, 70);
constexpr Color kScope = rgb(110, 230, 160);
constexpr Color kKnob = rgb(56, 60, 72);
constexpr Color kKnobActive = rgb(76, 82, 98);
constexpr Color kKnobEdge = rgb(90, 96, 112);
constexpr Color kWhiteKey = rgb(210, 212, 218);
constexpr Color kBlackKey = rgb(24, 24, 28);
constexpr Color kHeld = rgb(255, 196, 60);

constexpr double kKnobStart = 225;
constexpr double kKnobSweep = 270;

float levelNormalised(float level)
{
    if (level <= 1e-6f)
        return 0;
    float db = 20.f * std::log10(level);
    return std::clamp((db + 60.f) / 60.f, 0.f, 1.f);
}

Color levelColour(float n)
{
    if (n > 0.9f)
        return rgb(240, 70, 60);
    if (n > 0.75f)
        return rgb(240, 200, 60);
    return rgb(90, 210, 120);
}

bool isHeld(const std::array<uint64_t, 2> &held, int key)
{
    return key >= 0 && key < 128 && (held[(size_t)(key >> 6)] >> (key & 63)) & 1;
}

bool isBlack(int key)
{
    int pc = key % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

// the 320x240 layout, scaled by whole steps and centred
struct Grid
{
    int u, ox, oy;
    Rect operator()(int x, int y, int w, int h) const
    {
        return {ox + x * u, oy + y * u, w * u, h * u};
    }
};

Grid gridFor(int width, int height)
{
    int u = std::max(1, std::min(width / 320, height / 240));
    return {u, (width - 320 * u) / 2, (height - 240 * u) / 2};
}

Rect regionRect(const Grid &R, int region, bool sticks)
{
    if (region >= kRegionFirstRow && region < kRegionScope)
        return R(6, 20 + (region - kRegionFirstRow) * 25, 308, 23);
    switch (region) {
    case kRegionHeader:
        return R(0, 0, 320, 20);
    case kRegionScope:
        // with sticks, the scope makes room for a pad showing each
        return R(6, 122, sticks ? 206 : 282, 72);
    case kRegionSticks:
        return sticks ? R(214, 122, 76, 72) : Rect{};
    case kRegionMeter:
        return R(294, 122, 20, 72);
    case kRegionKeys:
        return R(6, 200, 308, 34);
    default:
        return {};
    }
}

void drawKeyboard(Canvas &c, const Rect &r, int lowKey, int octaves,
                  const std::array<uint64_t, 2> &held)
{
    int whites = octaves * 7 + 1;
    int ww = r.w / whites;
    int x0 = r.x + (r.w - ww * whites) / 2;
    int bw = std::max(ww * 2 / 3, 2);
    int bh = r.h * 3 / 5;
    int top = lowKey + octaves * 12;
    auto whiteX = [&](int key) {
        int n = 0;
        for (int k = lowKey; k < key; ++k)
            n += !isBlack(k);
        return x0 + n * ww;
    };
    for (int k = lowKey; k <= top; ++k) {
        if (isBlack(k))
            continue;
        int x = whiteX(k);
        c.fillRect({x, r.y, ww - 1, r.h}, isHeld(held, k) ? kHeld : kWhiteKey);
    }
    for (int k = lowKey; k <= top; ++k) {
        if (!isBlack(k))
            continue;
        int x = whiteX(k) - bw / 2;
        c.fillRect({x, r.y, bw, bh}, isHeld(held, k) ? kHeld : kBlackKey);
    }
}
} // namespace

Color paramColour(int index)
{
    static constexpr Color colours[kNumParams] = {rgb(255, 150, 50), rgb(110, 220, 120),
                                                  rgb(90, 170, 255), rgb(240, 110, 190)};
    return index >= 0 && index < kNumParams ? colours[index] : kText;
}

const char *noteName(int key, char *buf, size_t size)
{
    static constexpr const char *names[12] = {"C",  "C#", "D",  "D#", "E",  "F",
                                              "F#", "G",  "G#", "A",  "A#", "B"};
    std::snprintf(buf, size, "%s%d", names[((key % 12) + 12) % 12], key / 12 - 1);
    return buf;
}

namespace
{
void drawHeader(Canvas &c, const Grid &R, const DisplayState &s)
{
    c.text(R(8, 6, 200, 8), "SAW FILTER", kText, R.u, Align::Start, Align::Start);
    char octave[16];
    std::snprintf(octave, sizeof(octave), "OCT %+d", s.octave);
    c.text(R(8, 6, 304, 8), octave, kDim, R.u, Align::End, Align::Start);
}

void drawRow(Canvas &c, const Grid &R, const DisplayState &s, int i)
{
    int u = R.u;
    int y = 20 + i * 25;
    auto row = R(6, y, 308, 23);
    bool sel = i == s.selected;
    auto colour = paramColour(i);
    if (sel) {
        c.fillRoundRect(row, 3 * u, kSelected);
        c.strokeRoundRect(row, 3 * u, colour, u);
    }
    c.text(R(12, y + 4, 200, 8), kParams[(size_t)i].name, sel ? kText : kDim, u, Align::Start,
           Align::Start);
    auto value = formatValue(kParams[(size_t)i].id, s.values[(size_t)i]);
    c.text(R(12, y + 4, 296, 8), value, sel ? colour : kDim, u, Align::End, Align::Start);
    auto bar = R(12, y + 15, 296, 4);
    c.fillRect(bar, kTrack);
    int filled = (int)std::lround(bar.w * toNormalised(i, s.values[(size_t)i]));
    c.fillRect({bar.x, bar.y, filled, bar.h}, sel ? colour : deh::mix(colour, kTrack, 110));
}

void drawScope(Canvas &c, const Grid &R, const DisplayState &s)
{
    int u = R.u;
    auto scope = regionRect(R, kRegionScope, s.sticks);
    c.fillRect(scope, kPanel);
    int mid = scope.y + scope.h / 2;
    c.hline(scope.x, scope.right() - 1, mid, kTrack);
    int amp = scope.h / 2 - 2 * u;
    int px = 0, py = 0;
    for (int x = 0; x < scope.w; ++x) {
        float v = std::clamp(s.scope[(size_t)(x * kScopeSamples / scope.w)], -1.f, 1.f);
        int y = mid - (int)std::lround(v * amp);
        if (x > 0)
            c.line(scope.x + px, py, scope.x + x, y, kScope, u);
        px = x;
        py = y;
    }
    std::string names;
    char buf[8];
    for (int k = 0; k < 128 && names.size() < 40; ++k)
        if (isHeld(s.held, k))
            names += std::string(names.empty() ? "" : " ") + noteName(k, buf, sizeof(buf));
    c.text(scope.x + 4 * u, scope.y + 4 * u, names.empty() ? "-" : names, kHeld, u);
}

void drawSticks(Canvas &c, const Grid &R, const DisplayState &s)
{
    int u = R.u;
    auto pad = [&](int x, const char *name, const std::array<float, 2> &v) {
        c.text(R(x, 126, 34, 8), name, kDim, u);
        auto r = R(x, 138, 34, 34);
        c.fillRect(r, kPanel);
        int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
        c.hline(r.x, r.right() - 1, cy, kTrack);
        c.vline(cx, r.y, r.bottom() - 1, kTrack);
        bool moved = v[0] != 0 || v[1] != 0;
        int reach = r.w / 2 - 3 * u;
        int px = cx + (int)std::lround(std::clamp(v[0], -1.f, 1.f) * reach);
        int py = cy - (int)std::lround(std::clamp(v[1], -1.f, 1.f) * reach);
        c.fillRect({px - 2 * u, py - 2 * u, 4 * u, 4 * u}, moved ? kScope : kDim);
    };
    pad(216, "L", s.stickL);
    pad(254, "R", s.stickR);
}

void drawMeter(Canvas &c, const Grid &R, const DisplayState &s)
{
    int u = R.u;
    auto meter = regionRect(R, kRegionMeter, s.sticks);
    c.fillRect(meter, kPanel);
    float n = levelNormalised(s.level);
    int h = (int)std::lround((meter.h - 4 * u) * n);
    c.fillRect({meter.x + 3 * u, meter.bottom() - 2 * u - h, meter.w - 6 * u, h}, levelColour(n));
}

void drawKeys(Canvas &c, const Grid &R, const DisplayState &s)
{
    int low = std::clamp(48 + 12 * s.octave - 12, 0, 127 - 36);
    drawKeyboard(c, regionRect(R, kRegionKeys, s.sticks), low, 3, s.held);
}
} // namespace

Rect displayRegion(int width, int height, int region, bool sticks)
{
    return regionRect(gridFor(width, height), region, sticks).intersect({0, 0, width, height});
}

uint32_t changedRegions(const DisplayState &a, const DisplayState &b)
{
    if (a.sticks != b.sticks)
        return kAllRegions;
    uint32_t r = 0;
    auto mark = [&r](int region, bool changed) {
        if (changed)
            r |= 1u << region;
    };
    mark(kRegionHeader, a.octave != b.octave);
    for (int i = 0; i < kNumParams; ++i)
        mark(kRegionFirstRow + i,
             a.values[(size_t)i] != b.values[(size_t)i] || (a.selected == i) != (b.selected == i));
    mark(kRegionScope, a.scope != b.scope || a.held != b.held);
    mark(kRegionSticks, a.sticks && (a.stickL != b.stickL || a.stickR != b.stickR));
    mark(kRegionMeter, a.level != b.level);
    mark(kRegionKeys, a.held != b.held || a.octave != b.octave);
    return r;
}

void renderDisplay(Canvas &c, const DisplayState &s, uint32_t regions)
{
    auto R = gridFor(c.width(), c.height());
    c.resetClip();
    if (regions == kAllRegions)
        c.fill(kBackground);
    for (int region = 0; region < kRegionCount; ++region) {
        auto r = regionRect(R, region, s.sticks);
        if (!(regions & (1u << region)) || r.empty())
            continue;
        deh::ClipScope clip(c, r);
        if (regions != kAllRegions)
            c.fillRect(r, kBackground);
        if (region == kRegionHeader)
            drawHeader(c, R, s);
        else if (region < kRegionScope)
            drawRow(c, R, s, region - kRegionFirstRow);
        else if (region == kRegionScope)
            drawScope(c, R, s);
        else if (region == kRegionSticks)
            drawSticks(c, R, s);
        else if (region == kRegionMeter)
            drawMeter(c, R, s);
        else
            drawKeys(c, R, s);
    }
}

Rect guiKnobRect(int index)
{
    return {index * 120, 44, 120, 156};
}

void renderGui(Canvas &c, const GuiState &s)
{
    c.resetClip();
    c.fill(kBackground);
    c.text(16, 14, "SAW FILTER", kText, 2);
    c.text(Rect{16, 18, 448, 8}, "dev_embedded_host", kDim, 1, Align::End, Align::Start);
    c.hline(16, 463, 40, kTrack);

    for (int i = 0; i < kNumParams; ++i) {
        auto box = guiKnobRect(i);
        int cx = box.x + box.w / 2, cy = 108;
        bool active = i == s.active;
        auto colour = paramColour(i);
        double n = toNormalised(i, s.values[(size_t)i]);
        c.arc(cx, cy, 42, 7, kKnobStart, kKnobSweep, kTrack);
        if (n > 0)
            c.arc(cx, cy, 42, 7, kKnobStart, kKnobSweep * n, colour);
        c.fillCircle(cx, cy, 28, active ? kKnobActive : kKnob);
        c.strokeCircle(cx, cy, 28, kKnobEdge);
        int px, py;
        Canvas::polar(cx, cy, 22, kKnobStart + kKnobSweep * n, px, py);
        c.line(cx, cy, px, py, kText, 3);

        c.text(Rect{box.x, 162, box.w, 8}, kParams[(size_t)i].name, active ? colour : kText);
        c.text(Rect{box.x, 178, box.w, 8}, formatValue(kParams[(size_t)i].id, s.values[(size_t)i]),
               kDim);
    }

    c.text(16, 212, "OUT", kDim);
    Rect meter{52, 210, 412, 12};
    c.fillRect(meter, kPanel);
    float n = levelNormalised(s.level);
    c.fillRect({meter.x + 2, meter.y + 2, (int)std::lround((meter.w - 4) * n), meter.h - 4},
               levelColour(n));
}

} // namespace sawfilter
