// The looper's engine with nothing around it, built for the Tracker's processor with the
// device build's flags. cost.py loads this into a Cortex-M4 emulator and calls these
// functions to count what a block of audio costs. Nothing here runs on a Tracker.
#include "engine/Engine.h"

using namespace looper;

namespace
{
// Where the device keeps it: the SDRAM, so the emulator can tell these accesses apart.
__attribute__((section(".sdram"), aligned(4))) uint8_t gMemory[0xFF0000];
Engine gEngine;
int16_t gIn[kBlock * 2], gLeft[kBlock], gRight[kBlock];
uint32_t gPhase = 0, gStep = 0;

// A triangle wave at a quarter of full scale: something for the effects to chew on. Integer
// only, so the input costs nothing that could be mistaken for the engine.
void fill()
{
    for (int i = 0; i < kBlock; i++)
    {
        gPhase += gStep;
        const int32_t x = (int32_t)(gPhase >> 15); // 0..131071
        const int32_t triangle = x < 65536 ? x - 32768 : 98303 - x;
        const int16_t sample = gStep != 0 ? (int16_t)(triangle / 4) : 0;
        gIn[2 * i] = sample;
        gIn[2 * i + 1] = sample;
    }
}
} // namespace

extern "C"
{
void cost_init()
{
    gEngine.init(gMemory, sizeof(gMemory));
    while (gEngine.service())
    {
    }
}
void cost_post(int command, int track, int a, int b)
{
    gEngine.post((Engine::Command)command, (uint8_t)track, a, b);
}
void cost_input(uint32_t step)
{
    gStep = step;
}
// Blocks nobody is counting: getting a scenario into place.
void cost_run(int blocks)
{
    for (int b = 0; b < blocks; b++)
    {
        fill();
        gEngine.render(gIn, gLeft, gRight);
        gEngine.service();
    }
}
void cost_prepare()
{
    gEngine.service();
    fill();
}
// The one that's counted: exactly what the audio interrupt runs.
void cost_block()
{
    gEngine.render(gIn, gLeft, gRight);
}
// What the load guard would do on a device, set by hand: the grain ceiling, how many
// resonators each bank runs, and how many devices are switched off (Engine::setLean).
void cost_ease(int grains, int bands, int lean)
{
    gEngine.setGrainCeiling(grains);
    gEngine.setRingBands(bands);
    gEngine.setLean(lean);
}
uint32_t cost_state(int track)
{
    return (uint32_t)gEngine.track(track).state.load();
}
uint32_t cost_length(int track)
{
    return gEngine.track(track).length.load();
}
// Loudest sample of the last block, to prove a scenario is making sound.
int cost_peak()
{
    int peak = 0;
    for (int i = 0; i < kBlock; i++)
    {
        const int l = gLeft[i] < 0 ? -gLeft[i] : gLeft[i];
        const int r = gRight[i] < 0 ? -gRight[i] : gRight[i];
        peak = l > peak ? l : peak;
        peak = r > peak ? r : peak;
    }
    return peak;
}
}
