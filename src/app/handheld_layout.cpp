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

#include "handheld_layout.h"

#include <algorithm>
#include <cmath>

namespace deh
{

namespace
{
using Element = clap_embedded_hardware_element_info_t;
namespace ids = embedded::ids;

constexpr int kMargin = 16;
constexpr int kStripGap = 6;
constexpr int kFooterLines = 3;
constexpr int kNarrowFooterLines = 10;
// below this the footer's long lines do not fit
constexpr int kNarrowFooterWidth = 820;
// the top panel is seen at a slant, so drawn squashed
constexpr double kTopFactor = 0.3;

bool isGraphicDisplay(const embedded::Device &d, size_t index)
{
    auto *dd = d.display(index);
    return dd && dd->display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
}
} // namespace

bool handheldIsRound(const Element &e)
{
    return e.shape == CLAP_EMBEDDED_HARDWARE_SHAPE_ROUND;
}

namespace
{
HandheldLayout layoutAt(const embedded::Device &d, double k)
{
    HandheldLayout l;
    l.scale = k;
    l.elements.assign(d.elements.size(), Rect{});

    const Element *screen = nullptr;
    for (size_t i = 0; i < d.elements.size(); ++i) {
        auto &e = d.elements[i];
        if (isGraphicDisplay(d, i) &&
            (!screen || (e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN &&
                         screen->role != CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN))) {
            screen = &e;
            l.screenIndex = (int)i;
        }
    }
    const clap_embedded_hardware_panel_info_t *main = nullptr, *top = nullptr;
    for (auto &p : d.panels) {
        if (screen ? p.id == screen->panel_id
                   : (!main && p.face == CLAP_EMBEDDED_HARDWARE_FACE_FRONT))
            main = &p;
        if (!top && p.face == CLAP_EMBEDDED_HARDWARE_FACE_TOP)
            top = &p;
    }
    double W = main ? main->width_mm : 150, H = main ? main->height_mm : 75;

    int sw = 0, sh = 0;
    if (screen) {
        auto *dd = d.display((size_t)l.screenIndex);
        l.screenPixelWidth = (int)dd->width;
        l.screenPixelHeight = (int)dd->height;
        sw = std::max(1, (int)std::lround(screen->width_mm * k));
        sh = std::max(1, (int)std::lround(screen->height_mm * k));
        l.zoom = l.screenPixelWidth ? (double)sw / l.screenPixelWidth : 1.0;
    }
    auto px = [k](double mm) { return (int)std::lround(mm * k); };
    int caseW = px(W), caseH = px(H);
    int stripH = top ? px(top->height_mm * kTopFactor) : 0;

    int caseY = kMargin + (top ? stripH + kStripGap : 0);
    l.caseRect = {kMargin, caseY, caseW, caseH};
    if (top)
        l.topStrip = {kMargin, kMargin, caseW, stripH};
    if (screen)
        l.screen = {kMargin + (int)std::lround(screen->x_mm * k - sw / 2.0),
                    caseY + (int)std::lround(screen->y_mm * k - sh / 2.0), sw, sh};
    l.narrowFooter = caseW + 2 * kMargin < kNarrowFooterWidth;
    // clear of the case's shadow, which shakes with it
    l.footer = {kMargin, l.caseRect.bottom() + 24, caseW,
                (l.narrowFooter ? kNarrowFooterLines : kFooterLines) * kHandheldFooterLine};
    l.width = caseW + 2 * kMargin;
    l.height = l.footer.bottom() + 10;

    for (size_t i = 0; i < d.elements.size(); ++i) {
        auto &e = d.elements[i];
        if ((int)i == l.screenIndex) {
            l.elements[i] = l.screen;
            continue;
        }
        if (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_NO_GEOMETRY)
            continue;
        int w = std::max(2, px(e.width_mm)), h = std::max(2, px(e.height_mm));
        double cx, cy;
        if (main && e.panel_id == main->id) {
            cx = l.caseRect.x + e.x_mm * k;
            cy = l.caseRect.y + e.y_mm * k;
        } else if (top && e.panel_id == top->id) {
            double x = top->width_mm > 0 ? e.x_mm * W / top->width_mm : e.x_mm;
            cx = l.caseRect.x + x * k;
            cy = l.topStrip.y + e.y_mm * k * kTopFactor;
            h = std::max(2, px(e.height_mm * kTopFactor));
        } else {
            continue;
        }
        l.elements[i] = {(int)std::lround(cx - w / 2.0), (int)std::lround(cy - h / 2.0), w, h};
    }
    return l;
}
} // namespace

HandheldLayout handheldLayout(const embedded::Device &d)
{
    auto fits = [](const HandheldLayout &l) {
        return l.width <= kHandheldMaxWidth && l.height <= kHandheldMaxHeight;
    };
    auto l = layoutAt(d, kHandheldScale);
    if (fits(l))
        return l;
    // the margins and footer stay the same size, so shrink what scales and check again
    int fixedW = l.width - l.caseRect.w;
    int fixedH = l.height - l.caseRect.h - l.topStrip.h;
    double f = std::min((double)(kHandheldMaxWidth - fixedW) / l.caseRect.w,
                        (double)(kHandheldMaxHeight - fixedH) / (l.caseRect.h + l.topStrip.h));
    double k = kHandheldScale * std::clamp(f, 0.05, 1.0);
    for (l = layoutAt(d, k); !fits(l) && k > 0.5; l = layoutAt(d, k))
        k *= 0.98;
    return l;
}

int HandheldLayout::elementAt(const embedded::Device &d, int x, int y) const
{
    int best = -1;
    long bestArea = 0;
    for (size_t i = 0; i < elements.size() && i < d.elements.size(); ++i) {
        auto &r = elements[i];
        if (r.empty() || !r.contains(x, y))
            continue;
        auto &e = d.elements[i];
        if (handheldIsRound(e)) {
            double rx = r.w / 2.0, ry = r.h / 2.0;
            double nx = (x + 0.5 - (r.x + rx)) / rx, ny = (y + 0.5 - (r.y + ry)) / ry;
            if (nx * nx + ny * ny > 1.0)
                continue;
        }
        long area = (long)r.w * r.h;
        if (best < 0 || area < bestArea) {
            best = (int)i;
            bestArea = area;
        }
    }
    // a part answers for its parent, as the hand meets the knob, not the switch in it
    while (best >= 0 && d.elements[(size_t)best].parent_id != CLAP_INVALID_ID) {
        int p = d.elementIndex(d.elements[(size_t)best].parent_id);
        if (p < 0)
            break;
        best = p;
    }
    return best;
}

Rect HandheldLayout::menuItemOnScreen(int index) const
{
    int w = std::min(300, screenPixelWidth - 40), h = 34, gap = 6;
    int total = kHandheldMenuItems * h + (kHandheldMenuItems - 1) * gap;
    int top = screenPixelHeight / 2 - total / 2 + 10;
    return {screenPixelWidth / 2 - w / 2, top + index * (h + gap), w, h};
}

Rect HandheldLayout::menuItem(int index) const
{
    auto r = menuItemOnScreen(index);
    auto at = [&](int v) { return (int)std::lround(v * zoom); };
    return {screen.x + at(r.x), screen.y + at(r.y), at(r.w), at(r.h)};
}

const char *handheldMenuLabel(int index, bool suspended)
{
    switch (index) {
    case 0:
        return "Resume";
    case 1:
        return suspended ? "Wake device" : "Suspend device";
    case 2:
        return "Quit plugin";
    default:
        return "";
    }
}

std::string handheldFooter(bool narrow)
{
    if (narrow)
        return "keyboard:\n"
               "  arrow keys: d-pad\n"
               "  keys X Z S A: buttons A B X Y\n"
               "  Return: START   Right Shift: SELECT\n"
               "  Esc: MENU   F5: suspend / wake\n"
               "  Q W: L1 R1   1 2: L2 R2\n"
               "  T F G H: left stick, V clicks it\n"
               "  I J K L: right stick, M clicks it\n"
               "mouse: click buttons, drag a stick,\n"
               "  right-click clicks a stick";
    return "keyboard:  arrow keys: d-pad   keys X Z S A: buttons A B X Y   Return: START   "
           "Right Shift: SELECT   Esc: MENU   F5: suspend / wake\n"
           "Q W: L1 R1   1 2: L2 R2   T F G H: left stick, V clicks it   "
           "I J K L: right stick, M clicks it\n"
           "mouse: click buttons, drag a stick, right-click clicks a stick";
}

HandheldKey handheldKeyBinding(KeyCode k)
{
    using A = HandheldKey;
    switch (k) {
    case KeyCode::Up:
        return {A::Button, ids::kDpadUp};
    case KeyCode::Down:
        return {A::Button, ids::kDpadDown};
    case KeyCode::Left:
        return {A::Button, ids::kDpadLeft};
    case KeyCode::Right:
        return {A::Button, ids::kDpadRight};
    case KeyCode::X:
        return {A::Button, ids::kFaceEast};
    case KeyCode::Z:
        return {A::Button, ids::kFaceSouth};
    case KeyCode::S:
        return {A::Button, ids::kFaceNorth};
    case KeyCode::A:
        return {A::Button, ids::kFaceWest};
    case KeyCode::Return:
        return {A::Button, ids::kStart};
    case KeyCode::RightShift:
        return {A::Button, ids::kSelect};
    case KeyCode::Escape:
        return {A::Button, ids::kMenu};
    case KeyCode::Q:
        return {A::Button, ids::kL1};
    case KeyCode::W:
        return {A::Button, ids::kR1};
    case KeyCode::Digit1:
        return {A::Button, ids::kL2};
    case KeyCode::Digit2:
        return {A::Button, ids::kR2};
    case KeyCode::T:
        return {A::Stick, ids::kStickL, 0, 1};
    case KeyCode::G:
        return {A::Stick, ids::kStickL, 0, -1};
    case KeyCode::F:
        return {A::Stick, ids::kStickL, -1, 0};
    case KeyCode::H:
        return {A::Stick, ids::kStickL, 1, 0};
    case KeyCode::V:
        return {A::Button, ids::kStickLClick};
    case KeyCode::I:
        return {A::Stick, ids::kStickR, 0, 1};
    case KeyCode::K:
        return {A::Stick, ids::kStickR, 0, -1};
    case KeyCode::J:
        return {A::Stick, ids::kStickR, -1, 0};
    case KeyCode::L:
        return {A::Stick, ids::kStickR, 1, 0};
    case KeyCode::M:
        return {A::Button, ids::kStickRClick};
    case KeyCode::F5:
        return {A::ToggleSuspend};
    default:
        return {};
    }
}

} // namespace deh
