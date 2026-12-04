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

#include "painter.h"

#include "font.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <vector>

namespace deh
{

namespace
{
constexpr double kPi = 3.14159265358979323846;

// device coordinates stay well inside int, so sums of them cannot overflow; nan goes to 0
int toInt(double v)
{
    constexpr double kLimit = 1 << 29;
    if (std::isnan(v))
        return 0;
    return (int)std::clamp(v, -kLimit, kLimit);
}

// share of a pixel covered at signed distance d from an edge feather pixels wide
double coverage(double d, double feather)
{
    double v = std::clamp(0.5 - d / feather, 0.0, 1.0);
    return feather > 1.5 ? v * v * (3 - 2 * v) : v;
}

double roundRectDistance(double px, double py, double cx, double cy, double hw, double hh, double r)
{
    double qx = std::abs(px - cx) - (hw - r);
    double qy = std::abs(py - cy) - (hh - r);
    double outside = std::hypot(std::max(qx, 0.0), std::max(qy, 0.0));
    return outside + std::min(std::max(qx, qy), 0.0) - r;
}

// visits the device pixels of box inside the clip, blending col by the coverage dist gives
template <typename Dist, typename Col>
void cover(Canvas &c, double x0, double y0, double x1, double y1, double feather, double alpha,
           Dist &&dist, Col &&col)
{
    if (!(alpha > 0) || !std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) ||
        !std::isfinite(y1))
        return;
    int ix0 = toInt(std::floor(x0)), iy0 = toInt(std::floor(y0));
    int ix1 = toInt(std::ceil(x1)), iy1 = toInt(std::ceil(y1));
    auto a = Rect{ix0, iy0, ix1 - ix0, iy1 - iy0}.intersect(c.clip());
    if (a.empty())
        return;
    for (int y = a.y; y < a.bottom(); ++y) {
        auto *p = c.row(y);
        double py = y + 0.5;
        for (int x = a.x; x < a.right(); ++x) {
            double px = x + 0.5;
            double k = coverage(dist(px, py), feather) * alpha;
            // also skips nan from degenerate shapes
            if (!(k > 0))
                continue;
            auto t = (uint32_t)std::lround(k * 255);
            if (!t)
                continue;
            Color colour = col(px, py);
            p[x] = t >= 255 ? colour : mix(p[x], colour, t);
        }
    }
}
} // namespace

Painter::Painter(Canvas &c, double scale) : c_(c), s_(scale > 0 ? scale : 1.0) {}

int Painter::px(double size) const
{
    // a glyph bitmap is px squared, so a silly size must not reach the font
    return std::clamp(toInt(std::round(size * s_)), 1, 1024);
}

Rect Painter::toDevice(const RectF &r) const
{
    int x0 = toInt(std::floor(r.x * s_ + 1e-9)), y0 = toInt(std::floor(r.y * s_ + 1e-9));
    int x1 = toInt(std::ceil(r.right() * s_ - 1e-9));
    int y1 = toInt(std::ceil(r.bottom() * s_ - 1e-9));
    return {x0, y0, x1 - x0, y1 - y0};
}

void Painter::fill(Color c)
{
    c_.fillRect(c_.clip(), c);
}

void Painter::fillRect(const RectF &r, Color c, double alpha)
{
    fillRoundRect(r, 0, c, alpha);
}

void Painter::fillRoundRect(const RectF &r, double radius, Color c, double alpha)
{
    if (r.empty())
        return;
    double s = s_;
    double hw = r.w * s / 2, hh = r.h * s / 2;
    double rad = std::clamp(radius * s, 0.0, std::min(hw, hh));
    double cx = r.cx() * s, cy = r.cy() * s;
    cover(
        c_, r.x * s, r.y * s, r.right() * s, r.bottom() * s, 1.0, alpha,
        [&](double x, double y) { return roundRectDistance(x, y, cx, cy, hw, hh, rad); },
        [c](double, double) { return c; });
}

void Painter::fillRoundRectGradient(const RectF &r, double radius, Color top, Color bottom)
{
    if (r.empty())
        return;
    double s = s_;
    double hw = r.w * s / 2, hh = r.h * s / 2;
    double rad = std::clamp(radius * s, 0.0, std::min(hw, hh));
    double cx = r.cx() * s, cy = r.cy() * s, y0 = r.y * s, h = r.h * s;
    cover(
        c_, r.x * s, r.y * s, r.right() * s, r.bottom() * s, 1.0, 1.0,
        [&](double x, double y) { return roundRectDistance(x, y, cx, cy, hw, hh, rad); },
        [&](double, double y) {
            return mix(top, bottom, (uint32_t)std::clamp((y - y0) / h * 255, 0.0, 255.0));
        });
}

void Painter::strokeRoundRect(const RectF &r, double radius, Color c, double width, double alpha)
{
    if (r.empty() || width <= 0)
        return;
    double s = s_;
    double hw = r.w * s / 2, hh = r.h * s / 2;
    double rad = std::clamp(radius * s, 0.0, std::min(hw, hh));
    double cx = r.cx() * s, cy = r.cy() * s, half = width * s / 2;
    cover(
        c_, r.x * s, r.y * s, r.right() * s, r.bottom() * s, 1.0, alpha,
        [&](double x, double y) {
            return std::abs(roundRectDistance(x, y, cx, cy, hw, hh, rad) + half) - half;
        },
        [c](double, double) { return c; });
}

void Painter::fillCircle(double cx, double cy, double radius, Color c, double alpha)
{
    fillRoundRect({cx - radius, cy - radius, 2 * radius, 2 * radius}, radius, c, alpha);
}

void Painter::fillCircleShaded(double cx, double cy, double radius, Color light, Color dark)
{
    double s = s_, x0 = cx * s, y0 = cy * s, r = radius * s;
    // the highlight sits up and left of the centre
    double hx = x0 - r * 0.35, hy = y0 - r * 0.45;
    cover(
        c_, x0 - r, y0 - r, x0 + r, y0 + r, 1.0, 1.0,
        [&](double x, double y) { return std::hypot(x - x0, y - y0) - r; },
        [&](double x, double y) {
            double t = std::clamp(std::hypot(x - hx, y - hy) / (1.6 * r), 0.0, 1.0);
            return mix(light, dark, (uint32_t)std::lround(t * 255));
        });
}

void Painter::strokeCircle(double cx, double cy, double radius, Color c, double width, double alpha)
{
    strokeRoundRect({cx - radius, cy - radius, 2 * radius, 2 * radius}, radius, c, width, alpha);
}

void Painter::softRoundRect(const RectF &r, double radius, double blur, Color c, double alpha)
{
    if (r.empty())
        return;
    double s = s_, b = std::max(blur * s, 1.0);
    double hw = r.w * s / 2, hh = r.h * s / 2;
    double rad = std::clamp(radius * s, 0.0, std::min(hw, hh));
    double cx = r.cx() * s, cy = r.cy() * s;
    cover(
        c_, r.x * s - b, r.y * s - b, r.right() * s + b, r.bottom() * s + b, 2 * b, alpha,
        [&](double x, double y) { return roundRectDistance(x, y, cx, cy, hw, hh, rad); },
        [c](double, double) { return c; });
}

void Painter::softCircle(double cx, double cy, double radius, double blur, Color c, double alpha)
{
    softRoundRect({cx - radius, cy - radius, 2 * radius, 2 * radius}, radius, blur, c, alpha);
}

void Painter::line(double x0, double y0, double x1, double y1, Color c, double width, double alpha)
{
    double s = s_;
    double ax = x0 * s, ay = y0 * s, bx = x1 * s, by = y1 * s, half = width * s / 2;
    double dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
    cover(
        c_, std::min(ax, bx) - half - 1, std::min(ay, by) - half - 1, std::max(ax, bx) + half + 1,
        std::max(ay, by) + half + 1, 1.0, alpha,
        [&](double x, double y) {
            double t = len2 > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / len2, 0.0, 1.0) : 0;
            return std::hypot(x - (ax + t * dx), y - (ay + t * dy)) - half;
        },
        [c](double, double) { return c; });
}

void Painter::arc(double cx, double cy, double radius, double width, double startDeg,
                  double sweepDeg, Color c)
{
    if (sweepDeg < 0) {
        startDeg += sweepDeg;
        sweepDeg = -sweepDeg;
    }
    bool full = sweepDeg >= 360;
    double start = std::fmod(std::fmod(startDeg, 360.0) + 360.0, 360.0);
    double s = s_, x0 = cx * s, y0 = cy * s, r = radius * s, half = width * s / 2;
    double mid = r - half;
    cover(
        c_, x0 - r, y0 - r, x0 + r, y0 + r, 1.0, 1.0,
        [&](double x, double y) {
            double d = std::abs(std::hypot(x - x0, y - y0) - mid) - half;
            if (!full) {
                double deg = std::atan2(x - x0, y0 - y) * 180.0 / kPi;
                if (std::fmod(deg - start + 720.0, 360.0) > sweepDeg)
                    return 1e9;
            }
            return d;
        },
        [c](double, double) { return c; });
}

void Painter::pixels(const uint32_t *src, int w, int h, int strideBytes, const RectF &dst)
{
    if (!src || w <= 0 || h <= 0 || dst.empty())
        return;
    auto d = toDevice(dst);
    auto a = d.intersect(c_.clip());
    int stride = strideBytes / 4;
    for (int y = a.y; y < a.bottom(); ++y) {
        int sy = std::min(h - 1, (int)((int64_t)(y - d.y) * h / d.h));
        auto *s = src + (size_t)sy * (size_t)stride;
        auto *p = c_.row(y);
        for (int x = a.x; x < a.right(); ++x)
            p[x] = s[std::min(w - 1, (int)((int64_t)(x - d.x) * w / d.w))];
    }
}

namespace
{
struct Tap
{
    int index;
    float weight;
};

// the source pixels each destination pixel from..to-1 covers, and how much of each
void coverage(int srcSize, int dstSize, int dstOrigin, int from, int to, std::vector<int> &start,
              std::vector<Tap> &taps)
{
    start.clear();
    taps.clear();
    double step = (double)srcSize / dstSize;
    for (int i = from; i < to; ++i) {
        start.push_back((int)taps.size());
        double s0 = (i - dstOrigin) * step, s1 = s0 + step;
        int first = std::max(0, (int)std::floor(s0));
        int last = std::min(srcSize - 1, (int)std::ceil(s1) - 1);
        for (int k = first; k <= last; ++k) {
            double cover = std::min(s1, k + 1.0) - std::max(s0, (double)k);
            if (cover > 0)
                taps.push_back({k, (float)(cover / step)});
        }
    }
    start.push_back((int)taps.size());
}
} // namespace

void Painter::pixelsSmooth(const uint32_t *src, int w, int h, int strideBytes, const RectF &dst)
{
    if (!src || w <= 0 || h <= 0 || dst.empty())
        return;
    auto d = toDevice(dst);
    if (d.w % w == 0 && d.h % h == 0) {
        pixels(src, w, h, strideBytes, dst);
        return;
    }
    auto a = d.intersect(c_.clip());
    if (a.empty())
        return;
    std::vector<int> colStart, rowStart;
    std::vector<Tap> cols, rows;
    coverage(w, d.w, d.x, a.x, a.right(), colStart, cols);
    coverage(h, d.h, d.y, a.y, a.bottom(), rowStart, rows);
    int stride = strideBytes / 4;
    for (int y = a.y; y < a.bottom(); ++y) {
        auto *p = c_.row(y);
        int ry = y - a.y;
        for (int x = a.x; x < a.right(); ++x) {
            int cx = x - a.x;
            float r = 0, g = 0, b = 0;
            for (int i = rowStart[(size_t)ry]; i < rowStart[(size_t)ry + 1]; ++i) {
                auto *s = src + (size_t)rows[(size_t)i].index * (size_t)stride;
                float wy = rows[(size_t)i].weight;
                for (int j = colStart[(size_t)cx]; j < colStart[(size_t)cx + 1]; ++j) {
                    Color c = s[cols[(size_t)j].index];
                    float wt = wy * cols[(size_t)j].weight;
                    r += wt * red(c);
                    g += wt * green(c);
                    b += wt * blue(c);
                }
            }
            p[x] = rgb((uint32_t)std::lround(std::min(r, 255.f)),
                       (uint32_t)std::lround(std::min(g, 255.f)),
                       (uint32_t)std::lround(std::min(b, 255.f)));
        }
    }
}

double Painter::text(double x, double baseline, std::string_view s, Color c, double size)
{
    auto &font = Font::ui();
    int p = px(size);
    std::vector<uint32_t> cps;
    Font::decode(s, cps);
    double pen = x * s_;
    int base = toInt(std::round(baseline * s_));
    auto clip = c_.clip();
    for (size_t i = 0; i < cps.size(); ++i) {
        auto &g = font.glyph(cps[i], p);
        int gx = toInt(std::round(pen)) + g.left, gy = base + g.top;
        auto a = Rect{gx, gy, g.width, g.height}.intersect(clip);
        for (int y = a.y; y < a.bottom(); ++y) {
            auto *row = c_.row(y);
            auto *al = g.alpha.data() + (size_t)(y - gy) * (size_t)g.width;
            for (int xx = a.x; xx < a.right(); ++xx) {
                uint32_t t = al[xx - gx];
                if (t)
                    row[xx] = t >= 255 ? c : mix(row[xx], c, t);
            }
        }
        pen += g.advance;
        if (i + 1 < cps.size())
            pen += font.kern(cps[i], cps[i + 1], p);
    }
    return pen / s_;
}

void Painter::text(const RectF &box, std::string_view s, Color c, double size, Align h, Align v)
{
    double w = textWidth(s, size), cap = capHeight(size);
    double x = h == Align::Start ? box.x : h == Align::End ? box.right() - w : box.cx() - w / 2;
    double base = v == Align::Start ? box.y + cap
                  : v == Align::End ? box.bottom()
                                    : box.cy() + cap / 2;
    text(x, base, s, c, size);
}

double Painter::textWidth(std::string_view s, double size) const
{
    return Font::ui().width(s, px(size)) / s_;
}

double Painter::capHeight(double size) const
{
    return Font::ui().metrics(px(size)).capHeight / s_;
}

std::string Painter::fitted(std::string_view s, double width, double size) const
{
    if (textWidth(s, size) <= width)
        return std::string(s);
    std::string t(s);
    while (!t.empty()) {
        while (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0x80)
            t.pop_back();
        if (!t.empty())
            t.pop_back();
        while (!t.empty() && t.back() == ' ')
            t.pop_back();
        auto cut = t + "\xE2\x80\xA6";
        if (textWidth(cut, size) <= width)
            return cut;
    }
    return {};
}

std::vector<std::string> Painter::wrap(std::string_view text, double width, double size,
                                       size_t maxLines) const
{
    std::vector<std::string> lines;
    auto push = [&](std::string l) {
        while (!l.empty() && l.back() == ' ')
            l.pop_back();
        lines.push_back(std::move(l));
    };
    std::istringstream paragraphs{std::string(text)};
    std::string para;
    while (std::getline(paragraphs, para)) {
        std::vector<std::string> pieces;
        std::string cur;
        for (char ch : para) {
            cur += ch;
            if (ch == ' ' || ch == '/') {
                pieces.push_back(cur);
                cur.clear();
            }
        }
        if (!cur.empty())
            pieces.push_back(cur);
        std::string line;
        for (auto &piece : pieces) {
            if (textWidth(line + piece, size) <= width) {
                line += piece;
                continue;
            }
            if (!line.empty())
                push(line);
            std::string w = piece;
            while (textWidth(w, size) > width && w.size() > 1) {
                size_t cut = w.size();
                while (cut > 1 && textWidth(std::string_view(w).substr(0, cut), size) > width) {
                    --cut;
                    while (cut > 1 && ((unsigned char)w[cut] & 0xC0) == 0x80)
                        --cut;
                }
                push(w.substr(0, cut));
                w = w.substr(cut);
            }
            line = w;
        }
        push(line);
    }
    if (lines.size() > maxLines) {
        lines.resize(maxLines);
        lines.back() = fitted(lines.back() + "\xE2\x80\xA6", width, size);
    }
    return lines;
}

PainterClip::PainterClip(Painter &p, const RectF &r)
    : p_(p), previous_(p.canvas().setClip(p.toDevice(r).intersect(p.canvas().clip())))
{}

PainterClip::~PainterClip()
{
    p_.canvas().setClip(previous_);
}

} // namespace deh
