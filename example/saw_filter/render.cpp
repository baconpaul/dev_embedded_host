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

void renderDisplay(Canvas &c, const DisplayState &s)
{
    c.resetClip();
    c.fill(kBackground);
    int u = std::max(1, std::min(c.width() / 320, c.height() / 240));
    int ox = (c.width() - 320 * u) / 2, oy = (c.height() - 240 * u) / 2;
    auto R = [&](int x, int y, int w, int h) { return Rect{ox + x * u, oy + y * u, w * u, h * u}; };

    c.text(R(8, 6, 200, 8), "SAW FILTER", kText, u, Align::Start, Align::Start);
    char octave[16];
    std::snprintf(octave, sizeof(octave), "OCT %+d", s.octave);
    c.text(R(8, 6, 304, 8), octave, kDim, u, Align::End, Align::Start);

    for (int i = 0; i < kNumParams; ++i) {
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

    // with sticks, the scope makes room for a pad showing each
    auto scope = R(6, 122, s.sticks ? 206 : 282, 72);
    if (s.sticks) {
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
    c.fillRect(scope, kPanel);
    {
        deh::ClipScope clip(c, scope);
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

    auto meter = R(294, 122, 20, 72);
    c.fillRect(meter, kPanel);
    float n = levelNormalised(s.level);
    int h = (int)std::lround((meter.h - 4 * u) * n);
    c.fillRect({meter.x + 3 * u, meter.bottom() - 2 * u - h, meter.w - 6 * u, h}, levelColour(n));

    int low = std::clamp(48 + 12 * s.octave - 12, 0, 127 - 36);
    drawKeyboard(c, R(6, 200, 308, 34), low, 3, s.held);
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
