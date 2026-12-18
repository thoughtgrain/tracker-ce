#include "Ft812Model.h"
#include "HostRuntime.h"

#include <cstdio>
#include <cstring>

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace
{
// Register addresses (FT81x datasheet, and platforms/imx/3rdparty/FT812/FT812.h)
constexpr uint32_t REG_ID = 0x302000;
constexpr uint32_t REG_FRAMES = 0x302004;
constexpr uint32_t REG_CLOCK = 0x302008;
constexpr uint32_t REG_CPURESET = 0x302020;
constexpr uint32_t REG_DLSWAP = 0x302054;
constexpr uint32_t REG_CMD_READ = 0x3020F8;
constexpr uint32_t REG_CMD_WRITE = 0x3020FC;
constexpr uint32_t REG_CMD_DL = 0x302100;

constexpr uint32_t kFrameUs = 16667; // the panel runs at 60 Hz
constexpr uint32_t kFaultPointer = 0xFFF;

// The ramp the chip keeps in ROM for CMD_GRADIENT: 128 zeros, 0..255, then 128 x 255.
// core/libs/FT812/DisplayList.cpp points BITMAP_SOURCE at it.
constexpr uint32_t kRampAddress = 0x200065;

enum : uint32_t
{
    CMD_DLSTART = 0xFFFFFF00,
    CMD_SWAP = 0xFFFFFF01,
    CMD_INTERRUPT = 0xFFFFFF02,
    CMD_BGCOLOR = 0xFFFFFF09,
    CMD_FGCOLOR = 0xFFFFFF0A,
    CMD_GRADIENT = 0xFFFFFF0B,
    CMD_TEXT = 0xFFFFFF0C,
    CMD_BUTTON = 0xFFFFFF0D,
    CMD_KEYS = 0xFFFFFF0E,
    CMD_PROGRESS = 0xFFFFFF0F,
    CMD_SLIDER = 0xFFFFFF10,
    CMD_SCROLLBAR = 0xFFFFFF11,
    CMD_TOGGLE = 0xFFFFFF12,
    CMD_GAUGE = 0xFFFFFF13,
    CMD_CLOCK = 0xFFFFFF14,
    CMD_CALIBRATE = 0xFFFFFF15,
    CMD_SPINNER = 0xFFFFFF16,
    CMD_STOP = 0xFFFFFF17,
    CMD_MEMCRC = 0xFFFFFF18,
    CMD_REGREAD = 0xFFFFFF19,
    CMD_MEMWRITE = 0xFFFFFF1A,
    CMD_MEMSET = 0xFFFFFF1B,
    CMD_MEMZERO = 0xFFFFFF1C,
    CMD_MEMCPY = 0xFFFFFF1D,
    CMD_APPEND = 0xFFFFFF1E,
    CMD_SNAPSHOT = 0xFFFFFF1F,
    CMD_BITMAP_TRANSFORM = 0xFFFFFF21,
    CMD_INFLATE = 0xFFFFFF22,
    CMD_GETPTR = 0xFFFFFF23,
    CMD_LOADIMAGE = 0xFFFFFF24,
    CMD_GETPROPS = 0xFFFFFF25,
    CMD_LOADIDENTITY = 0xFFFFFF26,
    CMD_TRANSLATE = 0xFFFFFF27,
    CMD_SCALE = 0xFFFFFF28,
    CMD_ROTATE = 0xFFFFFF29,
    CMD_SETMATRIX = 0xFFFFFF2A,
    CMD_SETFONT = 0xFFFFFF2B,
    CMD_TRACK = 0xFFFFFF2C,
    CMD_DIAL = 0xFFFFFF2D,
    CMD_NUMBER = 0xFFFFFF2E,
    CMD_SCREENSAVER = 0xFFFFFF2F,
    CMD_SKETCH = 0xFFFFFF30,
    CMD_LOGO = 0xFFFFFF31,
    CMD_COLDSTART = 0xFFFFFF32,
    CMD_GETMATRIX = 0xFFFFFF33,
    CMD_GRADCOLOR = 0xFFFFFF34,
    CMD_SETROTATE = 0xFFFFFF36,
    CMD_SNAPSHOT2 = 0xFFFFFF37,
    CMD_SETBASE = 0xFFFFFF38,
    CMD_MEDIAFIFO = 0xFFFFFF39,
    CMD_PLAYVIDEO = 0xFFFFFF3A,
    CMD_SETFONT2 = 0xFFFFFF3B,
    CMD_SETSCRATCH = 0xFFFFFF3C,
    CMD_VIDEOSTART = 0xFFFFFF40,
    CMD_VIDEOFRAME = 0xFFFFFF41,
    CMD_SYNC = 0xFFFFFF42,
    CMD_SETBITMAP = 0xFFFFFF43,
    CMD_ROMFONT = 0xFFFFFF3F,
};

// Parameter words of commands the model accepts but doesn't act on. -1 = unknown command.
int plainParameterWords(uint32_t command)
{
    switch (command)
    {
        case CMD_STOP:
        case CMD_LOADIDENTITY:
        case CMD_SETMATRIX:
        case CMD_SCREENSAVER:
        case CMD_LOGO:
        case CMD_COLDSTART:
        case CMD_VIDEOSTART:
        case CMD_SYNC: return 0;
        case CMD_INTERRUPT:
        case CMD_GRADCOLOR:
        case CMD_ROTATE:
        case CMD_SETROTATE:
        case CMD_SETSCRATCH:
        case CMD_SNAPSHOT:
        case CMD_CALIBRATE:
        case CMD_PLAYVIDEO:
        case CMD_GETPTR: return 1;
        case CMD_SPINNER:
        case CMD_TRANSLATE:
        case CMD_SCALE:
        case CMD_MEDIAFIFO:
        case CMD_VIDEOFRAME:
        case CMD_REGREAD:
        case CMD_ROMFONT: return 2;
        case CMD_DIAL:
        case CMD_TRACK:
        case CMD_MEMCRC: return 3;
        case CMD_PROGRESS:
        case CMD_SLIDER:
        case CMD_SCROLLBAR:
        case CMD_GAUGE:
        case CMD_CLOCK:
        case CMD_SKETCH: return 4;
        case CMD_GETMATRIX: return 6;
        case CMD_BITMAP_TRANSFORM: return 13;
        default: return -1;
    }
}

int16_t lo16(uint32_t w)
{
    return (int16_t)(w & 0xFFFF);
}
int16_t hi16(uint32_t w)
{
    return (int16_t)(w >> 16);
}
} // namespace

Ft812Model& ft812()
{
    static Ft812Model model;
    return model;
}

Ft812Model::Ft812Model() : ramG_(kRamGSize), rom_(kRomSize)
{
    reset();
}

void Ft812Model::reset()
{
    std::fill(ramG_.begin(), ramG_.end(), 0);
    std::fill(rom_.begin(), rom_.end(), 0);
    memset(dl_, 0, sizeof(dl_));
    memset(regs_, 0, sizeof(regs_));
    memset(cmd_, 0, sizeof(cmd_));
    front_ = 0;
    swapPending_ = false;
    frames_ = 0;
    cmdRead_ = 0;
    cmdDl_ = 0;
    fault_ = false;
    streaming_ = Stream::kNone;
    stream_.clear();
    for (auto& f : fonts_)
    {
        f = FontSlot{};
    }
    numberBase_ = 10;

    reg(REG_ID) = 0x7C;

    for (uint32_t i = 0; i < 512; i++)
    {
        uint32_t v = i < 128 ? 0 : (i < 384 ? i - 128 : 255);
        rom_[kRampAddress - kRom + i] = (uint8_t)v;
    }
    buildRomFonts();
}

uint32_t& Ft812Model::reg(uint32_t address)
{
    return *reinterpret_cast<uint32_t*>(&regs_[(address - kRamReg) & ~3u]);
}

uint32_t Ft812Model::reg32(uint32_t address) const
{
    uint32_t v;
    memcpy(&v, &regs_[(address - kRamReg) & ~3u], 4);
    return v;
}

const uint8_t* Ft812Model::memory(uint32_t address) const
{
    if (address < kRamGSize)
        return &ramG_[address];
    if (address >= kRom && address < kRom + kRomSize)
        return &rom_[address - kRom];
    return nullptr;
}

uint8_t Ft812Model::byteAt(uint32_t address) const
{
    if (address < kRamGSize)
        return ramG_[address];
    if (address >= kRom && address < kRom + kRomSize)
        return rom_[address - kRom];
    return 0;
}

// -- SPI ---------------------------------------------------------------------------------------------
void Ft812Model::setChipSelect(bool selected)
{
    if (selected)
    {
        phase_ = Phase::kAddress;
        addressBytes_ = 0;
        address_ = 0;
    }
    else if (phase_ != Phase::kIdle)
    {
        phase_ = Phase::kIdle;
        endTransaction();
    }
}

uint8_t Ft812Model::transfer(uint8_t out)
{
    switch (phase_)
    {
        case Phase::kIdle: return 0;
        case Phase::kAddress:
            if (addressBytes_ == 0)
            {
                // Top two bits: 10 = write, 00 = read, 01 = host command (ACTIVE, CLKEXT, ...)
                if ((out & 0xC0) == 0x40)
                {
                    phase_ = Phase::kHostCommand;
                    return 0;
                }
                // ACTIVE ("00 00 00") reads as a read of address 0 that reads nothing.
                address_ = (uint32_t)(out & 0x3F) << 16;
                touchedCmdWrite_ = touchedDlSwap_ = touchedCpuReset_ = false;
                addressBytes_ = (out & 0x80) ? 0x81 : 1; // bit 7 remembers the direction
                return 0;
            }
            address_ |= (uint32_t)out << (8 * (2 - (addressBytes_ & 0x0F)));
            addressBytes_++;
            if ((addressBytes_ & 0x0F) == 3)
            {
                phase_ = (addressBytes_ & 0x80) ? Phase::kWrite : Phase::kDummy;
            }
            return 0;
        case Phase::kDummy: phase_ = Phase::kRead; return 0;
        case Phase::kRead: return read8(address_++);
        case Phase::kWrite: write8(address_++, out); return 0;
        case Phase::kHostCommand: return 0;
    }
    return 0;
}

uint8_t Ft812Model::read8(uint32_t address)
{
    if (address < kRamGSize)
        return ramG_[address];
    if (address >= kRom && address < kRom + kRomSize)
        return rom_[address - kRom];
    if (address >= kRamDl && address < kRamDl + kRamDlSize)
    {
        // Reads and writes of RAM_DL reach the list being prepared, not the one on screen.
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(dl_[front_ ^ 1]);
        return bytes[address - kRamDl];
    }
    if (address >= kRamReg && address < kRamReg + kRamRegSize)
    {
        const uint32_t aligned = address & ~3u;
        uint32_t value;
        switch (aligned)
        {
            case REG_DLSWAP:
                tick(hostRuntime::micros());
                value = swapPending_ ? 2u : 0u;
                break;
            case REG_CMD_READ: value = fault_ ? kFaultPointer : cmdRead_; break;
            case REG_CMD_DL: value = cmdDl_; break;
            case REG_FRAMES: value = frames_; break;
            case REG_CLOCK: value = (uint32_t)(hostRuntime::micros() * 60); break; // 60 MHz
            default: value = reg32(aligned); break;
        }
        return (uint8_t)(value >> (8 * (address & 3)));
    }
    if (address >= kRamCmd && address < kRamCmd + kRamCmdSize)
        return cmd_[address - kRamCmd];
    return 0;
}

void Ft812Model::write8(uint32_t address, uint8_t value)
{
    if (address < kRamGSize)
    {
        ramG_[address] = value;
        return;
    }
    if (address >= kRamDl && address < kRamDl + kRamDlSize)
    {
        uint8_t* bytes = reinterpret_cast<uint8_t*>(dl_[front_ ^ 1]);
        bytes[address - kRamDl] = value;
        return;
    }
    if (address >= kRamReg && address < kRamReg + kRamRegSize)
    {
        regs_[address - kRamReg] = value;
        const uint32_t aligned = address & ~3u;
        if (aligned == REG_CMD_WRITE)
            touchedCmdWrite_ = true;
        else if (aligned == REG_DLSWAP)
            touchedDlSwap_ = true;
        else if (aligned == REG_CPURESET)
            touchedCpuReset_ = true;
        else if (aligned == REG_CMD_READ)
        {
            // Writable while the coprocessor is held in reset (EVE_IsCmdFifoEmpty's recovery).
            cmdRead_ = reg32(REG_CMD_READ) & 4095;
        }
        else if (aligned == REG_CMD_DL)
            cmdDl_ = reg32(REG_CMD_DL) & (kRamDlSize - 1);
        return;
    }
    if (address >= kRamCmd && address < kRamCmd + kRamCmdSize)
    {
        cmd_[address - kRamCmd] = value;
        return;
    }
    // ROM and unmapped addresses ignore writes, as on the chip.
}

void Ft812Model::endTransaction()
{
    if (touchedCpuReset_)
    {
        touchedCpuReset_ = false;
        if (reg32(REG_CPURESET) & 1)
        {
            fault_ = false;
            streaming_ = Stream::kNone;
            stream_.clear();
        }
    }
    if (touchedDlSwap_)
    {
        touchedDlSwap_ = false;
        if (reg32(REG_DLSWAP) & 3)
            requestSwap(hostRuntime::micros());
    }
    if (touchedCmdWrite_)
    {
        touchedCmdWrite_ = false;
        if (!(reg32(REG_CPURESET) & 1))
            runCoprocessor();
    }
}

// -- display-list swap -------------------------------------------------------------------------------
void Ft812Model::requestSwap(uint64_t nowUs)
{
    if (swapPending_)
        return;
    swapPending_ = true;
    swapDueUs_ = (nowUs / kFrameUs + 1) * kFrameUs;
}

void Ft812Model::completeSwap()
{
    swapPending_ = false;
    front_ ^= 1;
    swaps_++;
    reg(REG_DLSWAP) = 0;
    if (onSwap_)
        onSwap_();
}

void Ft812Model::tick(uint64_t nowUs)
{
    if (nowUs / kFrameUs != lastNowUs_ / kFrameUs)
        frames_ += (uint32_t)(nowUs / kFrameUs - lastNowUs_ / kFrameUs);
    lastNowUs_ = nowUs;
    if (swapPending_ && nowUs >= swapDueUs_)
        completeSwap();
}

// -- coprocessor -------------------------------------------------------------------------------------
uint32_t Ft812Model::cmdWrite() const
{
    return reg32(REG_CMD_WRITE) & 4095;
}

uint32_t Ft812Model::available() const
{
    return (cmdWrite() - cmdRead_) & 4095;
}

uint32_t Ft812Model::peek(uint32_t wordIndex) const
{
    uint32_t v;
    memcpy(&v, &cmd_[(cmdRead_ + wordIndex * 4) & 4095], 4);
    return v;
}

void Ft812Model::poke(uint32_t wordIndex, uint32_t value)
{
    memcpy(&cmd_[(cmdRead_ + wordIndex * 4) & 4095], &value, 4);
}

void Ft812Model::consume(uint32_t bytes)
{
    cmdRead_ = (cmdRead_ + bytes) & 4095;
}

void Ft812Model::warnOnce(uint32_t command)
{
    for (uint32_t& w : warned_)
    {
        if (w == command)
            return;
        if (w == 0)
        {
            w = command;
            fprintf(stderr, "ft812: coprocessor command 0x%08X isn't modelled, skipped\n", command);
            return;
        }
    }
}

void Ft812Model::dlWord(uint32_t word)
{
    // The coprocessor writes the list being prepared. If a swap is still waiting for the frame,
    // the chip holds the coprocessor until it happens; here the frame comes early instead.
    if (swapPending_)
        completeSwap();
    dl_[front_ ^ 1][(cmdDl_ / 4) % kDlWords] = word;
    cmdDl_ = (cmdDl_ + 4) & (kRamDlSize - 1);
}

void Ft812Model::runCoprocessor()
{
    while (!fault_ && available() >= 4)
    {
        if (streaming_ != Stream::kNone)
        {
            if (!continueStream())
                return;
            continue;
        }
        const uint32_t word = peek(0);
        if ((word & 0xFFFFFF00) != 0xFFFFFF00)
        {
            dlWord(word);
            consume(4);
            continue;
        }
        if (!executeCommand(word))
            return;
    }
}

bool Ft812Model::stringLength(uint32_t fromWord,
                              uint32_t& paddedBytes,
                              std::vector<char>& text) const
{
    const uint32_t start = fromWord * 4;
    const uint32_t have = available();
    text.clear();
    for (uint32_t i = start; i < have; i++)
    {
        char c = (char)cmd_[(cmdRead_ + i) & 4095];
        if (c == 0)
        {
            paddedBytes = ((i - start + 1) + 3) & ~3u;
            return start + paddedBytes <= have;
        }
        text.push_back(c);
    }
    return false;
}

bool Ft812Model::executeCommand(uint32_t command)
{
    auto need = [&](uint32_t words) { return available() >= 4 * (words + 1); };
    std::vector<char> text;
    uint32_t stringBytes = 0;

    switch (command)
    {
        case CMD_DLSTART:
            cmdDl_ = 0;
            consume(4);
            return true;
        case CMD_SWAP:
            consume(4);
            requestSwap(hostRuntime::micros());
            return true;
        case CMD_BGCOLOR:
            if (!need(1))
                return false;
            bgColor_ = peek(1);
            consume(8);
            return true;
        case CMD_FGCOLOR:
            if (!need(1))
                return false;
            fgColor_ = peek(1);
            consume(8);
            return true;
        case CMD_SETBASE:
            if (!need(1))
                return false;
            numberBase_ = peek(1);
            consume(8);
            return true;
        case CMD_TEXT:
            if (!need(2) || !stringLength(3, stringBytes, text))
                return false;
            drawText(lo16(peek(1)), hi16(peek(1)), lo16(peek(2)), hi16(peek(2)) & 0xFFFF, text.data(),
                     (uint32_t)text.size());
            consume(12 + stringBytes);
            return true;
        case CMD_BUTTON:
        case CMD_KEYS:
            if (!need(3) || !stringLength(4, stringBytes, text))
                return false;
            warnOnce(command);
            consume(16 + stringBytes);
            return true;
        case CMD_TOGGLE:
            if (!need(3) || !stringLength(4, stringBytes, text))
                return false;
            warnOnce(command);
            consume(16 + stringBytes);
            return true;
        case CMD_NUMBER:
        {
            if (!need(3))
                return false;
            const uint32_t options = hi16(peek(2)) & 0xFFFF;
            int32_t n = (int32_t)peek(3);
            char buffer[40];
            char* end = buffer + sizeof(buffer);
            char* out = end;
            uint32_t value = (uint32_t)n;
            const bool negative = (options & 256) && n < 0;
            if (negative)
                value = 0u - value;
            const uint32_t base = (numberBase_ >= 2 && numberBase_ <= 36) ? numberBase_ : 10;
            const uint32_t wanted = options & 255;
            uint32_t produced = 0;
            do
            {
                const uint32_t digit = value % base;
                *--out = (char)(digit < 10 ? '0' + digit : 'A' + digit - 10);
                value /= base;
                produced++;
            } while (wanted != 0 ? produced < wanted && produced < 32 : value != 0);
            if (negative)
                *--out = '-';
            drawText(lo16(peek(1)), hi16(peek(1)), lo16(peek(2)), options, out, (uint32_t)(end - out));
            consume(16);
            return true;
        }
        case CMD_GRADIENT:
            if (!need(4))
                return false;
            drawGradient(lo16(peek(1)), hi16(peek(1)), peek(2), lo16(peek(3)), hi16(peek(3)), peek(4));
            consume(20);
            return true;
        case CMD_MEMSET:
        case CMD_MEMZERO:
        {
            const uint32_t words = command == CMD_MEMSET ? 3 : 2;
            if (!need(words))
                return false;
            const uint32_t ptr = peek(1);
            const uint8_t value = command == CMD_MEMSET ? (uint8_t)peek(2) : 0;
            const uint32_t num = peek(words);
            for (uint32_t i = 0; i < num; i++)
                write8(ptr + i, value);
            consume(4 * (words + 1));
            return true;
        }
        case CMD_MEMCPY:
        {
            if (!need(3))
                return false;
            const uint32_t dest = peek(1), src = peek(2), num = peek(3);
            std::vector<uint8_t> tmp(num);
            for (uint32_t i = 0; i < num; i++)
                tmp[i] = read8(src + i);
            for (uint32_t i = 0; i < num; i++)
                write8(dest + i, tmp[i]);
            consume(16);
            return true;
        }
        case CMD_APPEND:
        {
            if (!need(2))
                return false;
            const uint32_t ptr = peek(1), num = peek(2);
            for (uint32_t i = 0; i + 4 <= num; i += 4)
            {
                uint32_t w = (uint32_t)read8(ptr + i) | ((uint32_t)read8(ptr + i + 1) << 8) |
                             ((uint32_t)read8(ptr + i + 2) << 16) | ((uint32_t)read8(ptr + i + 3) << 24);
                dlWord(w);
            }
            consume(12);
            return true;
        }
        case CMD_MEMWRITE:
            if (!need(2))
                return false;
            streamPtr_ = peek(1);
            streamRemaining_ = peek(2);
            consume(12);
            streaming_ = Stream::kMemWrite;
            stream_.clear();
            return true;
        case CMD_LOADIMAGE:
            if (!need(2))
                return false;
            streamPtr_ = peek(1);
            streamOptions_ = peek(2);
            consume(12);
            streaming_ = Stream::kLoadImage;
            stream_.clear();
            return true;
        case CMD_GETPROPS:
            if (!need(3))
                return false;
            // The coprocessor answers in place of the parameters; DisplayDriverImpl::getImgProps
            // reads them back from 12, 8 and 4 bytes before the write pointer.
            poke(1, loadImageEnd_);
            poke(2, loadImageWidth_);
            poke(3, loadImageHeight_);
            consume(16);
            return true;
        case CMD_SETBITMAP:
        {
            if (!need(3))
                return false;
            const uint32_t source = peek(1);
            const uint32_t format = peek(2) & 0xFFFF;
            const uint32_t width = peek(2) >> 16;
            const uint32_t height = peek(3) & 0xFFFF;
            uint32_t bpp = 8;
            switch (format)
            {
                case 0:
                case 6:
                case 7: bpp = 16; break;
                case 1: bpp = 1; break;
                case 2: bpp = 4; break;
                case 17: bpp = 2; break;
                default: bpp = 8; break;
            }
            const uint32_t stride = (width * bpp + 7) / 8;
            consume(16);
            dlWord(0x01000000 | (source & 0x3FFFFF));
            dlWord(0x29000000 | ((width >> 9) << 2) | (height >> 9));
            dlWord(0x08000000 | ((width & 511) << 9) | (height & 511));
            dlWord(0x28000000 | ((stride >> 10) << 2) | (height >> 9));
            dlWord(0x07000000 | (format << 19) | ((stride & 1023) << 9) | (height & 511));
            return true;
        }
        case CMD_SETFONT:
            if (!need(2))
                return false;
            fonts_[peek(1) & 31] = FontSlot{ peek(2), 0 };
            consume(12);
            return true;
        case CMD_SETFONT2:
            if (!need(3))
                return false;
            fonts_[peek(1) & 31] = FontSlot{ peek(2), peek(3) };
            consume(16);
            return true;
        case CMD_SNAPSHOT2:
            if (!need(4))
                return false;
            snapshot2(peek(1), peek(2), lo16(peek(3)), hi16(peek(3)), lo16(peek(4)), hi16(peek(4)));
            consume(20);
            return true;
        default:
        {
            const int words = plainParameterWords(command);
            if (words < 0)
            {
                // What the chip does with an unknown command: stop and show 0xFFF in REG_CMD_READ
                // until the firmware resets the coprocessor.
                fprintf(stderr, "ft812: unknown coprocessor command 0x%08X, coprocessor fault\n", command);
                fault_ = true;
                return false;
            }
            if (!need((uint32_t)words))
                return false;
            warnOnce(command);
            consume(4 * (uint32_t)(words + 1));
            return true;
        }
    }
}

// Data that follows LOADIMAGE or MEMWRITE in the FIFO. Returns false when it needs more.
bool Ft812Model::continueStream()
{
    if (streaming_ == Stream::kMemWrite)
    {
        while (streamRemaining_ > 0 && available() > 0)
        {
            write8(streamPtr_++, cmd_[cmdRead_]);
            consume(1);
            streamRemaining_--;
        }
        if (streamRemaining_ > 0)
            return false;
        consume((4 - (cmdRead_ & 3)) & 3);
        streaming_ = Stream::kNone;
        return true;
    }

    // LOADIMAGE has no length: the image ends where its format says it does (JPEG's EOI
    // marker, PNG's IEND chunk), and the FIFO continues at the next word after it.
    while (available() > 0)
    {
        stream_.push_back(cmd_[cmdRead_]);
        consume(1);
        const size_t n = stream_.size();
        bool done = false;
        if (n >= 2 && stream_[0] == 0xFF && stream_[1] == 0xD8)
            done = n >= 4 && stream_[n - 2] == 0xFF && stream_[n - 1] == 0xD9;
        else if (n >= 8 && stream_[0] == 0x89 && stream_[1] == 'P')
            done = n >= 12 && memcmp(&stream_[n - 8], "IEND", 4) == 0;
        else if (n >= 4 && !(stream_[0] == 0xFF || stream_[0] == 0x89))
            done = true; // not an image; the chip would fault, the decode below reports it
        if (done)
        {
            consume((4 - (cmdRead_ & 3)) & 3);
            finishLoadImage();
            streaming_ = Stream::kNone;
            return true;
        }
    }
    return false;
}

void Ft812Model::finishLoadImage()
{
    int w = 0, h = 0, channels = 0;
    const bool mono = (streamOptions_ & 1) != 0; // OPT_MONO
    stbi_uc* pixels =
      stbi_load_from_memory(stream_.data(), (int)stream_.size(), &w, &h, &channels, mono ? 1 : 3);
    if (pixels == nullptr)
    {
        fprintf(stderr, "ft812: LOADIMAGE couldn't decode %zu bytes (%s)\n", stream_.size(),
                stbi_failure_reason());
        stream_.clear();
        return;
    }
    // JPEG decodes to RGB565 or L8 (OPT_MONO), the same as the chip.
    uint32_t dest = streamPtr_;
    for (int i = 0; i < w * h; i++)
    {
        if (mono)
        {
            write8(dest++, pixels[i]);
        }
        else
        {
            const uint8_t* p = &pixels[i * 3];
            const uint16_t v = (uint16_t)(((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3));
            write8(dest++, (uint8_t)v);
            write8(dest++, (uint8_t)(v >> 8));
        }
    }
    stbi_image_free(pixels);
    stream_.clear();
    loadImageEnd_ = dest;
    loadImageWidth_ = (uint32_t)w;
    loadImageHeight_ = (uint32_t)h;

    if (!(streamOptions_ & 2)) // without OPT_NODL the chip sets up the bitmap in the list
    {
        const uint32_t format = mono ? 3 : 7;
        const uint32_t stride = (uint32_t)w * (mono ? 1 : 2);
        dlWord(0x01000000 | (streamPtr_ & 0x3FFFFF));
        dlWord(0x28000000 | ((stride >> 10) << 2) | ((uint32_t)h >> 9));
        dlWord(0x07000000 | (format << 19) | ((stride & 1023) << 9) | ((uint32_t)h & 511));
        dlWord(0x29000000 | (((uint32_t)w >> 9) << 2) | ((uint32_t)h >> 9));
        dlWord(0x08000000 | (((uint32_t)w & 511) << 9) | ((uint32_t)h & 511));
    }
}

const uint8_t* Ft812Model::fontMetrics(uint32_t font) const
{
    font &= 31;
    if (fonts_[font].metrics != 0)
        return memory(fonts_[font].metrics);
    if (font >= 16)
    {
        uint32_t table;
        memcpy(&table, &rom_[kRomFontTablePointer - kRom], 4);
        return memory(table + (font - 16) * kRomFontBlockSize);
    }
    return nullptr;
}

// The words CMD_TEXT and CMD_NUMBER put in the list: one glyph per character, placed by the
// font's width table.
void Ft812Model::drawText(int32_t x,
                          int32_t y,
                          uint32_t font,
                          uint32_t options,
                          const char* text,
                          uint32_t count)
{
    const uint8_t* metrics = fontMetrics(font);
    if (metrics == nullptr)
    {
        warnOnce(CMD_TEXT);
        return;
    }
    int32_t width = -1;
    for (uint32_t i = 0; i < count; i++)
        width += metrics[(uint8_t)text[i] & 127];
    if (options & 512) // OPT_CENTERX
        x -= width >> 1;
    if (options & 2048) // OPT_RIGHTX
        x -= width;
    if (options & 1024) // OPT_CENTERY
        y -= metrics[140] / 2;

    const uint32_t handle = font & 31;
    dlWord(0x22000000);          // SAVE_CONTEXT
    dlWord(0x27000002);          // VERTEX_FORMAT(2)
    dlWord(0x05000000 | handle); // BITMAP_HANDLE
    dlWord(0x1F000001);          // BEGIN(BITMAPS)
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t c = (uint8_t)text[i] & 127;
        if (x >= 0 && x < 512 && y >= 0 && y < 512)
        {
            dlWord(0x80000000 | ((uint32_t)x << 21) | ((uint32_t)y << 12) | (handle << 7) | c);
        }
        else
        {
            dlWord(0x06000000 | c);
            dlWord(0x40000000 | (((uint32_t)(x * 4) & 0x7FFF) << 15) | ((uint32_t)(y * 4) & 0x7FFF));
        }
        x += metrics[c];
    }
    dlWord(0x23000000); // RESTORE_CONTEXT
}

// The ROM ramp stretched along the gradient's line, drawn over the whole screen in the colour
// of each end weighted by the ramp. Close to the chip's output, not bit-exact.
void Ft812Model::drawGradient(int32_t x0, int32_t y0, uint32_t rgb0, int32_t x1, int32_t y1, uint32_t rgb1)
{
    const int32_t dx = x1 - x0, dy = y1 - y0;
    const int32_t lengthSquared = dx * dx + dy * dy;
    dlWord(0x22000000);
    if (lengthSquared == 0)
    {
        dlWord(0x1501FFFF);
        dlWord(0x1601FFFF);
        dlWord(0x1801FFFF);
        dlWord(0x1901FFFF);
        dlWord(0x17FFFFFF);
        dlWord(0x1AFFFFFF);
    }
    else
    {
        const int32_t a = dx * 65536 / lengthSquared;
        const int32_t b = dy * 65536 / lengthSquared;
        const int64_t dot = (int64_t)x0 * dx + (int64_t)y0 * dy;
        const int32_t c = (int32_t)(((int64_t)0x8000 * lengthSquared - dot * 65536) / lengthSquared);
        dlWord(0x15000000 | ((uint32_t)a & 0x1FFFF));
        dlWord(0x16000000 | ((uint32_t)b & 0x1FFFF));
        dlWord(0x18000000);
        dlWord(0x19000000);
        dlWord(0x17000000 | ((uint32_t)c & 0xFFFFFF));
        dlWord(0x1A000000);
    }
    dlWord(0x0500000F);
    dlWord(0x01000000 | kRampAddress);
    dlWord(0x28000000);
    dlWord(0x071C0001);
    dlWord(0x29000000);
    dlWord(0x08040000);
    dlWord(0x04000000 | (rgb0 & 0xFFFFFF));
    dlWord(0x100000FF);
    dlWord(0x0B000008);
    dlWord(0x2000000F);
    dlWord(0x1F000001);
    dlWord(0x80000780);
    dlWord(0x04000000 | (rgb1 & 0xFFFFFF));
    dlWord(0x0B00001D); // BLEND_FUNC(DST_ALPHA, ONE_MINUS_DST_ALPHA) over the first pass
    dlWord(0x2000000E);
    dlWord(0x80000780);
    dlWord(0x23000000);
}

void Ft812Model::snapshot2(uint32_t format, uint32_t ptr, int32_t x, int32_t y, int32_t w, int32_t h)
{
    // ARGB8 (0x20) counts the width in half pixels, so 1600 is the whole 800-pixel row.
    const int32_t pixels = format == 0x20 ? w / 2 : w;
    std::vector<uint8_t> rgb;
    if (snapshot_)
        snapshot_(rgb);
    for (int32_t row = 0; row < h; row++)
    {
        for (int32_t col = 0; col < pixels; col++)
        {
            const int32_t sx = x + col, sy = y + row;
            uint8_t r = 0, g = 0, b = 0;
            if (!rgb.empty() && sx >= 0 && sx < kWidth && sy >= 0 && sy < kHeight)
            {
                const uint8_t* p = &rgb[(sy * kWidth + sx) * 3];
                r = p[0];
                g = p[1];
                b = p[2];
            }
            const uint32_t at = ptr + (uint32_t)(row * pixels + col) * (format == 0x20 ? 4 : 2);
            if (format == 0x20)
            {
                write8(at, b);
                write8(at + 1, g);
                write8(at + 2, r);
                write8(at + 3, 255);
            }
            else
            {
                const uint16_t v = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
                write8(at, (uint8_t)v);
                write8(at + 1, (uint8_t)(v >> 8));
            }
        }
    }
}
