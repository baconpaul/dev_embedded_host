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

#include "keys.h"

namespace deh
{

const char *keyName(KeyCode k)
{
    static constexpr const char *names[] = {
        "unknown",   "left",       "right",       "up",  "down", "return", "escape", "space", "tab",
        "backspace", "left shift", "right shift", "a",   "b",    "c",      "d",      "e",     "f",
        "g",         "h",          "i",           "j",   "k",    "l",      "m",      "n",     "o",
        "p",         "q",          "r",           "s",   "t",    "u",      "v",      "w",     "x",
        "y",         "z",          "0",           "1",   "2",    "3",      "4",      "5",     "6",
        "7",         "8",          "9",           "[",   "]",    "\\",     ",",      ".",     "/",
        "-",         "=",          "f1",          "f2",  "f3",   "f4",     "f5",     "f6",    "f7",
        "f8",        "f9",         "f10",         "f11", "f12"};
    static_assert(sizeof(names) / sizeof(names[0]) == (size_t)KeyCode::Count);
    return k < KeyCode::Count ? names[(size_t)k] : "unknown";
}

char keyChar(KeyCode k, bool shift)
{
    if (k >= KeyCode::A && k <= KeyCode::Z)
        return (char)((shift ? 'A' : 'a') + ((int)k - (int)KeyCode::A));
    if (int d = keyDigit(k); d >= 0)
        return shift ? ")!@#$%^&*("[d] : (char)('0' + d);
    switch (k) {
    case KeyCode::Space:
        return ' ';
    case KeyCode::LeftBracket:
        return shift ? '{' : '[';
    case KeyCode::RightBracket:
        return shift ? '}' : ']';
    case KeyCode::Backslash:
        return shift ? '|' : '\\';
    case KeyCode::Comma:
        return shift ? '<' : ',';
    case KeyCode::Period:
        return shift ? '>' : '.';
    case KeyCode::Slash:
        return shift ? '?' : '/';
    case KeyCode::Minus:
        return shift ? '_' : '-';
    case KeyCode::Equal:
        return shift ? '+' : '=';
    default:
        return 0;
    }
}

} // namespace deh
