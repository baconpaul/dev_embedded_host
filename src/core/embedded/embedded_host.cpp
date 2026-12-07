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

#include "embedded_host_internal.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#if defined(__APPLE__)
#include <mach/mach_time.h>
#elif defined(_WIN32)
#include <windows.h>
#else
#include <time.h>
#endif

namespace deh::embedded
{

static_assert(sizeof(InputEvent) <= sizeof(ClapEventStorage),
              "embedded input events must fit the process event list");

namespace
{
constexpr uint32_t kTickMs = 17;
constexpr uint32_t kMaxProblems = 64;
constexpr uint32_t kMaxLogged = 20;
// in the clock word: frozen, with the time it froze at below, or about to freeze
constexpr uint64_t kFrozen = 1ull << 63;
constexpr uint64_t kFreezing = 1ull << 62;
constexpr uint64_t kClockBits = kFreezing - 1;
// host default for an output the plugin leaves alone
constexpr clap_color_t kHostStatus{60, 255, 255, 255};

#if defined(__APPLE__)
mach_timebase_info_data_t timebase()
{
    mach_timebase_info_data_t t{};
    mach_timebase_info(&t);
    return t;
}
#endif

uint64_t rawNs()
{
#if defined(__APPLE__)
    static const mach_timebase_info_data_t tb = timebase();
    uint64_t t = mach_absolute_time();
    if (tb.numer == tb.denom)
        return t;
    return (uint64_t)((unsigned __int128)t * tb.numer / tb.denom);
#elif defined(_WIN32)
    static const uint64_t freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return (uint64_t)f.QuadPart;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    // split so the multiply cannot overflow
    uint64_t t = (uint64_t)c.QuadPart;
    return t / freq * 1000000000ull + t % freq * 1000000000ull / freq;
#else
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

uint8_t defaultInputRoute(uint16_t type)
{
    switch (type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON:
    case CLAP_EMBEDDED_HARDWARE_EVENT_SWITCH:
    case CLAP_EMBEDDED_HARDWARE_EVENT_VALUE:
    case CLAP_EMBEDDED_HARDWARE_EVENT_DELTA:
    case CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH:
        return kProcess;
    default:
        return 0;
    }
}

void setTimestamp(InputEvent &ev, uint64_t ns)
{
    switch (ev.header.type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON:
        ev.button.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_SWITCH:
        ev.switch_.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_VALUE:
        ev.value.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_DELTA:
        ev.delta.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH:
        ev.touch.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_AXIS:
    case CLAP_EMBEDDED_HARDWARE_EVENT_MOTION:
        ev.axis.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH_POINT:
        ev.touchPoint.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_RESET:
        ev.reset.timestamp_ns = ns;
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS:
        ev.focus.timestamp_ns = ns;
        break;
    default:
        break;
    }
}

bool touchCapable(const clap_embedded_hardware_element_info_t &e)
{
    return e.kind == CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP ||
           (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_TOUCH_SENSE);
}
} // namespace

EmbeddedHost::EmbeddedHost(MainLoop &loop, Device device)
    : loop_(loop), device_(std::move(device)), inputs_(device_),
      mainIn_(std::make_unique<InputEventList>())
{
    // init the timebase off the audio thread
    rawNs();
    for (size_t i = 0; i < device_.elements.size(); ++i) {
        auto *dd = device_.display(i);
        if (device_.elements[i].kind != CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY || !dd ||
            dd->display_kind != CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC)
            continue;
        auto d = std::make_unique<Display>();
        d->id = device_.elements[i].id;
        d->index = i;
        d->nativeWidth = dd->width;
        d->nativeHeight = dd->height;
        displays_.push_back(std::move(d));
    }
    resetState();
}

EmbeddedHost::~EmbeddedHost()
{
    if (tickTimer_)
        loop_.removeTimer(tickTimer_);
}

EmbeddedHost *EmbeddedHost::from(const clap_host_t *h)
{
    return embeddedHostOf(h);
}

void EmbeddedHost::resetState()
{
    plugin_ = nullptr;
    ext_ = nullptr;
    queried_ = initReturned_ = delivering_ = false;
    startPending_ = routingPending_ = quitPending_ = false;
    suspended_ = resuming_ = menuOpen_ = false;
    // a plugin destroyed while asleep leaves the clock frozen
    uint64_t word = clock_.load(std::memory_order_relaxed);
    if (word & kFrozen)
        clock_.store(rawClock() - (word & kClockBits), std::memory_order_seq_cst);
    size_t n = device_.elements.size();
    inRoute_.assign(n, InRoute{});
    outRoute_.assign(n, OutRoute{});
    owned_.assign(n, 0);
    focused_.assign(device_.panels.size(), 1);
    taken_.assign(device_.panels.size(), 0);
    audioEnabled_ = false;
    audioResetPending_ = false;
    overflowed_ = false;
    AudioItem stale;
    while (toAudio_.pop(stale)) {
    }
    fromAudio_.clear();
    pendingMain_.clear();
    mainRequested_ = false;
    pixels_.assign(n, {});
    rumble_.assign(n, {});
    text_.assign(n, {});
    for (size_t i = 0; i < n; ++i) {
        auto &e = device_.elements[i];
        if (hasPixels(e.kind))
            pixels_[i].assign(device_.pixelCount(i), kOff);
        if (auto *dd = device_.display(i)) {
            bool graphic = dd->display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
            text_[i].assign(graphic ? dd->height / kTextCell : dd->height, "");
        }
    }
    for (auto &d : displays_) {
        d->claimed = false;
        d->requested = false;
        d->offered = d->visible = d->renderAfterVisible = false;
        d->preferredApi.clear();
        d->width = d->height = d->strideWords = 0;
        d->target.clear();
        d->presented.clear();
        d->frames = 0;
        d->age = 0;
    }
    if (tickTimer_) {
        loop_.removeTimer(tickTimer_);
        tickTimer_ = 0;
    }
    diag_ = {};
    logged_ = 0;
    offMain_ = 0;
    for (auto &o : offMainBy_) {
        o.name = nullptr;
        o.count = 0;
        o.reported = 0;
    }
    badFrameRequests_ = 0;
    earlyRequests_ = 0;
    audioRefused_ = 0;
    audioResets_ = 0;
    audioEvents_ = 0;
    mainResets_ = mainEvents_ = 0;
    reportedBadFrames_ = reportedRefused_ = 0;
    outputsDirty_ = true;
    checkCapacity();
    publishSnapshot();
}

void EmbeddedHost::checkCapacity()
{
    size_t states = 0;
    for (auto &e : device_.elements)
        for (auto t : inputEventTypes(e))
            states += t != CLAP_EMBEDDED_HARDWARE_EVENT_DELTA &&
                      t != CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH_POINT;
    if (states > kMaxReplay)
        problem(diag_.hostLimits,
                "the device has %zu input states, more than the %zu a RESET on process() replays",
                states, kMaxReplay);
    if (device_.panels.size() > kMaxPanels)
        problem(diag_.hostLimits,
                "the device has %zu panels, more than the %zu whose focus process() is told",
                device_.panels.size(), kMaxPanels);
}

bool EmbeddedHost::checkMain(const char *what)
{
    if (loop_.isMainThread())
        return true;
    offMain_.fetch_add(1, std::memory_order_relaxed);
    for (auto &o : offMainBy_) {
        const char *name = o.name.load(std::memory_order_acquire);
        if (!name && o.name.compare_exchange_strong(name, what, std::memory_order_acq_rel))
            name = what;
        if (name == what || !std::strcmp(name, what)) {
            o.count.fetch_add(1, std::memory_order_relaxed);
            break;
        }
    }
    return false;
}

void EmbeddedHost::problem(uint32_t &counter, const char *fmt, ...)
{
    ++counter;
    char buf[320];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (diag_.problems.size() < kMaxProblems)
        diag_.problems.emplace_back(buf);
    if (logProblems_ && logged_ < kMaxLogged) {
        ++logged_;
        std::fprintf(stderr, "[embedded] %s%s\n", buf,
                     logged_ == kMaxLogged ? " (further problems not logged)" : "");
    }
}

void EmbeddedHost::addListener(Listener *l)
{
    if (l && std::find(listeners_.begin(), listeners_.end(), l) == listeners_.end())
        listeners_.push_back(l);
}

void EmbeddedHost::removeListener(Listener *l)
{
    listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), l), listeners_.end());
}

uint64_t EmbeddedHost::nowNs() const
{
    // a live read while freezing could pass the frozen time; main is only between two stores
    for (;;) {
        uint64_t c = clock_.load(std::memory_order_seq_cst);
        if (c & kFrozen)
            return c & kClockBits;
        if (c & kFreezing)
            continue;
        uint64_t raw = rawClock();
        if (clock_.load(std::memory_order_seq_cst) == c)
            return raw - c;
    }
}

uint64_t EmbeddedHost::rawClock() const
{
    return testClock_ ? testClock_() : rawNs();
}

void EmbeddedHost::schedulePump()
{
    if (postScheduled_)
        return;
    postScheduled_ = true;
    std::weak_ptr<int> alive = alive_;
    loop_.post([this, alive] {
        if (alive.lock())
            idle();
    });
}

void EmbeddedHost::beforeCreate()
{
    resetState();
}

void EmbeddedHost::afterInit(const clap_plugin_t *plugin)
{
    plugin_ = plugin;
    initReturned_ = true;
    ext_ = static_cast<const clap_plugin_embedded_hardware_t *>(
        plugin->get_extension(plugin, CLAP_EXT_EMBEDDED_HARDWARE));
    if (ext_) {
        const char *missing = !ext_->input_routing               ? "input_routing"
                              : !ext_->output_routing            ? "output_routing"
                              : !ext_->process_main_thread       ? "process_main_thread"
                              : !ext_->hardware_changed          ? "hardware_changed"
                              : !ext_->display_get_preferred_api ? "display_get_preferred_api"
                              : !ext_->display_open              ? "display_open"
                              : !ext_->display_set_visible       ? "display_set_visible"
                              : !ext_->display_render            ? "display_render"
                              : !ext_->display_close             ? "display_close"
                              : !ext_->suspend                   ? "suspend"
                              : !ext_->resume                    ? "resume"
                                                                 : nullptr;
        if (missing) {
            problem(diag_.incompleteExtension,
                    "clap_plugin_embedded_hardware.%s is null; the plugin side is ignored",
                    missing);
            ext_ = nullptr;
        }
    }
    if (queried_)
        startDelivery();
}

void EmbeddedHost::beforeDestroy()
{
    if (!plugin_)
        return;
    if (delivering_)
        closeDisplays();
    audioEnabled_ = false;
    delivering_ = false;
    if (tickTimer_) {
        loop_.removeTimer(tickTimer_);
        tickTimer_ = 0;
    }
    for (size_t i = 0; i < rumble_.size(); ++i)
        rumble_[i] = {};
    plugin_ = nullptr;
    ext_ = nullptr;
    notify([](Listener *l) { l->outputsChanged(); });
}

void EmbeddedHost::suspendBegin()
{
    if (!checkMain("suspend") || suspended_)
        return;
    if (delivering_ && ext_) {
        PluginCall c(*this);
        ext_->suspend(plugin_);
    }
    suspended_ = true;
    // nothing reaches the main thread while asleep; the RESET after resume replays the state
    pendingMain_.clear();
}

void EmbeddedHost::suspendEnd()
{
    if (!checkMain("suspendEnd") || !suspended_)
        return;
    setDisplaysVisible(false);
    stopRumble();
    uint64_t word = clock_.load(std::memory_order_relaxed);
    if (!(word & kFrozen)) {
        // announced first, so no reader can see a time past the one it freezes at
        clock_.store(kFreezing | word, std::memory_order_seq_cst);
        clock_.store(kFrozen | (rawClock() - word), std::memory_order_seq_cst);
    }
    notify([](Listener *l) { l->outputsChanged(); });
}

void EmbeddedHost::resumeBegin()
{
    if (!checkMain("resume") || !suspended_)
        return;
    uint64_t word = clock_.load(std::memory_order_relaxed);
    if (word & kFrozen)
        clock_.store(rawClock() - (word & kClockBits), std::memory_order_seq_cst);
    if (delivering_ && ext_) {
        PluginCall c(*this);
        ext_->resume(plugin_);
    }
    suspended_ = false;
    resuming_ = true;
    outputsDirty_ = true;
}

void EmbeddedHost::resumeEnd()
{
    if (!checkMain("resumeEnd") || !resuming_)
        return;
    resuming_ = false;
    if (delivering_) {
        // the audio thread gets its reset when processing restarts
        if (ext_)
            queueReset(Thread::Main, CLAP_INVALID_ID, true);
        publishSnapshot();
        setDisplaysVisible(shown_);
    }
    schedulePump();
}

void EmbeddedHost::startDelivery()
{
    startPending_ = false;
    if (delivering_ || !plugin_ || !initReturned_ || !queried_)
        return;
    askRouting();
}

void EmbeddedHost::askRouting()
{
    bool first = !delivering_;
    if (!plugin_) {
        ++diag_.routingBeforeOptIn;
        return;
    }
    size_t n = device_.elements.size();
    std::vector<InRoute> in(n, InRoute{});
    std::vector<OutRoute> out(n, OutRoute{});
    for (size_t i = 0; i < n; ++i) {
        auto &e = device_.elements[i];
        for (auto t : inputEventTypes(e)) {
            uint32_t r = defaultInputRoute(t);
            if (ext_) {
                PluginCall c(*this);
                r = ext_->input_routing(plugin_, e.id, t);
            }
            if (r & ~kRouteBits) {
                problem(diag_.routingBadFlags,
                        "input_routing(%u %s, %s) returned 0x%x, outside the two route bits", e.id,
                        kindName(e.kind), eventTypeName(t), r);
                r &= kRouteBits;
            }
            in[i][t] = (uint8_t)r;
        }
        for (auto t : outputEventTypes(e)) {
            uint32_t r = kRouteBits;
            if (ext_) {
                PluginCall c(*this);
                r = ext_->output_routing(plugin_, e.id, t);
            }
            if (r & ~kRouteBits) {
                problem(diag_.routingBadFlags,
                        "output_routing(%u %s, %s) returned 0x%x, outside the two route bits", e.id,
                        kindName(e.kind), eventTypeName(t), r);
                r &= kRouteBits;
            }
            out[i][(size_t)(t - CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS)] = (uint8_t)r;
        }
    }

    // a thread which gains a route resets too, so a button held now is pressed before released
    bool changedProcess = false, changedMain = false;
    for (size_t i = 0; i < n; ++i) {
        for (size_t t = 0; t < in[i].size(); ++t) {
            uint8_t changed = first ? 0 : (uint8_t)(inRoute_[i][t] ^ in[i][t]);
            changedProcess |= (changed & kProcess) != 0;
            changedMain |= (changed & kMain) != 0;
        }
        bool was = !first && ownsIndex(i);
        // without the plugin side an output is handed over by its first event, not here
        bool now = ext_ ? out[i][0] || out[i][1] || out[i][2] : was;
        // taken: dark until the plugin sends; given back: the host's own again
        if (now != was)
            clearOutputs(i);
        owned_[i] = now ? 1 : 0;
    }
    inRoute_ = std::move(in);
    outRoute_ = std::move(out);
    outputsDirty_ = true;

    if (first) {
        delivering_ = true;
        std::fill(focused_.begin(), focused_.end(), 1);
        for (size_t p = 0; p < device_.panels.size(); ++p)
            if (taken_[p])
                focused_[p] = 0;
        audioEnabled_.store(true, std::memory_order_release);
        queueReset(Thread::Process, CLAP_INVALID_ID, true);
        if (ext_)
            queueReset(Thread::Main, CLAP_INVALID_ID, true);
        publishSnapshot();
        offerDisplays();
        std::weak_ptr<int> alive = alive_;
        tickTimer_ = loop_.addTimer(kTickMs, [this, alive] {
            if (alive.lock())
                tick();
        });
        return;
    }
    if (changedProcess)
        queueReset(Thread::Process, CLAP_INVALID_ID, true);
    if (changedMain && ext_)
        queueReset(Thread::Main, CLAP_INVALID_ID, true);
    publishSnapshot();
}

InputEvent EmbeddedHost::stamp(uint16_t type, uint32_t size, bool live) const
{
    InputEvent ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.header.size = size;
    ev.header.time = 0;
    ev.header.space_id = kSpaceId;
    ev.header.type = type;
    ev.header.flags = live ? CLAP_EVENT_IS_LIVE : 0;
    return ev;
}

void EmbeddedHost::toAudio(const InputEvent &ev)
{
    if (!delivering_) {
        ++diag_.eventsBeforeOptIn;
        return;
    }
    AudioItem item;
    item.seq = ++seq_;
    item.ev = ev;
    // the reset waits for the snapshot holding this event's state, see publishSnapshot
    if (!toAudio_.push(item))
        overflowed_ = true;
    snapshotDirty_ = true;
}

void EmbeddedHost::queueReset(Thread t, clap_id panel, bool withReplay)
{
    auto emit = [this, t](const InputEvent &ev) {
        if (t == Thread::Process) {
            toAudio(ev);
            return;
        }
        if (!delivering_) {
            ++diag_.eventsBeforeOptIn;
            return;
        }
        pendingMain_.push_back(ev);
    };
    auto r = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_RESET, sizeof(clap_embedded_hardware_event_reset_t),
                   false);
    r.reset.panel_id = panel;
    r.reset.timestamp_ns = nowNs();
    emit(r);
    if (withReplay)
        replay(t, panel, r.reset.timestamp_ns, emit);
    for (size_t p = 0; p < device_.panels.size(); ++p) {
        auto id = device_.panels[p].id;
        if ((panel == CLAP_INVALID_ID || panel == id) && !focused_[p])
            queueFocus(t, id, false);
    }
}

void EmbeddedHost::queueFocus(Thread t, clap_id panel, bool focused)
{
    auto f = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS, sizeof(clap_embedded_hardware_event_focus_t),
                   false);
    f.focus.panel_id = panel;
    f.focus.focused = focused ? 1 : 0;
    f.focus.timestamp_ns = nowNs();
    if (t == Thread::Process)
        toAudio(f);
    else if (delivering_)
        pendingMain_.push_back(f);
}

void EmbeddedHost::replay(Thread t, clap_id panel, uint64_t now,
                          const std::function<void(const InputEvent &)> &emit) const
{
    uint8_t bit = t == Thread::Process ? kProcess : kMain;
    for (size_t i = 0; i < device_.elements.size(); ++i) {
        auto &e = device_.elements[i];
        if (!isInputKind(e.kind) || (panel != CLAP_INVALID_ID && e.panel_id != panel))
            continue;
        int p = device_.panelIndex(e.panel_id);
        if (p >= 0 && taken_[(size_t)p])
            continue;
        auto &s = inputs_.at(i);
        auto &route = inRoute_[i];
        // what a RESET replays: whatever is away from rest, and every absolute position
        auto replay = [&](uint16_t type, bool away) {
            InputEvent ev;
            if (away && (route[type] & bit) && stateEvent(i, type, now, ev))
                emit(ev);
        };
        switch (e.kind) {
        case CLAP_EMBEDDED_HARDWARE_KIND_BUTTON:
            replay(CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON, s.pressed != 0);
            replay(CLAP_EMBEDDED_HARDWARE_EVENT_VALUE,
                   (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_ANALOG) ||
                       ((e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_PRESSURE) && s.pressed));
            break;
        case CLAP_EMBEDDED_HARDWARE_KIND_SWITCH:
            replay(CLAP_EMBEDDED_HARDWARE_EVENT_SWITCH, true);
            break;
        case CLAP_EMBEDDED_HARDWARE_KIND_POT:
        case CLAP_EMBEDDED_HARDWARE_KIND_FADER:
        case CLAP_EMBEDDED_HARDWARE_KIND_PEDAL:
        case CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP:
            replay(CLAP_EMBEDDED_HARDWARE_EVENT_VALUE, true);
            break;
        case CLAP_EMBEDDED_HARDWARE_KIND_STICK:
            replay(CLAP_EMBEDDED_HARDWARE_EVENT_AXIS,
                   s.axes[0] != 0 || s.axes[1] != 0 || s.axes[2] != 0);
            break;
        default:
            break;
        }
        if (touchCapable(e))
            replay(CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH, s.touched != 0);
    }
}

bool EmbeddedHost::stateEvent(size_t index, uint16_t type, uint64_t now, InputEvent &ev) const
{
    if (index >= device_.elements.size())
        return false;
    auto &e = device_.elements[index];
    if (!isInputKind(e.kind))
        return false;
    auto types = inputEventTypes(e);
    if (std::find(types.begin(), types.end(), type) == types.end())
        return false;
    auto &s = inputs_.at(index);
    switch (type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON:
        ev = stamp(type, sizeof(clap_embedded_hardware_event_button_t), false);
        ev.button.element_id = e.id;
        ev.button.pressed = s.pressed ? 1 : 0;
        ev.button.velocity = 1.0;
        ev.button.timestamp_ns = now;
        return true;
    case CLAP_EMBEDDED_HARDWARE_EVENT_SWITCH:
        ev = stamp(type, sizeof(clap_embedded_hardware_event_switch_t), false);
        ev.switch_.element_id = e.id;
        ev.switch_.selected_index = s.position;
        ev.switch_.timestamp_ns = now;
        return true;
    case CLAP_EMBEDDED_HARDWARE_EVENT_VALUE:
        ev = stamp(type, sizeof(clap_embedded_hardware_event_value_t), false);
        ev.value.element_id = e.id;
        ev.value.value = s.value;
        ev.value.timestamp_ns = now;
        return true;
    case CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH:
        ev = stamp(type, sizeof(clap_embedded_hardware_event_touch_t), false);
        ev.touch.element_id = e.id;
        ev.touch.touched = s.touched ? 1 : 0;
        ev.touch.timestamp_ns = now;
        return true;
    case CLAP_EMBEDDED_HARDWARE_EVENT_AXIS:
    case CLAP_EMBEDDED_HARDWARE_EVENT_MOTION:
        ev = stamp(type, sizeof(clap_embedded_hardware_event_axis_t), false);
        ev.axis.element_id = e.id;
        ev.axis.axis_count = device_.axisCount(index);
        std::copy_n(s.axes, 3, ev.axis.values);
        ev.axis.timestamp_ns = now;
        return true;
    default:
        // DELTA and TOUCH_POINT have no single state
        return false;
    }
}

void EmbeddedHost::publishSnapshot()
{
    auto &s = snapshot_.back();
    s.seq = seq_;
    s.count = 0;
    // the audio thread stamps these with its RESET's time
    if (delivering_)
        replay(Thread::Process, CLAP_INVALID_ID, 0, [&s](const InputEvent &ev) {
            if (s.count < kMaxReplay)
                s.events[s.count++] = ev;
        });
    s.unfocusedCount = 0;
    for (size_t p = 0; p < device_.panels.size(); ++p)
        if (delivering_ && !focused_[p] && s.unfocusedCount < kMaxPanels)
            s.unfocused[s.unfocusedCount++] = device_.panels[p].id;
    snapshot_.publish();
    snapshotDirty_ = false;
    if (overflowed_) {
        overflowed_ = false;
        audioResetPending_.store(true, std::memory_order_release);
    }
}

void EmbeddedHost::deliver(int index, const InputEvent &ev)
{
    if (!delivering_ || suspended_)
        return;
    auto &e = device_.elements[(size_t)index];
    int p = device_.panelIndex(e.panel_id);
    if (p >= 0 && taken_[(size_t)p])
        return;
    uint8_t r = inRoute_[(size_t)index][ev.header.type];
    if (r & kProcess)
        toAudio(ev);
    if ((r & kMain) && ext_)
        pendingMain_.push_back(ev);
}

void EmbeddedHost::finishInput()
{
    if (snapshotDirty_)
        publishSnapshot();
    schedulePump();
}

void EmbeddedHost::audioBlockStart(InputEventList &in, bool firstAfterStart)
{
    if (!audioEnabled_.load(std::memory_order_acquire))
        return;
    bool reset = audioResetPending_.exchange(false, std::memory_order_acq_rel) || firstAfterStart;
    uint64_t cutoff = 0;
    if (reset) {
        const auto &snap = snapshot_.read();
        if (in.size() + 1 + snap.count + snap.unfocusedCount > InputEventList::kCapacity) {
            // no room for the whole reset this block; the queue waits behind it
            audioResetPending_.store(true, std::memory_order_release);
            return;
        }
        cutoff = snap.seq;
        uint64_t now = nowNs();
        auto r = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_RESET,
                       sizeof(clap_embedded_hardware_event_reset_t), false);
        r.reset.panel_id = CLAP_INVALID_ID;
        r.reset.timestamp_ns = now;
        in.push(&r.header);
        for (uint32_t k = 0; k < snap.count; ++k) {
            auto ev = snap.events[k];
            setTimestamp(ev, now);
            in.push(&ev.header);
        }
        for (uint32_t k = 0; k < snap.unfocusedCount; ++k) {
            auto f = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS,
                           sizeof(clap_embedded_hardware_event_focus_t), false);
            f.focus.panel_id = snap.unfocused[k];
            f.focus.focused = 0;
            f.focus.timestamp_ns = now;
            in.push(&f.header);
        }
        audioResets_.fetch_add(1, std::memory_order_relaxed);
    }
    // what does not fit stays queued for the next block, so no release or RESET is lost
    AudioItem item;
    while (in.size() < InputEventList::kCapacity && toAudio_.pop(item)) {
        if (item.seq <= cutoff)
            continue;
        if (!in.push(&item.ev.header)) {
            audioResetPending_.store(true, std::memory_order_release);
            break;
        }
        if (item.ev.header.type == CLAP_EMBEDDED_HARDWARE_EVENT_RESET)
            audioResets_.fetch_add(1, std::memory_order_relaxed);
        else
            audioEvents_.fetch_add(1, std::memory_order_relaxed);
    }
}

void EmbeddedHost::deliverMain()
{
    // a request made while asleep is answered after resume
    if (suspended_) {
        pendingMain_.clear();
        return;
    }
    bool requested = mainRequested_.exchange(false, std::memory_order_acq_rel);
    if (!ext_ || !delivering_) {
        if (requested && plugin_)
            earlyRequests_.fetch_add(1, std::memory_order_relaxed);
        pendingMain_.clear();
        return;
    }
    if (pendingMain_.empty() && !requested)
        return;
    // taken whole so anything queued during the call waits for the next one
    std::vector<InputEvent> events;
    events.swap(pendingMain_);
    size_t at = 0;
    do {
        mainIn_->clear();
        while (at < events.size() && mainIn_->size() < InputEventList::kCapacity) {
            if (events[at].header.type == CLAP_EMBEDDED_HARDWARE_EVENT_RESET)
                ++mainResets_;
            else
                ++mainEvents_;
            mainIn_->push(&events[at++].header);
        }
        OutputEventList out(
            [](void *ctx, const clap_event_header_t *ev) {
                return static_cast<EmbeddedHost *>(ctx)->validateOutput(ev, Thread::Main);
            },
            this);
        ++diag_.mainThreadCalls;
        PluginCall c(*this);
        ext_->process_main_thread(plugin_, mainIn_->clap(), out.clap());
    } while (at < events.size());
}

void EmbeddedHost::syncCounters() const
{
    diag_.offMainThread = offMain_.load(std::memory_order_relaxed);
    diag_.badFrameRequests = badFrameRequests_.load(std::memory_order_relaxed);
    diag_.requestsBeforeDelivery = earlyRequests_.load(std::memory_order_relaxed);
    diag_.refusedOutputs = audioRefused_.load(std::memory_order_relaxed);
}

const Diagnostics &EmbeddedHost::diagnostics() const
{
    syncCounters();
    return diag_;
}

void EmbeddedHost::idle()
{
    postScheduled_ = false;
    if (!loop_.isMainThread())
        return;
    if (startPending_)
        startDelivery();
    if (routingPending_ && delivering_) {
        routingPending_ = false;
        askRouting();
    }
    // counted on threads which cannot log, reported here
    syncCounters();
    uint32_t unused = 0;
    for (auto &o : offMainBy_) {
        const char *name = o.name.load(std::memory_order_acquire);
        if (!name)
            continue;
        uint32_t count = o.count.load(std::memory_order_relaxed);
        if (count > o.reported)
            problem(unused, "%s called from another thread %u times; it is [main-thread]", name,
                    count - o.reported);
        o.reported = count;
    }
    if (diag_.badFrameRequests > reportedBadFrames_)
        problem(unused, "%u display_request_frame calls for a display the plugin has not opened",
                diag_.badFrameRequests - reportedBadFrames_);
    if (diag_.refusedOutputs > reportedRefused_)
        problem(unused, "%u output events from process() refused: too large or the queue was full",
                diag_.refusedOutputs - reportedRefused_);
    reportedBadFrames_ = diag_.badFrameRequests;
    reportedRefused_ = diag_.refusedOutputs;
    while (fromAudio_.pop(popped_))
        if (popped_.size() >= sizeof(clap_event_header_t))
            validateOutput(reinterpret_cast<const clap_event_header_t *>(popped_.data()),
                           Thread::Process);
    deliverMain();
    if (snapshotDirty_)
        publishSnapshot();
    if (quitPending_) {
        quitPending_ = false;
        auto reason = quitReason_;
        notify([&reason](Listener *l) { l->quitRequested(reason); });
    }
    if (outputsDirty_) {
        outputsDirty_ = false;
        notify([](Listener *l) { l->outputsChanged(); });
    }
}

void EmbeddedHost::inputChanged(size_t index, uint16_t type, double velocity)
{
    InputEvent ev;
    if (!stateEvent(index, type, nowNs(), ev))
        return;
    ev.header.flags = CLAP_EVENT_IS_LIVE;
    if (type == CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON)
        ev.button.velocity = velocity;
    deliver((int)index, ev);
    snapshotDirty_ = true;
    finishInput();
}

bool EmbeddedHost::press(clap_id element, bool down, double velocity)
{
    int i = device_.elementIndex(element);
    if (i < 0 || device_.elements[(size_t)i].kind != CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
        return false;
    auto &e = device_.elements[(size_t)i];
    auto &s = inputs_.at((size_t)i);
    if ((s.pressed != 0) == down)
        return true;
    s.pressed = down ? 1 : 0;
    bool hasVelocity = e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_VELOCITY;
    inputChanged((size_t)i, CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON,
                 down && hasVelocity ? std::clamp(velocity, 0.0, 1.0) : 1.0);
    return true;
}

bool EmbeddedHost::encoderDelta(clap_id element, int32_t steps)
{
    int i = device_.elementIndex(element);
    if (i < 0 || device_.elements[(size_t)i].kind != CLAP_EMBEDDED_HARDWARE_KIND_ENCODER)
        return false;
    if (steps == 0)
        return true;
    auto ev = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_DELTA,
                    sizeof(clap_embedded_hardware_event_delta_t), true);
    ev.delta.element_id = element;
    ev.delta.steps = steps;
    ev.delta.timestamp_ns = nowNs();
    deliver(i, ev);
    finishInput();
    return true;
}

bool EmbeddedHost::setValue(clap_id element, double value)
{
    int i = device_.elementIndex(element);
    if (i < 0)
        return false;
    auto &e = device_.elements[(size_t)i];
    bool analog =
        e.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON &&
        (e.flags & (CLAP_EMBEDDED_HARDWARE_FLAG_ANALOG | CLAP_EMBEDDED_HARDWARE_FLAG_PRESSURE));
    bool valued = e.kind == CLAP_EMBEDDED_HARDWARE_KIND_POT ||
                  e.kind == CLAP_EMBEDDED_HARDWARE_KIND_FADER ||
                  e.kind == CLAP_EMBEDDED_HARDWARE_KIND_PEDAL ||
                  e.kind == CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP;
    if (!analog && !valued)
        return false;
    value = std::clamp(value, 0.0, 1.0);
    auto &s = inputs_.at((size_t)i);
    if (s.value == value)
        return true;
    s.value = value;
    inputChanged((size_t)i, CLAP_EMBEDDED_HARDWARE_EVENT_VALUE);
    if (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_ANALOG) {
        // press at half travel, release a little below, so a shaky finger does not chatter
        if (!s.pressed && value >= 0.5)
            press(element, true);
        else if (s.pressed && value < 0.4)
            press(element, false);
    }
    return true;
}

bool EmbeddedHost::setAxes(clap_id element, double x, double y, double z)
{
    int i = device_.elementIndex(element);
    if (i < 0)
        return false;
    auto &e = device_.elements[(size_t)i];
    bool stick = e.kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK;
    if (!stick && e.kind != CLAP_EMBEDDED_HARDWARE_KIND_MOTION)
        return false;
    auto &s = inputs_.at((size_t)i);
    double v[3] = {x, y, device_.axisCount((size_t)i) > 2 ? z : 0.0};
    if (stick)
        for (auto &a : v)
            a = std::clamp(a, -1.0, 1.0);
    if (std::equal(v, v + 3, s.axes))
        return true;
    std::copy_n(v, 3, s.axes);
    inputChanged((size_t)i,
                 stick ? CLAP_EMBEDDED_HARDWARE_EVENT_AXIS : CLAP_EMBEDDED_HARDWARE_EVENT_MOTION);
    return true;
}

clap_id EmbeddedHost::menuPanel() const
{
    if (auto *m = device_.byRole(CLAP_EMBEDDED_HARDWARE_INPUT_MENU))
        return m->panel_id;
    return device_.panels.empty() ? CLAP_INVALID_ID : device_.panels[0].id;
}

void EmbeddedHost::menuOpen(bool open)
{
    if (open == menuOpen_)
        return;
    menuOpen_ = open;
    clap_id panel = menuPanel();
    int p = device_.panelIndex(panel);
    if (p < 0)
        return;
    taken_[(size_t)p] = open ? 1 : 0;
    focused_[(size_t)p] = open ? 0 : 1;
    if (delivering_ && !suspended_) {
        for (auto t : {Thread::Process, Thread::Main}) {
            if (t == Thread::Main && !ext_)
                continue;
            // taking: RESET then FOCUS 0; giving back: RESET, the state, FOCUS 1
            queueReset(t, panel, !open);
            if (!open)
                queueFocus(t, panel, true);
        }
    }
    if (open) {
        // a rumble cut short by focus loss stays stopped
        for (size_t i = 0; i < rumble_.size(); ++i)
            if (device_.elements[i].panel_id == panel && rumble_[i].intensity > 0) {
                rumble_[i] = {};
                outputsDirty_ = true;
            }
    }
    publishSnapshot();
    notify([panel, open](Listener *l) { l->focusChanged(panel, !open); });
    schedulePump();
}

const InputState *EmbeddedHost::inputState(clap_id element) const
{
    int i = device_.elementIndex(element);
    if (i < 0 || !isInputKind(device_.elements[(size_t)i].kind))
        return nullptr;
    return &inputs_.at((size_t)i);
}

bool EmbeddedHost::panelFocused(clap_id panel) const
{
    int p = device_.panelIndex(panel);
    return p >= 0 && focused_[(size_t)p];
}

uint32_t EmbeddedHost::inputRouting(clap_id element, uint16_t type) const
{
    int i = device_.elementIndex(element);
    if (i < 0 || !delivering_ || type >= 8)
        return 0;
    return inRoute_[(size_t)i][type];
}

uint32_t EmbeddedHost::outputRouting(clap_id element, uint16_t type) const
{
    int i = device_.elementIndex(element);
    if (i < 0 || !delivering_ || type < CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS ||
        type > CLAP_EMBEDDED_HARDWARE_EVENT_TEXT)
        return 0;
    return outRoute_[(size_t)i][(size_t)(type - CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS)];
}

bool EmbeddedHost::pluginOwns(clap_id element) const
{
    int i = device_.elementIndex(element);
    return i >= 0 && ownsIndex((size_t)i);
}

bool EmbeddedHost::shownPixels(clap_id element, std::vector<clap_color_t> &out) const
{
    int i = device_.elementIndex(element);
    if (i < 0 || !hasPixels(device_.elements[(size_t)i].kind))
        return false;
    auto &e = device_.elements[(size_t)i];
    auto n = device_.pixelCount((size_t)i);
    out.assign(n, kOff);
    if (ownsIndex((size_t)i)) {
        if (!suspended_)
            out = pixels_[(size_t)i];
    } else if (e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STATUS) {
        out.assign(n, kHostStatus);
    }
    return true;
}

double EmbeddedHost::rumbleIntensity(clap_id element) const
{
    int i = device_.elementIndex(element);
    if (i < 0)
        return 0;
    auto &r = rumble_[(size_t)i];
    return r.intensity > 0 && nowNs() < r.until ? r.intensity : 0.0;
}

std::vector<std::string> EmbeddedHost::textLines(clap_id display) const
{
    int i = device_.elementIndex(display);
    auto *d = displayFor(display);
    if (i < 0 || !ownsIndex((size_t)i) || (d && d->claimed))
        return {};
    return text_[(size_t)i];
}

uint32_t EmbeddedHost::resetsSent(Thread t) const
{
    return t == Thread::Process ? audioResets_.load() : mainResets_;
}

uint32_t EmbeddedHost::eventsSent(Thread t) const
{
    return t == Thread::Process ? audioEvents_.load() : mainEvents_;
}

} // namespace deh::embedded
