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

#ifndef DEH_CORE_EMBEDDED_BYTE_QUEUE_H
#define DEH_CORE_EMBEDDED_BYTE_QUEUE_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace deh::embedded
{

// single producer single consumer ring of variable sized records, wait-free on both ends
template <size_t N> class SpscByteQueue
{
    static_assert(N >= 64 && (N & (N - 1)) == 0, "capacity must be a power of two");
    static constexpr uint32_t kWrap = UINT32_MAX;
    static constexpr size_t kHeader = 8;

    static size_t padded(size_t n) { return (n + 7) & ~size_t(7); }

  public:
    // the largest record push takes
    static constexpr size_t maxRecord() { return N / 4; }

    bool push(const void *data, uint32_t size)
    {
        size_t need = kHeader + padded(size);
        if (need > maxRecord())
            return false;
        size_t h = head_.load(std::memory_order_relaxed);
        size_t t = tail_.load(std::memory_order_acquire);
        size_t at = h & (N - 1);
        size_t tillEnd = N - at;
        size_t skip = tillEnd < need ? tillEnd : 0;
        if ((h - t) + skip + need > N)
            return false;
        if (skip) {
            std::memcpy(&buf_[at], &kWrap, 4);
            h += skip;
            at = 0;
        }
        std::memcpy(&buf_[at], &size, 4);
        std::memcpy(&buf_[at + kHeader], data, size);
        head_.store(h + need, std::memory_order_release);
        return true;
    }

    // the next record into out, resized to fit; false when empty
    bool pop(std::vector<uint8_t> &out)
    {
        size_t t = tail_.load(std::memory_order_relaxed);
        if (t == head_.load(std::memory_order_acquire))
            return false;
        size_t at = t & (N - 1);
        uint32_t size;
        std::memcpy(&size, &buf_[at], 4);
        if (size == kWrap) {
            t += N - at;
            at = 0;
            std::memcpy(&size, &buf_[at], 4);
        }
        out.resize(size);
        std::memcpy(out.data(), &buf_[at + kHeader], size);
        tail_.store(t + kHeader + padded(size), std::memory_order_release);
        return true;
    }

    bool empty() const
    {
        return tail_.load(std::memory_order_acquire) == head_.load(std::memory_order_acquire);
    }

    // only while neither end is in use
    void clear()
    {
        head_.store(0);
        tail_.store(0);
    }

  private:
    alignas(8) std::array<uint8_t, N> buf_{};
    alignas(64) std::atomic<size_t> head_{0};
    alignas(64) std::atomic<size_t> tail_{0};
};

// one writer publishes whole values, one reader takes the latest; wait-free
template <typename T> class TripleBuffer
{
    static constexpr int kFresh = 4;

  public:
    T &back() { return bufs_[back_]; }
    // [writer]
    void publish()
    {
        int prev = middle_.exchange(back_ | kFresh, std::memory_order_acq_rel);
        back_ = prev & 3;
    }
    // [reader] the latest published value
    const T &read()
    {
        if (middle_.load(std::memory_order_acquire) & kFresh) {
            int prev = middle_.exchange(front_, std::memory_order_acq_rel);
            front_ = prev & 3;
        }
        return bufs_[front_];
    }

  private:
    std::array<T, 3> bufs_{};
    int back_{0};
    int front_{1};
    std::atomic<int> middle_{2};
};

} // namespace deh::embedded

#endif // DEH_CORE_EMBEDDED_BYTE_QUEUE_H
