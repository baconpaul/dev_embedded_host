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

#ifndef DEH_CORE_UTIL_H
#define DEH_CORE_UTIL_H

#include <cctype>
#include <chrono>
#include <string>
#include <thread>

namespace deh
{

inline std::string lower(std::string s)
{
    for (auto &ch : s)
        ch = (char)std::tolower((unsigned char)ch);
    return s;
}

// how long the main thread waits for the audio thread to act on a request
inline constexpr std::chrono::milliseconds kAudioThreadWait{500};

// polls every millisecond; false if done never came true within limit
template <typename Done>
bool waitUntil(Done &&done, std::chrono::milliseconds limit = kAudioThreadWait)
{
    auto until = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= until)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

} // namespace deh

#endif // DEH_CORE_UTIL_H
