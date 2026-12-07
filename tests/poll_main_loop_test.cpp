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

#include "core/poll_main_loop.h"

#include <clap/ext/posix-fd-support.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>
#ifndef _WIN32
#include <unistd.h>
#endif

using namespace deh;

TEST_CASE("poll loop runs timers until quit")
{
    PollMainLoop loop;
    int ticks = 0;
    MainLoop::TimerId id = 0;
    id = loop.addTimer(1, [&] {
        if (++ticks == 3) {
            loop.removeTimer(id);
            loop.quit();
        }
    });
    loop.run();
    REQUIRE(ticks == 3);
}

TEST_CASE("poll loop runs work posted from another thread on its own thread")
{
    PollMainLoop loop;
    bool ranOnMain = false;
    std::thread t([&] {
        loop.post([&] {
            ranOnMain = loop.isMainThread();
            loop.quit();
        });
    });
    loop.run();
    t.join();
    REQUIRE(ranOnMain);
}

TEST_CASE("poll loop runs the before wait hook and does not block when it did work")
{
    PollMainLoop loop;
    int calls = 0;
    loop.setBeforeWait([&] {
        ++calls;
        return calls < 3;
    });
    auto start = std::chrono::steady_clock::now();
    loop.iterate(1000);
    loop.iterate(1000);
    REQUIRE(calls == 2);
    REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(500));
    loop.addTimer(5, [&] { loop.quit(); });
    loop.run();
    REQUIRE(calls >= 3);
}

#ifdef _WIN32
TEST_CASE("poll loop refuses fds on windows")
{
    PollMainLoop loop;
    REQUIRE_FALSE(loop.addFd(0, CLAP_POSIX_FD_READ, [](uint32_t) {}));
    REQUIRE_FALSE(loop.modifyFd(0, CLAP_POSIX_FD_READ));
    REQUIRE_FALSE(loop.removeFd(0));
}
#else
TEST_CASE("poll loop reports readable fds")
{
    PollMainLoop loop;
    int p[2];
    REQUIRE(pipe(p) == 0);
    uint32_t got = 0;
    REQUIRE(loop.addFd(p[0], CLAP_POSIX_FD_READ, [&](uint32_t flags) {
        got = flags;
        char c;
        [[maybe_unused]] auto r = read(p[0], &c, 1);
        loop.quit();
    }));
    REQUIRE_FALSE(loop.addFd(p[0], CLAP_POSIX_FD_READ, [](uint32_t) {}));
    char c = 'x';
    REQUIRE(write(p[1], &c, 1) == 1);
    loop.run();
    REQUIRE((got & CLAP_POSIX_FD_READ));
    REQUIRE(loop.removeFd(p[0]));
    REQUIRE_FALSE(loop.removeFd(p[0]));
    close(p[0]);
    close(p[1]);
}

#endif

TEST_CASE("poll loop timers keep their schedule rather than drifting by the wake latency")
{
    using namespace std::chrono;
    PollMainLoop loop;
    int ticks = 0;
    loop.addTimer(100, [&] { ++ticks; });
    auto start = steady_clock::now();
    std::this_thread::sleep_until(start + milliseconds(130));
    loop.iterate(0);
    REQUIRE(ticks == 1);
    // a loaded machine can oversleep past the next tick, which is rescheduled from then
    if (steady_clock::now() >= start + milliseconds(190))
        SKIP("overslept the first tick");
    // due at 200 ms; one scheduled from the late tick would be due at 230 ms
    std::this_thread::sleep_until(start + milliseconds(210));
    loop.iterate(0);
    REQUIRE(ticks == 2);
}

TEST_CASE("poll loop waits until a timer is due rather than spinning just before it")
{
    PollMainLoop loop;
    bool fired = false;
    loop.addTimer(3, [&] { fired = true; });
    int passes = 0;
    while (!fired && passes < 1000) {
        loop.iterate(1000);
        ++passes;
    }
    REQUIRE(fired);
    REQUIRE(passes <= 3);
}

#ifndef _WIN32
TEST_CASE("poll loop reports a closed but registered fd once, then stops polling it")
{
    PollMainLoop loop;
    int p[2];
    REQUIRE(pipe(p) == 0);
    int errors = 0, calls = 0;
    REQUIRE(loop.addFd(p[0], CLAP_POSIX_FD_READ, [&](uint32_t flags) {
        ++calls;
        if (flags & CLAP_POSIX_FD_ERROR)
            ++errors;
    }));
    close(p[0]);
    close(p[1]);
    for (int i = 0; i < 5; ++i)
        loop.iterate(0);
    REQUIRE(calls == 1);
    REQUIRE(errors == 1);
    REQUIRE(loop.removeFd(p[0]));
}
#endif
