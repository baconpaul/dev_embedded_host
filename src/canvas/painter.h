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

#ifndef DEH_CANVAS_PAINTER_H
#define DEH_CANVAS_PAINTER_H

#include "canvas.h"

#include <string>
#include <string_view>
#include <vector>

namespace deh
{

struct RectF
{
    double x{0}, y{0}, w{0}, h{0};

    RectF() = default;
    RectF(double x_, double y_, double w_, double h_) : x(x_), y(y_), w(w_), h(h_) {}
    RectF(const Rect &r) : x(r.x), y(r.y), w(r.w), h(r.h) {}

    double right() const { return x + w; }
    double bottom() const { return y + h; }
    double cx() const { return x + w / 2; }
    double cy() const { return y + h / 2; }
    bool empty() const { return w <= 0 || h <= 0; }
    RectF inset(double d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    RectF shifted(double dx, double dy) const { return {x + dx, y + dy, w, h}; }
};

// anti-aliased drawing in logical units on a canvas scale times larger; main thread (glyph cache)
class Painter
{
  public:
    explicit Painter(Canvas &c, double scale = 1.0);

    Canvas &canvas() { return c_; }
    double scale() const { return s_; }

    void fill(Color c);
    void fillRect(const RectF &r, Color c, double alpha = 1);
    void fillRoundRect(const RectF &r, double radius, Color c, double alpha = 1);
    // top to bottom
    void fillRoundRectGradient(const RectF &r, double radius, Color top, Color bottom);
    // inside the edge
    void strokeRoundRect(const RectF &r, double radius, Color c, double width = 1,
                         double alpha = 1);
    void fillCircle(double cx, double cy, double radius, Color c, double alpha = 1);
    // lit from the top left
    void fillCircleShaded(double cx, double cy, double radius, Color light, Color dark);
    void strokeCircle(double cx, double cy, double radius, Color c, double width = 1,
                      double alpha = 1);
    // blurred over blur units each way, for shadows and glows
    void softRoundRect(const RectF &r, double radius, double blur, Color c, double alpha);
    void softCircle(double cx, double cy, double radius, double blur, Color c, double alpha);
    // round caps
    void line(double x0, double y0, double x1, double y1, Color c, double width = 1,
              double alpha = 1);
    // a ring segment, degrees clockwise from 12 o'clock as Canvas::arc
    void arc(double cx, double cy, double radius, double width, double startDeg, double sweepDeg,
             Color c);

    // nearest neighbour, so each source pixel stays a sharp block
    void pixels(const uint32_t *src, int w, int h, int strideBytes, const RectF &dst);
    void pixels(const Canvas &src, const RectF &dst)
    {
        pixels(src.data(), src.width(), src.height(), src.strideBytes(), dst);
    }
    // each device pixel averages the source it covers, so any scale keeps the detail; whole
    // number scales are copied as pixels does
    void pixelsSmooth(const uint32_t *src, int w, int h, int strideBytes, const RectF &dst);
    void pixelsSmooth(const Canvas &src, const RectF &dst)
    {
        pixelsSmooth(src.data(), src.width(), src.height(), src.strideBytes(), dst);
    }

    // size is the em size; returns the x after the text
    double text(double x, double baseline, std::string_view s, Color c, double size);
    // vertically centred on the capitals
    void text(const RectF &box, std::string_view s, Color c, double size, Align h = Align::Centre,
              Align v = Align::Centre);
    double textWidth(std::string_view s, double size) const;
    double capHeight(double size) const;
    // cut at whole utf-8 characters to fit width, ending in an ellipsis
    std::string fitted(std::string_view s, double width, double size) const;
    // breaks after spaces and slashes, and inside a word too long for a line
    std::vector<std::string> wrap(std::string_view text, double width, double size,
                                  size_t maxLines) const;

    // the device pixels a logical rect covers, rounded outwards
    Rect toDevice(const RectF &r) const;

  private:
    int px(double size) const;

    Canvas &c_;
    double s_;
};

// clips a painter to a logical rect inside what is clipped already
class PainterClip
{
  public:
    PainterClip(Painter &p, const RectF &r);
    ~PainterClip();
    PainterClip(const PainterClip &) = delete;
    PainterClip &operator=(const PainterClip &) = delete;

  private:
    Painter &p_;
    Rect previous_;
};

} // namespace deh

#endif // DEH_CANVAS_PAINTER_H
