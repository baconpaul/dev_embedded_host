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

#include "canvas/canvas.h"
#include "canvas/font.h"
#include "canvas/painter.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <climits>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace deh;
using Catch::Approx;

namespace
{
constexpr Color kRed = rgb(255, 0, 0);
constexpr Color kGreen = rgb(0, 255, 0);
constexpr Color kBlue = rgb(0, 0, 255);

int count(const Canvas &c, Color col)
{
    int n = 0;
    for (int y = 0; y < c.height(); ++y)
        for (int x = 0; x < c.width(); ++x)
            n += c.pixel(x, y) == col;
    return n;
}
} // namespace

TEST_CASE("canvas colours pack as xrgb8888")
{
    CHECK(rgb(0x12, 0x34, 0x56) == 0x123456u);
    CHECK(red(0x123456) == 0x12);
    CHECK(green(0x123456) == 0x34);
    CHECK(blue(0x123456) == 0x56);
    CHECK(mix(0x000000, 0xffffff, 0) == 0x000000u);
    CHECK(mix(0x000000, 0xffffff, 255) == 0xffffffu);
    CHECK(mix(0x000000, 0xff00ff, 128) == rgb(128, 0, 128));
}

TEST_CASE("canvas fill and rects")
{
    Canvas c(20, 10);
    CHECK(count(c, 0) == 200);
    c.fill(kBlue);
    CHECK(count(c, kBlue) == 200);

    c.fillRect({2, 3, 4, 5}, kRed);
    CHECK(count(c, kRed) == 20);
    CHECK(c.pixel(2, 3) == kRed);
    CHECK(c.pixel(5, 7) == kRed);
    CHECK(c.pixel(6, 7) == kBlue);
    CHECK(c.pixel(5, 8) == kBlue);

    c.fill(0);
    c.strokeRect({0, 0, 20, 10}, kGreen);
    CHECK(count(c, kGreen) == 2 * 20 + 2 * 8);
    CHECK(c.pixel(1, 1) == 0);

    c.fill(0);
    c.fillRect({-5, -5, 100, 100}, kRed);
    CHECK(count(c, kRed) == 200);
    CHECK(c.pixel(-1, 0) == 0);
    CHECK(c.pixel(20, 0) == 0);
}

TEST_CASE("canvas lines")
{
    Canvas c(10, 10);
    c.line(0, 0, 9, 9, kRed);
    for (int i = 0; i < 10; ++i)
        CHECK(c.pixel(i, i) == kRed);
    CHECK(count(c, kRed) == 10);

    c.fill(0);
    c.hline(2, 7, 4, kGreen);
    c.vline(1, 0, 9, kBlue);
    CHECK(count(c, kGreen) == 6);
    CHECK(count(c, kBlue) == 10);

    c.fill(0);
    c.line(1, 5, 8, 5, kRed, 3);
    CHECK(c.pixel(4, 4) == kRed);
    CHECK(c.pixel(4, 6) == kRed);
    CHECK(c.pixel(4, 3) == 0);
}

TEST_CASE("canvas circles and arcs")
{
    Canvas c(41, 41);
    c.fillCircle(20, 20, 10, kRed);
    CHECK(c.pixel(20, 20) == kRed);
    CHECK(c.pixel(30, 20) == kRed);
    CHECK(c.pixel(20, 10) == kRed);
    CHECK(c.pixel(31, 20) == 0);
    CHECK(c.pixel(28, 28) == 0);
    // close to pi r squared
    int area = count(c, kRed);
    CHECK(area > 300);
    CHECK(area < 380);

    c.fill(0);
    c.strokeCircle(20, 20, 10, kGreen, 2);
    CHECK(c.pixel(20, 20) == 0);
    CHECK(c.pixel(30, 20) == kGreen);
    CHECK(c.pixel(29, 20) == kGreen);
    CHECK(c.pixel(27, 20) == 0);

    // a quarter from 12 o'clock clockwise is the upper right
    c.fill(0);
    c.arc(20, 20, 15, 4, 0, 90, kBlue);
    CHECK(c.pixel(30, 10) == kBlue);
    CHECK(c.pixel(10, 10) == 0);
    CHECK(c.pixel(30, 30) == 0);
    CHECK(c.pixel(20, 20) == 0);

    int x, y;
    Canvas::polar(20, 20, 10, 90, x, y);
    CHECK(x == 30);
    CHECK(y == 20);
    Canvas::polar(20, 20, 10, 180, x, y);
    CHECK(x == 20);
    CHECK(y == 30);
}

TEST_CASE("canvas rounded rects")
{
    Canvas c(30, 20);
    c.fillRoundRect({0, 0, 30, 20}, 6, kRed);
    CHECK(c.pixel(0, 0) == 0);
    CHECK(c.pixel(29, 19) == 0);
    CHECK(c.pixel(15, 0) == kRed);
    CHECK(c.pixel(0, 10) == kRed);
    CHECK(c.pixel(15, 10) == kRed);

    c.fill(0);
    c.strokeRoundRect({0, 0, 30, 20}, 6, kGreen, 2);
    CHECK(c.pixel(15, 0) == kGreen);
    CHECK(c.pixel(15, 1) == kGreen);
    CHECK(c.pixel(15, 2) == 0);
    CHECK(c.pixel(15, 10) == 0);
    CHECK(c.pixel(0, 0) == 0);
}

TEST_CASE("canvas clip")
{
    Canvas c(20, 20);
    c.setClip({5, 5, 10, 10});
    c.fill(kRed);
    CHECK(count(c, kRed) == 100);
    CHECK(c.pixel(4, 5) == 0);
    CHECK(c.pixel(5, 5) == kRed);
    c.fillCircle(0, 0, 8, kGreen);
    CHECK(c.pixel(1, 1) == 0);
    c.line(0, 10, 19, 10, kBlue);
    CHECK(count(c, kBlue) == 10);
    c.text(0, 0, "MMMM", kBlue, 2);
    CHECK(c.pixel(0, 0) == 0);

    {
        ClipScope s(c, {0, 0, 8, 8});
        CHECK(c.clip().x == 5);
        CHECK(c.clip().w == 3);
    }
    CHECK(c.clip().w == 10);
    c.resetClip();
    CHECK(c.clip().w == 20);
    c.setClip({-10, -10, 100, 100});
    CHECK(c.clip().x == 0);
    CHECK(c.clip().w == 20);
}

TEST_CASE("canvas text")
{
    Canvas c(64, 16);
    CHECK(Canvas::textWidth("AB") == 16);
    CHECK(Canvas::textWidth("AB", 2) == 32);
    CHECK(Canvas::lineHeight(3) == 24);
    // a utf-8 sequence is one glyph
    CHECK(Canvas::textWidth("\xe2\x96\xb3") == 8);

    int end = c.text(0, 0, "I", kRed);
    CHECK(end == 8);
    // font8x8 'I' row 0 is 0x1E: columns 1..4
    CHECK(c.pixel(0, 0) == 0);
    CHECK(c.pixel(1, 0) == kRed);
    CHECK(c.pixel(4, 0) == kRed);
    CHECK(c.pixel(5, 0) == 0);
    CHECK(count(c, kRed) == 4 + 2 * 5 + 4);
    c.fill(0);
    c.text(0, 0, " ", kRed);
    CHECK(count(c, kRed) == 0);

    c.fill(0);
    c.text(0, 0, "I", kRed, 2);
    CHECK(count(c, kRed) == 4 * 18);
    CHECK(c.pixel(2, 0) == kRed);
    CHECK(c.pixel(3, 1) == kRed);

    c.fill(0);
    c.text(Rect{0, 0, 64, 16}, "I", kGreen, 1, Align::End, Align::End);
    CHECK(c.pixel(57, 8) == kGreen);
    CHECK(c.pixel(57, 7) == 0);
}

TEST_CASE("canvas blits")
{
    std::vector<uint32_t> src = {kRed, kGreen, kBlue, 0x123456};
    Canvas c(10, 10);
    c.blit(src.data(), 2, 2, 8, 1, 1);
    CHECK(c.pixel(1, 1) == kRed);
    CHECK(c.pixel(2, 1) == kGreen);
    CHECK(c.pixel(1, 2) == kBlue);
    CHECK(c.pixel(2, 2) == 0x123456u);
    CHECK(c.pixel(3, 3) == 0);

    c.fill(0);
    c.blit(src.data(), 2, 2, 8, 0, 0, 3);
    CHECK(c.pixel(0, 0) == kRed);
    CHECK(c.pixel(2, 2) == kRed);
    CHECK(c.pixel(3, 0) == kGreen);
    CHECK(c.pixel(5, 5) == 0x123456u);
    CHECK(c.pixel(6, 6) == 0);

    // clipped at the edge
    c.fill(0);
    c.blit(src.data(), 2, 2, 8, 9, 9, 2);
    CHECK(c.pixel(9, 9) == kRed);

    Canvas big(6, 4);
    big.blitScaled(src.data(), 2, 2, 8, {0, 0, 6, 4});
    CHECK(big.pixel(0, 0) == kRed);
    CHECK(big.pixel(2, 1) == kRed);
    CHECK(big.pixel(3, 0) == kGreen);
    CHECK(big.pixel(5, 3) == 0x123456u);

    Canvas other(2, 1);
    other.fill(kGreen);
    c.fill(0);
    c.blit(other, 4, 4);
    CHECK(c.pixel(4, 4) == kGreen);
    CHECK(c.pixel(5, 4) == kGreen);
    CHECK(count(c, kGreen) == 2);
}

TEST_CASE("canvas over a caller buffer with stride")
{
    // 4 wide, stride 6 pixels; the padding must stay untouched
    std::vector<uint32_t> buf(6 * 3, 0xdeadbeef);
    Canvas c(buf.data(), 4, 3, 6 * 4);
    CHECK(c.strideBytes() == 24);
    c.fill(kRed);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 6; ++x)
            CHECK(buf[(size_t)(y * 6 + x)] == (x < 4 ? kRed : 0xdeadbeef));
    }
}

TEST_CASE("canvas copies own their pixels and moves leave the source empty")
{
    Canvas a(4, 3);
    a.fill(kRed);
    Canvas b = a;
    CHECK(b.data() != a.data());
    b.fill(kGreen);
    CHECK(count(a, kRed) == 12);
    CHECK(count(b, kGreen) == 12);

    Canvas c(1, 1);
    c = a;
    CHECK(c.data() != a.data());
    CHECK(c.width() == 4);
    CHECK(count(c, kRed) == 12);
    auto &same = c;
    c = same;
    CHECK(count(c, kRed) == 12);

    Canvas m = std::move(b);
    CHECK(count(m, kGreen) == 12);
    CHECK(b.width() == 0);
    CHECK(b.data() == nullptr);
    Canvas n;
    n = std::move(m);
    CHECK(count(n, kGreen) == 12);
    CHECK(m.data() == nullptr);
    m.fill(kRed);

    std::vector<Canvas> many;
    for (int i = 0; i < 20; ++i) {
        many.emplace_back(2, 2);
        many.back().fill((Color)i);
    }
    for (int i = 0; i < 20; ++i)
        CHECK(count(many[(size_t)i], (Color)i) == 4);

    // a borrowed canvas copies as a second view of the same buffer
    std::vector<uint32_t> buf(4, 0);
    Canvas v(buf.data(), 2, 2, 8);
    Canvas w = v;
    CHECK(w.data() == buf.data());
    w.fill(kBlue);
    CHECK(buf[3] == kBlue);
    Canvas moved = std::move(v);
    CHECK(moved.data() == buf.data());
    CHECK(v.data() == nullptr);
}

TEST_CASE("canvas over a caller buffer rejects a stride shorter than a row")
{
    std::vector<uint32_t> buf(16, 0xdeadbeef);
    Canvas c(buf.data(), 4, 4, 8);
    CHECK(c.width() == 0);
    CHECK(c.height() == 0);
    CHECK(c.clip().empty());
    c.fill(kRed);
    c.line(0, 0, 3, 3, kRed);
    c.text(0, 0, "AB", kRed);
    for (auto p : buf)
        CHECK(p == 0xdeadbeef);
    CHECK(Canvas(buf.data(), 0, 4, 0).width() == 0);
    CHECK(Canvas(nullptr, 4, 4, 16).width() == 0);
    CHECK(Canvas(buf.data(), 4, 4, 16).width() == 4);
}

TEST_CASE("canvas survives extreme coordinates")
{
    Canvas c(10, 10);
    // used to walk every step to x = 1e9
    c.line(0, 5, 1000000000, 5, kRed);
    CHECK(count(c, kRed) == 10);
    c.fill(0);
    c.line(INT_MIN, INT_MIN, INT_MAX, INT_MAX, kRed);
    CHECK(count(c, kRed) == 10);
    CHECK(c.pixel(3, 3) == kRed);
    c.fill(0);
    c.line(-1000000000, 5, 1000000000, 5, kGreen, 3);
    CHECK(count(c, kGreen) == 30);
    c.fill(0);
    c.line(20, 20, 30, 0, kGreen);
    CHECK(count(c, kGreen) == 0);

    Rect edge{INT_MAX - 5, 0, 100, 10};
    CHECK(edge.contains(INT_MAX - 1, 1));
    CHECK_FALSE(edge.contains(0, 0));
    CHECK(edge.intersect(c.bounds()).empty());
    CHECK(Rect{INT_MIN, INT_MIN, INT_MAX, INT_MAX}.intersect(Rect{0, 0, INT_MAX, INT_MAX}).empty());

    c.fill(0);
    c.fillRect({5, 5, INT_MAX, INT_MAX}, kBlue);
    CHECK(count(c, kBlue) == 25);
    c.blit(c.data(), INT_MAX, INT_MAX, 40, 0, 0, 4);
}

TEST_CASE("painter ignores nan and clamps huge coordinates")
{
    Canvas c(10, 10);
    Painter p(c);
    double nan = std::numeric_limits<double>::quiet_NaN();
    double inf = std::numeric_limits<double>::infinity();
    p.fillRect({nan, 0, 5, 5}, kRed);
    p.fillRect({0, 0, inf, 5}, kRed);
    p.fillRect({0, 0, 5, 5}, kRed, nan);
    p.line(0, 0, nan, 5, kRed);
    p.fillCircle(nan, nan, 3, kRed);
    p.arc(5, 5, nan, 2, 0, 90, kRed);
    p.pixels(c.data(), 10, 10, 40, {nan, nan, 1e300, 1e300});
    CHECK(count(c, kRed) == 0);

    p.fillRect({-1e300, -1e300, 2e300, 2e300}, kRed);
    CHECK(count(c, kRed) == 100);
    p.line(0, 5, 1e12, 5, kGreen, 2);
    CHECK(c.pixel(9, 5) == kGreen);
    CHECK(c.pixel(9, 2) == kRed);
    p.text(nan, nan, "Hi", kBlue, nan);
    p.text(1e300, -1e300, "Hi", kBlue, 1e300);
    {
        PainterClip clip(p, {-1e300, -1e300, 2e300, 2e300});
        CHECK(c.clip().w == 10);
    }
}

TEST_CASE("utf-8 gives one replacement per maximal invalid subsequence")
{
    auto dec = [](std::string_view s) {
        std::vector<uint32_t> v;
        Font::decode(s, v);
        return v;
    };
    using V = std::vector<uint32_t>;
    constexpr uint32_t R = 0xfffd;
    CHECK(dec("A\xc3\xa9") == V{'A', 0xe9});
    CHECK(dec("\xe2\x82\xac") == V{0x20ac});
    CHECK(dec("\xf0\x9f\x98\x80") == V{0x1f600});
    CHECK(dec("\xed\x9f\xbf") == V{0xd7ff});
    CHECK(dec("\xf4\x8f\xbf\xbf") == V{0x10ffff});
    // truncated: one replacement, and the byte that broke it starts again
    CHECK(dec("\xe2\x82"
              "A") == V{R, 'A'});
    CHECK(dec("\xf0\x9f\x98") == V{R});
    CHECK(dec("\xc3") == V{R});
    CHECK(dec("\x80\xbf") == V{R, R});
    // overlong
    CHECK(dec("\xc0\xaf") == V{R, R});
    CHECK(dec("\xe0\x80\xaf") == V{R, R, R});
    CHECK(dec("\xf0\x80\x80\xaf") == V{R, R, R, R});
    // surrogates and past U+10FFFF
    CHECK(dec("\xed\xa0\x80") == V{R, R, R});
    CHECK(dec("\xf4\x90\x80\x80") == V{R, R, R, R});
    CHECK(dec("\xf5\x80") == V{R, R});
    CHECK(dec("\xff") == V{R});

    // the bitmap font draws the same count as '?'
    CHECK(Canvas::textWidth("\xe2\x82") == 8);
    CHECK(Canvas::textWidth("\x80\x80") == 16);
    CHECK(Canvas::textWidth("\xe2\x82"
                            "A") == 16);
    CHECK(Canvas::textWidth("\xed\xa0\x80") == 24);
    CHECK(Canvas::textWidth("\xf0\x9f\x98\x80") == 8);
}

TEST_CASE("font glyph cache stays bounded")
{
    auto &f = Font::ui();
    REQUIRE(f.valid());
    double a12 = f.glyph('A', 12).advance;
    for (int px = 1; px <= 64; ++px)
        f.glyph('A', px);
    for (uint32_t cp = 0x20; cp < 0x20 + 3000; ++cp)
        f.glyph(cp, 12);
    CHECK(f.cachedGlyphs() < 6 * 512 + 1);
    CHECK(f.glyph('A', 12).advance == a12);
}

TEST_CASE("painter anti-aliases a circle's edge")
{
    Canvas c(40, 40);
    Painter p(c);
    p.fillCircle(20, 20, 10.3, rgb(255, 255, 255));
    CHECK(c.pixel(20, 20) == rgb(255, 255, 255));
    CHECK(c.pixel(35, 20) == 0);
    CHECK(c.pixel(20, 35) == 0);
    // brightness falls off across a one pixel edge
    int partial = 0;
    uint32_t last = 255;
    for (int x = 20; x < 36; ++x) {
        uint32_t r = red(c.pixel(x, 20));
        CHECK(r <= last);
        last = r;
        partial += r > 0 && r < 255;
    }
    CHECK(partial <= 2);
    // all the way round, wherever the edge crosses a pixel
    partial = 0;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 40; ++x) {
            uint32_t r = red(c.pixel(x, y));
            partial += r > 0 && r < 255;
        }
    CHECK(partial > 30);

    Canvas big(80, 80);
    Painter p2(big, 2.0);
    p2.fillCircle(20, 20, 10.3, rgb(255, 255, 255));
    int lit = 0, lit2 = 0;
    for (int yy = 0; yy < 80; ++yy)
        for (int xx = 0; xx < 80; ++xx) {
            lit += yy < 40 && xx < 40 && c.pixel(xx, yy) != 0;
            lit2 += big.pixel(xx, yy) != 0;
        }
    CHECK(lit2 > lit * 3);
    CHECK(lit2 < lit * 5);
}

TEST_CASE("painter text inks within its measured width")
{
    Canvas c(240, 40);
    Painter p(c);
    double w = p.textWidth("Hello", 20);
    REQUIRE(w > 20);
    double end = p.text(10, 30, "Hello", rgb(255, 255, 255), 20);
    CHECK(end - 10 == w);
    int first = 240, last = -1, top = 40;
    for (int y = 0; y < 40; ++y)
        for (int x = 0; x < 240; ++x)
            if (c.pixel(x, y) != 0) {
                first = std::min(first, x);
                last = std::max(last, x);
                top = std::min(top, y);
            }
    REQUIRE(last >= 0);
    CHECK(first >= 9);
    CHECK(first < 10 + w / 4);
    CHECK(last <= 10 + w + 1);
    CHECK(last > 10 + w * 3 / 4);
    // capitals stand about cap height above the baseline
    CHECK(30 - top == Approx(p.capHeight(20)).margin(2));
}

TEST_CASE("painter scales pixels smoothly, copying whole number scales exactly")
{
    // a one pixel checker of two colours, with the spare top byte set as a frame may have it
    const Color a = 0xff204060u, b = 0xffa0c0e0u;
    std::vector<uint32_t> src(8 * 8);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            src[(size_t)y * 8 + x] = (x + y) % 2 ? b : a;

    Canvas same(8, 8);
    Painter(same).pixelsSmooth(src.data(), 8, 8, 32, RectF{0, 0, 8, 8});
    Canvas twice(16, 16);
    Painter(twice).pixelsSmooth(src.data(), 8, 8, 32, RectF{0, 0, 16, 16});
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            if (x < 8 && y < 8)
                CHECK(same.pixel(x, y) == src[(size_t)y * 8 + x]);
            CHECK(twice.pixel(x, y) == src[(size_t)(y / 2) * 8 + x / 2]);
        }

    // halving averages each 2x2 block, where nearest would keep one colour
    Canvas half(4, 4);
    Painter(half).pixelsSmooth(src.data(), 8, 8, 32, RectF{0, 0, 4, 4});
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            CHECK(half.pixel(x, y) == rgb(0x60, 0x80, 0xa0));

    // an odd scale keeps the average too
    Canvas odd(5, 5);
    Painter(odd).pixelsSmooth(src.data(), 8, 8, 32, RectF{0, 0, 5, 5});
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 5; ++x) {
            auto c = odd.pixel(x, y);
            CHECK(red(c) >= 0x40);
            CHECK(red(c) <= 0x80);
        }
}

TEST_CASE("painter fits and wraps text to a width")
{
    Canvas c(10, 10);
    Painter p(c);
    double w = p.textWidth("alpha beta", 14);
    CHECK(p.fitted("alpha beta", w, 14) == "alpha beta");
    auto cut = p.fitted("alpha beta gamma", w, 14);
    CHECK(cut.size() < std::string("alpha beta gamma").size());
    CHECK(cut.substr(cut.size() - 3) == "\xE2\x80\xA6");
    CHECK(p.textWidth(cut, 14) <= w);

    double w2 = std::max(w, p.textWidth("gamma/delta", 14));
    auto lines = p.wrap("alpha beta gamma/delta\nnext", w2, 14, 10);
    REQUIRE(lines.size() == 3);
    CHECK(lines[0] == "alpha beta");
    CHECK(lines[1] == "gamma/delta");
    CHECK(lines[2] == "next");

    // a word too long for a line breaks inside it, at whole utf-8 characters
    std::string longWord;
    for (int i = 0; i < 30; ++i)
        longWord += "\xC3\xA9";
    lines = p.wrap(longWord, w, 14, 10);
    REQUIRE(lines.size() > 1);
    std::string joined;
    for (auto &l : lines) {
        CHECK(p.textWidth(l, 14) <= w);
        joined += l;
    }
    CHECK(joined == longWord);

    lines = p.wrap("one two three four five six seven eight", p.textWidth("three", 14), 14, 2);
    REQUIRE(lines.size() == 2);
    CHECK(lines[1].substr(lines[1].size() - 3) == "\xE2\x80\xA6");
}
