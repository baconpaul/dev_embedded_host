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

#ifndef DEH_CORE_EMBEDDED_EMBEDDED_HOST_INTERNAL_H
#define DEH_CORE_EMBEDDED_EMBEDDED_HOST_INTERNAL_H

// shared by the embedded_*.cpp files which together implement EmbeddedHost
#include "embedded_host.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <vector>

namespace deh::embedded
{

inline constexpr uint8_t kProcess = CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS;
inline constexpr uint8_t kMain = CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD;
inline constexpr uint32_t kRouteBits = kProcess | kMain;
// pixels per character when the host draws text on a graphic display
inline constexpr uint32_t kTextCell = 16;
inline constexpr clap_color_t kOff{0, 0, 0, 0};

struct EmbeddedHost::Display
{
    clap_id id{CLAP_INVALID_ID};
    size_t index{0};
    uint32_t nativeWidth{0}, nativeHeight{0};
    std::atomic<bool> claimed{false};
    std::atomic<bool> requested{false};
    bool offered{false};
    bool visible{false};
    bool renderAfterVisible{false};
    std::string preferredApi;
    uint32_t width{0}, height{0}, strideWords{0};
    // guard, rows of strideWords, guard
    std::vector<uint32_t> target;
    std::vector<uint32_t> presented;
    uint64_t frames{0};
    uint32_t age{0};
};

struct EmbeddedHost::PluginCall
{
    EmbeddedHost &h;
    explicit PluginCall(EmbeddedHost &host) : h(host)
    {
        if (h.callDepth_++ > 0)
            h.problem(h.diag_.reentrantCalls, "host called the plugin from inside another call");
    }
    ~PluginCall() { --h.callDepth_; }
    PluginCall(const PluginCall &) = delete;
    PluginCall &operator=(const PluginCall &) = delete;
};

template <typename Fn> void EmbeddedHost::notify(Fn &&fn)
{
    auto copy = listeners_;
    for (auto *l : copy)
        if (std::find(listeners_.begin(), listeners_.end(), l) != listeners_.end())
            fn(l);
}

} // namespace deh::embedded

#endif // DEH_CORE_EMBEDDED_EMBEDDED_HOST_INTERNAL_H
