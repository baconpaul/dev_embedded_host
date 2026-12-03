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

} // namespace deh
