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
#include <cstring>

namespace deh::embedded
{

namespace
{
constexpr uint32_t kGuardWords = 256;
constexpr uint32_t kStridePadWords = 16;
constexpr uint32_t kGuardPattern = 0xa5c3e1f7;
constexpr uint32_t kDamageCapacity = 16;
constexpr double kRefreshHz = 60.0;
} // namespace

EmbeddedHost::Display *EmbeddedHost::displayFor(clap_id id) const
{
    for (auto &d : displays_)
        if (d->id == id)
            return d.get();
    return nullptr;
}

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

    const clap_embedded_hardware_rect_t untouched{};
    if (std::memcmp(&damage[kDamageCapacity], &untouched, sizeof(untouched)))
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

bool EmbeddedHost::display(clap_id id, DisplayView &out) const
{
    auto *d = displayFor(id);
    if (!d)
        return false;
    out = {};
    out.id = d->id;
    out.claimed = d->claimed;
    out.visible = d->visible;
    out.width = d->width;
    out.height = d->height;
    out.pixels = d->claimed && d->frames ? d->presented.data() : nullptr;
    out.frames = d->frames;
    out.offered = d->offered;
    out.preferredApi = d->preferredApi;
    return true;
}

std::vector<clap_id> EmbeddedHost::displayIds() const
{
    std::vector<clap_id> r;
    for (auto &d : displays_)
        r.push_back(d->id);
    return r;
}

} // namespace deh::embedded
