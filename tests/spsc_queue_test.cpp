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

#include "core/spsc_queue.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <thread>

using deh::SpscQueue;

TEST_CASE("spsc queue keeps order and reports empty")
{
    SpscQueue<int, 8> q;
    REQUIRE(q.empty());
    int v = -1;
    REQUIRE_FALSE(q.pop(v));
    for (int i = 0; i < 5; ++i)
        REQUIRE(q.push(i));
    REQUIRE_FALSE(q.empty());
    for (int i = 0; i < 5; ++i) {
        REQUIRE(q.pop(v));
        REQUIRE(v == i);
    }
    REQUIRE(q.empty());
}

TEST_CASE("spsc queue holds capacity items then refuses")
{
    SpscQueue<int, 4> q;
    REQUIRE(q.capacity() == 3);
    REQUIRE(q.push(1));
    REQUIRE(q.push(2));
    REQUIRE(q.push(3));
    REQUIRE_FALSE(q.push(4));
    int v;
    REQUIRE(q.pop(v));
    REQUIRE(v == 1);
    REQUIRE(q.push(4));
    REQUIRE(q.pop(v));
    REQUIRE(v == 2);
    REQUIRE(q.pop(v));
    REQUIRE(v == 3);
    REQUIRE(q.pop(v));
    REQUIRE(v == 4);
    REQUIRE_FALSE(q.pop(v));
}

TEST_CASE("spsc queue wraps many times")
{
    SpscQueue<uint32_t, 4> q;
    uint32_t v;
    for (uint32_t i = 0; i < 1000; ++i) {
        REQUIRE(q.push(i));
        REQUIRE(q.pop(v));
        REQUIRE(v == i);
    }
}

TEST_CASE("spsc queue across two threads loses and reorders nothing")
{
    constexpr uint32_t kCount = 200000;
    SpscQueue<uint32_t, 64> q;
    std::thread producer([&] {
        for (uint32_t i = 0; i < kCount;)
            if (q.push(i))
                ++i;
    });
    uint32_t expected = 0;
    bool ordered = true;
    while (expected < kCount) {
        uint32_t v;
        if (q.pop(v)) {
            ordered = ordered && v == expected;
            ++expected;
        }
    }
    producer.join();
    REQUIRE(ordered);
    REQUIRE(q.empty());
}
