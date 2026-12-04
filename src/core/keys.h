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

#ifndef DEH_CORE_KEYS_H
#define DEH_CORE_KEYS_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace deh
{

// physical keys the host views bind, named for a us layout
enum class KeyCode : uint8_t
{
    Unknown,
    Left,
    Right,
    Up,
    Down,
    Return,
    Escape,
    Space,
    Tab,
    Backspace,
    LeftShift,
    RightShift,
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    Digit0,
    Digit1,
    Digit2,
    Digit3,
    Digit4,
    Digit5,
    Digit6,
    Digit7,
    Digit8,
    Digit9,
    LeftBracket,
    RightBracket,
    Backslash,
    Comma,
    Period,
    Slash,
    Minus,
    Equal,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    Count
};

// modifier bits
enum : uint32_t
{
    kModShift = 1u << 0,
    kModControl = 1u << 1,
    kModAlt = 1u << 2,
    // command on macOS, super on X11
    kModCommand = 1u << 3,
};

enum class MouseButton : uint8_t
{
    Left,
    Middle,
    Right
};

const char *keyName(KeyCode k);
// what the key types on a us layout, or 0 for a key that types nothing
char keyChar(KeyCode k, bool shift);

// a digit key's value, or -1
inline int keyDigit(KeyCode k)
{
    if (k < KeyCode::Digit0 || k > KeyCode::Digit9)
        return -1;
    return (int)k - (int)KeyCode::Digit0;
}

// which keys are down, so platforms can report repeats and release everything on focus loss
class KeyTracker
{
  public:
    // returns true when the key was already down, which makes this press a repeat
    bool press(KeyCode k)
    {
        bool was = down_[(size_t)k];
        down_[(size_t)k] = true;
        return was;
    }
    // returns true when the key was down
    bool release(KeyCode k)
    {
        bool was = down_[(size_t)k];
        down_[(size_t)k] = false;
        return was;
    }
    bool isDown(KeyCode k) const { return down_[(size_t)k]; }
    template <typename Fn> void releaseAll(Fn &&fn)
    {
        for (size_t i = 1; i < down_.size(); ++i)
            if (down_[i]) {
                down_[i] = false;
                fn((KeyCode)i);
            }
    }

  private:
    std::array<bool, (size_t)KeyCode::Count> down_{};
};

} // namespace deh

#endif // DEH_CORE_KEYS_H
