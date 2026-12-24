// The looper as the platform sees it: an implementation of the same six-method Tracker
// interface the tracker firmware implements, so platforms/mk66 (and the host simulator)
// link against it unchanged.
#include "DisplayDriver.h"
#include "Tracker.h"
#include "ui/App.h"

#include <cstring>

void unmuteAudioOutByKey(); // platforms/*/source: the output stage's enable line

#ifndef LOOPER_MEMORY_BYTES
// The SDRAM is 16 MB; the platform keeps a few KB of it for USB audio.
#define LOOPER_MEMORY_BYTES (0xFF0000u)
#endif

namespace
{
// The loop memory: the Tracker's SDRAM, nearly all of it. The region isn't cleared at
// start-up and nothing here assumes it is; the engine wipes every piece before first use.
#if defined(__arm__)
__attribute__((section(".noinit.$EXTERNAL_RAM"), aligned(4)))
#else
alignas(4)
#endif
uint8_t gMemory[LOOPER_MEMORY_BYTES];

looper::App gApp;
bool gReady = false;

// The codec's last block of input, copied when it arrives so the render that follows reads
// a block that can't change under it. Stereo frames, left sample first.
alignas(4) int16_t gInput[looper::kBlock * 2];
bool gHaveInput = false;

#if defined(__arm__)
// The processor's RAM above the statics is one stretch shared by the heap, growing up from
// the end of .bss, and the stack, growing down from the top (interrupts use the same stack).
// Filling it with a pattern at start-up shows afterwards how far either has ever reached,
// which is the number that says how close the looper comes to running out.
extern "C"
{
    extern unsigned long _ebss;
    extern unsigned long _estack;
    extern char* __brkval;
}
constexpr uint32_t kPaint = 0xC0DEC0DEu;

void paintRam()
{
    uint32_t* word = (uint32_t*)(((uintptr_t)__brkval + 3u) & ~(uintptr_t)3u);
    // Stops well short of this function's own frame; an interrupt arriving meanwhile only
    // writes above the part still to be filled or leaves its marks, which is what's wanted.
    uint32_t* end = (uint32_t*)__builtin_frame_address(0) - 128;
    while (word < end)
        *word++ = kPaint;
}

bool probeRam(looper::Ui::Ram& ram)
{
    const uintptr_t heapEnd = ((uintptr_t)__brkval + 3u) & ~(uintptr_t)3u;
    const uintptr_t here = (uintptr_t)__builtin_frame_address(0);
    const uint32_t* word = (const uint32_t*)heapEnd;
    while ((uintptr_t)word < here && *word == kPaint)
        word++;
    ram.total = (uint32_t)((uintptr_t)&_estack - (uintptr_t)&_ebss);
    ram.heap = (uint32_t)((uintptr_t)__brkval - (uintptr_t)&_ebss);
    ram.gap = (uint32_t)(here - heapEnd);
    ram.untouched = (uint32_t)((uintptr_t)word - heapEnd);
    return true;
}
#endif

void startDisplay(Platform* platform)
{
    // Called early in hardware bring-up, before the card and the rest: black, then on.
    DisplayDriver* driver = platform->getDisplayDriver();
    static const uint32_t kBlank[] = { 0x02000000u, 0x26000007u, 0x00000000u }; // clear, DISPLAY
    driver->writeDisplayList(0, kBlank, 3);
    driver->swapDisplayList();
    driver->setPowerState(true);
}

class LooperImpl final : public Tracker
{
  public:
    void init(Platform* platform) override
    {
        platform_ = platform;
#if defined(__arm__)
        paintRam();
        gApp.setRamProbe(probeRam);
#endif
        gApp.init(platform, gMemory, sizeof(gMemory));
        gReady = true;
        // The platform starts with the output stage switched off, so nothing thumps while
        // the codec comes up, and leaves it to the firmware to switch on. The tracker
        // firmware does that when its first screen is ready. Without this the looper runs
        // and is silent on every output.
        unmuteAudioOutByKey();
    }
    void update() override { gApp.update(); }

    // Audio interrupt.
    void updateAudioBuffers(void* left, void* right, int length) override
    {
        if (!gReady || length != looper::kBlock)
        {
            memset(left, 0, (size_t)length * 2);
            memset(right, 0, (size_t)length * 2);
            return;
        }
        gApp.render(gHaveInput ? gInput : nullptr, (int16_t*)left, (int16_t*)right);
        gHaveInput = false;
    }
    void updateInputAudioBuffers(void* dataI2s, void*, int length) override
    {
        if (dataI2s != nullptr && length == looper::kBlock)
        {
            memcpy(gInput, dataI2s, sizeof(gInput));
            gHaveInput = true;
        }
    }
    void (*getStartDisplayFunc())(Platform*) override { return startDisplay; }
    Platform* getPlatform() override { return platform_; }

  private:
    Platform* platform_ = nullptr;
};

LooperImpl gLooper;
} // namespace

Tracker* Tracker::getInstance()
{
    return &gLooper;
}

const char* Tracker::getVersion()
{
    return "Loopsie";
}

// The platform reports the panel through these.
void onButtonPush(uint8_t n)
{
    gApp.event(looper::App::kButtonDown, n);
}
void onButtonRelease(uint8_t n)
{
    gApp.event(looper::App::kButtonUp, n);
}
void onButtonHold(uint8_t) {}
void onPadPush(uint8_t n)
{
    gApp.event(looper::App::kPadDown, n);
}
void onPadRelease(uint8_t n)
{
    gApp.event(looper::App::kPadUp, n);
}
void onPadHold(uint8_t) {}
void onPotChange(uint8_t, int16_t value)
{
    gApp.turned(value);
}
