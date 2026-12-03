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

#include <cstdio>
#include <cstring>

namespace deh::embedded
{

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
    self->takeOver((size_t)i);
    self->applyPixels((size_t)i, first, count, colors, false);
    self->schedulePump();
    return true;
}

void EmbeddedHost::hostDisplayRequestFrame(const clap_host_t *h, clap_id id)
{
    auto *self = from(h);
    auto *d = self->displayFor(id);
    if (d && d->claimed.load(std::memory_order_relaxed))
        d->requested.store(true, std::memory_order_release);
    else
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
