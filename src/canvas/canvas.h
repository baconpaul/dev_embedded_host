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

#ifndef DEH_CANVAS_CANVAS_H
#define DEH_CANVAS_CANVAS_H

#include <cstdint>
#include <string_view>
#include <vector>

namespace deh
{

// 0x00RRGGBB, as XRGB8888 and pixels/2 store it in native endian
using Color = uint32_t;

constexpr Color rgb(uint32_t r, uint32_t g, uint32_t b)
{
    return ((r & 0xff) << 16) | ((g & 0xff) << 8) | (b & 0xff);
}
constexpr uint32_t red(Color c)
{
    return (c >> 16) & 0xff;
}
constexpr uint32_t green(Color c)
{
    return (c >> 8) & 0xff;
}
constexpr uint32_t blue(Color c)
{
    return c & 0xff;
}

// a + (b - a) * t / 255 per channel
Color mix(Color a, Color b, uint32_t t);

struct Rect
{
    int x{0}, y{0}, w{0}, h{0};

    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    bool contains(int px, int py) const
    {
        return px >= x && py >= y && (int64_t)px < (int64_t)x + w && (int64_t)py < (int64_t)y + h;
    }
    Rect intersect(const Rect &o) const;
    Rect inset(int d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
};

enum class Align
{
    Start,
    Centre,
    End
};

// a software rasteriser over an XRGB8888 buffer; every write is clipped to the clip rect
class Canvas
{
  public:
    Canvas() = default;
    // owns a zeroed buffer
    Canvas(int width, int height);
    // draws into the caller's buffer, which must outlive the canvas; a stride under a row is empty
    Canvas(uint32_t *pixels, int width, int height, int strideBytes);
    // a copy of an owned canvas owns its own pixels; a borrowed one borrows the same buffer
    Canvas(const Canvas &o);
    Canvas &operator=(const Canvas &o);
    Canvas(Canvas &&o) noexcept;
    Canvas &operator=(Canvas &&o) noexcept;

    // owned canvases only; contents are zeroed
    void resize(int width, int height);

    int width() const { return width_; }
    int height() const { return height_; }
    int strideBytes() const { return stride_ * 4; }
    Rect bounds() const { return {0, 0, width_, height_}; }
    uint32_t *data() { return px_; }
    const uint32_t *data() const { return px_; }
    uint32_t *row(int y) { return px_ + (size_t)y * (size_t)stride_; }
    const uint32_t *row(int y) const { return px_ + (size_t)y * (size_t)stride_; }

    // out of bounds reads give 0
    Color pixel(int x, int y) const;
    void setPixel(int x, int y, Color c);

    // returns the previous clip; the clip is always kept inside the bounds
    Rect setClip(const Rect &r);
    void resetClip() { clip_ = bounds(); }
    const Rect &clip() const { return clip_; }

    void fill(Color c);
    void fillRect(const Rect &r, Color c);
    void strokeRect(const Rect &r, Color c, int thickness = 1);
    void fillRoundRect(const Rect &r, int radius, Color c);
    void strokeRoundRect(const Rect &r, int radius, Color c, int thickness = 1);

    void hline(int x0, int x1, int y, Color c);
    void vline(int x, int y0, int y1, Color c);
    // both ends included; thickness > 1 stamps a square along the line
    void line(int x0, int y0, int x1, int y1, Color c, int thickness = 1);

    void fillCircle(int cx, int cy, int radius, Color c);
    void strokeCircle(int cx, int cy, int radius, Color c, int thickness = 1);
    // degrees clockwise from 12 o'clock as LED rings count; thickness >= radius fills a pie slice
    void arc(int cx, int cy, int radius, int thickness, double startDeg, double sweepDeg, Color c);
    // the point at radius and angle, same convention as arc
    static void polar(int cx, int cy, double radius, double deg, int &x, int &y);

    // copies an XRGB8888 image, each source pixel as a scale x scale block
    void blit(const uint32_t *src, int srcWidth, int srcHeight, int srcStrideBytes, int dx, int dy,
              int scale = 1);
    void blit(const Canvas &src, int dx, int dy, int scale = 1)
    {
        blit(src.data(), src.width(), src.height(), src.strideBytes(), dx, dy, scale);
    }
    // nearest neighbour into any destination rect
    void blitScaled(const uint32_t *src, int srcWidth, int srcHeight, int srcStrideBytes,
                    const Rect &dst);

    // 8x8 printable ascii, any other character or bad utf-8 as '?'; returns the x after
    int text(int x, int y, std::string_view s, Color c, int scale = 1);
    void text(const Rect &box, std::string_view s, Color c, int scale = 1, Align h = Align::Centre,
              Align v = Align::Centre);
    static int textWidth(std::string_view s, int scale = 1);
    static int lineHeight(int scale = 1) { return 8 * scale; }

  private:
    bool ownsPixels() const;
    void glyph(int x, int y, uint8_t ch, Color c, int scale);
    void roundRect(const Rect &r, int radius, Color c, int thickness);

    std::vector<uint32_t> owned_;
    uint32_t *px_{nullptr};
    int width_{0}, height_{0};
    int stride_{0};
    Rect clip_{};
};

// RAII clip which restores the previous one, intersected with what is there
class ClipScope
{
  public:
    ClipScope(Canvas &c, const Rect &r) : c_(c), previous_(c.setClip(r.intersect(c.clip()))) {}
    ~ClipScope() { c_.setClip(previous_); }
    ClipScope(const ClipScope &) = delete;
    ClipScope &operator=(const ClipScope &) = delete;

  private:
    Canvas &c_;
    Rect previous_;
};

} // namespace deh

#endif // DEH_CANVAS_CANVAS_H
