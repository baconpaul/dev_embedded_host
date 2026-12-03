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

#ifndef DEH_CANVAS_FONT_H
#define DEH_CANVAS_FONT_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace deh
{

// an outline font rasterised by stb_truetype; glyphs are cached, so main thread only
class Font
{
  public:
    struct Glyph
    {
        int width{0}, height{0};
        // from the pen on the baseline to the bitmap's top left, y down
        int left{0}, top{0};
        double advance{0};
        std::vector<uint8_t> alpha;
    };
    // pixels; descent is positive below the baseline
    struct Metrics
    {
        double ascent{0}, descent{0}, capHeight{0};
    };

    // Inter SemiBold, built in
    static Font &ui();

    // the data must outlive the font
    Font(const unsigned char *ttf, size_t size);
    ~Font();
    Font(const Font &) = delete;
    Font &operator=(const Font &) = delete;

    bool valid() const;
    // px is the em size in device pixels; valid until the next glyph call
    const Glyph &glyph(uint32_t codepoint, int px);
    double kern(uint32_t a, uint32_t b, int px) const;
    Metrics metrics(int px) const;
    double width(std::string_view utf8, int px);
    size_t cachedGlyphs() const;

    // U+FFFD for each maximal invalid subsequence
    static void decode(std::string_view utf8, std::vector<uint32_t> &out);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace deh

#endif // DEH_CANVAS_FONT_H
