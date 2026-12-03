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

#ifndef DEH_CORE_SPSC_QUEUE_H
#define DEH_CORE_SPSC_QUEUE_H

#include <array>
#include <atomic>
#include <cstddef>

namespace deh
{

// single producer single consumer ring, wait-free on both ends; holds N - 1 items
template <typename T, size_t N> class SpscQueue
{
    static_assert(N >= 2 && (N & (N - 1)) == 0, "capacity must be a power of two");

  public:
    bool push(const T &v)
    {
        auto h = head_.load(std::memory_order_relaxed);
        auto next = (h + 1) & (N - 1);
        if (next == tail_.load(std::memory_order_acquire))
            return false;
        buf_[h] = v;
        head_.store(next, std::memory_order_release);
        return true;
    }

    bool pop(T &v)
    {
        auto t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire))
            return false;
        v = buf_[t];
        tail_.store((t + 1) & (N - 1), std::memory_order_release);
        return true;
    }

    bool empty() const
    {
        return tail_.load(std::memory_order_acquire) == head_.load(std::memory_order_acquire);
    }

    static constexpr size_t capacity() { return N - 1; }

  private:
    std::array<T, N> buf_{};
    alignas(64) std::atomic<size_t> head_{0};
    alignas(64) std::atomic<size_t> tail_{0};
};

} // namespace deh

#endif // DEH_CORE_SPSC_QUEUE_H
