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

#ifndef SAW_FILTER_PARAMS_H
#define SAW_FILTER_PARAMS_H

#include <clap/id.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sawfilter
{

// ids are stable: they are in saved state and host automation
enum ParamId : clap_id
{
    kCutoff = 1,
    kResonance = 2,
    kRelease = 3,
    kVolume = 4,
};

inline constexpr int kNumParams = 4;

struct ParamSpec
{
    clap_id id;
    const char *name;
    const char *unit;
    double min, max, def;
};

// cutoff is stored 0..1 and shown in Hz, so a host's linear control sweeps it in octaves
inline constexpr std::array<ParamSpec, kNumParams> kParams = {{
    {kCutoff, "Cutoff", "Hz", 0.0, 1.0, 0.6666666666666666},
    {kResonance, "Resonance", "", 0.0, 1.0, 0.3},
    {kRelease, "Release", "s", 0.01, 4.0, 0.3},
    {kVolume, "Volume", "dB", -60.0, 6.0, -6.0},
}};

using Values = std::array<double, kNumParams>;

Values defaultValues();
int paramIndex(clap_id id);
double clampValue(int index, double v);

// 0..1 along the param's range, as knobs and LED rings show it
double toNormalised(int index, double v);
double fromNormalised(int index, double n);

double cutoffHz(double v);
double cutoffFromHz(double hz);
double dbToGain(double db);

std::string formatValue(clap_id id, double v);
bool parseValue(clap_id id, const char *text, double &v);

// "SAWF", version, count, then (id, value) pairs, little endian
std::vector<uint8_t> saveState(const Values &v);
// false for a foreign, truncated or newer stream; missing params keep their defaults
bool loadState(const uint8_t *data, size_t size, Values &v);
// far beyond any state we write, so a longer stream is not ours
inline constexpr size_t kMaxStateBytes = 65536;

} // namespace sawfilter

#endif // SAW_FILTER_PARAMS_H
