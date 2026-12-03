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

#include "param_sync.h"

namespace sawfilter
{

void ParamSync::beginGesture(int index)
{
    begins_[(size_t)index].fetch_add(1, std::memory_order_release);
}

void ParamSync::edit(int index, double value)
{
    auto bit = 1u << index;
    toAudio_[(size_t)index].store(value, std::memory_order_relaxed);
    // dirty before notify: takeFromMain reads them the other way round
    toAudioDirty_.fetch_or(bit, std::memory_order_release);
    toAudioNotify_.fetch_or(bit, std::memory_order_release);
}

void ParamSync::endGesture(int index)
{
    ends_[(size_t)index].fetch_add(1, std::memory_order_release);
}

void ParamSync::load(const Values &v)
{
    for (size_t i = 0; i < v.size(); ++i)
        toAudio_[i].store(v[i], std::memory_order_relaxed);
    loadPending_.store(true, std::memory_order_release);
}

uint32_t ParamSync::takeHostChanges(Values &out)
{
    // until the audio side takes the load, what it reports may predate it
    if (loadPending_.load(std::memory_order_acquire))
        return 0;
    auto mask = toMainDirty_.exchange(0, std::memory_order_acquire);
    for (size_t i = 0; i < out.size(); ++i)
        if (mask & (1u << i))
            out[i] = toMain_[i].load(std::memory_order_relaxed);
    return mask;
}

void ParamSync::reportHostChange(int index, double value)
{
    toMain_[(size_t)index].store(value, std::memory_order_relaxed);
    toMainDirty_.fetch_or(1u << index, std::memory_order_release);
}

ParamSync::FromMain ParamSync::takeFromMain()
{
    FromMain r;
    // ends first and begins last: seeing an end or a value means seeing what came before it
    std::array<uint32_t, kNumParams> ends, begins;
    for (size_t i = 0; i < ends.size(); ++i)
        ends[i] = ends_[i].load(std::memory_order_acquire);
    r.value = toAudioNotify_.exchange(0, std::memory_order_acquire);
    r.apply = toAudioDirty_.exchange(0, std::memory_order_acquire);
    for (size_t i = 0; i < begins.size(); ++i)
        begins[i] = begins_[i].load(std::memory_order_acquire);

    if (loadPending_.load(std::memory_order_acquire)) {
        r.apply = kAll;
        toMainDirty_.store(0, std::memory_order_relaxed);
        loadPending_.store(false, std::memory_order_release);
    }
    for (size_t i = 0; i < r.values.size(); ++i)
        if (r.apply & (1u << i))
            r.values[i] = toAudio_[i].load(std::memory_order_relaxed);

    // nested or back to back gestures on one param reach the host as one
    for (size_t i = 0; i < begins.size(); ++i) {
        auto bit = 1u << i;
        if (begins[i] != beginsSeen_[i]) {
            beginsSeen_[i] = begins[i];
            if (!(open_ & bit)) {
                r.begin |= bit;
                open_ |= bit;
            }
        }
        if ((open_ & bit) && ends[i] == begins[i]) {
            r.end |= bit;
            open_ &= ~bit;
        }
    }
    return r;
}

} // namespace sawfilter
