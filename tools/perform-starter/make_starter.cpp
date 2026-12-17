// Builds the Perform starter kit: an engine sidecar (perform.pte) and a demo performance of
// moves for pattern 1 (moves_01.mvs, moves.idx), to drop into a project's patterns folder.
//
// It writes them with the firmware's own structs and code (PerformEngineTypes.h, PerformEngine,
// MovesList), so the files are byte for byte what the Tracker saves. Then it plays the moves
// back through the real engine on a test beat and writes a preview WAV, which checks the moves
// replay the way they will on the device.
//
// Usage: make_starter <output dir>   (writes <dir>/patterns/... and <dir>/starter_preview.wav)

#include "PerformEngine.h"
#include "PerformMovesList.h"

#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <vector>

using namespace perform;

namespace
{

constexpr int kPattern = 1;
constexpr int kSteps = 64;       // four bars of 16 steps
constexpr float kTempo = 120.0f; // the preview's tempo; the moves follow any tempo on the device
constexpr uint32_t kArenaBytes = 1536 * 1024;
alignas(32) uint8_t gArena[kArenaBytes];
PerformEngine gEngine;

// -- the scene
// -------------------------------------------------------------------------------------
enum Slot
{
    kGrain = 0,
    kFilter = 1,
    kDelay = 2,
    kReverb = 3
};

void buildScene()
{
    gEngine.loadDefaults(); // Grain(A) -> Filter -> Delay, Reverb(B)
    gEngine.attachArena(gArena, kArenaBytes);
    gEngine.configure(1); // applies each module's defaults, then the starter's tweaks on top

    EngineSettings& s = gEngine.settings();
    s.enabled = 1;
    auto set = [&](int slot, int idx, float v) { s.slots[slot].params[idx] = v; };

    set(kGrain, GrainModule::kSize, 120.0f);
    set(kGrain, GrainModule::kDensity, 55.0f);
    set(kGrain, GrainModule::kSpray, 25.0f);

    set(kFilter, FilterModule::kCutoff, 100.0f);
    set(kFilter, FilterModule::kResonance, 35.0f);
    // Mover 2 (triangle, 1/2 note) breathes the cutoff a little, so the filter is alive even
    // when no move is touching it.
    s.slots[kFilter].moverIdx[FilterModule::kCutoff] = 2;
    s.slots[kFilter].moverDepth[FilterModule::kCutoff] = -12;

    set(kDelay, DelayModule::kTime, 6.0f); // 1/8
    set(kDelay, DelayModule::kFeedback, 40.0f);
    set(kDelay, DelayModule::kMix, 55.0f);

    set(kReverb, ReverbModule::kSize, 70.0f);
    set(kReverb, ReverbModule::kDecay, 60.0f);
    set(kReverb, ReverbModule::kMix, 60.0f);
}

// -- the performance
// -------------------------------------------------------------------------------
std::vector<PerformMove> gMoves;

uint16_t tick(int step, int twelfth = 0)
{
    return (uint16_t)(step * kTicksPerStep + twelfth);
}

void param(uint16_t t, int slot, int idx, float v)
{
    gMoves.push_back({ t, kMoveParam, (uint8_t)(slot << 4 | idx), (int16_t)lroundf(v * 10.0f), 0 });
}
void throwOn(uint16_t t, int slot, int which)
{
    gMoves.push_back({ t, kMoveThrow, (uint8_t)slot, (int16_t)which, 0 });
}
void throwOff(uint16_t t, int slot)
{
    gMoves.push_back({ t, kMoveThrow, (uint8_t)slot, -1, 0 });
}
void hold(uint16_t t, int slot, bool on)
{
    gMoves.push_back({ t, kMoveHold, (uint8_t)slot, (int16_t)on, 0 });
}
void mute(uint16_t t, int slot, bool on)
{
    gMoves.push_back({ t, kMoveMute, (uint8_t)slot, (int16_t)on, 0 });
}

// A sweep of one parameter, a point every `every` ticks.
void sweep(uint16_t from, uint16_t to, int slot, int idx, float a, float b, int every = 6)
{
    for (int t = from; t <= to; t += every)
        param((uint16_t)t, slot, idx, a + (b - a) * (float)(t - from) / (float)(to - from));
}

void buildPerformance()
{
    // Bar 1: the filter closes over the second half and opens on the downbeat of bar 2, with a
    // delay stutter on the last beat. Short patterns (16 steps) hear this bar on every loop.
    param(tick(0), kFilter, FilterModule::kCutoff, 100.0f);
    sweep(tick(8), tick(15, 6), kFilter, FilterModule::kCutoff, 100.0f, 30.0f);
    throwOn(tick(12), kDelay, 0); // Stutter
    throwOff(tick(15, 6), kDelay);

    // Bar 2: back open; grain jumps an octave up on beat 3, scatters on beat 4.
    param(tick(16), kFilter, FilterModule::kCutoff, 100.0f);
    throwOn(tick(24), kGrain, 3); // Up
    throwOff(tick(28), kGrain);
    throwOn(tick(28), kGrain, 6); // Scatter
    throwOff(tick(31, 6), kGrain);

    // Bar 3: the reverb freezes on beat 2 and lets go on beat 4, while the resonance climbs.
    hold(tick(36), kReverb, true);
    sweep(tick(32), tick(44), kFilter, FilterModule::kResonance, 35.0f, 80.0f, 12);
    hold(tick(44), kReverb, false);
    param(tick(47), kFilter, FilterModule::kResonance, 35.0f);

    // Bar 4: the delay drops out for two beats, then a dub throw and a grain freeze to end on.
    mute(tick(48), kDelay, true);
    mute(tick(56), kDelay, false);
    throwOn(tick(56), kDelay, 7); // Dub
    throwOn(tick(60), kGrain, 0); // Freeze
    throwOff(tick(63, 6), kGrain);
    throwOff(tick(63, 6), kDelay);
}

// -- files
// -----------------------------------------------------------------------------------------
bool writeFile(const char* path, const void* data, size_t bytes)
{
    FILE* f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(data, 1, bytes, f) == bytes;
    return fclose(f) == 0 && ok;
}

void writeWav(const char* path, const std::vector<int16_t>& interleaved)
{
    const uint32_t dataBytes = (uint32_t)(interleaved.size() * sizeof(int16_t));
    uint8_t h[44];
    auto u32 = [&](int at, uint32_t v) { memcpy(h + at, &v, 4); };
    auto u16 = [&](int at, uint16_t v) { memcpy(h + at, &v, 2); };
    memcpy(h, "RIFF", 4);
    u32(4, 36 + dataBytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    u32(16, 16);
    u16(20, 1);
    u16(22, 2);
    u32(24, 44100);
    u32(28, 44100 * 4);
    u16(32, 4);
    u16(34, 16);
    memcpy(h + 36, "data", 4);
    u32(40, dataBytes);
    FILE* f = fopen(path, "wb");
    if (!f)
        return;
    fwrite(h, 1, 44, f);
    fwrite(interleaved.data(), 1, dataBytes, f);
    fclose(f);
}

// -- preview
// --------------------------------------------------------------------------------------- A plain
// beat: kick on the quarters, a hat on the off-beats and a short stab on the "and" of 2, sent to
// bus A (delay send) and, softer, to bus B (reverb send).
struct Beat
{
    uint32_t n = 0;
    uint32_t rnd = 0xBEA7u;
    void block(int16_t* dry, int16_t* a, int16_t* b)
    {
        const uint32_t beat = (uint32_t)(44100.0f * 60.0f / kTempo);
        for (int i = 0; i < kBlock; i++, n++)
        {
            uint32_t t = n % beat;
            float kick =
              sinf(6.2831853f * (50.0f + 90.0f * expf(-(float)t / 900.0f)) * (float)t / 44100.0f) *
              expf(-(float)t / 5000.0f);
            rnd ^= rnd << 13;
            rnd ^= rnd >> 17;
            rnd ^= rnd << 5;
            uint32_t th = (n + beat / 2) % beat;
            float hat = th < 1800
                          ? ((float)(rnd >> 9) / 4194304.0f - 1.0f) * (1.0f - (float)th / 1800.0f)
                          : 0.0f;
            uint32_t ts = (n + beat * 5 / 2) % (beat * 4);
            float stab = ts < 6000 ? sinf(6.2831853f * 330.0f * (float)ts / 44100.0f) *
                                       (1.0f - (float)ts / 6000.0f)
                                   : 0.0f;
            float mix = kick * 0.8f + hat * 0.25f + stab * 0.5f;
            dry[i] = (int16_t)(mix * 16000.0f);
            a[i] = (int16_t)((hat * 0.3f + stab * 0.7f) * 14000.0f);
            b[i] = (int16_t)((stab * 0.6f + kick * 0.15f) * 10000.0f);
        }
    }
};

void dispatch(const PerformMove& m)
{
    switch (m.kind)
    {
        case kMoveParam:
            gEngine.setAutomation(m.target >> 4, m.target & 0x0F, (float)m.value * 0.1f);
            break;
        case kMoveThrow:
            if (m.value >= 0)
                gEngine.throwOn(m.target, m.value);
            else
                gEngine.throwOff(m.target);
            break;
        case kMoveHold: gEngine.setHold(m.target, m.value != 0); break;
        case kMoveMute: gEngine.setMute(m.target, m.value != 0); break;
        default: break;
    }
}

// Wet RMS per beat of the first loop, so the run shows the moves reaching the engine.
float gWetBeat[kSteps / 4];

std::vector<int16_t> renderPreview(MovesList& list, int loops)
{
    gEngine.configure(1);
    gEngine.setTempo(kTempo);
    gEngine.resetMovers();
    list.restart();

    const double samplesPerTick = 44100.0 * 60.0 / kTempo / 4.0 / kTicksPerStep;
    const uint32_t patternTicks = kSteps * kTicksPerStep;
    const uint32_t blocks = (uint32_t)(patternTicks * loops * samplesPerTick / kBlock) + 1;

    Beat beat;
    std::vector<int16_t> out;
    out.reserve(blocks * kBlock * 2);
    int16_t dry[kBlock], a[kBlock], b[kBlock], l[kBlock], r[kBlock];
    for (uint32_t blk = 0; blk < blocks; blk++)
    {
        uint32_t t = (uint32_t)((double)blk * kBlock / samplesPerTick) % patternTicks;
        list.advance((uint16_t)t, dispatch);
        beat.block(dry, a, b);
        gEngine.process(a, b, l, r);
        double wet = 0.0;
        for (int i = 0; i < kBlock; i++)
            wet += (double)l[i] * l[i] + (double)r[i] * r[i];
        if ((double)blk * kBlock / samplesPerTick < patternTicks)
            gWetBeat[t / (4 * kTicksPerStep)] += (float)wet;
        for (int i = 0; i < kBlock; i++)
        {
            int vl = dry[i] + l[i], vr = dry[i] + r[i];
            out.push_back((int16_t)(vl > 32767 ? 32767 : (vl < -32768 ? -32768 : vl)));
            out.push_back((int16_t)(vr > 32767 ? 32767 : (vr < -32768 ? -32768 : vr)));
        }
    }
    return out;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "usage: %s <output dir>\n", argv[0]);
        return 2;
    }
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/patterns", argv[1]);
    mkdir(argv[1], 0755);
    mkdir(dir, 0755);

    buildScene();
    if (!gEngine.validateSettings())
    {
        fprintf(stderr, "starter settings don't validate\n");
        return 1;
    }

    buildPerformance();
    static MovesFile file;
    MovesList list;
    list.attach(&file);
    list.reset(kPattern);
    // Insert in tick order, the way the recorder keeps them.
    std::stable_sort(gMoves.begin(),
                     gMoves.end(),
                     [](const PerformMove& x, const PerformMove& y) { return x.tick < y.tick; });
    if (gMoves.size() > (size_t)kMaxMoves)
        return 1;
    for (size_t i = 0; i < gMoves.size(); i++)
        file.ev[i] = gMoves[i];
    file.count = (uint16_t)gMoves.size();
    if (!list.validate())
    {
        fprintf(stderr, "moves don't validate\n");
        return 1;
    }

    char path[600];
    snprintf(path, sizeof(path), "%s/perform.pte", dir);
    bool ok = writeFile(path, &gEngine.settings(), sizeof(EngineSettings));
    snprintf(path, sizeof(path), "%s/moves_%02d.mvs", dir, kPattern);
    ok = ok && writeFile(path, &file, 16 + file.count * sizeof(PerformMove));
    uint8_t index[32] = {};
    index[kPattern >> 3] |= (uint8_t)(1u << (kPattern & 7));
    snprintf(path, sizeof(path), "%s/moves.idx", dir);
    ok = ok && writeFile(path, index, sizeof(index));
    if (!ok)
    {
        fprintf(stderr, "couldn't write the kit to %s\n", dir);
        return 1;
    }

    std::vector<int16_t> preview = renderPreview(list, 2);
    snprintf(path, sizeof(path), "%s/starter_preview.wav", argv[1]);
    writeWav(path, preview);

    int peak = 0;
    for (int16_t v : preview)
        peak = abs(v) > peak ? abs(v) : peak;
    printf("perform.pte %zu bytes, %d moves for pattern %d, preview %.1f s, peak %d\n",
           sizeof(EngineSettings),
           (int)file.count,
           kPattern,
           (double)preview.size() / 2.0 / 44100.0,
           peak);
    printf("wet level per beat, loop 1:");
    const float perBeat = 44100.0f * 60.0f / kTempo * 2.0f;
    for (float w : gWetBeat)
        printf(" %d", (int)sqrtf(w / perBeat));
    printf("\n");
    return 0;
}
