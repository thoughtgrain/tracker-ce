// Stand-ins for the FT812's ROM fonts 16-31.
//
// The real ones are Bridgetek's and live in the chip, so they can't ship here. What the firmware
// needs from them is the metric block (it reads widths through the pointer at 0x2FFFFC to place
// text, core/libs/NewDisplay/display.cpp fontMetrics) and glyphs to draw. The heights and
// formats below match the datasheet's ROM font table; the widths are a monospaced estimate, so
// text on the start screen and the test screens lands close to where the device puts it, not
// exactly there. The glyphs are filled in by the renderer's font builder (Ft812Renderer.cpp).
#include "Ft812Model.h"

#include <cstring>

namespace
{
struct RomFont
{
    uint8_t format; // 1 = L1, 2 = L4
    uint8_t width;
    uint8_t height;
};

// Fonts 16..31
constexpr RomFont kRomFonts[16] = {
    { 1, 8, 8 },   { 1, 8, 8 },   { 1, 8, 16 },  { 1, 8, 16 },  { 1, 7, 13 },  { 1, 9, 17 },
    { 1, 10, 20 }, { 1, 11, 22 }, { 1, 14, 29 }, { 1, 19, 38 }, { 2, 8, 16 },  { 2, 10, 20 },
    { 2, 12, 25 }, { 2, 14, 28 }, { 2, 17, 36 }, { 2, 23, 49 },
};

constexpr uint32_t kBlocksAddress = 0x2F0000;
constexpr uint32_t kGlyphsAddress = 0x201000;

void put32(uint8_t* at, uint32_t v)
{
    memcpy(at, &v, 4);
}
} // namespace

void Ft812Model::buildRomFonts()
{
    uint8_t* rom = rom_.data();
    put32(&rom[kRomFontTablePointer - kRom], kBlocksAddress);

    uint32_t glyphs = kGlyphsAddress;
    for (int i = 0; i < 16; i++)
    {
        const RomFont& f = kRomFonts[i];
        uint8_t* block = &rom[kBlocksAddress - kRom + i * kRomFontBlockSize];
        for (int c = 0; c < 128; c++)
        {
            block[c] = c >= 32 ? f.width : 0;
        }
        const uint32_t stride = f.format == 1 ? (f.width + 7) / 8 : (f.width + 1) / 2;
        put32(&block[128], f.format);
        put32(&block[132], stride);
        put32(&block[136], f.width);
        put32(&block[140], f.height);
        // Glyph c is at pointer + c * stride * height, as on the chip.
        put32(&block[144], glyphs);
        glyphs += 128 * stride * f.height;
        glyphs = (glyphs + 3) & ~3u;
    }
}

// Where font `index` (16..31) keeps its glyphs, for the renderer's font builder.
uint32_t ft812RomFontGlyphs(const uint8_t* rom, int font, uint32_t& stride, uint32_t& width,
                            uint32_t& height, uint32_t& format)
{
    const uint8_t* block = rom + (kBlocksAddress - 0x200000) + (font - 16) * 148;
    uint32_t pointer;
    memcpy(&format, &block[128], 4);
    memcpy(&stride, &block[132], 4);
    memcpy(&width, &block[136], 4);
    memcpy(&height, &block[140], 4);
    memcpy(&pointer, &block[144], 4);
    return pointer;
}
