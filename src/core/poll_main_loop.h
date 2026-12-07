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

#ifndef DEH_CORE_POLL_MAIN_LOOP_H
#define DEH_CORE_POLL_MAIN_LOOP_H

#include "platform.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace deh
{

// a poll() based main loop for headless runs and for platforms without their own loop; on
// windows it has no fds and waits on a condition variable instead
class PollMainLoop : public MainLoop
{
  public:
    PollMainLoop();
    ~PollMainLoop() override;

    TimerId addTimer(uint32_t periodMs, std::function<void()> fn) override;
    void removeTimer(TimerId id) override;

    bool addFd(int fd, uint32_t flags, FdCallback fn) override;
    bool modifyFd(int fd, uint32_t flags) override;
    bool removeFd(int fd) override;

    void post(std::function<void()> fn) override;

    void run() override;
    void quit() override;
    bool isMainThread() const override;

    // one pass: posted work, due timers, then fds for at most maxWaitMs
    void iterate(int maxWaitMs);

    // runs just before each poll; returning true means it did work, so poll does not block
    void setBeforeWait(std::function<bool()> fn) { beforeWait_ = std::move(fn); }

  private:
    using Clock = std::chrono::steady_clock;
    struct Timer
    {
        uint32_t periodMs;
        Clock::time_point next;
        std::function<void()> fn;
    };
    struct Fd
    {
        uint32_t flags;
        FdCallback fn;
        bool invalid{false};
    };

    void wake();
    void runPosted();
    int runTimers();

    std::thread::id mainThread_;
    std::map<TimerId, Timer> timers_;
    std::map<int, Fd> fds_;
    TimerId nextTimer_{1};
    bool quit_{false};
    int wakeRead_{-1}, wakeWrite_{-1};
#ifdef _WIN32
    // under postedLock_
    bool woken_{false};
    std::condition_variable wakeCv_;
#endif
    std::mutex postedLock_;
    std::vector<std::function<void()>> posted_;
    std::function<bool()> beforeWait_;
};

} // namespace deh

#endif // DEH_CORE_POLL_MAIN_LOOP_H
