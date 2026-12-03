#include "embedded_host.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#if defined(__APPLE__)
#include <mach/mach_time.h>
#else
#include <time.h>
#endif

namespace deh::embedded
{

static_assert(sizeof(InputEvent) <= sizeof(ClapEventStorage),
              "embedded input events must fit the process event list");

namespace
{
constexpr uint8_t kProcess = CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS;
constexpr uint8_t kMain = CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD;
constexpr uint32_t kRouteBits = kProcess | kMain;
constexpr uint32_t kGuardWords = 256;
constexpr uint32_t kStridePadWords = 16;
constexpr uint32_t kGuardPattern = 0xa5c3e1f7;
constexpr uint64_t kMaxRumbleMs = 5000;
constexpr uint32_t kTextCell = 16;
constexpr uint32_t kDamageCapacity = 16;
constexpr double kRefreshHz = 60.0;
constexpr uint32_t kTickMs = 17;
constexpr uint32_t kMaxProblems = 64;
constexpr uint32_t kMaxLogged = 20;
// host default for an output the plugin leaves alone
constexpr clap_color_t kHostStatus{60, 255, 255, 255};
constexpr clap_color_t kOff{0, 0, 0, 0};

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

const char *threadName(Thread t)
{
    return t == Thread::Process ? "process" : "process_main_thread";
}

bool touchCapable(const clap_embedded_hardware_element_info_t &e)
{
    return e.kind == CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP ||
           (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_TOUCH_SENSE);
}
} // namespace

struct EmbeddedHost::Display
{
    clap_id id{CLAP_INVALID_ID};
    size_t index{0};
    uint32_t nativeWidth{0}, nativeHeight{0};
    std::atomic<bool> claimed{false};
    std::atomic<bool> requested{false};
    bool offered{false};
    bool visible{false};
    bool renderAfterVisible{false};
    std::string preferredApi;
    uint32_t width{0}, height{0}, strideWords{0};
    // guard, rows of strideWords, guard
    std::vector<uint32_t> target;
    std::vector<uint32_t> presented;
    uint64_t frames{0};
    uint32_t age{0};
};

struct EmbeddedHost::PluginCall
{
    EmbeddedHost &h;
    explicit PluginCall(EmbeddedHost &host) : h(host)
    {
        if (h.callDepth_++ > 0)
            h.problem(h.diag_.reentrantCalls, "host called the plugin from inside another call");
    }
    ~PluginCall() { --h.callDepth_; }
    PluginCall(const PluginCall &) = delete;
    PluginCall &operator=(const PluginCall &) = delete;
};

EmbeddedHost::EmbeddedHost(MainLoop &loop, Device device)
    : loop_(loop), device_(std::move(device)), inputs_(device_),
      mainIn_(std::make_unique<InputEventList>())
{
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
    suspended_ = menuOpen_ = false;
    size_t n = device_.elements.size();
    inRoute_.assign(n, InRoute{});
    outRoute_.assign(n, OutRoute{});
    focused_.assign(device_.panels.size(), 1);
    taken_.assign(device_.panels.size(), 0);
    audioEnabled_ = false;
    audioResetPending_ = false;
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
    badFrameRequests_ = 0;
    earlyRequests_ = 0;
    audioRefused_ = 0;
    audioResets_ = 0;
    audioEvents_ = 0;
    mainResets_ = mainEvents_ = 0;
    reportedOffMain_ = reportedBadFrames_ = reportedRefused_ = 0;
    outputsDirty_ = true;
    publishSnapshot();
}

const void *EmbeddedHost::extension(const char *id) const
{
    static const clap_host_event_registry_t registry = {&EmbeddedHost::hostQuerySpace};
    static const clap_host_embedded_hardware_t hardware = {
        &EmbeddedHost::hostCountDevices,        &EmbeddedHost::hostGetDevice,
        &EmbeddedHost::hostCountPanels,         &EmbeddedHost::hostGetPanel,
        &EmbeddedHost::hostCountElements,       &EmbeddedHost::hostGetElement,
        &EmbeddedHost::hostGetElementDetail,    &EmbeddedHost::hostGetInputState,
        &EmbeddedHost::hostRoutingChanged,      &EmbeddedHost::hostRequestProcessMainThread,
        &EmbeddedHost::hostGetTimeNs,           &EmbeddedHost::hostSetPixels,
        &EmbeddedHost::hostDisplayRequestFrame, &EmbeddedHost::hostRequestQuit,
        &EmbeddedHost::hostGetProperty,         &EmbeddedHost::hostDisplayIsApiSupported,
    };
    if (!id)
        return nullptr;
    if (!std::strcmp(id, CLAP_EXT_EVENT_REGISTRY))
        return &registry;
    if (!std::strcmp(id, CLAP_EXT_EMBEDDED_HARDWARE))
        return &hardware;
    return nullptr;
}

bool EmbeddedHost::checkMain(const char *what)
{
    if (loop_.isMainThread())
        return true;
    offMain_.fetch_add(1, std::memory_order_relaxed);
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

template <typename Fn> void EmbeddedHost::notify(Fn &&fn)
{
    auto copy = listeners_;
    for (auto *l : copy)
        if (std::find(listeners_.begin(), listeners_.end(), l) != listeners_.end())
            fn(l);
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
    auto &c = clock_[(size_t)clockSlot_.load(std::memory_order_acquire)];
    uint64_t raw = c.frozenAt ? c.frozenAt : rawNs();
    return raw - c.suspended;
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

// lifecycle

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
}

void EmbeddedHost::suspendEnd()
{
    setDisplaysVisible(false);
    stopRumble();
    int cur = clockSlot_.load();
    auto next = clock_[(size_t)cur];
    next.frozenAt = rawNs();
    clock_[(size_t)(1 - cur)] = next;
    clockSlot_.store(1 - cur, std::memory_order_release);
    outputsDirty_ = true;
    notify([](Listener *l) { l->outputsChanged(); });
    outputsDirty_ = false;
}

void EmbeddedHost::resumeBegin()
{
    if (!checkMain("resume") || !suspended_)
        return;
    int cur = clockSlot_.load();
    auto next = clock_[(size_t)cur];
    if (next.frozenAt) {
        next.suspended += rawNs() - next.frozenAt;
        next.frozenAt = 0;
    }
    clock_[(size_t)(1 - cur)] = next;
    clockSlot_.store(1 - cur, std::memory_order_release);
    if (delivering_ && ext_) {
        PluginCall c(*this);
        ext_->resume(plugin_);
    }
    suspended_ = false;
    outputsDirty_ = true;
}

void EmbeddedHost::resumeEnd()
{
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

    bool lostProcess = false, lostMain = false;
    for (size_t i = 0; i < n; ++i) {
        for (size_t t = 0; t < in[i].size(); ++t) {
            uint8_t gone = first ? 0 : (uint8_t)(inRoute_[i][t] & ~in[i][t]);
            lostProcess |= (gone & kProcess) != 0;
            lostMain |= (gone & kMain) != 0;
        }
        bool was = !first && ownsIndex(i);
        bool now = out[i][0] || out[i][1] || out[i][2];
        if (now && !was) {
            // the plugin's from now, dark until it sends
            std::fill(pixels_[i].begin(), pixels_[i].end(), kOff);
            rumble_[i] = {};
            std::fill(text_[i].begin(), text_[i].end(), std::string());
        } else if (was && !now) {
            outputsTakenBack(i);
        }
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
    if (lostProcess)
        queueReset(Thread::Process, CLAP_INVALID_ID, true);
    if (lostMain && ext_)
        queueReset(Thread::Main, CLAP_INVALID_ID, true);
    publishSnapshot();
}

void EmbeddedHost::outputsTakenBack(size_t index)
{
    std::fill(pixels_[index].begin(), pixels_[index].end(), kOff);
    rumble_[index] = {};
    std::fill(text_[index].begin(), text_[index].end(), std::string());
    outputsDirty_ = true;
}

void EmbeddedHost::stopRumble()
{
    for (auto &r : rumble_) {
        if (r.intensity > 0)
            outputsDirty_ = true;
        r = {};
    }
}

bool EmbeddedHost::ownsIndex(size_t index) const
{
    if (!delivering_ || index >= outRoute_.size())
        return false;
    auto &r = outRoute_[index];
    return r[0] || r[1] || r[2];
}

// displays

void EmbeddedHost::offerDisplays()
{
    if (!ext_)
        return;
    for (auto &dp : displays_) {
        auto &d = *dp;
        d.offered = true;
        const char *api = nullptr;
        bool hasApi;
        {
            PluginCall c(*this);
            hasApi = ext_->display_get_preferred_api(plugin_, d.id, &api);
        }
        if (hasApi && !api)
            problem(diag_.badPreferredApi,
                    "display_get_preferred_api(%u) returned true with a null api", d.id);
        else if (hasApi)
            d.preferredApi = api;

        // the plugin draws at the display's own size
        uint32_t w = d.nativeWidth, h = d.nativeHeight;
        clap_embedded_hardware_display_config_t config{};
        config.api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
        config.surface.ptr = nullptr;
        config.width = w;
        config.height = h;
        config.refresh_rate_hz = kRefreshHz;
        bool open;
        {
            PluginCall c(*this);
            open = ext_->display_open(plugin_, d.id, &config);
        }
        if (!open)
            continue;
        d.width = w;
        d.height = h;
        d.strideWords = w + kStridePadWords;
        d.target.assign(2 * kGuardWords + (size_t)d.strideWords * h, kGuardPattern);
        for (uint32_t y = 0; y < h; ++y)
            std::fill_n(d.target.begin() + kGuardWords + (size_t)y * d.strideWords, w, 0u);
        d.presented.assign((size_t)w * h, 0u);
        d.frames = 0;
        d.age = 0;
        d.claimed = true;
        d.visible = false;
    }
    if (!suspended_ && shown_)
        setDisplaysVisible(true);
}

void EmbeddedHost::setShown(bool shown)
{
    if (!checkMain("setShown") || shown == shown_)
        return;
    shown_ = shown;
    if (delivering_ && !suspended_)
        setDisplaysVisible(shown);
}

void EmbeddedHost::setDisplaysVisible(bool visible)
{
    for (auto &dp : displays_) {
        auto &d = *dp;
        if (!d.claimed || d.visible == visible || !ext_)
            continue;
        d.visible = visible;
        {
            PluginCall c(*this);
            ext_->display_set_visible(plugin_, d.id, visible);
        }
        d.renderAfterVisible = visible;
        d.requested = false;
    }
}

void EmbeddedHost::closeDisplays()
{
    for (auto &dp : displays_) {
        auto &d = *dp;
        if (!d.claimed || !ext_)
            continue;
        {
            PluginCall c(*this);
            ext_->display_close(plugin_, d.id);
        }
        d.claimed = false;
        d.visible = false;
    }
}

void EmbeddedHost::render(Display &d)
{
    clap_embedded_hardware_rect_t damage[kDamageCapacity + 1]{};
    clap_embedded_hardware_pixels_surface_t surface{};
    surface.data = d.target.data() + kGuardWords;
    surface.stride_bytes = d.strideWords * 4;
    surface.color_format = CLAP_EMBEDDED_HARDWARE_DISPLAY_COLOR_FORMAT_XRGB8888;
    surface.buffer_age = d.age;
    surface.damage_capacity = kDamageCapacity;
    surface.damage = damage;
    surface.damage_count = 0;
    clap_embedded_hardware_frame_t frame{};
    frame.api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
    frame.surface.pixels = &surface;
    frame.present_time_ns = nowNs() + (uint64_t)(1e9 / kRefreshHz);
    frame.width = d.width;
    frame.height = d.height;
    uint32_t result;
    {
        PluginCall c(*this);
        result = ext_->display_render(plugin_, d.id, &frame);
    }
    ++diag_.renders;

    uint32_t bad = 0;
    auto check = [&](size_t from, size_t count) {
        for (size_t k = from; k < from + count; ++k)
            if (d.target[k] != kGuardPattern) {
                ++bad;
                d.target[k] = kGuardPattern;
            }
    };
    check(0, kGuardWords);
    for (uint32_t y = 0; y < d.height; ++y)
        check(kGuardWords + (size_t)y * d.strideWords + d.width, kStridePadWords);
    check(kGuardWords + (size_t)d.strideWords * d.height, kGuardWords);
    if (bad)
        problem(diag_.guardViolations,
                "display_render(%u) wrote %u words outside its %ux%u surface (stride %u bytes)",
                d.id, bad, d.width, d.height, d.strideWords * 4);

    if (damage[kDamageCapacity].width || damage[kDamageCapacity].height)
        problem(diag_.guardViolations, "display_render(%u) wrote past damage_capacity %u", d.id,
                kDamageCapacity);

    if (result == CLAP_EMBEDDED_HARDWARE_RENDER_UNCHANGED) {
        ++diag_.rendersUnchanged;
        return;
    }
    if (result != CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED) {
        if (result != CLAP_EMBEDDED_HARDWARE_RENDER_FAILED)
            problem(diag_.badRenderResult, "display_render(%u) returned %u, not a render result",
                    d.id, result);
        ++diag_.rendersKept;
        d.age = 0;
        return;
    }

    // only the damage reaches the screen, as it would over a slow bus
    std::vector<clap_embedded_hardware_rect_t> rects;
    if (surface.damage_count > kDamageCapacity) {
        problem(diag_.badDamage, "display_render(%u) listed %u damage rects, capacity %u", d.id,
                surface.damage_count, kDamageCapacity);
    } else {
        for (uint32_t i = 0; i < surface.damage_count; ++i) {
            auto r = damage[i];
            if ((uint64_t)r.x + r.width > d.width || (uint64_t)r.y + r.height > d.height) {
                problem(diag_.badDamage,
                        "display_render(%u) damage %u,%u %ux%u is outside its %ux%u surface", d.id,
                        r.x, r.y, r.width, r.height, d.width, d.height);
                rects.clear();
                break;
            }
            rects.push_back(r);
        }
    }
    if (rects.empty())
        rects.push_back({0, 0, d.width, d.height});
    for (auto &r : rects)
        for (uint32_t y = r.y; y < r.y + r.height; ++y)
            std::copy_n(d.target.begin() + kGuardWords + (size_t)y * d.strideWords + r.x, r.width,
                        d.presented.begin() + (size_t)y * d.width + r.x);
    if (surface.damage_count)
        ++diag_.rendersDamaged;
    ++d.frames;
    d.age = 1;
    auto id = d.id;
    notify([id](Listener *l) { l->displayPresented(id); });
}

void EmbeddedHost::tick()
{
    if (!delivering_)
        return;
    if (!suspended_ && ext_) {
        for (auto &dp : displays_) {
            auto &d = *dp;
            if (!d.claimed || !d.visible)
                continue;
            bool want = d.renderAfterVisible;
            d.renderAfterVisible = false;
            if (d.requested.exchange(false, std::memory_order_acq_rel))
                want = true;
            if (want)
                render(d);
        }
    }
    auto now = nowNs();
    for (auto &r : rumble_)
        if (r.intensity > 0 && now >= r.until) {
            r = {};
            outputsDirty_ = true;
        }
    if (outputsDirty_) {
        outputsDirty_ = false;
        notify([](Listener *l) { l->outputsChanged(); });
    }
}

// input delivery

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
    if (!toAudio_.push(item))
        audioResetPending_.store(true, std::memory_order_release);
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
    if (t == Thread::Main)
        ++mainResets_;
    if (withReplay)
        replay(t, panel, emit);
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

void EmbeddedHost::replay(Thread t, clap_id panel,
                          const std::function<void(const InputEvent &)> &emit) const
{
    uint8_t bit = t == Thread::Process ? kProcess : kMain;
    uint64_t now = nowNs();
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
    if (delivering_)
        replay(Thread::Process, CLAP_INVALID_ID, [&s](const InputEvent &ev) {
            if (s.count < kMaxReplay)
                s.events[s.count++] = ev;
        });
    s.unfocusedCount = 0;
    for (size_t p = 0; p < device_.panels.size(); ++p)
        if (delivering_ && !focused_[p] && s.unfocusedCount < kMaxPanels)
            s.unfocused[s.unfocusedCount++] = device_.panels[p].id;
    snapshot_.publish();
    snapshotDirty_ = false;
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
    AudioItem item;
    while (toAudio_.pop(item)) {
        if (item.seq <= cutoff)
            continue;
        if (item.ev.header.type == CLAP_EMBEDDED_HARDWARE_EVENT_RESET)
            audioResets_.fetch_add(1, std::memory_order_relaxed);
        else
            audioEvents_.fetch_add(1, std::memory_order_relaxed);
        in.push(&item.ev.header);
    }
}

bool EmbeddedHost::audioOutput(const clap_event_header_t *ev)
{
    if (!ev || ev->space_id != kSpaceId)
        return true;
    if (ev->size < sizeof(clap_event_header_t) || !fromAudio_.push(ev, ev->size)) {
        audioRefused_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    return true;
}

void EmbeddedHost::deliverMain()
{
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
            if (events[at].header.type != CLAP_EMBEDDED_HARDWARE_EVENT_RESET)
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
    if (diag_.offMainThread > reportedOffMain_)
        problem(unused, "%u [main-thread] host calls came from another thread",
                diag_.offMainThread - reportedOffMain_);
    if (diag_.badFrameRequests > reportedBadFrames_)
        problem(unused, "%u display_request_frame calls for a display the plugin has not opened",
                diag_.badFrameRequests - reportedBadFrames_);
    if (diag_.refusedOutputs > reportedRefused_)
        problem(unused, "%u output events from process() refused: too large or the queue was full",
                diag_.refusedOutputs - reportedRefused_);
    reportedOffMain_ = diag_.offMainThread;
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

// outputs

bool EmbeddedHost::validateOutput(const clap_event_header_t *ev, Thread from)
{
    const char *thread = threadName(from);
    if (ev->space_id != kSpaceId) {
        if (from == Thread::Main)
            problem(diag_.invalidOutputs,
                    "%s: an event in space %u type %u; only this extension's outputs belong "
                    "there",
                    thread, ev->space_id, ev->type);
        return true;
    }
    uint16_t type = ev->type;
    if (!delivering_) {
        problem(diag_.outputsBeforeDelivery, "%s: %s before output_routing was asked; ignored",
                thread, eventTypeName(type));
        return true;
    }
    size_t need = 0;
    switch (type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS:
        need = sizeof(clap_embedded_hardware_event_pixels_t);
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE:
        need = sizeof(clap_embedded_hardware_event_rumble_t);
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_TEXT:
        need = sizeof(clap_embedded_hardware_event_text_t);
        break;
    default:
        problem(diag_.invalidOutputs, "%s: type %u (%s) is not an output event", thread, type,
                eventTypeName(type));
        return true;
    }
    if (ev->size < need) {
        problem(diag_.invalidOutputs, "%s: %s with header.size %u, smaller than its struct (%zu)",
                thread, eventTypeName(type), ev->size, need);
        return true;
    }
    // element_id follows the header in all three
    clap_id id;
    std::memcpy(&id, reinterpret_cast<const uint8_t *>(ev) + sizeof(clap_event_header_t),
                sizeof(id));
    int index = device_.elementIndex(id);
    if (index < 0) {
        problem(diag_.unknownElements, "%s: %s for unknown element %u", thread, eventTypeName(type),
                id);
        return true;
    }
    auto i = (size_t)index;
    auto &e = device_.elements[i];
    bool kindOk = (type == CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS && hasPixels(e.kind)) ||
                  (type == CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE &&
                   e.kind == CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE) ||
                  (type == CLAP_EMBEDDED_HARDWARE_EVENT_TEXT &&
                   e.kind == CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY);
    if (!kindOk) {
        problem(diag_.invalidOutputs, "%s: %s for element %u, a %s", thread, eventTypeName(type),
                id, kindName(e.kind));
        return true;
    }

    const clap_embedded_hardware_event_pixels_t *px = nullptr;
    const clap_embedded_hardware_event_rumble_t *rumble = nullptr;
    const clap_embedded_hardware_event_text_t *text = nullptr;
    switch (type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS: {
        px = reinterpret_cast<const clap_embedded_hardware_event_pixels_t *>(ev);
        if (px->mode != CLAP_EMBEDDED_HARDWARE_PIXELS_EACH &&
            px->mode != CLAP_EMBEDDED_HARDWARE_PIXELS_FILL) {
            problem(diag_.invalidOutputs, "%s: PIXELS for %u with unknown mode %u", thread, id,
                    px->mode);
            return true;
        }
        bool fill = px->mode == CLAP_EMBEDDED_HARDWARE_PIXELS_FILL;
        uint64_t expected = sizeof(clap_embedded_hardware_event_pixels_t) +
                            (fill ? 1 : (uint64_t)px->count) * sizeof(clap_color_t);
        if (ev->size != expected) {
            problem(diag_.pixelsSizeMismatch,
                    "%s: PIXELS for %u, %s count %u, has header.size %u; expected %llu", thread, id,
                    fill ? "FILL" : "EACH", px->count, ev->size, (unsigned long long)expected);
            return true;
        }
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE:
        rumble = reinterpret_cast<const clap_embedded_hardware_event_rumble_t *>(ev);
        if (ev->size != need) {
            problem(diag_.invalidOutputs, "%s: RUMBLE with header.size %u, expected %zu", thread,
                    ev->size, need);
            return true;
        }
        if (!(rumble->intensity >= 0.0 && rumble->intensity <= 1.0)) {
            problem(diag_.invalidOutputs, "%s: RUMBLE for %u with intensity %g, outside 0..1",
                    thread, id, rumble->intensity);
            return true;
        }
        break;
    case CLAP_EMBEDDED_HARDWARE_EVENT_TEXT:
        text = reinterpret_cast<const clap_embedded_hardware_event_text_t *>(ev);
        if (ev->size != need) {
            problem(diag_.invalidOutputs, "%s: TEXT with header.size %u, expected %zu", thread,
                    ev->size, need);
            return true;
        }
        if (!std::memchr(text->text, 0, sizeof(text->text))) {
            problem(diag_.invalidOutputs, "%s: TEXT for %u is not zero terminated", thread, id);
            return true;
        }
        break;
    default:
        break;
    }

    uint8_t bit = from == Thread::Process ? kProcess : kMain;
    uint8_t route = outRoute_[i][(size_t)(type - CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS)];
    if (!(route & bit)) {
        problem(diag_.unroutedOutputs,
                "%s: %s for %u (%s), which output_routing gave 0x%x, not this thread; ignored",
                thread, eventTypeName(type), id, kindName(e.kind), route);
        return true;
    }

    ++diag_.acceptedOutputs;
    if (px) {
        applyPixels(i, px->first, px->count, clap_embedded_hardware_pixels_colors_const(px),
                    px->mode == CLAP_EMBEDDED_HARDWARE_PIXELS_FILL);
    } else if (rumble) {
        int p = device_.panelIndex(e.panel_id);
        if (suspended_ || (p >= 0 && !focused_[(size_t)p])) {
            ++diag_.ignoredOutputs;
        } else if (rumble->intensity <= 0 || rumble->duration_ms == 0) {
            rumble_[i] = {};
        } else {
            uint64_t ms = std::min<uint64_t>(rumble->duration_ms, kMaxRumbleMs);
            rumble_[i] = {rumble->intensity, nowNs() + ms * 1000000ull};
        }
        outputsDirty_ = true;
    } else if (text) {
        bool claimed = false;
        for (auto &d : displays_)
            if (d->id == id && d->claimed)
                claimed = true;
        auto &lines = text_[i];
        if (claimed) {
            ++diag_.ignoredOutputs;
        } else if (text->line == UINT32_MAX) {
            std::fill(lines.begin(), lines.end(), std::string());
        } else if (text->line >= lines.size()) {
            ++diag_.ignoredOutputs;
        } else {
            auto *dd = device_.display(i);
            bool graphic = dd && dd->display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
            size_t columns = !dd ? 0 : graphic ? dd->width / kTextCell : dd->width;
            std::string s(text->text, strnlen(text->text, sizeof(text->text)));
            // cut at the width in characters, never inside one
            size_t chars = 0, at = 0;
            while (at < s.size() && chars < columns) {
                ++at;
                while (at < s.size() && ((unsigned char)s[at] & 0xc0) == 0x80)
                    ++at;
                ++chars;
            }
            s.resize(at);
            lines[text->line] = s;
        }
        outputsDirty_ = true;
    }
    return true;
}

void EmbeddedHost::applyPixels(size_t index, uint32_t first, uint64_t count,
                               const clap_color_t *colors, bool fill)
{
    auto &px = pixels_[index];
    uint64_t end = (uint64_t)first + count;
    if (first >= px.size())
        ++diag_.ignoredOutputs;
    for (uint64_t k = first; k < std::min<uint64_t>(end, px.size()); ++k)
        px[(size_t)k] = fill ? colors[0] : colors[k - first];
    outputsDirty_ = true;
}

// the ui's inputs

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
    auto ev = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON,
                    sizeof(clap_embedded_hardware_event_button_t), true);
    ev.button.element_id = element;
    ev.button.pressed = s.pressed;
    ev.button.timestamp_ns = nowNs();
    bool hasVelocity = e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_VELOCITY;
    ev.button.velocity = down && hasVelocity ? std::clamp(velocity, 0.0, 1.0) : 1.0;
    deliver(i, ev);
    snapshotDirty_ = true;
    finishInput();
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
    auto ev = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_VALUE,
                    sizeof(clap_embedded_hardware_event_value_t), true);
    ev.value.element_id = element;
    ev.value.value = value;
    ev.value.timestamp_ns = nowNs();
    deliver(i, ev);
    snapshotDirty_ = true;
    if (e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_ANALOG) {
        // press at half travel, release a little below, so a shaky finger does not chatter
        if (!s.pressed && value >= 0.5)
            press(element, true);
        else if (s.pressed && value < 0.4)
            press(element, false);
    }
    finishInput();
    return true;
}

bool EmbeddedHost::setPosition(clap_id element, uint32_t position)
{
    int i = device_.elementIndex(element);
    if (i < 0)
        return false;
    auto &e = device_.elements[(size_t)i];
    auto &sw = device_.details[(size_t)i].sw;
    if (e.kind != CLAP_EMBEDDED_HARDWARE_KIND_SWITCH ||
        (sw.header.size && position >= sw.position_count))
        return false;
    auto &s = inputs_.at((size_t)i);
    if (s.position == position)
        return true;
    s.position = position;
    auto ev = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_SWITCH,
                    sizeof(clap_embedded_hardware_event_switch_t), true);
    ev.switch_.element_id = element;
    ev.switch_.selected_index = position;
    ev.switch_.timestamp_ns = nowNs();
    deliver(i, ev);
    snapshotDirty_ = true;
    finishInput();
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
    uint32_t axisCount = device_.axisCount((size_t)i);
    double v[3] = {x, y, axisCount > 2 ? z : 0.0};
    if (stick)
        for (auto &a : v)
            a = std::clamp(a, -1.0, 1.0);
    if (std::equal(v, v + 3, s.axes))
        return true;
    std::copy_n(v, 3, s.axes);
    auto ev = stamp(stick ? CLAP_EMBEDDED_HARDWARE_EVENT_AXIS : CLAP_EMBEDDED_HARDWARE_EVENT_MOTION,
                    sizeof(clap_embedded_hardware_event_axis_t), true);
    ev.axis.element_id = element;
    ev.axis.axis_count = axisCount;
    std::copy_n(v, 3, ev.axis.values);
    ev.axis.timestamp_ns = nowNs();
    deliver(i, ev);
    snapshotDirty_ = true;
    finishInput();
    return true;
}

bool EmbeddedHost::setTouched(clap_id element, bool touched)
{
    int i = device_.elementIndex(element);
    if (i < 0 || !touchCapable(device_.elements[(size_t)i]))
        return false;
    auto &s = inputs_.at((size_t)i);
    if ((s.touched != 0) == touched)
        return true;
    s.touched = touched ? 1 : 0;
    auto ev = stamp(CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH,
                    sizeof(clap_embedded_hardware_event_touch_t), true);
    ev.touch.element_id = element;
    ev.touch.touched = s.touched;
    ev.touch.timestamp_ns = nowNs();
    deliver(i, ev);
    snapshotDirty_ = true;
    finishInput();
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

// reads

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
    if (i < 0 || !ownsIndex((size_t)i))
        return {};
    for (auto &d : displays_)
        if (d->id == display && d->claimed)
            return {};
    return text_[(size_t)i];
}

bool EmbeddedHost::display(clap_id id, DisplayView &out) const
{
    for (auto &dp : displays_) {
        auto &d = *dp;
        if (d.id != id)
            continue;
        out = {};
        out.id = d.id;
        out.claimed = d.claimed;
        out.visible = d.visible;
        out.width = d.width;
        out.height = d.height;
        out.pixels = d.claimed && d.frames ? d.presented.data() : nullptr;
        out.frames = d.frames;
        out.offered = d.offered;
        out.preferredApi = d.preferredApi;
        return true;
    }
    return false;
}

std::vector<clap_id> EmbeddedHost::displayIds() const
{
    std::vector<clap_id> r;
    for (auto &d : displays_)
        r.push_back(d->id);
    return r;
}

uint32_t EmbeddedHost::resetsSent(Thread t) const
{
    return t == Thread::Process ? audioResets_.load() : mainResets_;
}

uint32_t EmbeddedHost::eventsSent(Thread t) const
{
    return t == Thread::Process ? audioEvents_.load() : mainEvents_;
}

// the host functions

bool EmbeddedHost::hostQuerySpace(const clap_host_t *h, const char *name, uint16_t *space)
{
    auto *self = from(h);
    if (!space)
        return false;
    if (!name || std::strcmp(name, CLAP_EXT_EMBEDDED_HARDWARE) != 0) {
        *space = UINT16_MAX;
        return false;
    }
    if (!self->checkMain("event_registry.query")) {
        *space = UINT16_MAX;
        return false;
    }
    *space = kSpaceId;
    if (!self->queried_) {
        self->queried_ = true;
        // asked after init: start soon, outside the plugin's call
        if (self->initReturned_ && !self->delivering_) {
            self->startPending_ = true;
            self->schedulePump();
        }
    }
    return true;
}

uint32_t EmbeddedHost::hostCountDevices(const clap_host_t *h)
{
    auto *self = from(h);
    if (!self->checkMain("count_devices"))
        return 0;
    return 1;
}

bool EmbeddedHost::hostGetDevice(const clap_host_t *h, uint32_t index,
                                 clap_embedded_hardware_device_info_t *i)
{
    auto *self = from(h);
    if (!self->checkMain("get_device") || !i || index != 0)
        return false;
    *i = self->device_.info;
    return true;
}

uint32_t EmbeddedHost::hostCountPanels(const clap_host_t *h, clap_id device)
{
    auto *self = from(h);
    if (!self->checkMain("count_panels") || device != self->device_.info.id)
        return 0;
    return (uint32_t)self->device_.panels.size();
}

bool EmbeddedHost::hostGetPanel(const clap_host_t *h, clap_id device, uint32_t index,
                                clap_embedded_hardware_panel_info_t *p)
{
    auto *self = from(h);
    if (!self->checkMain("get_panel") || !p || device != self->device_.info.id ||
        index >= self->device_.panels.size())
        return false;
    *p = self->device_.panels[index];
    return true;
}

uint32_t EmbeddedHost::hostCountElements(const clap_host_t *h, clap_id panel)
{
    auto *self = from(h);
    if (!self->checkMain("count_elements"))
        return 0;
    return (uint32_t)self->device_.panelElements(panel).size();
}

bool EmbeddedHost::hostGetElement(const clap_host_t *h, clap_id panel, uint32_t index,
                                  clap_embedded_hardware_element_info_t *e)
{
    auto *self = from(h);
    if (!self->checkMain("get_element") || !e)
        return false;
    auto on = self->device_.panelElements(panel);
    if (index >= on.size())
        return false;
    *e = self->device_.elements[on[index]];
    return true;
}

bool EmbeddedHost::hostGetElementDetail(const clap_host_t *h, clap_id element, uint32_t type,
                                        clap_embedded_hardware_detail_header_t *detail,
                                        uint32_t capacity)
{
    auto *self = from(h);
    if (!self->checkMain("get_element_detail") || !detail)
        return false;
    int i = self->device_.elementIndex(element);
    if (i < 0)
        return false;
    auto *d = self->device_.details[(size_t)i].get(type);
    if (!d)
        return false;
    if (capacity < d->size) {
        self->problem(self->diag_.badQueries,
                      "get_element_detail(%u, %s) with capacity %u, the struct is %u bytes",
                      element, detailTypeName(type), capacity, d->size);
        return false;
    }
    std::memcpy(detail, d, d->size);
    std::memset(reinterpret_cast<uint8_t *>(detail) + d->size, 0, capacity - d->size);
    return true;
}

bool EmbeddedHost::hostGetInputState(const clap_host_t *h, clap_id element, uint16_t type,
                                     clap_event_header_t *state, uint32_t capacity)
{
    auto *self = from(h);
    if (!self->checkMain("get_input_state") || !state)
        return false;
    int i = self->device_.elementIndex(element);
    InputEvent ev;
    if (i < 0 || !self->stateEvent((size_t)i, type, self->nowNs(), ev))
        return false;
    if (capacity < ev.header.size) {
        self->problem(self->diag_.badQueries,
                      "get_input_state(%u, %s) with capacity %u, the event is %u bytes", element,
                      eventTypeName(type), capacity, ev.header.size);
        return false;
    }
    std::memcpy(state, &ev, ev.header.size);
    std::memset(reinterpret_cast<uint8_t *>(state) + ev.header.size, 0, capacity - ev.header.size);
    return true;
}

void EmbeddedHost::hostRoutingChanged(const clap_host_t *h)
{
    auto *self = from(h);
    if (!self->checkMain("routing_changed") || !self->delivering_)
        return;
    self->routingPending_ = true;
    self->schedulePump();
}

void EmbeddedHost::hostRequestProcessMainThread(const clap_host_t *h)
{
    auto *self = from(h);
    self->mainRequested_.store(true, std::memory_order_release);
}

uint64_t EmbeddedHost::hostGetTimeNs(const clap_host_t *h)
{
    return from(h)->nowNs();
}

bool EmbeddedHost::hostSetPixels(const clap_host_t *h, clap_id id, uint32_t first, uint32_t count,
                                 const clap_color_t *colors)
{
    auto *self = from(h);
    if (!self->checkMain("set_pixels"))
        return false;
    if (!self->delivering_) {
        self->problem(self->diag_.setPixelsBeforeDelivery,
                      "set_pixels(%u) before output_routing was asked", id);
        return false;
    }
    int i = self->device_.elementIndex(id);
    if (i < 0 || !hasPixels(self->device_.elements[(size_t)i].kind)) {
        self->problem(self->diag_.setPixelsRejected, "set_pixels(%u): not an element with pixels",
                      id);
        return false;
    }
    if (!(self->outRoute_[(size_t)i][0] & kMain)) {
        self->problem(self->diag_.setPixelsRejected,
                      "set_pixels(%u), which output_routing did not route ROUTE_MAIN_THREAD", id);
        return false;
    }
    if (count && !colors) {
        self->problem(self->diag_.setPixelsRejected, "set_pixels(%u) with no colours", id);
        return false;
    }
    ++self->diag_.acceptedOutputs;
    self->applyPixels((size_t)i, first, count, colors, false);
    self->schedulePump();
    return true;
}

void EmbeddedHost::hostDisplayRequestFrame(const clap_host_t *h, clap_id id)
{
    auto *self = from(h);
    for (auto &d : self->displays_) {
        if (d->id != id)
            continue;
        if (d->claimed.load(std::memory_order_relaxed))
            d->requested.store(true, std::memory_order_release);
        else
            self->badFrameRequests_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    self->badFrameRequests_.fetch_add(1, std::memory_order_relaxed);
}

void EmbeddedHost::hostRequestQuit(const clap_host_t *h, const char *reason)
{
    auto *self = from(h);
    if (!self->checkMain("request_quit"))
        return;
    self->quitReason_ = reason ? reason : "";
    self->quitPending_ = true;
    self->schedulePump();
}

int32_t EmbeddedHost::hostGetProperty(const clap_host_t *h, clap_id id, const char *key,
                                      char *value, uint32_t capacity)
{
    auto *self = from(h);
    auto none = [&]() -> int32_t {
        if (value && capacity)
            value[0] = 0;
        return -1;
    };
    if (!self->checkMain("get_property") || !key)
        return none();
    // the device, or one of its panels, which have no colour of their own
    if (id != self->device_.info.id && !self->device_.panel(id))
        return none();
    if (std::strcmp(key, CLAP_EMBEDDED_HARDWARE_PROPERTY_HOUSING_COLOR) != 0)
        return none();
    auto &v = self->device_.housingColor;
    if (value && capacity)
        std::snprintf(value, capacity, "%s", v.c_str());
    return (int32_t)v.size();
}

bool EmbeddedHost::hostDisplayIsApiSupported(const clap_host_t *h, clap_id id, const char *api)
{
    auto *self = from(h);
    if (!self->checkMain("display_is_api_supported") || !api)
        return false;
    int i = self->device_.elementIndex(id);
    auto *dd = i < 0 ? nullptr : self->device_.display((size_t)i);
    return dd && dd->display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC &&
           !std::strcmp(api, CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS);
}

} // namespace deh::embedded
