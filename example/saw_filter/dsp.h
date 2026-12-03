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

#ifndef SAW_FILTER_DSP_H
#define SAW_FILTER_DSP_H

#include "params.h"

#include <array>
#include <cstdint>

namespace sawfilter
{

// a voice that finished, for CLAP_EVENT_NOTE_END
struct EndedVoice
{
    int32_t noteId;
    int16_t port, channel, key;
    // frames into the render() call that ended it; 0 outside render()
    uint32_t time;
};

class VoiceListener
{
  public:
    virtual void voiceEnded(const EndedVoice &v) = 0;

  protected:
    ~VoiceListener() = default;
};

// eight polyblep saws into a 2-pole svf low pass with an attack/release envelope
class Synth
{
  public:
    static constexpr int kVoices = 8;
    // notes the plugin plays itself: never reported, never matched by a wildcard channel
    static constexpr int16_t kInternalChannel = 16;

    void setSampleRate(double sr);
    void reset();
    // told of each voice as it ends, inside the call that ends it, so none is ever dropped
    void setListener(VoiceListener *l) { listener_ = l; }

    // targets, smoothed over a few ms; snap jumps straight there
    void setParam(clap_id id, double value);
    void snapParams(const Values &v);
    // performance offsets on top of the params, smoothed like them
    void setBend(double semitones);
    void setCutoffOffset(double octaves);

    void noteOn(int key, double velocity, int32_t noteId, int16_t port, int16_t channel);
    // -1 in any field matches every value of it, as in clap's note events
    void release(int32_t noteId, int16_t port, int16_t channel, int16_t key);
    // stops the voices at once, without a release tail
    void choke(int32_t noteId, int16_t port, int16_t channel, int16_t key);

    // adds nothing, writes frames samples to each channel
    void render(float *left, float *right, uint32_t frames);

    // keys 0..127 with a gate open
    std::array<uint64_t, 2> heldKeys() const;

  private:
    struct Voice
    {
        bool active{false};
        bool gate{false};
        int16_t key{0}, port{0}, channel{0};
        int32_t noteId{-1};
        double phase{0}, dt{0};
        double env{0}, velocity{0};
        double ic1{0}, ic2{0};
        uint64_t age{0};
    };

    static bool match(const Voice &v, int32_t noteId, int16_t port, int16_t channel, int16_t key);
    void endVoice(Voice &v, uint32_t time);
    void updateRelease();

    double sampleRate_{48000};
    std::array<Voice, kVoices> voices_{};
    uint64_t counter_{0};
    VoiceListener *listener_{nullptr};

    Values target_{defaultValues()};
    double cutoff_{0}, resonance_{0}, gain_{0};
    double bendTarget_{0}, bend_{0}, cutoffOffsetTarget_{0}, cutoffOffset_{0};
    double smooth_{0};
    double attackStep_{0}, releaseCoef_{0};
};

} // namespace sawfilter

#endif // SAW_FILTER_DSP_H
