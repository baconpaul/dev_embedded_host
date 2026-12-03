#include "handheld_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace deh
{

namespace
{
using Element = clap_embedded_hardware_element_info_t;
namespace ids = embedded::ids;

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

constexpr int kMargin = 16;
constexpr int kStripGap = 6;
constexpr int kFooterLine = 16;
constexpr int kFooterLines = 3;
constexpr double kFooterSize = 11;
constexpr double kPrintSize = 9.5;
// the top panel is seen at a slant, so drawn squashed
constexpr double kTopFactor = 0.3;
constexpr double kPi = 3.14159265358979323846;

enum StickBit : uint8_t
{
    kUp = 1,
    kDown = 2,
    kLeft = 4,
    kRight = 8
};

Color colourOf(const clap_color_t &c)
{
    return rgb(c.red, c.green, c.blue);
}

Color capOf(const Element &e)
{
    return e.cap_color.alpha ? colourOf(e.cap_color) : kDefaultCap;
}

Color parseHousing(const std::string &hex)
{
    if (!embedded::parseHexColor(hex))
        return rgb(0x1e, 0x1f, 0x23);
    return (Color)std::strtoul(hex.c_str() + 1, nullptr, 16);
}

bool isGraphicDisplay(const embedded::Device &d, size_t index)
{
    auto *dd = d.display(index);
    return dd && dd->display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
}

bool isRound(const Element &e)
{
    return e.shape == CLAP_EMBEDDED_HARDWARE_SHAPE_ROUND;
}

Rect shifted(Rect r, int dx, int dy)
{
    r.x += dx;
    r.y += dy;
    return r;
}

int centreX(const Rect &r)
{
    return r.x + r.w / 2;
}

int centreY(const Rect &r)
{
    return r.y + r.h / 2;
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
    if (isRound(e)) {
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
    auto &els = m.device.elements;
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
    Color housing = parseHousing(m.device.housingColor);
    double round = 3;
    if (whole) {
        // one cross: the two bars, rounded at their ends, in a dished square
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
    // a hot core along the middle of each lit segment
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
    // the well in the case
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
    auto centred = [&](int line, const std::string &text, Color col, int scale) {
        int lh = Canvas::lineHeight(scale) + 8;
        c.text(Rect{s.x, centreY(s) + line * lh - lh / 2, s.w, lh}, text, col, scale);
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
        int lh = Canvas::lineHeight(2);
        for (size_t i = 0; i < m.textLines.size(); ++i)
            c.text(0, (int)i * lh, m.textLines[i], kText, 2);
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

void drawMenu(Canvas &c, const HandheldModel &m, const HandheldLayout &l)
{
    dim(c, c.bounds(), 150);
    auto local = [&](int i) { return shifted(l.menuItem(i), -l.screen.x, -l.screen.y); };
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

void HandheldModel::reset()
{
    size_t n = device.elements.size();
    pressed.assign(n, 0);
    pixels.assign(n, {});
    axes.assign(n, {0.0, 0.0});
    for (size_t i = 0; i < n; ++i)
        if (embedded::hasPixels(device.elements[i].kind))
            pixels[i].assign(device.pixelCount(i), clap_color_t{0, 0, 0, 0});
}

HandheldLayout handheldLayout(const embedded::Device &d)
{
    HandheldLayout l;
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
        sw = (int)dd->width;
        sh = (int)dd->height;
        if (screen->width_mm > 0)
            l.scale = sw / screen->width_mm;
    }
    double k = l.scale;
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
    // clear of the case's shadow, which shakes with it
    l.footer = {kMargin, l.caseRect.bottom() + 24, caseW, kFooterLines * kFooterLine};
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

int HandheldLayout::elementAt(const embedded::Device &d, int x, int y) const
{
    int best = -1;
    long bestArea = 0;
    for (size_t i = 0; i < elements.size() && i < d.elements.size(); ++i) {
        auto &r = elements[i];
        if (r.empty() || !r.contains(x, y))
            continue;
        auto &e = d.elements[i];
        if (isRound(e)) {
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

Rect HandheldLayout::menuItem(int index) const
{
    int w = 300, h = 34, gap = 6;
    int total = kHandheldMenuItems * h + (kHandheldMenuItems - 1) * gap;
    int top = centreY(screen) - total / 2 + 10;
    return {centreX(screen) - w / 2, top + index * (h + gap), w, h};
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

std::string handheldFooter()
{
    return "arrows d-pad   X Z S A: A B X Y   Return START   R-Shift SELECT   Esc MENU   "
           "Q W: L1 R1   1 2: L2 R2   F5 suspend/wake\n"
           "T F G H left stick, V clicks it   I J K L right stick, M clicks it\n"
           "mouse: click buttons, drag a stick, right-click clicks a stick";
}

void renderHandheldCase(Painter &p, const HandheldModel &m, const HandheldLayout &l)
{
    p.fill(kHandheldBackground);
    int dx = m.shakeX, dy = m.shakeY;
    double k = l.scale;
    Color housing = parseHousing(m.device.housingColor);

    if (!l.topStrip.empty()) {
        RectF strip = shifted(l.topStrip, dx, dy);
        double r = std::min(strip.h / 2, 18 * k);
        p.softRoundRect(strip.shifted(0, 3), r, 6, kBlack, 0.4);
        p.fillRoundRectGradient(strip, r, mix(housing, kWhite, 30), mix(housing, kBlack, 40));
        p.strokeRoundRect(strip, r, mix(housing, kWhite, 50), 1, 0.5);
    }
    RectF body = shifted(l.caseRect, dx, dy);
    // round ended grips, as most of a handheld's height
    double radius = std::min(body.h * 0.4, 30 * k);
    p.softRoundRect(body.shifted(0, k), radius, 2 * k, kBlack, 0.7);
    p.fillRoundRectGradient(body, radius, mix(housing, kWhite, 26), mix(housing, kBlack, 50));
    p.strokeRoundRect(body.inset(1.5), radius - 1.5, mix(housing, kWhite, 70), 1.5, 0.5);
    p.strokeRoundRect(body, radius, mix(housing, kBlack, 160), 1.5);

    if (!l.screen.empty()) {
        RectF s = shifted(l.screen, dx, dy);
        RectF plate = s.inset(-2.5 * k);
        Color plateTop = mix(housing, kWhite, 70), plateBottom = mix(housing, kWhite, 40);
        p.fillRoundRect(plate.inset(-1.5), 1.5 * k + 1.5, mix(housing, kBlack, 140));
        p.fillRoundRectGradient(plate, 1.5 * k, plateTop, plateBottom);
        p.strokeRoundRect(plate, 1.5 * k, mix(plateTop, kWhite, 40), 1, 0.5);
        p.fillRoundRect(s.inset(-3), 4, kBezel);
        RectF below{plate.x, s.bottom() + 3, plate.w, plate.bottom() - s.bottom() - 3};
        p.text(below, m.device.info.product, mix(plateBottom, kBlack, 110),
               std::clamp(below.h * 0.5, 7.0, 11.0));
    }

    auto &els = m.device.elements;
    for (size_t i = 0; i < els.size(); ++i)
        if (!l.elements[i].empty() && (int)i != l.screenIndex)
            drawPrint(p, els[i], shifted(l.elements[i], dx, dy), housing);
}

void renderHandheldParts(Painter &p, const HandheldModel &m, const HandheldLayout &l)
{
    int dx = m.shakeX, dy = m.shakeY;
    Color housing = parseHousing(m.device.housingColor);
    auto &els = m.device.elements;

    if (!l.screen.empty()) {
        Canvas screen(l.screen.w, l.screen.h);
        drawScreen(screen, m);
        if (m.menuOpen)
            drawMenu(screen, m, l);
        p.pixels(screen, shifted(l.screen, dx, dy));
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
        if (auto *light = m.device.light(i); light && !l.elements[i].empty())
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
    auto footer = handheldFooter();
    size_t start = 0;
    for (int line = 0; start <= footer.size(); ++line) {
        auto nl = footer.find('\n', start);
        auto text = footer.substr(start, nl == std::string::npos ? std::string::npos : nl - start);
        p.text(RectF{(double)l.footer.x, (double)(l.footer.y + line * kFooterLine),
                     (double)l.footer.w, (double)kFooterLine},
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

HandheldView::HandheldView(Platform &platform, PluginInstance &instance,
                           std::function<void()> onClosed, std::function<void()> onQuit)
    : platform_(platform), instance_(instance), onClosed_(std::move(onClosed)),
      onQuit_(std::move(onQuit))
{}

HandheldView::~HandheldView()
{
    close();
}

bool HandheldView::open(std::string &err)
{
    if (window_)
        return true;
    if (!instance_.plugin()) {
        err = "no plugin";
        return false;
    }
    layout_ = handheldLayout(host().device());
    holds_.assign(host().device().elements.size(), 0);
    sticks_.assign(host().device().elements.size(), {});
    caseScale_ = 0;
    std::string name = instance_.descriptor() ? instance_.descriptor()->name : "plugin";
    WindowSpec spec;
    spec.title = name + " \xE2\x80\x94 Handheld";
    spec.width = (uint32_t)layout_.width;
    spec.height = (uint32_t)layout_.height;
    spec.highResolution = true;
    window_ = platform_.createCanvasWindow(spec, this);
    if (!window_) {
        err = "could not create the handheld window";
        return false;
    }
    host().addListener(this);
    listening_ = true;
    host().setShown(true);
    visible_ = true;
    window_->show();
    window_->invalidate();
    updateShake();
    return true;
}

void HandheldView::hide()
{
    visible_ = false;
    releaseAll(Hold(kByKey | kByMouse));
    if (host().menuIsOpen())
        host().menuOpen(false);
    host().setShown(false);
    if (shakeTimer_) {
        platform_.loop().removeTimer(shakeTimer_);
        shakeTimer_ = 0;
    }
    shakeX_ = shakeY_ = 0;
    if (window_)
        window_->hide();
}

void HandheldView::close()
{
    if (!window_)
        return;
    hide();
    if (listening_) {
        host().removeListener(this);
        listening_ = false;
    }
    window_.reset();
}

HandheldModel HandheldView::model() const
{
    HandheldModel m;
    auto &h = host();
    m.device = h.device();
    m.reset();
    m.pluginName = instance_.descriptor() ? instance_.descriptor()->name : "";
    auto &els = m.device.elements;
    for (size_t i = 0; i < els.size(); ++i) {
        auto &e = els[i];
        if (embedded::isInputKind(e.kind)) {
            auto *s = h.inputState(e.id);
            m.pressed[i] = s && s->pressed ? 1 : 0;
            if (s && e.kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK)
                m.axes[i] = {s->axes[0], s->axes[1]};
        }
        if (embedded::hasPixels(e.kind))
            h.shownPixels(e.id, m.pixels[i]);
    }
    m.suspended = h.suspended();
    m.menuOpen = h.menuIsOpen();
    m.menuSelected = menuSelected_;
    m.shakeX = shakeX_;
    m.shakeY = shakeY_;

    if (m.suspended) {
        m.screen = HandheldScreen::Suspended;
    } else if (!h.optedIn()) {
        m.screen = HandheldScreen::NoExtension;
    } else if (layout_.screenIndex >= 0) {
        auto id = els[(size_t)layout_.screenIndex].id;
        embedded::EmbeddedHost::DisplayView v;
        if (h.display(id, v) && v.claimed) {
            m.screen = HandheldScreen::Frame;
            m.frame = v.pixels;
            m.frameWidth = v.width;
            m.frameHeight = v.height;
        } else if (h.pluginOwns(id)) {
            m.screen = HandheldScreen::Text;
            m.textLines = h.textLines(id);
        }
    }
    return m;
}

void HandheldView::invalidate()
{
    if (window_)
        window_->invalidate();
}

void HandheldView::paint(Canvas &canvas, double scale)
{
    auto m = model();
    canvas.resetClip();
    if (caseScale_ != scale || case_.width() != canvas.width() ||
        case_.height() != canvas.height()) {
        case_.resize(canvas.width(), canvas.height());
        Painter cp(case_, scale);
        auto still = m;
        still.shakeX = still.shakeY = 0;
        renderHandheldCase(cp, still, layout_);
        caseScale_ = scale;
    }
    int dx = (int)std::lround(m.shakeX * scale), dy = (int)std::lround(m.shakeY * scale);
    if (dx || dy)
        canvas.fill(kHandheldBackground);
    canvas.blit(case_, dx, dy);
    Painter p(canvas, scale);
    renderHandheldParts(p, m, layout_);
}

void HandheldView::hold(clap_id element, Hold by, bool down)
{
    int i = host().device().elementIndex(element);
    if (i < 0 || (size_t)i >= holds_.size())
        return;
    auto &h = holds_[(size_t)i];
    bool was = h != 0;
    h = down ? (uint8_t)(h | by) : (uint8_t)(h & ~by);
    if (was != (h != 0)) {
        host().press(element, h != 0);
        invalidate();
    }
}

void HandheldView::releaseAll(Hold by)
{
    auto &els = host().device().elements;
    for (size_t i = 0; i < holds_.size() && i < els.size(); ++i)
        if (holds_[i] & by)
            hold(els[i].id, by, false);
    mouseButton_ = mousePush_ = CLAP_INVALID_ID;
    for (size_t i = 0; i < sticks_.size(); ++i) {
        auto &s = sticks_[i];
        bool changed = false;
        if ((by & kByKey) && s.keys) {
            s.keys = 0;
            changed = true;
        }
        if ((by & kByMouse) && s.mouse) {
            s.mouse = false;
            changed = true;
        }
        if (changed)
            updateStick((int)i);
    }
    if (by & kByMouse)
        dragStick_ = -1;
}

clap_id HandheldView::pushSwitchOf(clap_id parent) const
{
    for (auto &p : host().device().elements)
        if (p.parent_id == parent && p.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
            return p.id;
    return CLAP_INVALID_ID;
}

void HandheldView::updateStick(int index)
{
    auto &els = host().device().elements;
    if (index < 0 || (size_t)index >= sticks_.size() || (size_t)index >= els.size())
        return;
    auto &s = sticks_[(size_t)index];
    double x = 0, y = 0;
    if (s.mouse) {
        x = s.x;
        y = s.y;
    } else {
        x = ((s.keys & kRight) ? 1 : 0) - ((s.keys & kLeft) ? 1 : 0);
        y = ((s.keys & kUp) ? 1 : 0) - ((s.keys & kDown) ? 1 : 0);
        // a stick in a round gate reaches the diagonal at 0.707 each way
        if (x != 0 && y != 0) {
            x *= std::sqrt(0.5);
            y *= std::sqrt(0.5);
        }
    }
    host().setAxes(els[(size_t)index].id, x, y);
    invalidate();
}

void HandheldView::stickKey(const HandheldKey &k, bool down)
{
    int i = host().device().elementIndex(k.element);
    if (i < 0 || (size_t)i >= sticks_.size())
        return;
    uint8_t bit = k.dy > 0 ? kUp : k.dy < 0 ? kDown : k.dx < 0 ? kLeft : kRight;
    auto &s = sticks_[(size_t)i];
    uint8_t was = s.keys;
    s.keys = down ? (uint8_t)(s.keys | bit) : (uint8_t)(s.keys & ~bit);
    if (s.keys != was)
        updateStick(i);
}

void HandheldView::stickMouse(int index, int x, int y)
{
    if (index < 0 || (size_t)index >= sticks_.size())
        return;
    RectF r = layout_.elements[(size_t)index];
    // the cap follows the pointer to the well's edge
    double reach = std::max(1.0, std::min(r.w, r.h) / 2);
    double ax = (x + 0.5 - r.cx()) / reach, ay = (r.cy() - (y + 0.5)) / reach;
    double len = std::hypot(ax, ay);
    if (len > 1) {
        ax /= len;
        ay /= len;
    }
    auto &s = sticks_[(size_t)index];
    s.mouse = true;
    s.x = ax;
    s.y = ay;
    updateStick(index);
}

void HandheldView::moveMenu(int steps)
{
    menuSelected_ =
        ((menuSelected_ + steps) % kHandheldMenuItems + kHandheldMenuItems) % kHandheldMenuItems;
    invalidate();
}

void HandheldView::toggleSuspend()
{
    if (host().suspended()) {
        instance_.resumeDevice();
        std::printf("handheld: device woken\n");
    } else {
        instance_.suspendDevice();
        std::printf("handheld: device suspended\n");
    }
    std::fflush(stdout);
    invalidate();
}

void HandheldView::setMenu(bool open)
{
    if (open == host().menuIsOpen())
        return;
    if (open)
        menuSelected_ = 0;
    host().menuOpen(open);
    std::printf("handheld: menu %s\n", open ? "open" : "closed");
    std::fflush(stdout);
    invalidate();
}

void HandheldView::activateMenu(int index)
{
    setMenu(false);
    switch (index) {
    case 1:
        toggleSuspend();
        break;
    case 2:
        std::printf("handheld: quit from the menu\n");
        std::fflush(stdout);
        if (onQuit_)
            onQuit_();
        break;
    default:
        break;
    }
}

void HandheldView::menuKey(const HandheldKey &k)
{
    auto &d = host().device();
    auto *e = d.element(k.element);
    if (!e)
        return;
    switch (e->role) {
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP:
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT:
        moveMenu(-1);
        break;
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN:
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT:
        moveMenu(1);
        break;
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH:
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST:
    case CLAP_EMBEDDED_HARDWARE_INPUT_START:
        activateMenu(menuSelected_);
        break;
    default:
        break;
    }
}

void HandheldView::onKey(KeyCode key, bool down, bool repeat, uint32_t mods)
{
    auto k = handheldKeyBinding(key);
    switch (k.action) {
    case HandheldKey::ToggleSuspend:
        if (down && !repeat)
            toggleSuspend();
        return;
    case HandheldKey::Stick:
        if (!repeat)
            stickKey(k, down);
        return;
    case HandheldKey::Button:
        break;
    default:
        return;
    }
    if (!down) {
        hold(k.element, kByKey, false);
        return;
    }
    if (repeat)
        return;
    auto &d = host().device();
    auto *e = d.element(k.element);
    if (!e)
        return;
    if (e->role == CLAP_EMBEDDED_HARDWARE_INPUT_MENU) {
        // pressed first, so a plugin which watches MENU sees it before the host takes over
        hold(k.element, kByKey, true);
        setMenu(!host().menuIsOpen());
        return;
    }
    auto *menu = d.byRole(CLAP_EMBEDDED_HARDWARE_INPUT_MENU);
    if (host().menuIsOpen() && menu && e->panel_id == menu->panel_id) {
        menuKey(k);
        return;
    }
    hold(k.element, kByKey, true);
}

void HandheldView::onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks)
{
    if (host().menuIsOpen() && button == MouseButton::Left) {
        for (int i = 0; i < kHandheldMenuItems; ++i)
            if (layout_.menuItem(i).contains(x, y)) {
                activateMenu(i);
                return;
            }
    }
    auto &d = host().device();
    int i = layout_.elementAt(d, x, y);
    if (i < 0)
        return;
    auto &e = d.elements[(size_t)i];
    if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK) {
        if (button == MouseButton::Left) {
            dragStick_ = i;
            stickMouse(i, x, y);
        } else if (button == MouseButton::Right) {
            auto push = pushSwitchOf(e.id);
            if (push != CLAP_INVALID_ID) {
                mousePush_ = push;
                hold(push, kByMouse, true);
            }
        }
        return;
    }
    if (button != MouseButton::Left || e.kind != CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
        return;
    mouseButton_ = e.id;
    if (e.role == CLAP_EMBEDDED_HARDWARE_INPUT_MENU) {
        hold(e.id, kByMouse, true);
        setMenu(!host().menuIsOpen());
        return;
    }
    auto *menu = d.byRole(CLAP_EMBEDDED_HARDWARE_INPUT_MENU);
    if (host().menuIsOpen() && menu && e.panel_id == menu->panel_id) {
        menuKey({HandheldKey::Button, e.id});
        return;
    }
    hold(e.id, kByMouse, true);
}

void HandheldView::onMouseUp(int x, int y, MouseButton button, uint32_t mods)
{
    if (button == MouseButton::Left) {
        if (mouseButton_ != CLAP_INVALID_ID)
            hold(mouseButton_, kByMouse, false);
        mouseButton_ = CLAP_INVALID_ID;
        if (dragStick_ >= 0) {
            // springs back to the middle, or to wherever keys still hold it
            sticks_[(size_t)dragStick_].mouse = false;
            updateStick(dragStick_);
            dragStick_ = -1;
        }
    } else if (button == MouseButton::Right) {
        if (mousePush_ != CLAP_INVALID_ID)
            hold(mousePush_, kByMouse, false);
        mousePush_ = CLAP_INVALID_ID;
    }
}

void HandheldView::onMouseMove(int x, int y, uint32_t mods)
{
    if (dragStick_ >= 0)
        stickMouse(dragStick_, x, y);
}

void HandheldView::onCloseRequested()
{
    hide();
    if (onClosed_)
        onClosed_();
}

void HandheldView::outputsChanged()
{
    updateShake();
    invalidate();
}

void HandheldView::displayPresented(clap_id display)
{
    invalidate();
}

void HandheldView::focusChanged(clap_id panel, bool focused)
{
    invalidate();
}

void HandheldView::updateShake()
{
    double intensity = 0;
    for (auto &e : host().device().elements)
        if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE)
            intensity = std::max(intensity, host().rumbleIntensity(e.id));
    if (intensity > 0 && visible_) {
        if (!shakeTimer_)
            shakeTimer_ = platform_.loop().addTimer(30, [this] { updateShake(); });
        // a few pixels each way, more for a harder motor
        int amp = std::max(1, (int)std::lround(intensity * 4));
        ++shakePhase_;
        shakeX_ = (shakePhase_ & 1) ? amp : -amp;
        shakeY_ = (shakePhase_ % 3 == 0) ? -amp / 2 : amp / 2;
        invalidate();
        return;
    }
    if (shakeTimer_) {
        platform_.loop().removeTimer(shakeTimer_);
        shakeTimer_ = 0;
    }
    if (shakeX_ || shakeY_) {
        shakeX_ = shakeY_ = 0;
        invalidate();
    }
}

} // namespace deh
