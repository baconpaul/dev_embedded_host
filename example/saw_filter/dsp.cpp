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

#include "dsp.h"

#include <algorithm>
#include <cmath>

namespace sawfilter
{

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr int kChunk = 16;
constexpr double kVoiceGain = 0.25;
constexpr double kSilent = 1e-4;
// svf damping from no resonance to full; 0.125 is a Q of 8, which rings without screaming
constexpr double kDampingOpen = 1.4142;
constexpr double kDampingFull = 0.125;

double polyBlep(double t, double dt)
{
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0;
    }
    if (t > 1.0 - dt) {
        t = (t - 1.0) / dt;
        return t * t + t + t + 1.0;
    }
    return 0.0;
}
} // namespace

void Synth::setSampleRate(double sr)
{
    sampleRate_ = sr > 0 ? sr : 48000;
    smooth_ = 1.0 - std::exp(-1.0 / (0.02 * sampleRate_));
    attackStep_ = 1.0 / (0.003 * sampleRate_);
    updateRelease();
    snapParams(target_);
    reset();
}

void Synth::reset()
{
    for (auto &v : voices_)
        v = Voice{};
}

void Synth::setParam(clap_id id, double value)
{
    int i = paramIndex(id);
    if (i < 0)
        return;
    target_[(size_t)i] = clampValue(i, value);
    if (id == kRelease)
        updateRelease();
}

void Synth::snapParams(const Values &v)
{
    for (int i = 0; i < kNumParams; ++i)
        target_[(size_t)i] = clampValue(i, v[(size_t)i]);
    cutoff_ = target_[0];
    resonance_ = target_[1];
    gain_ = dbToGain(target_[3]);
    updateRelease();
}

void Synth::setBend(double semitones)
{
    bendTarget_ = std::clamp(semitones, -24.0, 24.0);
}

void Synth::setCutoffOffset(double octaves)
{
    cutoffOffsetTarget_ = std::clamp(octaves, -8.0, 8.0);
}

void Synth::updateRelease()
{
    // -60 dB after the release time
    releaseCoef_ = std::exp(std::log(1e-3) / (target_[2] * sampleRate_));
}

void Synth::noteOn(int key, double velocity, int32_t noteId, int16_t port, int16_t channel)
{
    if (key < 0 || key > 127)
        return;
    Voice *slot = nullptr;
    for (auto &v : voices_)
        if (!v.active) {
            slot = &v;
            break;
        }
    // steal the oldest released voice, or failing that the oldest
    for (int pass = 0; pass < 2 && !slot; ++pass)
        for (auto &v : voices_)
            if ((pass == 1 || !v.gate) && (!slot || v.age < slot->age))
                slot = &v;
    if (slot->active)
        endVoice(*slot, 0);

    auto &v = *slot;
    v = Voice{};
    v.active = true;
    v.gate = true;
    v.key = (int16_t)key;
    v.port = port;
    v.channel = channel;
    v.noteId = noteId;
    v.velocity = std::clamp(velocity, 0.0, 1.0);
    v.dt = 440.0 * std::pow(2.0, (key - 69) / 12.0) / sampleRate_;
    v.age = ++counter_;
}

bool Synth::match(const Voice &v, int32_t noteId, int16_t port, int16_t channel, int16_t key)
{
    if (!v.active)
        return false;
    // a host's wildcard channel must not let go of the face buttons' notes
    if (v.channel == kInternalChannel && channel != kInternalChannel)
        return false;
    return (noteId < 0 || v.noteId == noteId) && (port < 0 || v.port == port) &&
           (channel < 0 || v.channel == channel) && (key < 0 || v.key == key);
}

void Synth::release(int32_t noteId, int16_t port, int16_t channel, int16_t key)
{
    for (auto &v : voices_)
        if (match(v, noteId, port, channel, key))
            v.gate = false;
}

void Synth::choke(int32_t noteId, int16_t port, int16_t channel, int16_t key)
{
    for (auto &v : voices_)
        if (match(v, noteId, port, channel, key))
            endVoice(v, 0);
}

void Synth::endVoice(Voice &v, uint32_t time)
{
    if (v.channel != kInternalChannel && listener_)
        listener_->voiceEnded({v.noteId, v.port, v.channel, v.key, time});
    v.active = false;
    v.gate = false;
}

void Synth::render(float *left, float *right, uint32_t frames)
{
    uint32_t done = 0;
    while (done < frames) {
        uint32_t n = std::min<uint32_t>(kChunk, frames - done);

        // cutoff and resonance move per chunk, the gain per sample
        double step = 1.0 - std::pow(1.0 - smooth_, (double)n);
        cutoff_ += (target_[0] - cutoff_) * step;
        resonance_ += (target_[1] - resonance_) * step;
        bend_ += (bendTarget_ - bend_) * step;
        cutoffOffset_ += (cutoffOffsetTarget_ - cutoffOffset_) * step;
        double ratio = std::pow(2.0, bend_ / 12.0);
        double hz =
            std::clamp(cutoffHz(cutoff_) * std::pow(2.0, cutoffOffset_), 20.0, 0.45 * sampleRate_);
        double g = std::tan(kPi * hz / sampleRate_);
        double k = kDampingOpen - (kDampingOpen - kDampingFull) * resonance_;
        double a1 = 1.0 / (1.0 + g * (g + k));
        double a2 = g * a1;
        double a3 = g * a2;

        float *l = left + done;
        float *r = right + done;
        std::fill(l, l + n, 0.f);

        for (auto &v : voices_) {
            if (!v.active)
                continue;
            double dt = std::min(v.dt * ratio, 0.5);
            for (uint32_t i = 0; i < n; ++i) {
                double saw = 2.0 * v.phase - 1.0 - polyBlep(v.phase, dt);
                v.phase += dt;
                if (v.phase >= 1.0)
                    v.phase -= 1.0;

                double v3 = saw - v.ic2;
                double v1 = a1 * v.ic1 + a2 * v3;
                double v2 = v.ic2 + a2 * v.ic1 + a3 * v3;
                v.ic1 = 2.0 * v1 - v.ic1;
                v.ic2 = 2.0 * v2 - v.ic2;

                if (v.gate)
                    v.env = std::min(1.0, v.env + attackStep_);
                else
                    v.env *= releaseCoef_;
                l[i] += (float)(v2 * v.env * v.velocity * kVoiceGain);
            }
            if (!v.gate && v.env < kSilent)
                endVoice(v, done + n - 1);
        }

        double gainTarget = dbToGain(target_[3]);
        for (uint32_t i = 0; i < n; ++i) {
            gain_ += (gainTarget - gain_) * smooth_;
            // soft clip, so eight resonant voices at full volume stay below 0 dBFS
            l[i] = (float)std::tanh(l[i] * gain_);
            r[i] = l[i];
        }
        done += n;
    }
}

std::array<uint64_t, 2> Synth::heldKeys() const
{
    std::array<uint64_t, 2> keys{};
    for (auto &v : voices_)
        if (v.active && v.gate)
            keys[(size_t)(v.key >> 6)] |= 1ull << (v.key & 63);
    return keys;
}

} // namespace sawfilter
