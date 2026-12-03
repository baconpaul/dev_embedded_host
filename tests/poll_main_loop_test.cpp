#include "core/poll_main_loop.h"

#include <clap/ext/posix-fd-support.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <thread>
#include <unistd.h>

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
