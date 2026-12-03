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

#ifndef DEH_CANVAS_UTF8_H
#define DEH_CANVAS_UTF8_H

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace deh
{

constexpr uint32_t kReplacementChar = 0xfffd;

// the code point at i, which moves past it; U+FFFD for each maximal invalid subsequence
inline uint32_t utf8Next(std::string_view s, size_t &i)
{
    auto c = (unsigned char)s[i++];
    if (c < 0x80)
        return c;
    int need;
    uint32_t cp;
    // the first continuation byte's range rules out overlongs, surrogates and > U+10FFFF
    unsigned char lo = 0x80, hi = 0xbf;
    if (c >= 0xc2 && c <= 0xdf) {
        need = 1;
        cp = c & 0x1fu;
    } else if (c >= 0xe0 && c <= 0xef) {
        need = 2;
        cp = c & 0x0fu;
        if (c == 0xe0)
            lo = 0xa0;
        else if (c == 0xed)
            hi = 0x9f;
    } else if (c >= 0xf0 && c <= 0xf4) {
        need = 3;
        cp = c & 0x07u;
        if (c == 0xf0)
            lo = 0x90;
        else if (c == 0xf4)
            hi = 0x8f;
    } else {
        return kReplacementChar;
    }
    for (; need > 0; --need) {
        if (i >= s.size())
            return kReplacementChar;
        auto cc = (unsigned char)s[i];
        // the bad byte starts the next sequence
        if (cc < lo || cc > hi)
            return kReplacementChar;
        lo = 0x80;
        hi = 0xbf;
        cp = (cp << 6) | (cc & 0x3fu);
        ++i;
    }
    return cp;
}

template <typename F> void forEachCodepoint(std::string_view s, F &&f)
{
    size_t i = 0;
    while (i < s.size())
        f(utf8Next(s, i));
}

} // namespace deh

#endif // DEH_CANVAS_UTF8_H
