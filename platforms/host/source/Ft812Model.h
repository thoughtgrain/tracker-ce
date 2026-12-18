// A model of the FT812 graphics chip, seen from its SPI port.
//
// The firmware's own FT812 driver (platforms/imx/3rdparty/FT812 and DisplayDriverImpl) runs
// unchanged on the host; only the bottom layer, the SPI bus and the chip-select pin, is replaced,
// and it lands here. So the simulator exercises the same transactions the hardware gets: the
// coprocessor FIFO and its pointers, the double-buffered display list and REG_DLSWAP, graphics
// memory and the ROM font table.
//
// What the coprocessor does is modelled only as far as the firmware uses it. Since v1.1.0 the
// screens build display lists in the MCU, so the coprocessor is left with fonts and bitmaps in
// graphics memory, JPEG/PNG decoding, MEMCPY/APPEND, SNAPSHOT2, and text, numbers and gradients
// on the start screen. Anything else is reported once on stderr and skipped.
#ifndef HOST_FT812_MODEL_H_
#define HOST_FT812_MODEL_H_

#include <cstdint>
#include <functional>
#include <vector>

class Ft812Model
{
  public:
    static constexpr uint32_t kRamG = 0x000000;
    static constexpr uint32_t kRamGSize = 1024 * 1024;
    static constexpr uint32_t kRom = 0x200000;
    static constexpr uint32_t kRomSize = 0x100000;
    static constexpr uint32_t kRamDl = 0x300000;
    static constexpr uint32_t kRamDlSize = 8192;
    static constexpr uint32_t kRamReg = 0x302000;
    static constexpr uint32_t kRamRegSize = 4096;
    static constexpr uint32_t kRamCmd = 0x308000;
    static constexpr uint32_t kRamCmdSize = 4096;
    static constexpr uint32_t kDlWords = kRamDlSize / 4;

    static constexpr int kWidth = 800;
    static constexpr int kHeight = 480;

    Ft812Model();
    void reset();

    // SPI side
    void setChipSelect(bool selected); // true = CS low
    uint8_t transfer(uint8_t out);

    // The panel's frame clock. Completes a pending display-list swap once a frame boundary has
    // passed; the window and the headless runner both call it with the simulated time.
    void tick(uint64_t nowUs);

    // For the renderer
    const uint32_t* frontList() const { return dl_[front_]; }
    const uint8_t* memory(uint32_t address) const; // RAM_G or ROM, else nullptr
    uint8_t* ramG() { return ramG_.data(); }
    uint32_t reg32(uint32_t address) const;
    uint8_t byteAt(uint32_t address) const; // RAM_G or ROM, 0 elsewhere
    uint32_t frames() const { return frames_; }
    uint32_t swaps() const { return swaps_; } // display lists shown so far
    // Called after each swap with the list that has just become visible.
    void setSwapListener(std::function<void()> listener) { onSwap_ = std::move(listener); }
    // Draws the front list into an 800x480 RGB888 buffer; set by the renderer once it exists.
    void setSnapshotRenderer(std::function<void(std::vector<uint8_t>& rgb)> renderer)
    {
        snapshot_ = std::move(renderer);
    }

    // ROM font stand-ins (Bridgetek's ROM fonts aren't redistributable); see Ft812Fonts.cpp.
    static constexpr uint32_t kRomFontTablePointer = 0x2FFFFC;
    static constexpr uint32_t kRomFontBlockSize = 148;

  private:
    // SPI transaction state
    enum class Phase
    {
        kIdle,
        kAddress,
        kDummy,
        kRead,
        kWrite,
        kHostCommand,
    };
    Phase phase_ = Phase::kIdle;
    uint32_t address_ = 0;
    int addressBytes_ = 0;
    bool touchedCmdWrite_ = false;
    bool touchedDlSwap_ = false;
    bool touchedCpuReset_ = false;

    std::vector<uint8_t> ramG_;
    std::vector<uint8_t> rom_;
    uint32_t dl_[2][kDlWords];
    int front_ = 0;
    uint8_t regs_[kRamRegSize];
    uint8_t cmd_[kRamCmdSize];

    bool swapPending_ = false;
    uint64_t swapDueUs_ = 0;
    uint64_t lastNowUs_ = 0;
    uint32_t frames_ = 0;
    uint32_t swaps_ = 0;

    // Coprocessor state
    uint32_t cmdRead_ = 0;
    uint32_t cmdDl_ = 0;
    bool fault_ = false;
    std::vector<uint8_t> stream_; // LOADIMAGE / MEMWRITE data in flight
    enum class Stream
    {
        kNone,
        kLoadImage,
        kMemWrite,
    };
    Stream streaming_ = Stream::kNone;
    uint32_t streamPtr_ = 0;
    uint32_t streamOptions_ = 0;
    uint32_t streamRemaining_ = 0;
    uint32_t loadImageEnd_ = 0; // GETPROPS answers
    uint32_t loadImageWidth_ = 0;
    uint32_t loadImageHeight_ = 0;
    struct FontSlot
    {
        uint32_t metrics = 0; // address of the metric block, 0 = not set
        uint32_t firstChar = 0;
    };
    FontSlot fonts_[32];
    uint32_t bgColor_ = 0x002040;
    uint32_t fgColor_ = 0x003870;
    uint32_t numberBase_ = 10;
    uint32_t warned_[4] = {};

    std::function<void()> onSwap_;
    std::function<void(std::vector<uint8_t>&)> snapshot_;

    uint8_t read8(uint32_t address);
    void write8(uint32_t address, uint8_t value);
    void endTransaction();
    void requestSwap(uint64_t nowUs);
    void completeSwap();
    uint32_t& reg(uint32_t address);

    // Coprocessor
    uint32_t cmdWrite() const;
    uint32_t available() const;
    uint32_t peek(uint32_t wordIndex) const; // word at read pointer + 4*index
    void poke(uint32_t wordIndex, uint32_t value);
    void consume(uint32_t bytes);
    void runCoprocessor();
    bool executeCommand(uint32_t command); // false = wait for more data
    bool stringLength(uint32_t fromWord, uint32_t& paddedBytes, std::vector<char>& text) const;
    bool continueStream();
    void finishLoadImage();
    void dlWord(uint32_t word);
    void drawText(int32_t x, int32_t y, uint32_t font, uint32_t options, const char* text, uint32_t count);
    void drawGradient(int32_t x0, int32_t y0, uint32_t rgb0, int32_t x1, int32_t y1, uint32_t rgb1);
    void snapshot2(uint32_t format, uint32_t ptr, int32_t x, int32_t y, int32_t w, int32_t h);
    const uint8_t* fontMetrics(uint32_t font) const;
    void warnOnce(uint32_t command);

    void buildRomFonts(); // Ft812Fonts.cpp
};

Ft812Model& ft812();

#endif
