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

#include "core/event_list.h"

#include <catch2/catch_test_macros.hpp>

using namespace deh;

namespace
{
clap_event_param_value_t param(uint32_t time, clap_id id)
{
    clap_event_param_value_t e{};
    e.header.size = sizeof(e);
    e.header.time = time;
    e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    e.header.type = CLAP_EVENT_PARAM_VALUE;
    e.param_id = id;
    return e;
}
} // namespace

TEST_CASE("input event list keeps events in time order, stable within a time")
{
    InputEventList l;
    auto a = param(10, 1), b = param(0, 2), c = param(10, 3), d = param(5, 4);
    REQUIRE(l.push(&a.header));
    REQUIRE(l.push(&b.header));
    REQUIRE(l.push(&c.header));
    REQUIRE(l.push(&d.header));

    auto *in = l.clap();
    REQUIRE(in->size(in) == 4);
    clap_id order[4];
    for (uint32_t i = 0; i < 4; ++i)
        order[i] = reinterpret_cast<const clap_event_param_value_t *>(in->get(in, i))->param_id;
    REQUIRE(order[0] == 2);
    REQUIRE(order[1] == 4);
    REQUIRE(order[2] == 1);
    REQUIRE(order[3] == 3);
    REQUIRE(in->get(in, 4) == nullptr);

    l.clear();
    REQUIRE(in->size(in) == 0);
}

TEST_CASE("input event list rejects oversized events and fills up")
{
    InputEventList l;
    struct Big
    {
        clap_event_header_t h;
        char pad[256];
    } big{};
    big.h.size = sizeof(big);
    REQUIRE_FALSE(l.push(&big.h));

    auto e = param(0, 1);
    for (uint32_t i = 0; i < InputEventList::kCapacity; ++i) {
        REQUIRE_FALSE(l.full());
        REQUIRE(l.push(&e.header));
    }
    REQUIRE(l.full());
    REQUIRE_FALSE(l.push(&e.header));
    l.clear();
    REQUIRE_FALSE(l.full());
}

TEST_CASE("output event list hands events to its sink")
{
    int seen = 0;
    OutputEventList out(
        [](void *ctx, const clap_event_header_t *ev) {
            ++*static_cast<int *>(ctx);
            return ev->type == CLAP_EVENT_PARAM_VALUE;
        },
        &seen);
    auto e = param(0, 9);
    REQUIRE(out.clap()->try_push(out.clap(), &e.header));
    REQUIRE(seen == 1);
}
