#include "font.h"

#include "stb_truetype.h"

#include <unordered_map>

namespace deh
{

extern const unsigned char kInterSemiBold[];
extern const size_t kInterSemiBold_size;

struct Font::Impl
{
    stbtt_fontinfo info{};
    bool ok{false};
    int ascent{0}, descent{0}, capHeight{0};
    std::unordered_map<uint64_t, Glyph> cache;

    float scale(int px) const { return stbtt_ScaleForMappingEmToPixels(&info, (float)px); }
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
    uint64_t key = ((uint64_t)(uint32_t)px << 32) | codepoint;
    auto it = impl_->cache.find(key);
    if (it != impl_->cache.end())
        return it->second;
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
    return impl_->cache.emplace(key, std::move(g)).first->second;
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
    size_t i = 0;
    while (i < s.size()) {
        auto c = (unsigned char)s[i];
        int extra = c < 0x80           ? 0
                    : (c >> 5) == 0x6  ? 1
                    : (c >> 4) == 0xe  ? 2
                    : (c >> 3) == 0x1e ? 3
                                       : -1;
        if (extra < 0 || i + (size_t)extra >= s.size()) {
            out.push_back(0xfffd);
            ++i;
            continue;
        }
        uint32_t cp = extra == 0 ? c : (uint32_t)(c & (0x3f >> extra));
        bool good = true;
        for (int k = 1; k <= extra; ++k) {
            auto cc = (unsigned char)s[i + (size_t)k];
            if ((cc & 0xc0) != 0x80) {
                good = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3f);
        }
        if (!good) {
            out.push_back(0xfffd);
            ++i;
            continue;
        }
        out.push_back(cp);
        i += (size_t)extra + 1;
    }
}

} // namespace deh
