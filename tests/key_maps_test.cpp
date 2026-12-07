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

#include "platform/key_maps.h"

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

using namespace deh;

namespace
{
// how many platform codes reach each key
template <typename Fn> std::map<KeyCode, int> coverage(uint32_t from, uint32_t to, Fn &&map)
{
    std::map<KeyCode, int> hits;
    for (uint32_t c = from; c <= to; ++c)
        ++hits[map(c)];
    return hits;
}
} // namespace

TEST_CASE("mac key codes map to keys")
{
    CHECK(keyFromMacKeyCode(0x7B) == KeyCode::Left);
    CHECK(keyFromMacKeyCode(0x7C) == KeyCode::Right);
    CHECK(keyFromMacKeyCode(0x7E) == KeyCode::Up);
    CHECK(keyFromMacKeyCode(0x7D) == KeyCode::Down);
    CHECK(keyFromMacKeyCode(0x24) == KeyCode::Return);
    CHECK(keyFromMacKeyCode(0x4C) == KeyCode::Return);
    CHECK(keyFromMacKeyCode(0x35) == KeyCode::Escape);
    CHECK(keyFromMacKeyCode(0x31) == KeyCode::Space);
    CHECK(keyFromMacKeyCode(0x30) == KeyCode::Tab);
    CHECK(keyFromMacKeyCode(0x33) == KeyCode::Backspace);
    CHECK(keyFromMacKeyCode(0x38) == KeyCode::LeftShift);
    CHECK(keyFromMacKeyCode(0x3C) == KeyCode::RightShift);
    CHECK(keyFromMacKeyCode(0x00) == KeyCode::A);
    CHECK(keyFromMacKeyCode(0x06) == KeyCode::Z);
    CHECK(keyFromMacKeyCode(0x07) == KeyCode::X);
    CHECK(keyFromMacKeyCode(0x01) == KeyCode::S);
    CHECK(keyFromMacKeyCode(0x0C) == KeyCode::Q);
    CHECK(keyFromMacKeyCode(0x0D) == KeyCode::W);
    CHECK(keyFromMacKeyCode(0x12) == KeyCode::Digit1);
    CHECK(keyFromMacKeyCode(0x1C) == KeyCode::Digit8);
    CHECK(keyFromMacKeyCode(0x1D) == KeyCode::Digit0);
    CHECK(keyFromMacKeyCode(0x21) == KeyCode::LeftBracket);
    CHECK(keyFromMacKeyCode(0x1E) == KeyCode::RightBracket);
    CHECK(keyFromMacKeyCode(0x2A) == KeyCode::Backslash);
    CHECK(keyFromMacKeyCode(0x2B) == KeyCode::Comma);
    CHECK(keyFromMacKeyCode(0x2F) == KeyCode::Period);
    CHECK(keyFromMacKeyCode(0x7A) == KeyCode::F1);
    CHECK(keyFromMacKeyCode(0x6F) == KeyCode::F12);
    CHECK(keyFromMacKeyCode(0x37) == KeyCode::Unknown);
    CHECK(keyFromMacKeyCode(0xFFFF) == KeyCode::Unknown);
}

TEST_CASE("x11 keysyms map to keys")
{
    CHECK(keyFromX11Keysym(0xff51) == KeyCode::Left);
    CHECK(keyFromX11Keysym(0xff52) == KeyCode::Up);
    CHECK(keyFromX11Keysym(0xff53) == KeyCode::Right);
    CHECK(keyFromX11Keysym(0xff54) == KeyCode::Down);
    CHECK(keyFromX11Keysym(0xff0d) == KeyCode::Return);
    CHECK(keyFromX11Keysym(0xff8d) == KeyCode::Return);
    CHECK(keyFromX11Keysym(0xff1b) == KeyCode::Escape);
    CHECK(keyFromX11Keysym(0x20) == KeyCode::Space);
    CHECK(keyFromX11Keysym(0xff09) == KeyCode::Tab);
    CHECK(keyFromX11Keysym(0xfe20) == KeyCode::Tab);
    CHECK(keyFromX11Keysym(0xff08) == KeyCode::Backspace);
    CHECK(keyFromX11Keysym(0xffe1) == KeyCode::LeftShift);
    CHECK(keyFromX11Keysym(0xffe2) == KeyCode::RightShift);
    CHECK(keyFromX11Keysym('a') == KeyCode::A);
    CHECK(keyFromX11Keysym('A') == KeyCode::A);
    CHECK(keyFromX11Keysym('z') == KeyCode::Z);
    CHECK(keyFromX11Keysym('0') == KeyCode::Digit0);
    CHECK(keyFromX11Keysym('9') == KeyCode::Digit9);
    CHECK(keyFromX11Keysym('[') == KeyCode::LeftBracket);
    CHECK(keyFromX11Keysym(']') == KeyCode::RightBracket);
    CHECK(keyFromX11Keysym('\\') == KeyCode::Backslash);
    CHECK(keyFromX11Keysym(',') == KeyCode::Comma);
    CHECK(keyFromX11Keysym('.') == KeyCode::Period);
    CHECK(keyFromX11Keysym(0xffbe) == KeyCode::F1);
    CHECK(keyFromX11Keysym(0xffc9) == KeyCode::F12);
    CHECK(keyFromX11Keysym(0xffca) == KeyCode::Unknown);
    CHECK(keyFromX11Keysym(0xffe3) == KeyCode::Unknown);
}

TEST_CASE("x11 keycodes map by position like the mac table")
{
    // evdev + 8, the same on qwerty, azerty and dvorak
    CHECK(keyFromX11Keycode(9) == KeyCode::Escape);
    CHECK(keyFromX11Keycode(10) == KeyCode::Digit1);
    CHECK(keyFromX11Keycode(11) == KeyCode::Digit2);
    CHECK(keyFromX11Keycode(19) == KeyCode::Digit0);
    CHECK(keyFromX11Keycode(24) == KeyCode::Q);
    CHECK(keyFromX11Keycode(25) == KeyCode::W);
    CHECK(keyFromX11Keycode(38) == KeyCode::A);
    CHECK(keyFromX11Keycode(52) == KeyCode::Z);
    CHECK(keyFromX11Keycode(23) == KeyCode::Tab);
    CHECK(keyFromX11Keycode(22) == KeyCode::Backspace);
    CHECK(keyFromX11Keycode(36) == KeyCode::Return);
    CHECK(keyFromX11Keycode(104) == KeyCode::Return);
    CHECK(keyFromX11Keycode(65) == KeyCode::Space);
    CHECK(keyFromX11Keycode(50) == KeyCode::LeftShift);
    CHECK(keyFromX11Keycode(62) == KeyCode::RightShift);
    CHECK(keyFromX11Keycode(34) == KeyCode::LeftBracket);
    CHECK(keyFromX11Keycode(35) == KeyCode::RightBracket);
    CHECK(keyFromX11Keycode(51) == KeyCode::Backslash);
    CHECK(keyFromX11Keycode(59) == KeyCode::Comma);
    CHECK(keyFromX11Keycode(60) == KeyCode::Period);
    CHECK(keyFromX11Keycode(61) == KeyCode::Slash);
    CHECK(keyFromX11Keycode(67) == KeyCode::F1);
    CHECK(keyFromX11Keycode(71) == KeyCode::F5);
    CHECK(keyFromX11Keycode(76) == KeyCode::F10);
    CHECK(keyFromX11Keycode(95) == KeyCode::F11);
    CHECK(keyFromX11Keycode(96) == KeyCode::F12);
    CHECK(keyFromX11Keycode(111) == KeyCode::Up);
    CHECK(keyFromX11Keycode(113) == KeyCode::Left);
    CHECK(keyFromX11Keycode(114) == KeyCode::Right);
    CHECK(keyFromX11Keycode(116) == KeyCode::Down);
    CHECK(keyFromX11Keycode(37) == KeyCode::Unknown);
    CHECK(keyFromX11Keycode(0) == KeyCode::Unknown);
    CHECK(keyFromX11Keycode(255) == KeyCode::Unknown);
}

TEST_CASE("every key table reaches every key")
{
    auto mac = coverage(0, 0x7f, [](uint32_t c) { return keyFromMacKeyCode((uint16_t)c); });
    auto x11 = coverage(0, 0xff, keyFromX11Keycode);
    auto win = coverage(0, 0xff, keyFromWin32Scancode);
    for (auto &[k, n] : coverage(0xE000, 0xE0ff, keyFromWin32Scancode))
        win[k] += n;
    std::map<KeyCode, int> keysyms;
    for (auto &[k, n] : coverage(0x20, 0x7e, keyFromX11Keysym))
        keysyms[k] += n;
    for (auto &[k, n] : coverage(0xfe00, 0xffff, keyFromX11Keysym))
        keysyms[k] += n;
    for (int i = 1; i < (int)KeyCode::Count; ++i) {
        auto k = (KeyCode)i;
        INFO("key " << keyName(k));
        CHECK(mac[k] >= 1);
        CHECK(x11[k] >= 1);
        CHECK(keysyms[k] >= 1);
        CHECK(win[k] >= 1);
    }
    // letters and digits each come from one physical key
    for (int i = (int)KeyCode::A; i <= (int)KeyCode::Digit9; ++i) {
        CHECK(mac[(KeyCode)i] == 1);
        CHECK(x11[(KeyCode)i] == 1);
        CHECK(win[(KeyCode)i] == 1);
    }
}

TEST_CASE("mac and x11 put a key at the same position")
{
    // kVK code and evdev + 8 for the same physical key on an ansi board
    struct Pair
    {
        uint16_t mac;
        uint32_t x11;
    };
    Pair pairs[] = {{0x00, 38}, {0x0C, 24}, {0x0D, 25}, {0x06, 52},  {0x12, 10},
                    {0x13, 11}, {0x1D, 19}, {0x21, 34}, {0x1E, 35},  {0x24, 36},
                    {0x30, 23}, {0x31, 65}, {0x35, 9},  {0x38, 50},  {0x3C, 62},
                    {0x7A, 67}, {0x60, 71}, {0x6F, 96}, {0x7B, 113}, {0x7E, 111}};
    for (auto &p : pairs) {
        INFO("mac " << p.mac << " x11 " << p.x11);
        CHECK(keyFromMacKeyCode(p.mac) == keyFromX11Keycode(p.x11));
        CHECK(keyFromMacKeyCode(p.mac) != KeyCode::Unknown);
    }
}

TEST_CASE("key names and digits")
{
    CHECK(std::string(keyName(KeyCode::LeftBracket)) == "[");
    CHECK(std::string(keyName(KeyCode::F12)) == "f12");
    CHECK(std::string(keyName(KeyCode::RightShift)) == "right shift");
    CHECK(keyDigit(KeyCode::Digit3) == 3);
    CHECK(keyDigit(KeyCode::A) == -1);
}

TEST_CASE("key tracker reports repeats and releases what is held")
{
    KeyTracker t;
    CHECK_FALSE(t.press(KeyCode::Up));
    CHECK(t.press(KeyCode::Up));
    CHECK_FALSE(t.press(KeyCode::A));
    CHECK(t.release(KeyCode::A));
    CHECK_FALSE(t.release(KeyCode::A));
    t.press(KeyCode::LeftShift);
    std::string released;
    t.releaseAll([&](KeyCode k) { released += std::string(keyName(k)) + ";"; });
    CHECK(released == "up;left shift;");
    CHECK_FALSE(t.isDown(KeyCode::Up));
}

TEST_CASE("windows scan codes map by position like the mac table")
{
    // kVK code and set 1 scan code, 0xE000 for extended, for the same key on an ansi board
    struct Pair
    {
        uint16_t mac;
        uint32_t win;
    };
    Pair pairs[] = {{0x00, 0x1E},   {0x0C, 0x10},   {0x0D, 0x11},   {0x06, 0x2C},
                    {0x07, 0x2D},   {0x01, 0x1F},   {0x12, 0x02},   {0x1D, 0x0B},
                    {0x24, 0x1C},   {0x30, 0x0F},   {0x31, 0x39},   {0x35, 0x01},
                    {0x38, 0x2A},   {0x3C, 0x36},   {0x7A, 0x3B},   {0x6F, 0x58},
                    {0x7B, 0xE04B}, {0x7C, 0xE04D}, {0x7D, 0xE050}, {0x7E, 0xE048}};
    for (auto &p : pairs) {
        INFO("mac " << p.mac << " win " << p.win);
        CHECK(keyFromMacKeyCode(p.mac) == keyFromWin32Scancode(p.win));
        CHECK(keyFromMacKeyCode(p.mac) != KeyCode::Unknown);
    }
    // keypad enter is another return; the plain keypad arrows are not arrows
    CHECK(keyFromWin32Scancode(0xE01C) == KeyCode::Return);
    CHECK(keyFromWin32Scancode(0x48) == KeyCode::Unknown);
    CHECK(keyFromWin32Scancode(0x4B) == KeyCode::Unknown);
    // an extended code is never its plain key: E0 2A is the fake shift some keys send
    CHECK(keyFromWin32Scancode(0xE02A) == KeyCode::Unknown);
    CHECK(keyFromWin32Scancode(0) == KeyCode::Unknown);
}
