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

#include "handheld_render.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace deh
{

namespace
{
using Element = clap_embedded_hardware_element_info_t;

constexpr Color kBlack = rgb(0, 0, 0);
constexpr Color kWhite = rgb(255, 255, 255);
constexpr Color kBezel = rgb(14, 15, 18);
constexpr Color kScreenOff = rgb(8, 9, 12);
constexpr Color kText = rgb(226, 228, 236);
constexpr Color kDim = rgb(130, 136, 150);
constexpr Color kFooter = rgb(150, 156, 170);
constexpr Color kPressedEdge = rgb(255, 228, 120);
constexpr Color kLedOff = rgb(44, 46, 52);
constexpr Color kMenuBox = rgb(28, 31, 40);
constexpr Color kMenuSelected = rgb(60, 92, 170);
constexpr Color kDefaultCap = rgb(90, 92, 100);
// smoked diffuser over an unlit ring
constexpr Color kRingOff = rgb(38, 40, 46);

constexpr double kFooterSize = 11;
constexpr double kPrintSize = 9.5;
constexpr double kPi = 3.14159265358979323846;

Color colourOf(const clap_color_t &c)
{
    return rgb(c.red, c.green, c.blue);
}

Color capOf(const Element &e)
{
    return e.cap_color.alpha ? colourOf(e.cap_color) : kDefaultCap;
}

Rect shifted(Rect r, int dx, int dy)
{
    r.x += dx;
    r.y += dy;
    return r;
}

void polarF(double cx, double cy, double radius, double deg, double &x, double &y)
{
    double a = deg * kPi / 180.0;
    x = cx + std::sin(a) * radius;
    y = cy - std::cos(a) * radius;
}

bool isDpad(const Element &e)
{
    return e.role == CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP ||
           e.role == CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN ||
           e.role == CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT ||
           e.role == CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT;
}

// a print on the case beside a control; prints on a control go with the control
void drawPrint(Painter &p, const Element &e, const RectF &r, Color housing)
{
    if (!e.label[0] || e.label_position == CLAP_EMBEDDED_HARDWARE_LABEL_UNKNOWN ||
        e.label_position == CLAP_EMBEDDED_HARDWARE_LABEL_ON)
        return;
    Color col = e.label_color.alpha ? colourOf(e.label_color) : mix(housing, kBlack, 170);
    double cap = p.capHeight(kPrintSize);
    switch (e.label_position) {
    case CLAP_EMBEDDED_HARDWARE_LABEL_BELOW:
        p.text(RectF{r.cx() - 100, r.bottom() + 5, 200, cap}, e.label, col, kPrintSize,
               Align::Centre, Align::Start);
        break;
    case CLAP_EMBEDDED_HARDWARE_LABEL_ABOVE:
        p.text(RectF{r.cx() - 100, r.y - 5 - cap, 200, cap}, e.label, col, kPrintSize,
               Align::Centre, Align::Start);
        break;
    case CLAP_EMBEDDED_HARDWARE_LABEL_LEFT:
        p.text(RectF{r.x - 206, r.cy() - 10, 200, 20}, e.label, col, kPrintSize, Align::End);
        break;
    case CLAP_EMBEDDED_HARDWARE_LABEL_RIGHT:
        p.text(RectF{r.right() + 6, r.cy() - 10, 200, 20}, e.label, col, kPrintSize, Align::Start);
        break;
    default:
        break;
    }
}

void drawCapLabel(Painter &p, const Element &e, const RectF &body)
{
    if (!e.label[0] || e.label_position != CLAP_EMBEDDED_HARDWARE_LABEL_ON)
        return;
    Color col = e.label_color.alpha ? colourOf(e.label_color) : mix(capOf(e), kWhite, 200);
    double size = std::clamp(std::min(body.w, body.h) * 0.45, 8.0, 26.0);
    p.text(body, e.label, col, size);
}

void drawButton(Painter &p, const Element &e, const RectF &r, bool pressed)
{
    Color cap = capOf(e);
    double size = std::min(r.w, r.h);
    double drop = std::max(1.0, size * 0.05);
    RectF body = r.shifted(0, pressed ? drop : 0);
    Color light = mix(cap, kWhite, pressed ? 15 : 50);
    Color dark = mix(cap, kBlack, pressed ? 110 : 60);
    Color rim = pressed ? kPressedEdge : mix(cap, kWhite, 40);
    double rimWidth = pressed ? 2 : 1;
    if (handheldIsRound(e)) {
        double rad = size / 2;
        if (!pressed)
            p.softCircle(r.cx(), r.cy() + drop, rad, drop * 1.5, kBlack, 0.6);
        p.fillCircleShaded(body.cx(), body.cy(), rad, light, dark);
        p.strokeCircle(body.cx(), body.cy(), rad, rim, rimWidth, pressed ? 1 : 0.6);
    } else {
        double rad = size / 2;
        if (!pressed)
            p.softRoundRect(r.shifted(0, drop), rad, drop * 1.5, kBlack, 0.6);
        p.fillRoundRectGradient(body, rad, light, dark);
        p.strokeRoundRect(body, rad, rim, rimWidth, pressed ? 1 : 0.6);
    }
    drawCapLabel(p, e, body);
}

void chevron(Painter &p, double cx, double cy, double s, uint32_t role, Color col)
{
    auto stroke = [&](double x0, double y0, double x1, double y1) {
        p.line(cx + x0, cy + y0, cx + x1, cy + y1, col, std::max(1.5, s * 0.5));
    };
    switch (role) {
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP:
        stroke(-s, s / 2, 0, -s / 2);
        stroke(0, -s / 2, s, s / 2);
        break;
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN:
        stroke(-s, -s / 2, 0, s / 2);
        stroke(0, s / 2, s, -s / 2);
        break;
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT:
        stroke(s / 2, -s, -s / 2, 0);
        stroke(-s / 2, 0, s / 2, s);
        break;
    default:
        stroke(-s / 2, -s, s / 2, 0);
        stroke(s / 2, 0, -s / 2, s);
        break;
    }
}

void drawDpad(Painter &p, const HandheldModel &m, const HandheldLayout &l, int dx, int dy)
{
    auto &els = m.device->elements;
    int arm[4] = {-1, -1, -1, -1}; // up, down, left, right
    for (size_t i = 0; i < els.size(); ++i) {
        if (l.elements[i].empty())
            continue;
        switch (els[i].role) {
        case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP:
            arm[0] = (int)i;
            break;
        case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN:
            arm[1] = (int)i;
            break;
        case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT:
            arm[2] = (int)i;
            break;
        case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT:
            arm[3] = (int)i;
            break;
        default:
            break;
        }
    }
    auto rect = [&](int i) { return RectF(shifted(l.elements[(size_t)i], dx, dy)); };
    bool whole = arm[0] >= 0 && arm[1] >= 0 && arm[2] >= 0 && arm[3] >= 0;
    Color cap = whole ? capOf(els[(size_t)arm[0]]) : kDefaultCap;
    Color housing = m.housing;
    double round = 3;
    if (whole) {
        auto up = rect(arm[0]), down = rect(arm[1]), left = rect(arm[2]), right = rect(arm[3]);
        RectF across{left.x, left.y, right.right() - left.x, left.h};
        RectF along{up.x, up.y, up.w, down.bottom() - up.y};
        round = across.h * 0.2;
        RectF well{across.x, along.y, across.w, along.h};
        well = well.inset(-across.h * 0.1);
        p.fillRoundRectGradient(well, well.w * 0.22, mix(housing, kBlack, 110),
                                mix(housing, kBlack, 20));
        p.strokeRoundRect(well, well.w * 0.22, mix(housing, kWhite, 24), 1, 0.4);
        for (auto &bar : {across, along})
            p.softRoundRect(bar.shifted(0, round * 0.5), round, round, kBlack, 0.6);
        for (auto &bar : {across, along})
            p.fillRoundRect(bar.inset(-1), round + 1, mix(cap, kBlack, 110));
        for (auto &bar : {across, along})
            p.fillRoundRectGradient(bar, round, mix(cap, kWhite, 30), mix(cap, kBlack, 20));
        RectF hub{left.right(), up.bottom(), right.x - left.right(), down.y - up.bottom()};
        p.fillCircleShaded(hub.cx(), hub.cy(), std::max(2.0, hub.w / 3.5), mix(cap, kBlack, 70),
                           mix(cap, kWhite, 30));
    }
    for (int i : arm) {
        if (i < 0)
            continue;
        auto &e = els[(size_t)i];
        bool pressed = m.pressed[(size_t)i] != 0;
        Color c = capOf(e);
        auto r = rect(i);
        if (!whole)
            p.fillRoundRect(r, round, c);
        if (pressed) {
            p.fillRoundRect(r, round, mix(c, kBlack, 100));
            p.strokeRoundRect(r, round, kPressedEdge, 2);
        }
        chevron(p, r.cx(), r.cy(), std::min(r.w, r.h) * 0.16, e.role,
                pressed ? kPressedEdge : mix(c, kWhite, 90));
        drawCapLabel(p, e, r);
    }
}

void drawLed(Painter &p, const RectF &r, const std::vector<clap_color_t> &px, Color housing)
{
    double rad = std::max(2.0, std::min(r.w, r.h) / 2);
    clap_color_t c = px.empty() ? clap_color_t{0, 0, 0, 0} : px[0];
    double cx = r.cx(), cy = r.cy();
    p.fillCircle(cx, cy, rad + 1, mix(housing, kBlack, 140));
    if (c.alpha) {
        Color lit = mix(kLedOff, colourOf(c), c.alpha);
        p.softCircle(cx, cy, rad + 2, 4, lit, 0.55);
        p.fillCircle(cx, cy, rad, lit);
    } else {
        p.fillCircleShaded(cx, cy, rad, mix(kLedOff, kWhite, 30), kLedOff);
    }
}

void drawRing(Painter &p, const clap_embedded_hardware_detail_light_t &light, const RectF &r,
              const std::vector<clap_color_t> &px, Color housing)
{
    double cx = r.cx(), cy = r.cy();
    double outer = std::min(r.w, r.h) / 2;
    double band = outer * 0.22;
    p.fillCircle(cx, cy, outer + 1, mix(housing, kBlack, 160));
    p.arc(cx, cy, outer - 1, band, 0, 360, kRingOff);
    auto n = (uint32_t)px.size();
    if (!n)
        return;
    // each pixel lights its share of the sweep, so a full ring has no gaps
    double step = n > 1 ? light.arc_sweep_deg / (n - 1) : 360.0;
    double span = std::min(std::abs(step), 360.0);
    auto centre = [&](uint32_t i) { return light.arc_start_deg + step * i; };
    double mid = outer - 1 - band / 2;
    auto lit = [&](uint32_t i) { return mix(kRingOff, colourOf(px[i]), px[i].alpha); };
    for (uint32_t i = 0; i < n; ++i) {
        if (!px[i].alpha)
            continue;
        double alpha = 0.3 * px[i].alpha / 255.0;
        if (span >= 360) {
            // one light for the whole ring glows all round it
            p.softCircle(cx, cy, outer - band / 2, band * 1.2, lit(i), alpha);
            continue;
        }
        double x, y;
        polarF(cx, cy, mid, centre(i), x, y);
        p.softCircle(x, y, band * 0.8, band * 1.2, lit(i), alpha);
    }
    for (uint32_t i = 0; i < n; ++i)
        if (px[i].alpha)
            p.arc(cx, cy, outer - 1, band, centre(i) - span / 2, span + 0.5, lit(i));
    // the middle of a real led segment is brighter than its diffused edges
    for (uint32_t i = 0; i < n; ++i)
        if (px[i].alpha)
            p.arc(cx, cy, mid + band * 0.18, band * 0.36, centre(i) - span / 2, span + 0.5,
                  mix(lit(i), kWhite, 90 * px[i].alpha / 255));
    p.strokeCircle(cx, cy, outer - 1 - band, mix(housing, kBlack, 120), 1.5);
}

void drawStick(Painter &p, const Element &e, const RectF &r, double ax, double ay, bool clicked,
               Color housing)
{
    Color cap = capOf(e);
    double cx = r.cx(), cy = r.cy();
    double rad = std::min(r.w, r.h) / 2;
    p.fillCircleShaded(cx, cy, rad, mix(housing, kBlack, 200), mix(housing, kBlack, 120));
    double capRad = rad * 0.8, travel = rad - capRad;
    double x = cx + std::clamp(ax, -1.0, 1.0) * travel;
    double y = cy - std::clamp(ay, -1.0, 1.0) * travel;
    p.softCircle(x, y + capRad * 0.08, capRad, capRad * 0.12, kBlack, 0.7);
    p.fillCircleShaded(x, y, capRad, mix(cap, kWhite, 60), mix(cap, kBlack, 80));
    // a grippy rim round the dished top, which is lit from the other side
    p.strokeCircle(x, y, capRad * 0.82, mix(cap, kBlack, 120), capRad * 0.06);
    p.fillCircleShaded(x, y, capRad * 0.7, mix(cap, kBlack, 70), mix(cap, kWhite, 35));
    if (clicked)
        p.strokeCircle(x, y, capRad, kPressedEdge, 2);
    else
        p.strokeCircle(x, y, capRad, mix(cap, kWhite, 40), 1, 0.6);
}

void dim(Canvas &c, const Rect &r, uint32_t amount)
{
    auto a = r.intersect(c.clip());
    for (int y = a.y; y < a.bottom(); ++y) {
        auto *p = c.row(y);
        for (int x = a.x; x < a.right(); ++x)
            p[x] = mix(p[x], kBlack, amount);
    }
}

// in the screen's own pixels, which are drawn as blocks: the firmware's look
void drawScreen(Canvas &c, const HandheldModel &m)
{
    auto s = c.bounds();
    c.fill(kScreenOff);
    // the firmware's text is half size on a small screen
    int big = s.w >= 480 ? 2 : 1;
    auto centred = [&](int line, const std::string &text, Color col, int scale) {
        scale = std::min(scale, big);
        int lh = Canvas::lineHeight(scale) + 8;
        c.text(Rect{s.x, (s.y + s.h / 2) + line * lh - lh / 2, s.w, lh}, text, col, scale);
    };
    switch (m.screen) {
    case HandheldScreen::Frame:
        c.fill(kBlack);
        if (m.frame && m.frameWidth && m.frameHeight) {
            int fw = (int)m.frameWidth, fh = (int)m.frameHeight;
            int scale = std::min(s.w / fw, s.h / fh);
            if (scale >= 1)
                c.blit(m.frame, fw, fh, fw * 4, (s.w - fw * scale) / 2, (s.h - fh * scale) / 2,
                       scale);
            else
                c.blitScaled(m.frame, fw, fh, fw * 4, s);
        }
        break;
    case HandheldScreen::Text: {
        c.fill(kBlack);
        int lh = Canvas::lineHeight(big);
        for (size_t i = 0; i < m.textLines.size(); ++i)
            c.text(0, (int)i * lh, m.textLines[i], kText, big);
        break;
    }
    case HandheldScreen::Idle:
        centred(-1, "no display claimed", kDim, 2);
        centred(1, m.pluginName, kText, 2);
        break;
    case HandheldScreen::NoExtension:
        centred(-1, "plugin does not use", kDim, 2);
        centred(0, "clap.embedded-hardware", kDim, 2);
        centred(2, m.pluginName, kText, 2);
        break;
    case HandheldScreen::Suspended:
        c.fill(kBlack);
        centred(0, "suspended", rgb(70, 74, 86), 2);
        centred(2, "F5 wakes it", rgb(56, 60, 70), 1);
        break;
    }
}

// clear coloured plastic: the board, screws and the wells of the controls show through
void drawTranslucentShell(Painter &p, const HandheldModel &m, const HandheldLayout &l,
                          const RectF &body, double radius, int dx, int dy)
{
    double k = l.scale;
    Color housing = m.housing;
    Color inside = mix(housing, kBlack, 150);
    p.fillRoundRectGradient(body, radius, mix(housing, kWhite, 50), mix(housing, kBlack, 40));

    RectF board = body.inset(6 * k);
    p.fillRoundRect(board, 3 * k, inside, 0.35);
    p.strokeRoundRect(board, 3 * k, mix(housing, kWhite, 60), 1, 0.25);
    auto &els = m.device->elements;
    for (size_t i = 0; i < els.size(); ++i) {
        if (l.elements[i].empty() || (int)i == l.screenIndex ||
            els[i].panel_id != m.device->panels[0].id)
            continue;
        RectF r = shifted(l.elements[i], dx, dy);
        if (els[i].kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK)
            p.fillCircle(r.cx(), r.cy(), r.w * 0.62, inside, 0.45);
        else if (els[i].kind != CLAP_EMBEDDED_HARDWARE_KIND_BUTTON ||
                 els[i].parent_id != CLAP_INVALID_ID || isDpad(els[i]))
            continue;
        else if (handheldIsRound(els[i]))
            p.fillCircle(r.cx(), r.cy(), r.w / 2 + 1.2 * k, inside, 0.3);
        else
            p.fillRoundRect(r.inset(-1.2 * k), 1.5 * k, inside, 0.3);
    }
    for (double fx : {0.0, 1.0})
        for (double fy : {0.0, 1.0}) {
            double x = board.x + 2.5 * k + fx * (board.w - 5 * k);
            double y = board.y + 2.5 * k + fy * (board.h - 5 * k);
            p.fillCircle(x, y, 1.3 * k, inside, 0.7);
            p.strokeCircle(x, y, 1.3 * k, mix(housing, kWhite, 90), 1, 0.4);
        }

    // light on the shell's top and down its edges
    p.fillRoundRect(RectF{body.x + 2 * k, body.y + 1.5 * k, body.w - 4 * k, body.h * 0.12},
                    radius * 0.8, kWhite, 0.07);
    p.strokeRoundRect(body.inset(1.5), radius - 1.5, mix(housing, kWhite, 140), 1.5, 0.55);
    p.strokeRoundRect(body, radius, mix(housing, kBlack, 120), 1.5);
}

void drawMenu(Canvas &c, const HandheldModel &m, const HandheldLayout &l)
{
    dim(c, c.bounds(), 150);
    auto local = [&](int i) { return l.menuItemOnScreen(i); };
    auto first = local(0);
    auto last = local(kHandheldMenuItems - 1);
    Rect box{first.x - 16, first.y - 44, first.w + 32, last.bottom() - first.y + 44 + 34};
    c.fillRoundRect(box, 10, kMenuBox);
    c.strokeRoundRect(box, 10, rgb(90, 100, 130), 2);
    c.text(Rect{box.x, box.y + 12, box.w, 16}, "MENU", kText, 2);
    for (int i = 0; i < kHandheldMenuItems; ++i) {
        auto r = local(i);
        bool sel = i == m.menuSelected;
        if (sel)
            c.fillRoundRect(r, 6, kMenuSelected);
        c.text(r, handheldMenuLabel(i, m.suspended), sel ? kWhite : kDim, 2);
    }
    c.text(Rect{box.x, last.bottom() + 12, box.w, 8}, "d-pad: choose  A/B: select  Esc: close",
           kDim);
}
} // namespace

const char *handheldScreenName(HandheldScreen s)
{
    switch (s) {
    case HandheldScreen::Frame:
        return "the plugin draws the screen";
    case HandheldScreen::Text:
        return "the plugin sends text";
    case HandheldScreen::Idle:
        return "no display claimed";
    case HandheldScreen::NoExtension:
        return "plugin does not use clap.embedded-hardware";
    case HandheldScreen::Suspended:
        return "suspended";
    }
    return "";
}

Color handheldHousing(const embedded::Device &d)
{
    if (!embedded::isHexColor(d.housingColor))
        return rgb(0x1e, 0x1f, 0x23);
    return (Color)std::strtoul(d.housingColor.c_str() + 1, nullptr, 16);
}

HandheldModel::HandheldModel(const embedded::Device &d) : device(&d), housing(handheldHousing(d))
{
    size_t n = d.elements.size();
    pressed.assign(n, 0);
    pixels.assign(n, {});
    axes.assign(n, {0.0, 0.0});
    for (size_t i = 0; i < n; ++i)
        if (embedded::hasPixels(d.elements[i].kind))
            pixels[i].assign(d.pixelCount(i), clap_color_t{0, 0, 0, 0});
}

void renderHandheldCase(Painter &p, const HandheldModel &m, const HandheldLayout &l)
{
    p.fill(kHandheldBackground);
    int dx = m.shakeX, dy = m.shakeY;
    double k = l.scale;
    Color housing = m.housing;

    if (!l.topStrip.empty()) {
        RectF strip = shifted(l.topStrip, dx, dy);
        double r = std::min(strip.h / 2, 18 * k);
        p.softRoundRect(strip.shifted(0, 3), r, 6, kBlack, 0.4);
        p.fillRoundRectGradient(strip, r, mix(housing, kWhite, 30), mix(housing, kBlack, 40));
        p.strokeRoundRect(strip, r, mix(housing, kWhite, 50), 1, 0.5);
    }
    RectF body = shifted(l.caseRect, dx, dy);
    // round ended grips as most of a wide handheld's height; a tall one has only round corners
    double radius = body.h > body.w ? 7 * k : std::min(body.h * 0.4, 30 * k);
    p.softRoundRect(body.shifted(0, k), radius, 2 * k, kBlack, 0.7);
    if (m.device->translucentHousing) {
        drawTranslucentShell(p, m, l, body, radius, dx, dy);
    } else {
        p.fillRoundRectGradient(body, radius, mix(housing, kWhite, 26), mix(housing, kBlack, 50));
        p.strokeRoundRect(body.inset(1.5), radius - 1.5, mix(housing, kWhite, 70), 1.5, 0.5);
        p.strokeRoundRect(body, radius, mix(housing, kBlack, 160), 1.5);
    }

    if (!l.screen.empty()) {
        RectF s = shifted(l.screen, dx, dy);
        RectF plate = s.inset(-2.5 * k);
        Color plateTop = mix(housing, kWhite, 70), plateBottom = mix(housing, kWhite, 40);
        p.fillRoundRect(plate.inset(-1.5), 1.5 * k + 1.5, mix(housing, kBlack, 140));
        p.fillRoundRectGradient(plate, 1.5 * k, plateTop, plateBottom);
        p.strokeRoundRect(plate, 1.5 * k, mix(plateTop, kWhite, 40), 1, 0.5);
        p.fillRoundRect(s.inset(-3), 4, kBezel);
        RectF below{plate.x, s.bottom() + 3, plate.w, plate.bottom() - s.bottom() - 3};
        p.text(below, m.device->info.product, mix(plateBottom, kBlack, 110),
               std::clamp(below.h * 0.5, 7.0, 11.0));
    }

    auto &els = m.device->elements;
    for (size_t i = 0; i < els.size(); ++i)
        if (!l.elements[i].empty() && (int)i != l.screenIndex)
            drawPrint(p, els[i], shifted(l.elements[i], dx, dy), housing);
}

void renderHandheldParts(Painter &p, const HandheldModel &m, const HandheldLayout &l)
{
    int dx = m.shakeX, dy = m.shakeY;
    Color housing = m.housing;
    auto &els = m.device->elements;

    if (!l.screen.empty()) {
        Canvas screen(l.screenPixelWidth, l.screenPixelHeight);
        drawScreen(screen, m);
        if (m.menuOpen)
            drawMenu(screen, m, l);
        p.pixelsSmooth(screen, shifted(l.screen, dx, dy));
    }

    drawDpad(p, m, l, dx, dy);
    auto pushedChild = [&](const Element &parent) {
        for (size_t j = 0; j < els.size(); ++j)
            if (els[j].parent_id == parent.id &&
                els[j].kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON && m.pressed[j])
                return true;
        return false;
    };
    // rings first, as the sticks sit in them
    for (size_t i = 0; i < els.size(); ++i) {
        if (els[i].kind != CLAP_EMBEDDED_HARDWARE_KIND_LED_RING &&
            els[i].kind != CLAP_EMBEDDED_HARDWARE_KIND_LED_STRIP)
            continue;
        if (auto *light = m.device->light(i); light && !l.elements[i].empty())
            drawRing(p, *light, shifted(l.elements[i], dx, dy), m.pixels[i], housing);
    }
    for (size_t i = 0; i < els.size(); ++i) {
        auto &e = els[i];
        if (l.elements[i].empty() || (int)i == l.screenIndex)
            continue;
        RectF r = shifted(l.elements[i], dx, dy);
        switch (e.kind) {
        case CLAP_EMBEDDED_HARDWARE_KIND_BUTTON:
            // a push switch is drawn by its stick
            if (!isDpad(e) && e.parent_id == CLAP_INVALID_ID)
                drawButton(p, e, r, m.pressed[i] != 0);
            break;
        case CLAP_EMBEDDED_HARDWARE_KIND_LED:
            drawLed(p, r, m.pixels[i], housing);
            break;
        case CLAP_EMBEDDED_HARDWARE_KIND_STICK:
            drawStick(p, e, r, m.axes[i][0], m.axes[i][1], pushedChild(e), housing);
            break;
        default:
            break;
        }
    }
    auto footer = handheldFooter(l.narrowFooter);
    size_t start = 0;
    for (int line = 0; start <= footer.size(); ++line) {
        auto nl = footer.find('\n', start);
        auto text = footer.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        p.text(RectF{(double)l.footer.x, (double)(l.footer.y + line * kHandheldFooterLine),
                     (double)l.footer.w, (double)kHandheldFooterLine},
               text, kFooter, kFooterSize, Align::Start);
        if (nl == std::string::npos)
            break;
        start = nl + 1;
    }
}

void renderHandheld(Canvas &c, const HandheldModel &m, const HandheldLayout &l, double scale)
{
    c.resetClip();
    Painter p(c, scale);
    renderHandheldCase(p, m, l);
    renderHandheldParts(p, m, l);
}

} // namespace deh
