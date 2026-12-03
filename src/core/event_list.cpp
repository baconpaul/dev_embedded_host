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

#include "event_list.h"

#include <cstring>

namespace deh
{

InputEventList::InputEventList()
{
    in_.ctx = this;
    in_.size = [](const clap_input_events_t *l) {
        return static_cast<const InputEventList *>(l->ctx)->size();
    };
    in_.get = [](const clap_input_events_t *l, uint32_t i) {
        return static_cast<const InputEventList *>(l->ctx)->get(i);
    };
}

bool InputEventList::push(const clap_event_header_t *ev)
{
    if (!ev || ev->size > sizeof(ClapEventStorage) || ev->size < sizeof(clap_event_header_t) ||
        count_ >= kCapacity)
        return false;
    // stable insert keeps arrival order among events at the same time
    uint32_t at = count_;
    while (at > 0 && events_[at - 1].header.time > ev->time) {
        events_[at] = events_[at - 1];
        --at;
    }
    std::memset(&events_[at], 0, sizeof(ClapEventStorage));
    std::memcpy(&events_[at], ev, ev->size);
    ++count_;
    return true;
}

const clap_event_header_t *InputEventList::get(uint32_t i) const
{
    return i < count_ ? &events_[i].header : nullptr;
}

OutputEventList::OutputEventList(Sink sink, void *ctx) : sink_(sink), ctx_(ctx)
{
    out_.ctx = this;
    out_.try_push = [](const clap_output_events_t *l, const clap_event_header_t *ev) {
        auto *self = static_cast<const OutputEventList *>(l->ctx);
        return self->sink_ ? self->sink_(self->ctx_, ev) : false;
    };
}

} // namespace deh
