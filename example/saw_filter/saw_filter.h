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

#ifndef SAW_FILTER_SAW_FILTER_H
#define SAW_FILTER_SAW_FILTER_H

#include "dsp.h"
#include "embedded.h"
#include "param_sync.h"
#include "params.h"
#include "render.h"

#include <clap/clap.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace sawfilter
{

extern const clap_plugin_descriptor_t kDescriptor;
const clap_plugin_t *createPlugin(const clap_host_t *host);

class Gui;

class SawFilter final : VoiceListener
{
  public:
    explicit SawFilter(const clap_host_t *host);
    ~SawFilter();

    static SawFilter *from(const clap_plugin_t *p)
    {
        return static_cast<SawFilter *>(p->plugin_data);
    }
    const clap_plugin_t *clapPlugin() const { return &plugin_; }
    const clap_host_t *host() const { return host_; }
    const clap_host_timer_support_t *hostTimer() const { return hostTimer_; }
    const clap_host_posix_fd_support_t *hostFd() const { return hostFd_; }
    void log(clap_log_severity s, const char *msg) const;

    // [main-thread] the params as the gui, the screen and the host's main thread see them
    const Values &values() const { return mainValues_; }
    void beginEdit(int index);
    void edit(int index, double value);
    void endEdit(int index);
    // begin, value and end at once, for a button or an encoder step
    void editOnce(int index, double value);
    // takes in what the host changed on the audio side
    void drainToMain();

    // [main-thread] clap.plugin, clap.params, clap.state and clap.gui
    bool init();
    bool activate(double sampleRate);
    void onMainThread();
    bool paramValue(clap_id id, double *value);
    bool saveState(const clap_ostream_t *stream);
    bool loadState(const clap_istream_t *stream);
    bool createGui();
    void destroyGui();
    Gui *gui() const { return gui_.get(); }
    HardwareUi &hardware() { return hardware_; }

    // [audio-thread], or the main thread while not processing
    void reset();
    clap_process_status process(const clap_process_t *p);
    void flush(const clap_input_events_t *in, const clap_output_events_t *out);
    const Values &audioValues() const { return audioValues_; }

    // [thread-safe] what the audio thread last measured
    float level() const { return level_.load(std::memory_order_relaxed); }
    std::array<uint64_t, 2> heldKeys() const;
    void copyScope(std::array<float, kScopeSamples> &out) const;

  private:
    void valueChangedOnMain(int index);
    void requestFlush() const;
    void drainToAudio(const clap_output_events_t *out);
    void handleEvent(const clap_event_header_t *ev, bool notes);
    void handleNote(const clap_event_header_t *ev);
    void measure(const float *samples, uint32_t frames);
    void voiceEnded(const EndedVoice &v) override;

    clap_plugin_t plugin_{};
    const clap_host_t *host_;
    const clap_host_params_t *hostParams_{nullptr};
    const clap_host_log_t *hostLog_{nullptr};
    const clap_host_timer_support_t *hostTimer_{nullptr};
    const clap_host_posix_fd_support_t *hostFd_{nullptr};

    ParamSync sync_;

    // [main-thread]
    Values mainValues_{defaultValues()};
    HardwareUi hardware_{*this};
    std::unique_ptr<Gui> gui_;

    // [audio-thread]
    double sampleRate_{48000};
    Synth synth_;
    Values audioValues_{defaultValues()};
    bool hostChangedParams_{false};
    // where NOTE_END goes, and the frame process() has reached, while process() runs
    const clap_output_events_t *processOut_{nullptr};
    uint32_t processFrame_{0};
    float levelState_{0};
    uint32_t scopeDecimate_{0};

    // [audio-thread] writes, any thread reads
    std::atomic<float> level_{0};
    std::array<std::atomic<float>, 1024> scope_{};
    std::atomic<uint32_t> scopePos_{0};
    std::array<std::atomic<uint64_t>, 2> held_{};
};

} // namespace sawfilter

#endif // SAW_FILTER_SAW_FILTER_H
