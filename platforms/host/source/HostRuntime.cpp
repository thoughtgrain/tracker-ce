#include "HostRuntime.h"
#include "HostInterrupts.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace
{
hostRuntime::Mode gMode = hostRuntime::Mode::kSimulated;

// Real time
std::recursive_mutex gLock;
std::chrono::steady_clock::time_point gStart;

// Simulated
uint64_t gNow = 0;          // microseconds
uint64_t gBlocksDone = 0;   // audio blocks rendered so far
int gDisableDepth = 0;      // DISABLE_*_INTERRUPTS nesting on the one thread
bool gInInterrupt = false;  // an interrupt is running; interrupts don't nest
void (*gTimerCallback)() = nullptr;
uint64_t gTimerDue = 0;

hostRuntime::AudioBlockFn gAudioBlock;

// Every clock read moves the simulated clock by this much. Firmware code that busy-waits on
// millis() would otherwise spin forever; this way it moves on, at the same point every run.
constexpr uint64_t kClockReadCostUs = 1;

uint64_t blockDueUs(uint64_t block)
{
    return block * hostRuntime::kBlockSamples * 1000000ull / hostRuntime::kSampleRate;
}
} // namespace

// -- interrupts on and off -------------------------------------------------------------------------
void hostInterruptsDisable()
{
    if (gMode == hostRuntime::Mode::kRealTime)
    {
        gLock.lock();
        return;
    }
    gDisableDepth++;
}

void hostInterruptsEnable()
{
    if (gMode == hostRuntime::Mode::kRealTime)
    {
        gLock.unlock();
        return;
    }
    if (gDisableDepth > 0)
        gDisableDepth--;
    if (gDisableDepth == 0)
        hostRuntime::serviceInterrupts(); // a pending interrupt fires as soon as it's allowed
}

// The IMX names for the same thing (core/source/interruptsControl.h).
void enableAudioInterrupt()
{
    hostInterruptsEnable();
}
void disableAudioInterrupt()
{
    hostInterruptsDisable();
}

namespace hostRuntime
{
void init(Mode mode)
{
    gMode = mode;
    gStart = std::chrono::steady_clock::now();
    gNow = 0;
    gBlocksDone = 0;
}

Mode mode()
{
    return gMode;
}

uint64_t micros()
{
    if (gMode == Mode::kRealTime)
    {
        return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
                 std::chrono::steady_clock::now() - gStart)
          .count();
    }
    gNow += kClockReadCostUs;
    serviceInterrupts();
    return gNow;
}

void delayMicros(uint64_t us)
{
    if (gMode == Mode::kRealTime)
    {
        std::this_thread::sleep_for(std::chrono::microseconds(us));
        return;
    }
    advance(us);
}

void advance(uint64_t us)
{
    const uint64_t end = gNow + us;
    // Step from one due interrupt to the next, so each fires at its own time.
    while (gNow < end)
    {
        uint64_t next = blockDueUs(gBlocksDone + 1);
        if (gTimerCallback && gTimerDue < next)
            next = gTimerDue;
        gNow = next < end ? (next > gNow ? next : gNow) : end;
        serviceInterrupts();
        if (gDisableDepth > 0 || gInInterrupt)
        {
            // Interrupts are off: time still passes, and whatever fell due runs when they're
            // turned back on (hostInterruptsEnable).
            gNow = end;
        }
    }
}

void setAudioBlock(AudioBlockFn fn)
{
    gAudioBlock = std::move(fn);
}

void runAudioBlockFromThread()
{
    std::lock_guard<std::recursive_mutex> lock(gLock);
    gBlocksDone++;
    if (gAudioBlock)
        gAudioBlock();
}

void scheduleTimer(uint32_t delayUs, void (*callback)())
{
    if (gMode == Mode::kRealTime)
    {
        // The window's audio thread doesn't run a timer: fire it on a short-lived thread, under
        // the lock, like the IMX timer interrupt.
        std::thread([delayUs, callback]() {
            std::this_thread::sleep_for(std::chrono::microseconds(delayUs));
            std::lock_guard<std::recursive_mutex> lock(gLock);
            if (callback)
                callback();
        }).detach();
        return;
    }
    gTimerCallback = callback;
    gTimerDue = gNow + delayUs;
}

uint64_t blocksRendered()
{
    return gBlocksDone;
}

int disableDepth()
{
    return gDisableDepth;
}

void cancelTimer()
{
    gTimerCallback = nullptr;
}

void serviceInterrupts()
{
    if (gMode != Mode::kSimulated || gDisableDepth > 0 || gInInterrupt)
        return;
    gInInterrupt = true;
    // The interrupt runs with interrupts off, like the IMX handler.
    gDisableDepth++;
    for (;;)
    {
        if (gTimerCallback && gTimerDue <= gNow)
        {
            auto cb = gTimerCallback;
            gTimerCallback = nullptr;
            cb();
            continue;
        }
        if (blockDueUs(gBlocksDone + 1) <= gNow)
        {
            gBlocksDone++;
            if (gAudioBlock)
                gAudioBlock();
            continue;
        }
        break;
    }
    gDisableDepth--;
    gInInterrupt = false;
}
} // namespace hostRuntime

// -- small things the firmware expects the platform to provide ------------------------------------

// HostSamplePtr.h: sample pointers are stored as offsets from here.
extern "C"
{
    char hostPointerAnchor[16] = {};
}

void hostSamplePtrOutOfRange(const void* p)
{
    fprintf(stderr, "tracker-sim: a sample pointer (%p) is outside the 4 GB the file format can hold\n", p);
    abort();
}

void _debuglog(const char* msg)
{
    fprintf(stderr, "%s\n", msg);
}

void _debuglogf(const char* format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
}
