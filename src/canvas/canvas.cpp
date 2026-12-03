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

#include "canvas.h"

#include "font8x8.h"
#include "utf8.h"

#include <algorithm>
#include <climits>
#include <cmath>

namespace deh
{

namespace
{
constexpr double kPi = 3.14159265358979323846;

// pixel offsets within a circle of this radius; r * r + r rounds the edge like r + 0.5
int64_t circleLimit(int r)
{
    return (int64_t)r * r + r;
}

// printable ascii as is, anything else as one question mark per character
template <typename F> void forEachGlyph(std::string_view s, F &&f)
{
    forEachCodepoint(s, [&](uint32_t cp) { f((uint8_t)((cp >= 0x20 && cp <= 0x7e) ? cp : '?')); });
}

// liang-barsky; false when the segment misses the box
bool clipSegment(double &x0, double &y0, double &x1, double &y1, double l, double t, double r,
                 double b)
{
    double t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
    auto edge = [&](double p, double q) {
        if (p == 0)
            return q >= 0;
        double u = q / p;
        if (p < 0) {
            if (u > t1)
                return false;
            t0 = std::max(t0, u);
        } else {
            if (u < t0)
                return false;
            t1 = std::min(t1, u);
        }
        return true;
    };
    if (!edge(-dx, x0 - l) || !edge(dx, r - x0) || !edge(-dy, y0 - t) || !edge(dy, b - y0))
        return false;
    double ox = x0, oy = y0;
    if (t1 < 1) {
        x1 = ox + t1 * dx;
        y1 = oy + t1 * dy;
    }
    if (t0 > 0) {
        x0 = ox + t0 * dx;
        y0 = oy + t0 * dy;
    }
    return true;
}
} // namespace

Color mix(Color a, Color b, uint32_t t)
{
    t = std::min<uint32_t>(t, 255);
    auto ch = [t](uint32_t x, uint32_t y) {
        return (uint32_t)(((int)x * (int)(255 - t) + (int)y * (int)t + 127) / 255);
    };
    return rgb(ch(red(a), red(b)), ch(green(a), green(b)), ch(blue(a), blue(b)));
}

Rect Rect::intersect(const Rect &o) const
{
    // 64 bit, as x + w overflows int at the extremes
    int l = std::max(x, o.x), t = std::max(y, o.y);
    int64_t r = std::min({(int64_t)x + w, (int64_t)o.x + o.w, (int64_t)INT_MAX});
    int64_t b = std::min({(int64_t)y + h, (int64_t)o.y + o.h, (int64_t)INT_MAX});
    if (r <= l || b <= t)
        return {l, t, 0, 0};
    return {l, t, (int)std::min<int64_t>(r - l, INT_MAX), (int)std::min<int64_t>(b - t, INT_MAX)};
}

Canvas::Canvas(int width, int height)
{
    resize(width, height);
}

Canvas::Canvas(uint32_t *pixels, int width, int height, int strideBytes)
{
    if (pixels && width > 0 && height > 0 && (int64_t)strideBytes >= (int64_t)width * 4) {
        px_ = pixels;
        width_ = width;
        height_ = height;
        stride_ = strideBytes / 4;
    }
    clip_ = bounds();
}

Canvas::Canvas(const Canvas &o)
    : owned_(o.owned_), px_(o.ownsPixels() ? owned_.data() : o.px_), width_(o.width_),
      height_(o.height_), stride_(o.stride_), clip_(o.clip_)
{}

Canvas &Canvas::operator=(const Canvas &o)
{
    if (this != &o) {
        owned_ = o.owned_;
        px_ = o.ownsPixels() ? owned_.data() : o.px_;
        width_ = o.width_;
        height_ = o.height_;
        stride_ = o.stride_;
        clip_ = o.clip_;
    }
    return *this;
}

Canvas::Canvas(Canvas &&o) noexcept
{
    *this = std::move(o);
}

Canvas &Canvas::operator=(Canvas &&o) noexcept
{
    if (this != &o) {
        bool owned = o.ownsPixels();
        owned_ = std::move(o.owned_);
        px_ = owned ? owned_.data() : o.px_;
        width_ = o.width_;
        height_ = o.height_;
        stride_ = o.stride_;
        clip_ = o.clip_;
        o.owned_.clear();
        o.px_ = nullptr;
        o.width_ = o.height_ = o.stride_ = 0;
        o.clip_ = {};
    }
    return *this;
}

bool Canvas::ownsPixels() const
{
    return !owned_.empty() && px_ == owned_.data();
}

void Canvas::resize(int width, int height)
{
    width_ = std::max(width, 0);
    height_ = std::max(height, 0);
    stride_ = width_;
    owned_.assign((size_t)width_ * (size_t)height_, 0);
    px_ = owned_.empty() ? nullptr : owned_.data();
    clip_ = bounds();
}

Color Canvas::pixel(int x, int y) const
{
    if (x < 0 || y < 0 || x >= width_ || y >= height_)
        return 0;
    return row(y)[x];
}

void Canvas::setPixel(int x, int y, Color c)
{
    if (clip_.contains(x, y))
        row(y)[x] = c;
}

Rect Canvas::setClip(const Rect &r)
{
    auto previous = clip_;
    clip_ = r.intersect(bounds());
    return previous;
}

void Canvas::fill(Color c)
{
    fillRect(bounds(), c);
}

void Canvas::fillRect(const Rect &r, Color c)
{
    auto a = r.intersect(clip_);
    if (a.empty())
        return;
    for (int y = a.y; y < a.bottom(); ++y)
        std::fill(row(y) + a.x, row(y) + a.right(), c);
}

void Canvas::strokeRect(const Rect &r, Color c, int thickness)
{
    if (r.empty() || thickness <= 0)
        return;
    int t = std::min({thickness, (r.w + 1) / 2, (r.h + 1) / 2});
    fillRect({r.x, r.y, r.w, t}, c);
    fillRect({r.x, r.bottom() - t, r.w, t}, c);
    fillRect({r.x, r.y + t, t, r.h - 2 * t}, c);
    fillRect({r.right() - t, r.y + t, t, r.h - 2 * t}, c);
}

void Canvas::hline(int x0, int x1, int y, Color c)
{
    if (x1 < x0)
        std::swap(x0, x1);
    fillRect({x0, y, x1 - x0 + 1, 1}, c);
}

void Canvas::vline(int x, int y0, int y1, Color c)
{
    if (y1 < y0)
        std::swap(y0, y1);
    fillRect({x, y0, 1, y1 - y0 + 1}, c);
}

void Canvas::line(int x0, int y0, int x1, int y1, Color c, int thickness)
{
    if (clip_.empty())
        return;
    thickness = std::min(thickness, 2 * std::max(width_, height_) + 1);
    // far off ends are clipped before the walk; the slack keeps nearby lines pixel exact
    int margin = std::max(thickness, 1) / 2 + 4096;
    double fx0 = x0, fy0 = y0, fx1 = x1, fy1 = y1;
    if (!clipSegment(fx0, fy0, fx1, fy1, (double)clip_.x - margin, (double)clip_.y - margin,
                     (double)clip_.right() - 1 + margin, (double)clip_.bottom() - 1 + margin))
        return;
    x0 = (int)std::lround(fx0);
    y0 = (int)std::lround(fy0);
    x1 = (int)std::lround(fx1);
    y1 = (int)std::lround(fy1);
    int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int half = (thickness - 1) / 2;
    for (;;) {
        if (thickness <= 1)
            setPixel(x0, y0, c);
        else
            fillRect({x0 - half, y0 - half, thickness, thickness}, c);
        if (x0 == x1 && y0 == y1)
            break;
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void Canvas::fillCircle(int cx, int cy, int radius, Color c)
{
    arc(cx, cy, radius, radius + 1, 0, 360, c);
}

void Canvas::strokeCircle(int cx, int cy, int radius, Color c, int thickness)
{
    arc(cx, cy, radius, thickness, 0, 360, c);
}

void Canvas::arc(int cx, int cy, int radius, int thickness, double startDeg, double sweepDeg,
                 Color c)
{
    if (radius < 0 || thickness <= 0)
        return;
    if (sweepDeg < 0) {
        startDeg += sweepDeg;
        sweepDeg = -sweepDeg;
    }
    bool full = sweepDeg >= 360;
    double start = std::fmod(std::fmod(startDeg, 360.0) + 360.0, 360.0);
    auto outer = circleLimit(radius);
    int innerR = radius - thickness;
    auto inner = innerR > 0 ? circleLimit(innerR) : -1;

    auto box = Rect{cx - radius, cy - radius, 2 * radius + 1, 2 * radius + 1}.intersect(clip_);
    for (int y = box.y; y < box.bottom(); ++y) {
        int64_t dy = y - cy;
        auto *p = row(y);
        for (int x = box.x; x < box.right(); ++x) {
            int64_t dx = x - cx;
            auto d2 = dx * dx + dy * dy;
            if (d2 > outer || d2 <= inner)
                continue;
            if (!full) {
                double deg = std::atan2((double)dx, (double)-dy) * 180.0 / kPi;
                double a = std::fmod(deg - start + 720.0, 360.0);
                if (a > sweepDeg)
                    continue;
            }
            p[x] = c;
        }
    }
}

void Canvas::polar(int cx, int cy, double radius, double deg, int &x, int &y)
{
    double a = deg * kPi / 180.0;
    x = cx + (int)std::lround(std::sin(a) * radius);
    y = cy - (int)std::lround(std::cos(a) * radius);
}

void Canvas::roundRect(const Rect &r, int radius, Color c, int thickness)
{
    if (r.empty())
        return;
    radius = std::clamp(radius, 0, std::min(r.w, r.h) / 2);
    // the span of a rounded rect on row y, or false when the row misses it
    auto span = [](const Rect &q, int rad, int y, int &l, int &rr) {
        if (q.empty() || y < q.y || y >= q.bottom())
            return false;
        l = q.x;
        rr = q.right() - 1;
        int cyTop = q.y + rad, cyBottom = q.bottom() - 1 - rad;
        int dy = y < cyTop ? cyTop - y : (y > cyBottom ? y - cyBottom : 0);
        if (dy > 0) {
            auto lim = circleLimit(rad) - (int64_t)dy * dy;
            int dx = lim > 0 ? (int)std::sqrt((double)lim) : 0;
            l = q.x + rad - dx;
            rr = q.right() - 1 - rad + dx;
        }
        return true;
    };
    Rect in = r.inset(thickness);
    int inRadius = std::max(radius - thickness, 0);
    for (int y = r.y; y < r.bottom(); ++y) {
        int l, rr;
        if (!span(r, radius, y, l, rr))
            continue;
        int il, ir;
        if (thickness <= 0 || !span(in, inRadius, y, il, ir)) {
            hline(l, rr, y, c);
            continue;
        }
        if (il > l)
            hline(l, il - 1, y, c);
        if (ir < rr)
            hline(ir + 1, rr, y, c);
    }
}

void Canvas::fillRoundRect(const Rect &r, int radius, Color c)
{
    roundRect(r, radius, c, 0);
}

void Canvas::strokeRoundRect(const Rect &r, int radius, Color c, int thickness)
{
    if (thickness > 0)
        roundRect(r, radius, c, thickness);
}

void Canvas::blit(const uint32_t *src, int srcWidth, int srcHeight, int srcStrideBytes, int dx,
                  int dy, int scale)
{
    if (!src || scale <= 0)
        return;
    if (srcWidth <= 0 || srcHeight <= 0)
        return;
    auto a = Rect{dx, dy, (int)std::min<int64_t>((int64_t)srcWidth * scale, INT_MAX),
                  (int)std::min<int64_t>((int64_t)srcHeight * scale, INT_MAX)}
                 .intersect(clip_);
    int srcStride = srcStrideBytes / 4;
    for (int y = a.y; y < a.bottom(); ++y) {
        auto *s = src + (size_t)((y - dy) / scale) * (size_t)srcStride;
        auto *d = row(y);
        if (scale == 1) {
            std::copy(s + (a.x - dx), s + (a.right() - dx), d + a.x);
            continue;
        }
        for (int x = a.x; x < a.right(); ++x)
            d[x] = s[(x - dx) / scale];
    }
}

void Canvas::blitScaled(const uint32_t *src, int srcWidth, int srcHeight, int srcStrideBytes,
                        const Rect &dst)
{
    if (!src || dst.empty() || srcWidth <= 0 || srcHeight <= 0)
        return;
    auto a = dst.intersect(clip_);
    int srcStride = srcStrideBytes / 4;
    for (int y = a.y; y < a.bottom(); ++y) {
        int sy = (int)((int64_t)(y - dst.y) * srcHeight / dst.h);
        auto *s = src + (size_t)sy * (size_t)srcStride;
        auto *d = row(y);
        for (int x = a.x; x < a.right(); ++x)
            d[x] = s[(int64_t)(x - dst.x) * srcWidth / dst.w];
    }
}

void Canvas::glyph(int x, int y, uint8_t ch, Color c, int scale)
{
    const auto &g = kFont8x8[ch - 0x20];
    if (!Rect{x, y, 8 * scale, 8 * scale}.intersect(clip_).w)
        return;
    for (int r = 0; r < 8; ++r) {
        for (int b = 0; b < 8; ++b) {
            if (!(g[r] & (1u << b)))
                continue;
            if (scale == 1)
                setPixel(x + b, y + r, c);
            else
                fillRect({x + b * scale, y + r * scale, scale, scale}, c);
        }
    }
}

int Canvas::text(int x, int y, std::string_view s, Color c, int scale)
{
    scale = std::max(scale, 1);
    forEachGlyph(s, [&](uint8_t ch) {
        glyph(x, y, ch, c, scale);
        x += 8 * scale;
    });
    return x;
}

void Canvas::text(const Rect &box, std::string_view s, Color c, int scale, Align h, Align v)
{
    scale = std::max(scale, 1);
    int w = textWidth(s, scale), lh = lineHeight(scale);
    auto place = [](Align a, int start, int size, int content) {
        switch (a) {
        case Align::Start:
            return start;
        case Align::End:
            return start + size - content;
        default:
            return start + (size - content) / 2;
        }
    };
    text(place(h, box.x, box.w, w), place(v, box.y, box.h, lh), s, c, scale);
}

int Canvas::textWidth(std::string_view s, int scale)
{
    int n = 0;
    forEachGlyph(s, [&](uint8_t) { ++n; });
    return n * 8 * std::max(scale, 1);
}

} // namespace deh
