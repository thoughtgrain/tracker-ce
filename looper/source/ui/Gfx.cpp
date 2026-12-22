#include "Gfx.h"

#include "DisplayDriver.h"
#include "NewDisplay/CompressionRLE.h"
#include "Platform.h"
#include "RobotoMono-Bold_17_L4.h"
#include "RobotoMono-Light_14_L4.h"
#include "RobotoMono-Light_17_L4.h"
#include "RobotoMono-Regular_12_L4.h"
#include "RobotoMono-Regular_14_L4.h"

#include <cstring>

namespace looper
{
namespace
{
// FT81x display-list words.
constexpr uint32_t kBitmaps = 1, kLines = 3, kLineStrip = 4, kRects = 9;
inline uint32_t clearColour(uint32_t rgb) { return (0x02u << 24) | (rgb & 0xFFFFFF); }
inline uint32_t clearAll() { return (0x26u << 24) | 7; }
inline uint32_t colourRgb(uint32_t rgb) { return (0x04u << 24) | (rgb & 0xFFFFFF); }
inline uint32_t colourA(uint8_t a) { return (0x10u << 24) | a; }
inline uint32_t beginPrim(uint32_t p) { return (0x1Fu << 24) | p; }
inline uint32_t endPrim() { return 0x21u << 24; }
inline uint32_t lineWidth(uint32_t w) { return (0x0Eu << 24) | (w & 0xFFF); }
inline uint32_t vertexFormat(uint32_t f) { return (0x27u << 24) | (f & 7); }
inline uint32_t vertex2f(int x, int y) { return (1u << 30) | (((uint32_t)x & 0x7FFF) << 15) | ((uint32_t)y & 0x7FFF); }
inline uint32_t vertex2ii(int x, int y, uint32_t handle, uint32_t cell)
{
    return (2u << 30) | (((uint32_t)x & 511) << 21) | (((uint32_t)y & 511) << 12) | ((handle & 31) << 7) | (cell & 127);
}
inline uint32_t bitmapHandle(uint32_t h) { return (0x05u << 24) | (h & 31); }
inline uint32_t cell(uint32_t c) { return (0x06u << 24) | (c & 127); }
inline uint32_t bitmapSource(uint32_t a) { return (0x01u << 24) | (a & 0x3FFFFF); }
inline uint32_t bitmapLayout(uint32_t format, uint32_t stride, uint32_t height)
{
    return (0x07u << 24) | ((format & 31) << 19) | ((stride & 1023) << 9) | (height & 511);
}
inline uint32_t bitmapLayoutH(uint32_t stride, uint32_t height) { return (0x28u << 24) | (((stride >> 10) & 3) << 2) | ((height >> 9) & 3); }
inline uint32_t bitmapSize(uint32_t w, uint32_t h) { return (0x08u << 24) | ((w & 511) << 9) | (h & 511); } // nearest, border
inline uint32_t bitmapSizeH(uint32_t w, uint32_t h) { return (0x29u << 24) | (((w >> 9) & 3) << 2) | ((h >> 9) & 3); }
constexpr uint32_t kFormatL1 = 1;
constexpr uint32_t kScratchHandle = 15; // the bitmap handle bitmap1() borrows

struct FontSource
{
    const CompressedData* data;
    int count;
};
} // namespace

void Gfx::init(DisplayDriver* driver, Timer* timer, uint8_t* scratch)
{
    driver_ = driver;
    timer_ = timer;
    loadFonts(scratch);
}

void Gfx::loadFonts(uint8_t* scratch)
{
    const FontSource sources[kFontCount] = {
        { Roboto_Mono_Light_14_L4_compressed, sizeof(Roboto_Mono_Light_14_L4_compressed) / sizeof(CompressedData) },
        { Roboto_Mono_Light_17_L4_compressed, sizeof(Roboto_Mono_Light_17_L4_compressed) / sizeof(CompressedData) },
        { Roboto_Mono_Regular_14_L4_compressed, sizeof(Roboto_Mono_Regular_14_L4_compressed) / sizeof(CompressedData) },
        { Roboto_Mono_Bold_17_L4_compressed, sizeof(Roboto_Mono_Bold_17_L4_compressed) / sizeof(CompressedData) },
        { Roboto_Mono_Regular_12_L4_compressed, sizeof(Roboto_Mono_Regular_12_L4_compressed) / sizeof(CompressedData) },
    };
    uint32_t address = 0;
    for (int i = 0; i < kFontCount; i++)
    {
        // A converted FT81x font: 148 bytes of metrics (128 widths, then format, stride,
        // width and height as 32-bit words), then the glyphs it has, in character order.
        decompress(sources[i].data, sources[i].count, scratch);
        FontInfo& f = fonts_[i];
        memcpy(f.widths, scratch, 128);
        f.format = scratch[128];
        f.stride = scratch[132];
        f.width = scratch[136];
        f.height = scratch[140];
        int glyphs = 0, first = 127;
        for (int c = 0; c < 128; c++)
        {
            if (f.widths[c])
            {
                glyphs++;
                if (c < first)
                    first = c;
            }
        }
        const uint32_t size = 148 + (uint32_t)glyphs * f.stride * f.height;
        address = (address + 3) & ~3u;
        driver_->writeFontRAMG(scratch, size, address);
        // Moved back by the glyphs the font leaves out, so a cell number is a character code.
        f.source = address + 148 - (uint32_t)first * f.stride * f.height;
        address += size;
    }

    // One blank frame that points each font's handle at its glyphs. The chip keeps that.
    begin();
    for (int i = 0; i < kFontCount; i++)
    {
        const FontInfo& f = fonts_[i];
        put(bitmapHandle((uint32_t)i + 1));
        put(bitmapSource(f.source));
        put(bitmapLayoutH(f.stride, f.height));
        put(bitmapLayout(f.format, f.stride, f.height));
        put(bitmapSizeH(f.width, f.height));
        put(bitmapSize(f.width, f.height));
    }
    end();
}

bool Gfx::ready()
{
    if (!swapAsked_)
        return true;
    // A swap happens at the panel's next frame. With the panel off there is none: give up
    // waiting after a while instead of freezing the screen for good.
    if (!driver_->isDisplayListSwapPending() || timer_->millis() - swapAskedMs_ > 100)
    {
        swapAsked_ = false;
        return true;
    }
    return false;
}

void Gfx::begin(uint32_t background)
{
    count_ = 0;
    overflow_ = false;
    put(clearColour(background));
    put(clearAll());
    put(vertexFormat(0));
    put(lineWidth(16));
}

bool Gfx::end()
{
    if (overflow_)
    {
        overflows_++;
        return false;
    }
    words_[count_++] = 0; // DISPLAY
    lastWords_ = count_;
    while (!ready())
    {
    }
    driver_->writeDisplayList(0, words_, count_);
    driver_->swapDisplayList();
    swapAsked_ = true;
    swapAskedMs_ = timer_->millis();
    return true;
}

void Gfx::put(uint32_t word)
{
    if (count_ >= kMaxWords)
    {
        overflow_ = true;
        return;
    }
    words_[count_++] = word;
}

void Gfx::colour(uint32_t rgb)
{
    put(colourRgb(rgb));
}

void Gfx::alpha(uint8_t a)
{
    put(colourA(a));
}

void Gfx::rect(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    // The chip grows a rectangle by the line width (one pixel) on every side.
    put(beginPrim(kRects));
    put(vertex2f(x + 1, y + 1));
    put(vertex2f(x + w - 1, y + h - 1));
    put(endPrim());
}

void Gfx::outline(int x, int y, int w, int h)
{
    put(beginPrim(kRects));
    put(vertex2f(x + 1, y + 1));
    put(vertex2f(x + w - 1, y + 1));
    put(vertex2f(x + 1, y + h - 1));
    put(vertex2f(x + w - 1, y + h - 1));
    put(vertex2f(x + 1, y + 1));
    put(vertex2f(x + 1, y + h - 1));
    put(vertex2f(x + w - 1, y + 1));
    put(vertex2f(x + w - 1, y + h - 1));
    put(endPrim());
}

void Gfx::line(int x0, int y0, int x1, int y1, int width16)
{
    if (width16 != 16)
        put(lineWidth((uint32_t)width16));
    put(beginPrim(kLines));
    put(vertex2f(x0, y0));
    put(vertex2f(x1, y1));
    put(endPrim());
    if (width16 != 16)
        put(lineWidth(16));
}

void Gfx::beginRound(int radius)
{
    round_ = radius < 1 ? 1 : radius;
    put(lineWidth((uint32_t)round_ * 16));
    put(beginPrim(kRects));
}

void Gfx::roundRect(int x, int y, int w, int h)
{
    // The chip grows a rectangle by the line width on every side, which is what rounds it.
    if (w < 2 * round_)
        w = 2 * round_;
    put(vertex2f(x + round_, y + round_));
    put(vertex2f(x + w - round_, y + h - round_));
}

void Gfx::endRound()
{
    put(endPrim());
    put(lineWidth(16));
}

void Gfx::bitmap1Scaled(uint32_t address,
                        int x,
                        int y,
                        int w,
                        int h,
                        int stride,
                        int outW,
                        int outH)
{
    put(bitmapHandle(kScratchHandle));
    put(cell(0));
    put(bitmapSource(address));
    put(bitmapLayoutH((uint32_t)stride, (uint32_t)h));
    put(bitmapLayout(kFormatL1, (uint32_t)stride, (uint32_t)h));
    put(bitmapSizeH((uint32_t)outW, (uint32_t)outH));
    put(bitmapSize((uint32_t)outW, (uint32_t)outH));
    // Source pixels per screen pixel, 8.8. Put back to 1:1 after: the fonts are bitmaps too.
    put((0x15u << 24) | (uint32_t)((w * 256 + outW / 2) / outW));
    put((0x19u << 24) | (uint32_t)((h * 256 + outH / 2) / outH));
    put(beginPrim(kBitmaps));
    put(vertex2f(x, y));
    put(endPrim());
    put((0x15u << 24) | 256);
    put((0x19u << 24) | 256);
}

void Gfx::beginLines(int width16)
{
    put(lineWidth((uint32_t)width16));
    put(beginPrim(kLines));
}

void Gfx::segment(int x0, int y0, int x1, int y1)
{
    put(vertex2f(x0, y0));
    put(vertex2f(x1, y1));
}

void Gfx::beginStrip(int width16)
{
    put(lineWidth((uint32_t)width16));
    put(beginPrim(kLineStrip));
}

void Gfx::point(int x, int y)
{
    put(vertex2f(x, y));
}

void Gfx::endLines()
{
    put(endPrim());
    put(lineWidth(16));
}

int Gfx::textWidth(Font font, const char* string) const
{
    const FontInfo& f = fonts_[font - 1];
    int width = 0;
    for (const char* c = string; *c; c++)
        width += f.widths[(uint8_t)*c & 127];
    return width;
}

void Gfx::text(Font font, int x, int y, const char* string, Align align)
{
    const FontInfo& f = fonts_[font - 1];
    if (align == kCentre)
        x -= textWidth(font, string) / 2;
    else if (align == kRight)
        x -= textWidth(font, string);
    put(beginPrim(kBitmaps));
    bool handleSet = false;
    for (const char* c = string; *c; c++)
    {
        const uint32_t code = (uint8_t)*c & 127;
        if (code != ' ' && f.widths[code] != 0 && x >= 0 && y >= 0)
        {
            if (x < 512)
            {
                put(vertex2ii(x, y, font, code));
                handleSet = false; // VERTEX2II leaves its own handle and cell selected
            }
            else
            {
                if (!handleSet)
                {
                    put(bitmapHandle(font));
                    handleSet = true;
                }
                put(cell(code));
                put(vertex2f(x, y));
            }
        }
        x += f.widths[code];
    }
    put(endPrim());
}

void Gfx::textUp(Font font, int x, int bottom, const char* string)
{
    const FontInfo& f = fonts_[font - 1];
    // Each glyph is drawn in a square box, sampled a quarter turn round: going down the
    // screen is going back along the glyph, going right is going down it.
    const uint32_t side = f.width > f.height ? f.width : f.height;
    put(bitmapHandle(font));
    put(bitmapSizeH(side, side));
    put(bitmapSize(side, side));
    put((0x15u << 24) | 0);                               // A
    put((0x16u << 24) | ((uint32_t)-256 & 0x1FFFF));      // B
    put((0x17u << 24) | (((side - 1) * 256) & 0xFFFFFF)); // C
    put((0x18u << 24) | 256);                             // D
    put((0x19u << 24) | 0);                               // E
    put(beginPrim(kBitmaps));
    int y = bottom;
    for (const char* c = string; *c; c++)
    {
        const uint32_t code = (uint8_t)*c & 127;
        if (code != ' ' && f.widths[code] != 0 && y - (int)side >= 0 && x >= 0)
        {
            put(cell(code));
            put(vertex2f(x, y - (int)side));
        }
        y -= f.widths[code];
    }
    put(endPrim());
    // Back to upright: the transform and the size belong to everything drawn after.
    put((0x15u << 24) | 256);
    put((0x16u << 24) | 0);
    put((0x17u << 24) | 0);
    put((0x18u << 24) | 0);
    put((0x19u << 24) | 256);
    put(bitmapSizeH(f.width, f.height));
    put(bitmapSize(f.width, f.height));
}

void Gfx::bitmap1(uint32_t address, int x, int y, int w, int h, int stride)
{
    put(bitmapHandle(kScratchHandle));
    put(cell(0));
    put(bitmapSource(address));
    put(bitmapLayoutH((uint32_t)stride, (uint32_t)h));
    put(bitmapLayout(kFormatL1, (uint32_t)stride, (uint32_t)h));
    put(bitmapSizeH((uint32_t)w, (uint32_t)h));
    put(bitmapSize((uint32_t)w, (uint32_t)h));
    put(beginPrim(kBitmaps));
    put(vertex2f(x, y));
    put(endPrim());
}

void Gfx::upload(uint32_t address, const uint8_t* data, uint32_t bytes)
{
    driver_->writeDataRAMG(data, bytes, address);
}

} // namespace looper
