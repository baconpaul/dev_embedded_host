#include "params.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace sawfilter
{

namespace
{
constexpr uint32_t kStateVersion = 1;
constexpr uint8_t kMagic[4] = {'S', 'A', 'W', 'F'};

void putU32(std::vector<uint8_t> &out, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        out.push_back((uint8_t)(v >> (8 * i)));
}

void putF64(std::vector<uint8_t> &out, double d)
{
    uint64_t v;
    std::memcpy(&v, &d, 8);
    for (int i = 0; i < 8; ++i)
        out.push_back((uint8_t)(v >> (8 * i)));
}

uint32_t getU32(const uint8_t *p)
{
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i)
        v |= (uint32_t)p[i] << (8 * i);
    return v;
}

double getF64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v |= (uint64_t)p[i] << (8 * i);
    double d;
    std::memcpy(&d, &v, 8);
    return d;
}
} // namespace

Values defaultValues()
{
    Values v{};
    for (int i = 0; i < kNumParams; ++i)
        v[(size_t)i] = kParams[(size_t)i].def;
    return v;
}

int paramIndex(clap_id id)
{
    for (int i = 0; i < kNumParams; ++i)
        if (kParams[(size_t)i].id == id)
            return i;
    return -1;
}

double clampValue(int index, double v)
{
    auto &p = kParams[(size_t)index];
    if (!std::isfinite(v))
        return p.def;
    return std::clamp(v, p.min, p.max);
}

double toNormalised(int index, double v)
{
    auto &p = kParams[(size_t)index];
    return std::clamp((v - p.min) / (p.max - p.min), 0.0, 1.0);
}

double fromNormalised(int index, double n)
{
    auto &p = kParams[(size_t)index];
    return p.min + std::clamp(n, 0.0, 1.0) * (p.max - p.min);
}

double cutoffHz(double v)
{
    return 20.0 * std::pow(1000.0, std::clamp(v, 0.0, 1.0));
}

double cutoffFromHz(double hz)
{
    return std::clamp(std::log(std::max(hz, 1e-3) / 20.0) / std::log(1000.0), 0.0, 1.0);
}

double dbToGain(double db)
{
    return std::pow(10.0, db / 20.0);
}

std::string formatValue(clap_id id, double v)
{
    char buf[64];
    switch (id) {
    case kCutoff: {
        double hz = cutoffHz(v);
        if (hz >= 1000.0)
            std::snprintf(buf, sizeof(buf), "%.2f kHz", hz / 1000.0);
        else
            std::snprintf(buf, sizeof(buf), "%.0f Hz", hz);
        break;
    }
    case kResonance:
        std::snprintf(buf, sizeof(buf), "%.0f %%", v * 100.0);
        break;
    case kRelease:
        if (v < 1.0)
            std::snprintf(buf, sizeof(buf), "%.0f ms", v * 1000.0);
        else
            std::snprintf(buf, sizeof(buf), "%.2f s", v);
        break;
    case kVolume:
        std::snprintf(buf, sizeof(buf), "%.1f dB", v);
        break;
    default:
        std::snprintf(buf, sizeof(buf), "%g", v);
        break;
    }
    return buf;
}

bool parseValue(clap_id id, const char *text, double &v)
{
    int index = paramIndex(id);
    if (index < 0 || !text)
        return false;
    char *end = nullptr;
    double n = std::strtod(text, &end);
    if (end == text || !std::isfinite(n))
        return false;
    while (*end == ' ')
        ++end;
    bool kilo = *end == 'k' || *end == 'K';
    bool milli = end[0] == 'm' && end[1] == 's';
    bool percent = *end == '%';
    switch (id) {
    case kCutoff:
        v = cutoffFromHz(kilo ? n * 1000.0 : n);
        break;
    case kResonance:
        v = percent || n > 1.0 ? n / 100.0 : n;
        break;
    case kRelease:
        v = milli ? n / 1000.0 : n;
        break;
    default:
        v = n;
        break;
    }
    v = clampValue(index, v);
    return true;
}

std::vector<uint8_t> saveState(const Values &v)
{
    std::vector<uint8_t> out(kMagic, kMagic + 4);
    putU32(out, kStateVersion);
    putU32(out, (uint32_t)kNumParams);
    for (int i = 0; i < kNumParams; ++i) {
        putU32(out, kParams[(size_t)i].id);
        putF64(out, v[(size_t)i]);
    }
    return out;
}

bool loadState(const uint8_t *data, size_t size, Values &v)
{
    v = defaultValues();
    if (!data || size < 4 || std::memcmp(data, kMagic, 4) != 0)
        return false;
    if (size < 12)
        return true;
    // later versions only append, so any version reads as far as it goes
    uint32_t count = getU32(data + 8);
    size_t pos = 12;
    for (uint32_t i = 0; i < count && pos + 12 <= size; ++i, pos += 12) {
        int index = paramIndex(getU32(data + pos));
        if (index >= 0)
            v[(size_t)index] = clampValue(index, getF64(data + pos + 4));
    }
    return true;
}

} // namespace sawfilter
