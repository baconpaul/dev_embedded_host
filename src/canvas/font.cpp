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

#include "font.h"

#include "stb_truetype.h"
#include "utf8.h"

#include <algorithm>
#include <unordered_map>

namespace deh
{

extern const unsigned char kInterSemiBold[];
extern const size_t kInterSemiBold_size;

namespace
{
// a view draws in a handful of sizes; a resize or zoom walks through others
constexpr size_t kCachedSizes = 6;
constexpr size_t kGlyphsPerSize = 512;
} // namespace

struct Font::Impl
{
    stbtt_fontinfo info{};
    bool ok{false};
    int ascent{0}, descent{0}, capHeight{0};
    struct Size
    {
        int px;
        uint64_t used;
        std::unordered_map<uint32_t, Glyph> glyphs;
    };
    std::vector<Size> sizes;
    uint64_t tick{0};

    float scale(int px) const { return stbtt_ScaleForMappingEmToPixels(&info, (float)px); }

    std::unordered_map<uint32_t, Glyph> &cacheFor(int px)
    {
        ++tick;
        for (auto &s : sizes) {
            if (s.px == px) {
                s.used = tick;
                return s.glyphs;
            }
        }
        if (sizes.size() >= kCachedSizes) {
            auto lru = std::min_element(sizes.begin(), sizes.end(),
                                        [](auto &a, auto &b) { return a.used < b.used; });
            sizes.erase(lru);
        }
        sizes.push_back({px, tick, {}});
        return sizes.back().glyphs;
    }
};

Font &Font::ui()
{
    static Font font(kInterSemiBold, kInterSemiBold_size);
    return font;
}

Font::Font(const unsigned char *ttf, size_t size) : impl_(std::make_unique<Impl>())
{
    if (!ttf || size < 12 || stbtt_GetNumberOfFonts(ttf) < 1)
        return;
    int offset = stbtt_GetFontOffsetForIndex(ttf, 0);
    if (offset < 0 || !stbtt_InitFont(&impl_->info, ttf, offset))
        return;
    int gap = 0;
    stbtt_GetFontVMetrics(&impl_->info, &impl_->ascent, &impl_->descent, &gap);
    int x0, y0, x1, y1;
    if (stbtt_GetCodepointBox(&impl_->info, 'H', &x0, &y0, &x1, &y1))
        impl_->capHeight = y1;
    else
        impl_->capHeight = impl_->ascent * 7 / 10;
    impl_->ok = true;
}

Font::~Font() = default;

bool Font::valid() const
{
    return impl_->ok;
}

const Font::Glyph &Font::glyph(uint32_t codepoint, int px)
{
    auto &cache = impl_->cacheFor(px);
    auto it = cache.find(codepoint);
    if (it != cache.end())
        return it->second;
    if (cache.size() >= kGlyphsPerSize)
        cache.clear();
    Glyph g;
    if (impl_->ok && px > 0) {
        float s = impl_->scale(px);
        int index = stbtt_FindGlyphIndex(&impl_->info, (int)codepoint);
        int adv = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&impl_->info, index, &adv, &lsb);
        g.advance = adv * s;
        int x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBox(&impl_->info, index, s, s, &x0, &y0, &x1, &y1);
        g.width = x1 - x0;
        g.height = y1 - y0;
        g.left = x0;
        g.top = y0;
        if (g.width > 0 && g.height > 0) {
            g.alpha.assign((size_t)g.width * (size_t)g.height, 0);
            stbtt_MakeGlyphBitmap(&impl_->info, g.alpha.data(), g.width, g.height, g.width, s, s,
                                  index);
        } else {
            g.width = g.height = 0;
        }
    }
    return cache.emplace(codepoint, std::move(g)).first->second;
}

size_t Font::cachedGlyphs() const
{
    size_t n = 0;
    for (auto &s : impl_->sizes)
        n += s.glyphs.size();
    return n;
}

double Font::kern(uint32_t a, uint32_t b, int px) const
{
    if (!impl_->ok || px <= 0)
        return 0;
    return stbtt_GetCodepointKernAdvance(&impl_->info, (int)a, (int)b) * impl_->scale(px);
}

Font::Metrics Font::metrics(int px) const
{
    if (!impl_->ok || px <= 0)
        return {};
    float s = impl_->scale(px);
    return {impl_->ascent * s, -impl_->descent * s, impl_->capHeight * s};
}

double Font::width(std::string_view utf8, int px)
{
    std::vector<uint32_t> cps;
    decode(utf8, cps);
    double w = 0;
    for (size_t i = 0; i < cps.size(); ++i) {
        w += glyph(cps[i], px).advance;
        if (i + 1 < cps.size())
            w += kern(cps[i], cps[i + 1], px);
    }
    return w;
}

void Font::decode(std::string_view s, std::vector<uint32_t> &out)
{
    out.clear();
    forEachCodepoint(s, [&](uint32_t cp) { out.push_back(cp); });
}

} // namespace deh
