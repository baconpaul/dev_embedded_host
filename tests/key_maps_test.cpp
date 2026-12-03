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

TEST_CASE("both key tables reach every key")
{
    auto mac = coverage(0, 0x7f, [](uint32_t c) { return keyFromMacKeyCode((uint16_t)c); });
    std::map<KeyCode, int> x11;
    for (auto &[k, n] : coverage(0x20, 0x7e, keyFromX11Keysym))
        x11[k] += n;
    for (auto &[k, n] : coverage(0xfe00, 0xffff, keyFromX11Keysym))
        x11[k] += n;
    for (int i = 1; i < (int)KeyCode::Count; ++i) {
        auto k = (KeyCode)i;
        INFO("key " << keyName(k));
        CHECK(mac[k] >= 1);
        CHECK(x11[k] >= 1);
    }
    // letters and digits each come from one mac code
    for (int i = (int)KeyCode::A; i <= (int)KeyCode::Digit9; ++i)
        CHECK(mac[(KeyCode)i] == 1);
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
