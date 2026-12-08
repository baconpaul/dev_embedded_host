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

#include "poll_main_loop.h"

#include <clap/ext/posix-fd-support.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace deh
{

PollMainLoop::PollMainLoop() : mainThread_(std::this_thread::get_id())
{
#ifndef _WIN32
    int p[2];
    if (pipe(p) == 0) {
        wakeRead_ = p[0];
        wakeWrite_ = p[1];
        for (int fd : p) {
            fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
            fcntl(fd, F_SETFD, FD_CLOEXEC);
        }
    }
#endif
}

PollMainLoop::~PollMainLoop()
{
#ifndef _WIN32
    if (wakeRead_ >= 0)
        close(wakeRead_);
    if (wakeWrite_ >= 0)
        close(wakeWrite_);
#endif
}

MainLoop::TimerId PollMainLoop::addTimer(uint32_t periodMs, std::function<void()> fn)
{
    auto id = nextTimer_++;
    periodMs = std::max(periodMs, 1u);
    timers_[id] = {periodMs, Clock::now() + std::chrono::milliseconds(periodMs), std::move(fn)};
    return id;
}

void PollMainLoop::removeTimer(TimerId id)
{
    timers_.erase(id);
}

bool PollMainLoop::addFd(int fd, uint32_t flags, FdCallback fn)
{
#ifdef _WIN32
    // nothing to poll them with; the host does not offer posix-fd-support here
    return false;
#else
    if (fd < 0 || fds_.count(fd))
        return false;
    fds_[fd] = {flags, std::move(fn)};
    return true;
#endif
}

bool PollMainLoop::modifyFd(int fd, uint32_t flags)
{
    auto it = fds_.find(fd);
    if (it == fds_.end())
        return false;
    it->second.flags = flags;
    // the plugin may have reopened it under the same number
    it->second.invalid = false;
    return true;
}

bool PollMainLoop::removeFd(int fd)
{
    return fds_.erase(fd) > 0;
}

void PollMainLoop::post(std::function<void()> fn)
{
    {
        std::lock_guard<std::mutex> g(postedLock_);
        posted_.push_back(std::move(fn));
    }
    wake();
}

void PollMainLoop::wake()
{
#ifdef _WIN32
    {
        std::lock_guard<std::mutex> g(postedLock_);
        woken_ = true;
    }
    wakeCv_.notify_one();
#else
    if (wakeWrite_ < 0)
        return;
    char c = 1;
    [[maybe_unused]] auto r = write(wakeWrite_, &c, 1);
#endif
}

void PollMainLoop::run()
{
    quit_ = false;
    while (!quit_)
        iterate(-1);
}

void PollMainLoop::quit()
{
    quit_ = true;
    wake();
}

bool PollMainLoop::isMainThread() const
{
    return std::this_thread::get_id() == mainThread_;
}

void PollMainLoop::runPosted()
{
    std::vector<std::function<void()>> work;
    {
        std::lock_guard<std::mutex> g(postedLock_);
        work.swap(posted_);
    }
    for (auto &fn : work)
        fn();
}

int PollMainLoop::runTimers()
{
    auto now = Clock::now();
    std::vector<TimerId> due;
    for (auto &[id, t] : timers_)
        if (t.next <= now)
            due.push_back(id);
    // a callback may add or remove timers, so look each one up again
    for (auto id : due) {
        auto it = timers_.find(id);
        if (it == timers_.end())
            continue;
        auto &t = it->second;
        t.next += std::chrono::milliseconds(t.periodMs);
        // a stalled loop skips the ticks it missed rather than running them back to back
        if (t.next <= now)
            t.next = now + std::chrono::milliseconds(t.periodMs);
        auto fn = it->second.fn;
        fn();
    }
    if (timers_.empty())
        return -1;
    auto next = Clock::time_point::max();
    for (auto &[id, t] : timers_)
        next = std::min(next, t.next);
    // rounded up, as waking early only spins until the timer is due
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(next - Clock::now()).count();
    return (int)std::clamp<long long>((us + 999) / 1000, 0, 1000);
}

void PollMainLoop::iterate(int maxWaitMs)
{
    runPosted();
    int wait = runTimers();
    if (quit_)
        return;
    if (maxWaitMs >= 0)
        wait = wait < 0 ? maxWaitMs : std::min(wait, maxWaitMs);
    {
        std::lock_guard<std::mutex> g(postedLock_);
        if (!posted_.empty())
            wait = 0;
    }
    if (beforeWait_ && beforeWait_())
        wait = 0;
    if (quit_)
        return;

#ifdef _WIN32
    std::unique_lock<std::mutex> l(postedLock_);
    auto ready = [this] { return woken_ || !posted_.empty(); };
    if (wait < 0)
        wakeCv_.wait(l, ready);
    else
        wakeCv_.wait_for(l, std::chrono::milliseconds(wait), ready);
    woken_ = false;
#else
    std::vector<pollfd> pfds;
    if (wakeRead_ >= 0)
        pfds.push_back({wakeRead_, POLLIN, 0});
    for (auto &[fd, f] : fds_) {
        if (f.invalid)
            continue;
        short ev = 0;
        if (f.flags & CLAP_POSIX_FD_READ)
            ev |= POLLIN;
        if (f.flags & CLAP_POSIX_FD_WRITE)
            ev |= POLLOUT;
        pfds.push_back({fd, ev, 0});
    }
    int n = poll(pfds.data(), (nfds_t)pfds.size(), wait);
    if (n <= 0)
        return;
    for (auto &p : pfds) {
        if (!p.revents)
            continue;
        if (p.fd == wakeRead_) {
            char buf[64];
            while (read(wakeRead_, buf, sizeof(buf)) > 0) {
            }
            continue;
        }
        auto it = fds_.find(p.fd);
        if (it == fds_.end())
            continue;
        uint32_t flags = 0;
        if (p.revents & POLLIN)
            flags |= CLAP_POSIX_FD_READ;
        if (p.revents & POLLOUT)
            flags |= CLAP_POSIX_FD_WRITE;
        if (p.revents & (POLLERR | POLLHUP | POLLNVAL))
            flags |= CLAP_POSIX_FD_ERROR;
        // a closed fd reports POLLNVAL on every pass, so tell its owner once
        if (p.revents & POLLNVAL) {
            std::fprintf(stderr, "[host] fd %d was closed while registered; no longer polling it\n",
                         p.fd);
            it->second.invalid = true;
        }
        auto fn = it->second.fn;
        fn(flags);
    }
#endif
}

} // namespace deh
