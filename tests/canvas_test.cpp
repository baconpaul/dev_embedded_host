#include "canvas/canvas.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace deh;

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
