// Drawing for the looper: a display list built in memory and sent whole to the FT812.
//
// The chip's list is 8 KB (2,048 words) and a frame that doesn't fit doesn't draw, so every
// call here counts words and end() refuses a list that overflowed rather than send a broken
// one. Fonts are the Tracker's own Roboto Mono, loaded into graphics memory the same way the
// tracker firmware does it; text is one or two words a character.
#ifndef LOOPER_GFX_H_
#define LOOPER_GFX_H_

#include <cstdint>

class DisplayDriver;
class Timer;

namespace looper
{
enum Font : uint8_t
{
    kFontLight14 = 1,
    kFontLight17,
    kFontRegular14,
    kFontBold17,
    kFontRegular12,
    kFontCount = 5
};

enum Align : uint8_t
{
    kLeft,
    kCentre,
    kRight
};

// The palette: black, three greys, white, and red for anything that records.
namespace colour
{
constexpr uint32_t kBlack = 0x000000;
constexpr uint32_t kPanel = 0x0E0E0E;
constexpr uint32_t kFaint = 0x1B1B1B;
constexpr uint32_t kDim = 0x2A2A2A;
constexpr uint32_t kMid = 0x6A6A6A;
constexpr uint32_t kText = 0xC8C8C8;
constexpr uint32_t kWhite = 0xFFFFFF;
constexpr uint32_t kRed = 0xE8432E;
constexpr uint32_t kAmber = 0xD9A441;
// Measured off the Tracker's own parameter pages, for the pages laid out like them.
constexpr uint32_t kFrame = 0xCD1818;   // the frame on what the encoder turns
constexpr uint32_t kLabel = 0x777777;   // a parameter's name in the footer
constexpr uint32_t kDivider = 0x414141; // between footer cells
} // namespace colour

class Gfx
{
  public:
    static constexpr int kWidth = 800;
    static constexpr int kHeight = 480;
    static constexpr uint32_t kScratchBytes = 24 * 1024; // font decompression
    // Graphics memory above the fonts is the caller's: bitmaps go from here up.
    static constexpr uint32_t kBitmapBase = 0x40000;

    void init(DisplayDriver* driver, Timer* timer, uint8_t* scratch);

    // False while the chip hasn't shown the last frame yet: skip drawing this pass.
    bool ready();
    void begin(uint32_t background = colour::kBlack);
    // Sends the list and asks for the swap. False if the list overflowed (nothing is sent).
    bool end();
    uint32_t lastWords() const { return lastWords_; }
    uint32_t overflows() const { return overflows_; }

    void colour(uint32_t rgb);
    void alpha(uint8_t a);
    void rect(int x, int y, int w, int h);
    void outline(int x, int y, int w, int h);
    void line(int x0, int y0, int x1, int y1, int width16 = 16);
    // A run of rectangles with rounded corners of `radius` pixels.
    void beginRound(int radius);
    void roundRect(int x, int y, int w, int h);
    void endRound();
    // The same one-bit bitmap stretched to outW x outH.
    void
    bitmap1Scaled(uint32_t address, int x, int y, int w, int h, int stride, int outW, int outH);
    // A run of lines with round ends, `width16` sixteenths of a pixel from centre to edge. A
    // line of no length is a dot. Colours may change between segments.
    void beginLines(int width16);
    void segment(int x0, int y0, int x1, int y1);
    void endLines();
    // One line through a run of points: a word a point, where segments cost two.
    void beginStrip(int width16);
    void point(int x, int y);
    void endStrip() { endLines(); }
    void text(Font font, int x, int y, const char* string, Align align = kLeft);
    int textWidth(Font font, const char* string) const;
    // Text turned a quarter turn, reading upwards from (x, bottom), the way the Tracker
    // labels its Perform columns. x is the left edge of the column of glyphs.
    void textUp(Font font, int x, int bottom, const char* string);
    int fontHeight(Font font) const { return fonts_[font - 1].height; }
    // A one-bit bitmap already in graphics memory, drawn in the current colour.
    void bitmap1(uint32_t address, int x, int y, int w, int h, int stride);

    void upload(uint32_t address, const uint8_t* data, uint32_t bytes);

  private:
    struct FontInfo
    {
        uint8_t widths[128];
        uint8_t format, stride, width, height;
        uint32_t source; // where cell 0 would be
    };
    void put(uint32_t word);
    void loadFonts(uint8_t* scratch);

    DisplayDriver* driver_ = nullptr;
    Timer* timer_ = nullptr;
    FontInfo fonts_[kFontCount];
    static constexpr uint32_t kMaxWords = 2040;
    uint32_t words_[kMaxWords + 8];
    uint32_t count_ = 0;
    bool overflow_ = false;
    uint32_t lastWords_ = 0, overflows_ = 0;
    uint32_t swapAskedMs_ = 0;
    bool swapAsked_ = false;
    int round_ = 1;
};

} // namespace looper

#endif
