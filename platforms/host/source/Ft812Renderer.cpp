#include "Ft812Renderer.h"
#include "Ft812Model.h"
#include "Script.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO_OFF
#include "stb_image_write.h"

namespace
{
constexpr int W = Ft812Model::kWidth;
constexpr int H = Ft812Model::kHeight;

enum Prim : uint32_t
{
    kBitmaps = 1,
    kPoints = 2,
    kLines = 3,
    kLineStrip = 4,
    kEdgeStripR = 5,
    kEdgeStripL = 6,
    kEdgeStripA = 7,
    kEdgeStripB = 8,
    kRects = 9,
};

// Bitmap handle state. It belongs to the chip, not to a display list: a list that sets a
// handle up leaves it that way for the lists after it (cDisplay::bindFonts relies on this).
struct Handle
{
    uint32_t source = 0;
    uint32_t format = 0;
    uint32_t stride = 0; // bytes, with BITMAP_LAYOUT_H
    uint32_t layoutHeight = 0;
    uint32_t filter = 0;
    uint32_t wrapX = 0;
    uint32_t wrapY = 0;
    uint32_t width = 0; // with BITMAP_SIZE_H, 0 = 2048
    uint32_t height = 0;
    uint32_t strideHigh = 0;
    uint32_t layoutHeightHigh = 0;
    uint32_t widthHigh = 0;
    uint32_t heightHigh = 0;
};

struct Context
{
    uint8_t r = 255, g = 255, b = 255, a = 255;
    uint8_t clearR = 0, clearG = 0, clearB = 0, clearA = 0;
    uint8_t clearStencil = 0;
    uint32_t pointSize = 16;
    uint32_t lineWidth = 16;
    int32_t scissorX = 0, scissorY = 0, scissorW = 2048, scissorH = 2048;
    uint32_t handle = 0;
    uint32_t cell = 0;
    uint32_t alphaFunc = 7, alphaRef = 0;
    uint32_t stencilFunc = 7, stencilRef = 0, stencilMask = 255;
    uint32_t stencilFail = 1, stencilPass = 1, stencilWriteMask = 255;
    uint32_t blendSrc = 2, blendDst = 4;
    bool maskR = true, maskG = true, maskB = true, maskA = true;
    int32_t tA = 256, tB = 0, tC = 0, tD = 0, tE = 256, tF = 0;
    uint32_t vertexFormat = 4;
    int32_t translateX = 0, translateY = 0; // 1/16 px
    uint32_t palette = 0;
};

struct Texel
{
    uint8_t r, g, b, a;
};

int32_t signExtend(uint32_t v, int bits)
{
    const uint32_t m = 1u << (bits - 1);
    v &= (1u << bits) - 1;
    return (int32_t)((v ^ m) - m);
}

uint32_t bitsPerPixel(uint32_t format)
{
    switch (format)
    {
        case 1: return 1;
        case 17: return 2;
        case 2: return 4;
        case 0:
        case 6:
        case 7:
        case 14:
        case 15: return 16;
        default: return 8;
    }
}

class Raster
{
  public:
    Raster(const Ft812Model& chip, Handle* handles, bool draw)
      : chip_(chip), handles_(handles), draw_(draw)
    {
        if (draw_)
        {
            color_.assign(W * H * 4, 0);
            stencil_.assign(W * H, 0);
        }
    }

    void run(const uint32_t* list)
    {
        uint32_t pc = 0;
        uint32_t callStack[4];
        int callDepth = 0;
        for (int guard = 0; guard < 65536 && pc < Ft812Model::kDlWords; guard++)
        {
            const uint32_t w = list[pc++];
            const uint32_t top = w >> 30;
            if (top == 1) // VERTEX2F
            {
                const float scale = 1.0f / (float)(1u << std::min<uint32_t>(ctx_.vertexFormat, 4));
                vertex(signExtend(w >> 15, 15) * scale + ctx_.translateX / 16.0f,
                       signExtend(w, 15) * scale + ctx_.translateY / 16.0f, ctx_.handle, ctx_.cell);
                continue;
            }
            if (top == 2) // VERTEX2II
            {
                vertex((float)((w >> 21) & 511) + ctx_.translateX / 16.0f,
                       (float)((w >> 12) & 511) + ctx_.translateY / 16.0f, (w >> 7) & 31, w & 127);
                continue;
            }
            const uint32_t op = w >> 24;
            if (op == 0x00) // DISPLAY
                break;
            if (op == 0x1D || op == 0x1E) // CALL, JUMP
            {
                if (op == 0x1D)
                {
                    if (callDepth == 4)
                        break;
                    callStack[callDepth++] = pc;
                }
                pc = w & 0xFFFF;
                continue;
            }
            if (op == 0x24) // RETURN
            {
                if (callDepth == 0)
                    break;
                pc = callStack[--callDepth];
                continue;
            }
            if (op == 0x25) // MACRO: runs the word in REG_MACRO_0/1
            {
                execute(chip_.reg32(0x3020D8 + 4 * (w & 1)));
                continue;
            }
            execute(w);
        }
    }

    const std::vector<uint8_t>& color() const { return color_; }

  private:
    const Ft812Model& chip_;
    Handle* handles_;
    bool draw_;
    std::vector<uint8_t> color_;
    std::vector<uint8_t> stencil_;
    Context ctx_;
    Context saved_[4];
    int savedDepth_ = 0;
    uint32_t prim_ = 0;
    bool havePrevious_ = false;
    float prevX_ = 0, prevY_ = 0;
    int vertexCount_ = 0;

    Handle& handle() { return handles_[ctx_.handle & 31]; }

    void execute(uint32_t w)
    {
        const uint32_t op = w >> 24;
        switch (op)
        {
            case 0x01: handle().source = w & 0x3FFFFF; break;
            case 0x02:
                ctx_.clearR = (uint8_t)(w >> 16);
                ctx_.clearG = (uint8_t)(w >> 8);
                ctx_.clearB = (uint8_t)w;
                break;
            case 0x03: break; // TAG
            case 0x04:
                ctx_.r = (uint8_t)(w >> 16);
                ctx_.g = (uint8_t)(w >> 8);
                ctx_.b = (uint8_t)w;
                break;
            case 0x05: ctx_.handle = w & 31; break;
            case 0x06: ctx_.cell = w & 127; break;
            case 0x07:
            {
                Handle& h = handle();
                h.format = (w >> 19) & 31;
                h.stride = ((w >> 9) & 1023) | (h.strideHigh << 10);
                h.layoutHeight = (w & 511) | (h.layoutHeightHigh << 9);
                break;
            }
            case 0x08:
            {
                Handle& h = handle();
                h.filter = (w >> 20) & 1;
                h.wrapX = (w >> 19) & 1;
                h.wrapY = (w >> 18) & 1;
                h.width = ((w >> 9) & 511) | (h.widthHigh << 9);
                h.height = (w & 511) | (h.heightHigh << 9);
                break;
            }
            case 0x09:
                ctx_.alphaFunc = (w >> 8) & 7;
                ctx_.alphaRef = w & 255;
                break;
            case 0x0A:
                ctx_.stencilFunc = (w >> 16) & 15;
                ctx_.stencilRef = (w >> 8) & 255;
                ctx_.stencilMask = w & 255;
                break;
            case 0x0B:
                ctx_.blendSrc = (w >> 3) & 7;
                ctx_.blendDst = w & 7;
                break;
            case 0x0C:
                ctx_.stencilFail = (w >> 3) & 7;
                ctx_.stencilPass = w & 7;
                break;
            case 0x0D: ctx_.pointSize = w & 0x1FFF; break;
            case 0x0E: ctx_.lineWidth = w & 0xFFF; break;
            case 0x0F: ctx_.clearA = (uint8_t)w; break;
            case 0x10: ctx_.a = (uint8_t)w; break;
            case 0x11: ctx_.clearStencil = (uint8_t)w; break;
            case 0x12: break; // CLEAR_TAG
            case 0x13: ctx_.stencilWriteMask = w & 255; break;
            case 0x14: break; // TAG_MASK
            case 0x15: ctx_.tA = signExtend(w, 17); break;
            case 0x16: ctx_.tB = signExtend(w, 17); break;
            case 0x17: ctx_.tC = signExtend(w, 24); break;
            case 0x18: ctx_.tD = signExtend(w, 17); break;
            case 0x19: ctx_.tE = signExtend(w, 17); break;
            case 0x1A: ctx_.tF = signExtend(w, 24); break;
            case 0x1B:
                ctx_.scissorX = (w >> 11) & 2047;
                ctx_.scissorY = w & 2047;
                break;
            case 0x1C:
                ctx_.scissorW = (w >> 12) & 4095;
                ctx_.scissorH = w & 4095;
                break;
            case 0x1F:
                prim_ = w & 15;
                havePrevious_ = false;
                vertexCount_ = 0;
                break;
            case 0x20:
                ctx_.maskR = (w >> 3) & 1;
                ctx_.maskG = (w >> 2) & 1;
                ctx_.maskB = (w >> 1) & 1;
                ctx_.maskA = w & 1;
                break;
            case 0x21:
                prim_ = 0;
                havePrevious_ = false;
                break;
            case 0x22:
                if (savedDepth_ < 4)
                    saved_[savedDepth_++] = ctx_;
                break;
            case 0x23:
                if (savedDepth_ > 0)
                    ctx_ = saved_[--savedDepth_];
                break;
            case 0x26: clear((w >> 2) & 1, (w >> 1) & 1); break;
            case 0x27: ctx_.vertexFormat = w & 7; break;
            case 0x28:
            {
                Handle& h = handle();
                h.strideHigh = (w >> 2) & 3;
                h.layoutHeightHigh = w & 3;
                h.stride = (h.stride & 1023) | (h.strideHigh << 10);
                h.layoutHeight = (h.layoutHeight & 511) | (h.layoutHeightHigh << 9);
                break;
            }
            case 0x29:
            {
                Handle& h = handle();
                h.widthHigh = (w >> 2) & 3;
                h.heightHigh = w & 3;
                h.width = (h.width & 511) | (h.widthHigh << 9);
                h.height = (h.height & 511) | (h.heightHigh << 9);
                break;
            }
            case 0x2A: ctx_.palette = w & 0x3FFFFF; break;
            case 0x2B: ctx_.translateX = signExtend(w, 17); break;
            case 0x2C: ctx_.translateY = signExtend(w, 17); break;
            default: break; // NOP and anything unknown
        }
    }

    // -- pixels -------------------------------------------------------------------------------
    bool inScissor(int x, int y) const
    {
        return x >= ctx_.scissorX && x < ctx_.scissorX + ctx_.scissorW && y >= ctx_.scissorY &&
               y < ctx_.scissorY + ctx_.scissorH;
    }

    void clear(bool c, bool s)
    {
        if (!draw_)
            return;
        const int x0 = std::max(0, ctx_.scissorX), y0 = std::max(0, ctx_.scissorY);
        const int x1 = std::min(W, ctx_.scissorX + ctx_.scissorW), y1 = std::min(H, ctx_.scissorY + ctx_.scissorH);
        for (int y = y0; y < y1; y++)
        {
            for (int x = x0; x < x1; x++)
            {
                if (c)
                {
                    uint8_t* p = &color_[(y * W + x) * 4];
                    p[0] = ctx_.clearR;
                    p[1] = ctx_.clearG;
                    p[2] = ctx_.clearB;
                    p[3] = ctx_.clearA;
                }
                if (s)
                    stencil_[y * W + x] = ctx_.clearStencil;
            }
        }
    }

    static bool compare(uint32_t func, uint32_t a, uint32_t b)
    {
        switch (func)
        {
            case 0: return false;
            case 1: return a < b;
            case 2: return a <= b;
            case 3: return a > b;
            case 4: return a >= b;
            case 5: return a == b;
            case 6: return a != b;
            default: return true;
        }
    }

    uint8_t stencilOp(uint32_t op, uint8_t value) const
    {
        switch (op)
        {
            case 0: return 0;
            case 2: return (uint8_t)ctx_.stencilRef;
            case 3: return value == 255 ? 255 : value + 1;
            case 4: return value == 0 ? 0 : value - 1;
            case 5: return (uint8_t)~value;
            default: return value;
        }
    }

    static float factor(uint32_t f, float srcA, float dstA)
    {
        switch (f)
        {
            case 0: return 0.0f;
            case 1: return 1.0f;
            case 2: return srcA;
            case 3: return dstA;
            case 4: return 1.0f - srcA;
            case 5: return 1.0f - dstA;
            default: return 1.0f;
        }
    }

    // One fragment: the colour, already multiplied by COLOR_RGB/COLOR_A, and its coverage.
    void fragment(int x, int y, Texel t, float coverage)
    {
        if (x < 0 || y < 0 || x >= W || y >= H || !inScissor(x, y))
            return;
        const float a = t.a * coverage;
        const uint32_t ai = (uint32_t)lrintf(a);
        if (!compare(ctx_.alphaFunc, ai, ctx_.alphaRef))
            return;
        uint8_t& st = stencil_[y * W + x];
        const bool pass =
          compare(ctx_.stencilFunc, ctx_.stencilRef & ctx_.stencilMask, st & ctx_.stencilMask);
        const uint8_t next = stencilOp(pass ? ctx_.stencilPass : ctx_.stencilFail, st);
        st = (uint8_t)((st & ~ctx_.stencilWriteMask) | (next & ctx_.stencilWriteMask));
        if (!pass)
            return;

        uint8_t* p = &color_[(y * W + x) * 4];
        const float srcA = a / 255.0f, dstA = p[3] / 255.0f;
        const float fs = factor(ctx_.blendSrc, srcA, dstA);
        const float fd = factor(ctx_.blendDst, srcA, dstA);
        auto mix = [&](float s, uint8_t d) {
            const float v = s * fs + d * fd;
            return (uint8_t)std::min(255.0f, std::max(0.0f, v + 0.5f));
        };
        const uint8_t nr = mix(t.r, p[0]), ng = mix(t.g, p[1]), nb = mix(t.b, p[2]), na = mix(a, p[3]);
        if (ctx_.maskR)
            p[0] = nr;
        if (ctx_.maskG)
            p[1] = ng;
        if (ctx_.maskB)
            p[2] = nb;
        if (ctx_.maskA)
            p[3] = na;
    }

    Texel flat() const { return Texel{ ctx_.r, ctx_.g, ctx_.b, ctx_.a }; }

    // Shapes with antialiased edges: `inside` is tested at 4x4 points in each pixel.
    template<typename Inside>
    void coverShape(float minX, float minY, float maxX, float maxY, Inside inside)
    {
        const int x0 = std::max(0, (int)floorf(minX)), y0 = std::max(0, (int)floorf(minY));
        const int x1 = std::min(W - 1, (int)ceilf(maxX)), y1 = std::min(H - 1, (int)ceilf(maxY));
        const Texel t = flat();
        for (int y = y0; y <= y1; y++)
        {
            for (int x = x0; x <= x1; x++)
            {
                int hits = 0;
                for (int j = 0; j < 4; j++)
                    for (int i = 0; i < 4; i++)
                        hits += inside(x + (i + 0.5f) / 4.0f, y + (j + 0.5f) / 4.0f) ? 1 : 0;
                if (hits > 0)
                    fragment(x, y, t, hits / 16.0f);
            }
        }
    }

    // -- vertices -----------------------------------------------------------------------------
    void vertex(float x, float y, uint32_t handleIndex, uint32_t cell)
    {
        if (!draw_)
            return;
        switch (prim_)
        {
            case kBitmaps: bitmap(x, y, handleIndex, cell); break;
            case kPoints:
            {
                const float r = ctx_.pointSize / 16.0f;
                coverShape(x - r, y - r, x + r, y + r, [&](float px, float py) {
                    return (px - x) * (px - x) + (py - y) * (py - y) < r * r;
                });
                break;
            }
            case kLines:
            case kLineStrip:
                if (havePrevious_ && (prim_ == kLineStrip || (vertexCount_ & 1)))
                    line(prevX_, prevY_, x, y);
                break;
            case kRects:
                if (havePrevious_ && (vertexCount_ & 1))
                    rect(prevX_, prevY_, x, y);
                break;
            case kEdgeStripR:
            case kEdgeStripL:
            case kEdgeStripA:
            case kEdgeStripB:
                if (havePrevious_)
                    edge(prevX_, prevY_, x, y);
                break;
            default: break;
        }
        prevX_ = x;
        prevY_ = y;
        havePrevious_ = true;
        vertexCount_++;
    }

    static float distanceToSegment(float px, float py, float x0, float y0, float x1, float y1)
    {
        const float dx = x1 - x0, dy = y1 - y0;
        const float len2 = dx * dx + dy * dy;
        float t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0.0f;
        t = std::max(0.0f, std::min(1.0f, t));
        const float ex = x0 + t * dx - px, ey = y0 + t * dy - py;
        return sqrtf(ex * ex + ey * ey);
    }

    // LINE_WIDTH is the half-width: a line is a capsule that far around the segment.
    void line(float x0, float y0, float x1, float y1)
    {
        const float r = ctx_.lineWidth / 16.0f;
        coverShape(std::min(x0, x1) - r, std::min(y0, y1) - r, std::max(x0, x1) + r, std::max(y0, y1) + r,
                   [&](float px, float py) { return distanceToSegment(px, py, x0, y0, x1, y1) < r; });
    }

    // A rectangle grows by LINE_WIDTH on every side, with corners rounded to that radius.
    void rect(float x0, float y0, float x1, float y1)
    {
        const float r = std::max(ctx_.lineWidth / 16.0f, 0.5f);
        const float lx = std::min(x0, x1), hx = std::max(x0, x1), ly = std::min(y0, y1), hy = std::max(y0, y1);
        coverShape(lx - r, ly - r, hx + r, hy + r, [&](float px, float py) {
            const float dx = std::max(0.0f, std::max(lx - px, px - hx));
            const float dy = std::max(0.0f, std::max(ly - py, py - hy));
            return dx * dx + dy * dy < r * r;
        });
    }

    // Edge strips fill from the segment to one side of the screen.
    void edge(float x0, float y0, float x1, float y1)
    {
        const bool horizontal = prim_ == kEdgeStripA || prim_ == kEdgeStripB;
        if (horizontal)
        {
            const float lx = std::min(x0, x1), hx = std::max(x0, x1);
            if (hx <= lx)
                return;
            coverShape(lx, 0, hx, H, [&](float px, float py) {
                if (px < lx || px >= hx)
                    return false;
                const float ey = y0 + (y1 - y0) * (px - x0) / (x1 - x0);
                return prim_ == kEdgeStripA ? py < ey : py >= ey;
            });
        }
        else
        {
            const float ly = std::min(y0, y1), hy = std::max(y0, y1);
            if (hy <= ly)
                return;
            coverShape(0, ly, W, hy, [&](float px, float py) {
                if (py < ly || py >= hy)
                    return false;
                const float ex = x0 + (x1 - x0) * (py - y0) / (y1 - y0);
                return prim_ == kEdgeStripR ? px >= ex : px < ex;
            });
        }
    }

    // -- bitmaps ------------------------------------------------------------------------------
    // Bitmap addresses are 22 bits and wrap: a font whose first glyphs are left out has its
    // source moved back below zero (cDisplay::bindFonts), and the chip comes round to RAM_G.
    uint8_t mem(uint32_t address) const { return chip_.byteAt(address & 0x3FFFFF); }
    uint16_t mem16(uint32_t address) const { return (uint16_t)(mem(address) | (mem(address + 1) << 8)); }

    Texel texel(const Handle& h, uint32_t base, uint32_t tx, uint32_t ty) const
    {
        const uint32_t row = base + ty * h.stride;
        switch (h.format)
        {
            case 1: return Texel{ 255, 255, 255, (uint8_t)(((mem(row + tx / 8) >> (7 - tx % 8)) & 1) * 255) };
            case 17: return Texel{ 255, 255, 255, (uint8_t)(((mem(row + tx / 4) >> (6 - 2 * (tx % 4))) & 3) * 85) };
            case 2:
            {
                const uint8_t v = mem(row + tx / 2);
                return Texel{ 255, 255, 255, (uint8_t)(((tx & 1) ? (v & 15) : (v >> 4)) * 17) };
            }
            case 3: return Texel{ 255, 255, 255, mem(row + tx) };
            case 0:
            {
                const uint16_t v = mem16(row + 2 * tx);
                return Texel{ (uint8_t)(((v >> 10) & 31) * 255 / 31), (uint8_t)(((v >> 5) & 31) * 255 / 31),
                              (uint8_t)((v & 31) * 255 / 31), (uint8_t)((v >> 15) ? 255 : 0) };
            }
            case 4:
            {
                const uint8_t v = mem(row + tx);
                return Texel{ (uint8_t)((v >> 5) * 255 / 7), (uint8_t)(((v >> 2) & 7) * 255 / 7),
                              (uint8_t)((v & 3) * 85), 255 };
            }
            case 5:
            {
                const uint8_t v = mem(row + tx);
                return Texel{ (uint8_t)(((v >> 4) & 3) * 85), (uint8_t)(((v >> 2) & 3) * 85), (uint8_t)((v & 3) * 85),
                              (uint8_t)((v >> 6) * 85) };
            }
            case 6:
            {
                const uint16_t v = mem16(row + 2 * tx);
                return Texel{ (uint8_t)(((v >> 8) & 15) * 17), (uint8_t)(((v >> 4) & 15) * 17), (uint8_t)((v & 15) * 17),
                              (uint8_t)((v >> 12) * 17) };
            }
            case 7:
            {
                const uint16_t v = mem16(row + 2 * tx);
                return Texel{ (uint8_t)((v >> 11) * 255 / 31), (uint8_t)(((v >> 5) & 63) * 255 / 63),
                              (uint8_t)((v & 31) * 255 / 31), 255 };
            }
            case 16: // PALETTED8: ARGB8888 entries
            {
                const uint32_t at = ctx_.palette + 4u * mem(row + tx);
                return Texel{ mem(at + 2), mem(at + 1), mem(at), mem(at + 3) };
            }
            case 14: // PALETTED565
            {
                const uint16_t v = mem16(ctx_.palette + 2u * mem(row + tx));
                return Texel{ (uint8_t)((v >> 11) * 255 / 31), (uint8_t)(((v >> 5) & 63) * 255 / 63),
                              (uint8_t)((v & 31) * 255 / 31), 255 };
            }
            case 15: // PALETTED4444
            {
                const uint16_t v = mem16(ctx_.palette + 2u * mem(row + tx));
                return Texel{ (uint8_t)(((v >> 8) & 15) * 17), (uint8_t)(((v >> 4) & 15) * 17), (uint8_t)((v & 15) * 17),
                              (uint8_t)((v >> 12) * 17) };
            }
            default: return Texel{ 0, 0, 0, 0 }; // TEXT8X8, TEXTVGA, BARGRAPH: unused by the firmware
        }
    }

    // ROM fonts (handles 16-31) have no glyphs in the model (Ft812Fonts.cpp); draw them with
    // the firmware's own Roboto Mono, scaled to the ROM font's cell. Light 17 (handle 2) for
    // the small ones, Bold 17 (handle 4) from 25 px up, once the firmware has set those up.
    bool romFontStandIn(uint32_t handleIndex, const Handle& rom, const Handle*& source) const
    {
        if (handleIndex < 16 || rom.source < Ft812Model::kRom)
            return false;
        const Handle& s = handles_[rom.height >= 25 ? 4 : 2];
        if (s.stride == 0 || s.width == 0 || s.height == 0)
            return false;
        source = &s;
        return true;
    }

    void bitmap(float ox, float oy, uint32_t handleIndex, uint32_t cell)
    {
        const Handle& h = handles_[handleIndex & 31];
        const Handle* standIn = nullptr;
        const bool romFont = romFontStandIn(handleIndex & 31, h, standIn);
        const uint32_t drawW = h.width ? h.width : 2048;
        const uint32_t drawH = h.height ? h.height : 2048;
        const uint32_t layoutH = h.layoutHeight ? h.layoutHeight : 2048;
        if (h.stride == 0)
            return;
        const uint32_t layoutW = h.stride * 8 / bitsPerPixel(h.format);
        const uint32_t base = h.source + cell * h.stride * layoutH;

        const int x0 = std::max({ 0, (int)floorf(ox), ctx_.scissorX });
        const int y0 = std::max({ 0, (int)floorf(oy), ctx_.scissorY });
        const int x1 = std::min({ W, (int)floorf(ox) + (int)drawW, ctx_.scissorX + ctx_.scissorW });
        const int y1 = std::min({ H, (int)floorf(oy) + (int)drawH, ctx_.scissorY + ctx_.scissorH });
        const Texel tint = flat();
        for (int y = y0; y < y1; y++)
        {
            for (int x = x0; x < x1; x++)
            {
                const float rx = x + 0.5f - ox, ry = y + 0.5f - oy;
                const float u = (ctx_.tA * rx + ctx_.tB * ry + ctx_.tC) / 256.0f;
                const float v = (ctx_.tD * rx + ctx_.tE * ry + ctx_.tF) / 256.0f;
                int32_t tx = (int32_t)floorf(u), ty = (int32_t)floorf(v);
                if (h.wrapX)
                    tx = ((tx % (int32_t)layoutW) + (int32_t)layoutW) % (int32_t)layoutW;
                else if (tx < 0 || tx >= (int32_t)layoutW)
                    continue;
                if (h.wrapY)
                    ty = ((ty % (int32_t)layoutH) + (int32_t)layoutH) % (int32_t)layoutH;
                else if (ty < 0 || ty >= (int32_t)layoutH)
                    continue;
                Texel t;
                if (romFont)
                {
                    const Handle& src = *standIn;
                    const uint32_t srcLayoutH = src.layoutHeight ? src.layoutHeight : 2048;
                    const uint32_t sx = (uint32_t)tx * src.width / std::max<uint32_t>(h.width, 1);
                    const uint32_t sy = (uint32_t)ty * src.height / std::max<uint32_t>(layoutH, 1);
                    t = texel(src, src.source + cell * src.stride * srcLayoutH, sx, sy);
                }
                else
                {
                    t = texel(h, base, (uint32_t)tx, (uint32_t)ty);
                }
                t.r = (uint8_t)(t.r * tint.r / 255);
                t.g = (uint8_t)(t.g * tint.g / 255);
                t.b = (uint8_t)(t.b * tint.b / 255);
                t.a = (uint8_t)(t.a * tint.a / 255);
                fragment(x, y, t, 1.0f);
            }
        }
    }
};

// What the handles hold before the list on screen, and after it.
Handle gBefore[32];
Handle gAfter[32];

void resetHandles(const Ft812Model& chip, Handle* handles)
{
    for (int i = 0; i < 32; i++)
        handles[i] = Handle{};
    // At reset the chip points handles 16-31 at its ROM fonts.
    uint32_t table = 0;
    for (int b = 0; b < 4; b++)
        table |= (uint32_t)chip.byteAt(Ft812Model::kRomFontTablePointer + b) << (8 * b);
    for (int f = 16; f < 32; f++)
    {
        const uint32_t block = table + (f - 16) * Ft812Model::kRomFontBlockSize;
        auto word = [&](uint32_t at) {
            uint32_t v = 0;
            for (int b = 0; b < 4; b++)
                v |= (uint32_t)chip.byteAt(block + at + b) << (8 * b);
            return v;
        };
        Handle& h = handles[f];
        h.format = word(128);
        h.stride = word(132);
        h.width = word(136);
        h.height = word(140);
        h.layoutHeight = h.height;
        h.source = word(144);
    }
}
} // namespace

namespace ft812Renderer
{
void render(const Ft812Model& chip, std::vector<uint8_t>& rgb)
{
    Handle handles[32];
    memcpy(handles, gBefore, sizeof(handles));
    if (getenv("FT812_DEBUG"))
        for (int i = 1; i <= 5; i++)
            fprintf(stderr, "handle %d: src %u fmt %u stride %u lh %u w %u h %u\n", i, handles[i].source,
                    handles[i].format, handles[i].stride, handles[i].layoutHeight, handles[i].width,
                    handles[i].height);
    Raster raster(chip, handles, true);
    raster.run(chip.frontList());

    // REG_ROTATE 1 is upright on the hardware (the panel is mounted the other way up), so
    // anything else is shown turned round, as the user would see it.
    const bool turned = (chip.reg32(0x302058) & 1) == 0;
    rgb.resize(W * H * 3);
    const std::vector<uint8_t>& c = raster.color();
    for (int y = 0; y < H; y++)
    {
        for (int x = 0; x < W; x++)
        {
            const int sx = turned ? W - 1 - x : x, sy = turned ? H - 1 - y : y;
            memcpy(&rgb[(y * W + x) * 3], &c[(sy * W + sx) * 4], 3);
        }
    }
}

bool writePng(const std::string& path, const std::vector<uint8_t>& rgb)
{
    return stbi_write_png(path.c_str(), W, H, 3, rgb.data(), W * 3) != 0;
}

void install(Ft812Model& chip)
{
    resetHandles(chip, gBefore);
    resetHandles(chip, gAfter);
    chip.setSwapListener([&chip]() {
        // Walk the new list for what it leaves in the bitmap handles; drawing waits until
        // someone wants the picture.
        memcpy(gBefore, gAfter, sizeof(gBefore));
        Raster state(chip, gAfter, false);
        state.run(chip.frontList());
    });
    chip.setSnapshotRenderer([&chip](std::vector<uint8_t>& rgb) { render(chip, rgb); });
    Script::screenshot = [&chip](const std::string& path) {
        std::vector<uint8_t> rgb;
        render(chip, rgb);
        return writePng(path, rgb);
    };
}
} // namespace ft812Renderer
