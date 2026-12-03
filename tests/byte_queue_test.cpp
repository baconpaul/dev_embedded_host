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

#include "core/embedded/byte_queue.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

using deh::embedded::SpscByteQueue;
using deh::embedded::TripleBuffer;

namespace
{
std::vector<uint8_t> record(uint32_t seq, uint32_t size)
{
    std::vector<uint8_t> r(size);
    for (uint32_t i = 0; i < size; ++i)
        r[i] = (uint8_t)(seq * 31 + i);
    return r;
}

template <size_t N> bool push(SpscByteQueue<N> &q, uint32_t seq, uint32_t size)
{
    auto r = record(seq, size);
    return q.push(r.data(), size);
}

template <size_t N> bool popIs(SpscByteQueue<N> &q, uint32_t seq, uint32_t size)
{
    std::vector<uint8_t> out;
    return q.pop(out) && out == record(seq, size);
}
} // namespace

TEST_CASE("byte queue keeps mixed size records in order")
{
    SpscByteQueue<256> q;
    std::vector<uint8_t> out;
    REQUIRE(q.empty());
    REQUIRE_FALSE(q.pop(out));
    uint32_t sizes[] = {1, 7, 8, 9, 23, 40, 3};
    for (uint32_t i = 0; i < 7; ++i)
        REQUIRE(push(q, i, sizes[i]));
    REQUIRE_FALSE(q.empty());
    for (uint32_t i = 0; i < 7; ++i)
        REQUIRE(popIs(q, i, sizes[i]));
    REQUIRE(q.empty());
    REQUIRE_FALSE(q.pop(out));
}

TEST_CASE("byte queue takes a record of exactly maxRecord and refuses a larger one")
{
    using Q = SpscByteQueue<256>;
    Q q;
    // maxRecord counts the 8 byte header
    constexpr uint32_t biggest = (uint32_t)Q::maxRecord() - 8;
    REQUIRE_FALSE(push(q, 0, biggest + 1));
    REQUIRE(q.empty());
    for (uint32_t i = 0; i < 4; ++i)
        REQUIRE(push(q, i, biggest));
    // the ring is full now
    REQUIRE_FALSE(push(q, 9, 1));
    REQUIRE(popIs(q, 0, biggest));
    REQUIRE(push(q, 4, biggest));
    for (uint32_t i = 1; i < 5; ++i)
        REQUIRE(popIs(q, i, biggest));
    REQUIRE(q.empty());
}

TEST_CASE("byte queue skips the ring's tail with a wrap marker")
{
    SpscByteQueue<256> q;
    // five 48 byte records leave 16 bytes before the end
    for (uint32_t i = 0; i < 5; ++i)
        REQUIRE(push(q, i, 40));
    REQUIRE(popIs(q, 0, 40));
    // 64 bytes are free, but a 56 byte record after the 16 byte skip is not
    REQUIRE_FALSE(push(q, 99, 48));
    // a 48 byte record fits exactly once the tail is skipped
    REQUIRE(push(q, 5, 40));
    REQUIRE_FALSE(push(q, 99, 1));
    for (uint32_t i = 1; i < 6; ++i)
        REQUIRE(popIs(q, i, 40));
    REQUIRE(q.empty());

    // and with the tail only one header long
    q.clear();
    for (uint32_t i = 0; i < 4; ++i)
        REQUIRE(push(q, i, 56));
    for (uint32_t i = 0; i < 4; ++i)
        REQUIRE(popIs(q, i, 56));
    REQUIRE(push(q, 10, 56));
    REQUIRE(push(q, 11, 56));
    REQUIRE(push(q, 12, 56));
    REQUIRE(push(q, 13, 48));
    REQUIRE(popIs(q, 10, 56));
    REQUIRE(push(q, 14, 1));
    REQUIRE(push(q, 15, 40));
    for (uint32_t i : {11, 12})
        REQUIRE(popIs(q, i, 56));
    REQUIRE(popIs(q, 13, 48));
    REQUIRE(popIs(q, 14, 1));
    REQUIRE(popIs(q, 15, 40));
    REQUIRE(q.empty());
}

TEST_CASE("byte queue wraps many times with every record size")
{
    SpscByteQueue<128> q;
    constexpr uint32_t biggest = (uint32_t)SpscByteQueue<128>::maxRecord() - 8;
    uint32_t pushed = 0, popped = 0;
    for (uint32_t round = 0; round < 2000; ++round) {
        while (push(q, pushed, 1 + pushed % biggest))
            ++pushed;
        uint32_t take = 1 + round % 3;
        for (uint32_t i = 0; i < take && popped < pushed; ++i, ++popped)
            REQUIRE(popIs(q, popped, 1 + popped % biggest));
    }
    while (popped < pushed) {
        REQUIRE(popIs(q, popped, 1 + popped % biggest));
        ++popped;
    }
    REQUIRE(q.empty());
    REQUIRE(pushed > 2000);
}

TEST_CASE("byte queue across two threads loses and corrupts nothing")
{
    constexpr uint32_t kCount = 100000;
    using Q = SpscByteQueue<1024>;
    constexpr uint32_t biggest = (uint32_t)Q::maxRecord() - 8;
    Q q;
    auto sizeOf = [](uint32_t i) { return 1 + (i * 7919u) % biggest; };
    std::thread producer([&] {
        for (uint32_t i = 0; i < kCount;)
            if (push(q, i, sizeOf(i)))
                ++i;
    });
    uint32_t expected = 0;
    bool intact = true;
    std::vector<uint8_t> out;
    while (expected < kCount) {
        if (q.pop(out)) {
            intact = intact && out == record(expected, sizeOf(expected));
            ++expected;
        }
    }
    producer.join();
    REQUIRE(intact);
    REQUIRE(q.empty());
}

TEST_CASE("triple buffer reads the latest published value")
{
    TripleBuffer<int> b;
    CHECK(b.read() == 0);
    b.back() = 1;
    b.publish();
    CHECK(b.read() == 1);
    CHECK(b.read() == 1);
    b.back() = 2;
    b.publish();
    b.back() = 3;
    b.publish();
    CHECK(b.read() == 3);
    // writing the back buffer never touches what the reader holds
    const int &held = b.read();
    b.back() = 4;
    CHECK(held == 3);
    b.publish();
    CHECK(held == 3);
    CHECK(b.read() == 4);
}

TEST_CASE("triple buffer across two threads gives whole values, never older ones")
{
    struct Pair
    {
        uint64_t a{0}, b{0};
    };
    constexpr uint64_t kLast = 200000;
    TripleBuffer<Pair> buf;
    std::atomic<bool> done{false};
    std::thread writer([&] {
        for (uint64_t i = 1; i <= kLast; ++i) {
            buf.back() = {i, ~i};
            buf.publish();
        }
        done = true;
    });
    uint64_t last = 0;
    bool whole = true, ordered = true;
    for (;;) {
        bool finished = done.load();
        auto v = buf.read();
        if (v.a != 0)
            whole = whole && v.b == ~v.a;
        ordered = ordered && v.a >= last;
        last = v.a;
        if (finished)
            break;
    }
    writer.join();
    REQUIRE(whole);
    REQUIRE(ordered);
    CHECK(buf.read().a == kLast);
}
