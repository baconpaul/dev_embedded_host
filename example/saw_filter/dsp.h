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
};

// eight polyblep saws into a 2-pole svf low pass with an attack/release envelope
class Synth
{
  public:
    static constexpr int kVoices = 8;
    // notes the plugin plays itself, never reported to the host
    static constexpr int16_t kInternalChannel = 16;

    void setSampleRate(double sr);
    // silence and forget every voice
    void reset();

    // targets, smoothed over a few ms; snap jumps straight there
    void setParam(clap_id id, double value);
    void snapParams(const Values &v);
    // performance offsets on top of the params, smoothed like them
    void setBend(double semitones);
    void setCutoffOffset(double octaves);

    void noteOn(int key, double velocity, int32_t noteId, int16_t port, int16_t channel);
    // channel or noteId -1 matches any
    void noteOff(int key, int16_t channel, int32_t noteId = -1);
    void releaseAll();

    // adds nothing, writes frames samples to each channel
    void render(float *left, float *right, uint32_t frames);

    // voices ended since the last call, at most max of them
    int takeEnded(EndedVoice *out, int max);

    int activeVoices() const;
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

    void endVoice(Voice &v);
    void updateRelease();

    double sampleRate_{48000};
    std::array<Voice, kVoices> voices_{};
    uint64_t counter_{0};

    Values target_{defaultValues()};
    double cutoff_{0}, resonance_{0}, gain_{0};
    double bendTarget_{0}, bend_{0}, cutoffOffsetTarget_{0}, cutoffOffset_{0};
    double smooth_{0};
    double attackStep_{0}, releaseCoef_{0};

    std::array<EndedVoice, kVoices * 2> ended_{};
    int endedCount_{0};
};

} // namespace sawfilter

#endif // SAW_FILTER_DSP_H
