// The host's clock and "interrupts".
//
// Two ways to run:
// - Real time (the window): the clock is the computer's, and the audio interrupt is the audio
//   device's callback thread. "Interrupts off" is a recursive lock the audio thread also holds
//   for each block.
// - Simulated (headless): one thread. The clock only moves when the simulator moves it, and
//   interrupts fire at the points where the firmware could be interrupted: when it reads the
//   clock, waits, or turns interrupts back on. Each run is the same as the last, to the sample.
//
// On the device the audio DMA interrupt pre-empts the main loop at any instruction. Here it can
// only pre-empt at those points, which is coarser but still exercises the same orderings the
// firmware's DISABLE/ENABLE pairs protect.
#ifndef HOST_RUNTIME_H_
#define HOST_RUNTIME_H_

#include <cstdint>
#include <functional>

namespace hostRuntime
{
constexpr int kBlockSamples = 128;
constexpr uint32_t kSampleRate = 44100;

enum class Mode
{
    kRealTime,
    kSimulated
};

void init(Mode mode);
Mode mode();

uint64_t micros();
void delayMicros(uint64_t us);

// Simulated mode: move the clock on by `us`, firing every interrupt that falls due on the way.
void advance(uint64_t us);

// The audio "interrupt": renders one block of 128 stereo frames. Set by main.cpp.
using AudioBlockFn = std::function<void()>;
void setAudioBlock(AudioBlockFn fn);

// Real-time mode: the audio thread calls this for each block it needs, under the lock.
void runAudioBlockFromThread();

// The MIDI clock timer (Timer::scheduleMidiClockUs).
void scheduleTimer(uint32_t delayUs, void (*callback)());
void cancelTimer();

// Simulated mode: run any interrupt that's due now, if interrupts are on.
void serviceInterrupts();

// For the runner's summary: audio blocks rendered, and how deep interrupts are disabled now.
uint64_t blocksRendered();
int disableDepth();
} // namespace hostRuntime

#endif
