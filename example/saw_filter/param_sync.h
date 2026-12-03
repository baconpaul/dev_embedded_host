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

#ifndef SAW_FILTER_PARAM_SYNC_H
#define SAW_FILTER_PARAM_SYNC_H

#include "params.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace sawfilter
{

// params between the main and audio threads, wait-free; only each one's latest value crosses
class ParamSync
{
  public:
    // [main-thread]
    void beginGesture(int index);
    // a change the host hears about, inside a gesture
    void edit(int index, double value);
    void endGesture(int index);
    // replaces every value without telling the host; host changes made before it are dropped
    void load(const Values &v);
    // the host's changes on the audio side since the last call, into out
    uint32_t takeHostChanges(Values &out);

    // [audio-thread], or the main thread while not processing
    void reportHostChange(int index, double value);

    // in each mask, bit i is param i
    struct FromMain
    {
        // the values to take
        uint32_t apply{0};
        Values values{};
        // what to tell the host, per param in this order
        uint32_t begin{0}, value{0}, end{0};
    };
    FromMain takeFromMain();

  private:
    static constexpr uint32_t kAll = (1u << kNumParams) - 1;

    std::array<std::atomic<double>, kNumParams> toAudio_{};
    std::atomic<uint32_t> toAudioDirty_{0}, toAudioNotify_{0};
    // counts, so a gesture which starts and ends between two takes is still seen
    std::array<std::atomic<uint32_t>, kNumParams> begins_{}, ends_{};
    std::atomic<bool> loadPending_{false};

    std::array<std::atomic<double>, kNumParams> toMain_{};
    std::atomic<uint32_t> toMainDirty_{0};

    // [audio-thread]
    std::array<uint32_t, kNumParams> beginsSeen_{};
    uint32_t open_{0};
};

} // namespace sawfilter

#endif // SAW_FILTER_PARAM_SYNC_H
