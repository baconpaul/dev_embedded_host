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
constexpr uint64_t kMaxRumbleMs = 5000;

const char *threadName(Thread t)
{
    return t == Thread::Process ? "process" : "process_main_thread";
}
} // namespace

void EmbeddedHost::clearOutputs(size_t index)
{
    std::fill(pixels_[index].begin(), pixels_[index].end(), kOff);
    rumble_[index] = {};
    std::fill(text_[index].begin(), text_[index].end(), std::string());
    outputsDirty_ = true;
}

void EmbeddedHost::takeOver(size_t index)
{
    if (owned_[index])
        return;
    owned_[index] = 1;
    clearOutputs(index);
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
    return delivering_ && index < owned_.size() && owned_[index];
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
    takeOver(i);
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
        auto *d = displayFor(id);
        bool claimed = d && d->claimed;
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

} // namespace deh::embedded
