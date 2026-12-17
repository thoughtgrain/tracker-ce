// Host test for the perform engine (core/AudioEngine/performEngine).
//
// Renders the real firmware engine on the host with a fixed input and checks:
//  - each built-in module alone, and the starter chain with throws, movers, Hold and Mute,
//    against golden hashes, so an unintended change to the DSP shows up as a failure;
//  - that nothing produces NaN or runs away (output stays finite and bounded);
//  - that a disabled engine is silent, and that a slot that can't fit reports kNoMemory.
// Goldens are host-only regression hashes, not ARM bit-exactness: run `make print-goldens`
// after an intended DSP change and paste the result into goldens.mk.

#include "PerformEngine.h"
#include "PerformMovesList.h"
#include "PerformPtfxModule.h"

#include <new>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace perform;

namespace
{
constexpr uint32_t kArenaBytes = 1536 * 1024; // the short delay's buffer on the Tracker
alignas(32) uint8_t gArena[kArenaBytes];
PerformEngine gEngine;

bool gPrint = false;
int gFailures = 0;

uint32_t fnv(uint32_t h, const int16_t* d, int n)
{
    for (int i = 0; i < n; i++)
    {
        uint16_t v = (uint16_t)d[i];
        h = (h ^ (v & 0xff)) * 16777619u;
        h = (h ^ (v >> 8)) * 16777619u;
    }
    return h;
}

// Deterministic program material: a decaying 220 Hz tone retriggered every quarter at 120 BPM,
// plus a noise hat on the off-beats, so filters, delays and grains all have something to chew.
struct Source
{
    uint32_t n = 0;
    uint32_t rnd = 0xC0FFEEu;
    void block(int16_t* a, int16_t* b)
    {
        for (int i = 0; i < kBlock; i++, n++)
        {
            uint32_t beat = 22050;
            uint32_t t = n % beat;
            float env = expf(-(float)t / 4000.0f);
            float tone = sinf(6.2831853f * 220.0f * (float)n / 44100.0f) * env;
            rnd ^= rnd << 13;
            rnd ^= rnd >> 17;
            rnd ^= rnd << 5;
            uint32_t th = (n + beat / 2) % beat;
            float hat = th < 1500 ? ((float)(rnd >> 9) / 4194304.0f - 1.0f) * (1.0f - (float)th / 1500.0f) : 0.0f;
            a[i] = (int16_t)(tone * 12000.0f + hat * 6000.0f);
            b[i] = (int16_t)(tone * 9000.0f);
        }
    }
};

struct Result
{
    uint32_t hash;
    int peak;
};

typedef void (*Script)(int block);

Result render(int blocks, Script script)
{
    Source src;
    int16_t a[kBlock], b[kBlock], l[kBlock], r[kBlock];
    uint32_t h = 2166136261u;
    int peak = 0;
    for (int i = 0; i < blocks; i++)
    {
        if (script)
            script(i);
        src.block(a, b);
        gEngine.process(a, b, l, r);
        h = fnv(h, l, kBlock);
        h = fnv(h, r, kBlock);
        for (int n = 0; n < kBlock; n++)
        {
            int v = abs(l[n]) > abs(r[n]) ? abs(l[n]) : abs(r[n]);
            peak = v > peak ? v : peak;
        }
    }
    return { h, peak };
}

void check(const char* name, uint32_t got, uint32_t want)
{
    if (gPrint)
    {
        printf("%s 0x%08x\n", name, got);
        return;
    }
    if (got != want)
    {
        printf("FAIL %s: hash 0x%08x, golden 0x%08x\n", name, got, want);
        gFailures++;
    }
    else
    {
        printf("ok   %s\n", name);
    }
}

void expect(bool cond, const char* what)
{
    if (!cond)
    {
        printf("FAIL %s\n", what);
        gFailures++;
    }
    else if (!gPrint)
    {
        printf("ok   %s\n", what);
    }
}

void soloModule(const char* id, uint8_t input)
{
    gEngine.loadDefaults();
    for (int s = 0; s < kSlots; s++)
        gEngine.setSlotModule(s, "");
    gEngine.setSlotModule(0, id);
    gEngine.settings().slots[0].input = input;
    gEngine.settings().enabled = 1;
}

// Throws, Hold and movers on the starter chain.
void chainScript(int block)
{
    switch (block)
    {
        case 100: gEngine.throwOn(0, 2); break; // Grain: Cloud
        case 300: gEngine.throwOff(0); break;
        case 350: gEngine.throwOn(1, 0); break; // Filter: Close
        case 450: gEngine.throwOff(1); break;
        case 500: gEngine.setHold(2, true); break; // Delay: Freeze
        case 700: gEngine.setHold(2, false); break;
        case 750: gEngine.setHold(3, true); break; // Reverb: Freeze
        case 850: gEngine.setHold(3, false); gEngine.setMute(0, true); break;
        case 900: gEngine.setMute(0, false); break;
        default: break;
    }
}

void moverScript(int block)
{
    if (block == 0)
    {
        SlotSettings& f = gEngine.settings().slots[1];
        f.moverIdx[FilterModule::kCutoff] = 1;
        f.moverDepth[FilterModule::kCutoff] = 40;
        SlotSettings& g = gEngine.settings().slots[0];
        g.params[GrainModule::kMix] = 60;
        g.moverIdx[GrainModule::kPitch] = 3;
        g.moverDepth[GrainModule::kPitch] = 25;
        gEngine.settings().movers[2].shape = kMoverRandomStep;
    }
}
} // namespace

#ifndef GOLDEN_GRAIN
#define GOLDEN_GRAIN 0
#define GOLDEN_FILTER 0
#define GOLDEN_MOD_0 0
#define GOLDEN_MOD_1 0
#define GOLDEN_MOD_2 0
#define GOLDEN_MOD_3 0
#define GOLDEN_MOD_4 0
#define GOLDEN_MOD_5 0
#define GOLDEN_MOD_6 0
#define GOLDEN_DELAY 0
#define GOLDEN_REVERB 0
#define GOLDEN_CHAIN 0
#define GOLDEN_MOVERS 0
#endif

MovesFile gMovesFile;

PerformMove mv(uint16_t tick, uint8_t kind, uint8_t target, int16_t value, uint16_t tracks = 0)
{
    return { tick, kind, target, value, tracks };
}

void testMoves()
{
    MovesList list;
    list.attach(&gMovesFile);
    list.reset(1);
    const uint16_t len = 16 * kTicksPerStep;

    // Sorted, with simultaneous FX hits on several tracks merged into one event.
    list.record(mv(24, kMoveFxSet, 1, 50, 1 << 0), len);
    list.record(mv(24, kMoveFxSet, 1, 50, 1 << 3), len);
    list.record(mv(12, kMoveParam, 0x12, 300), len);
    expect(list.count() == 2 && list.at(0).tick == 12 && list.at(1).tracks == 0x9, "moves sorted and FX tracks merged");

    // Replay hits every event once per pass, in order, and starts over on the wrap.
    int seen = 0;
    for (uint16_t t = 0; t < len; t++)
        list.advance(t, [&](const PerformMove&) { seen++; });
    for (uint16_t t = 0; t < 30; t++)
        list.advance(t, [&](const PerformMove&) { seen++; });
    expect(seen == 4, "replay fires each move once per pass");

    // Playing a control over its old moves rewrites them instead of layering.
    list.reset(1);
    for (uint16_t t = 0; t < 60; t += 6)
        list.record(mv(t, kMoveParam, 0x01, (int16_t)t), len);
    list.endRecording();
    for (uint16_t t = 20; t <= 40; t += 10)
        list.record(mv(t, kMoveParam, 0x01, -1), len);
    int old = 0, fresh = 0;
    for (int i = 0; i < list.count(); i++)
    {
        if (list.at(i).value == -1)
            fresh++;
        else if (list.at(i).tick > 20 && list.at(i).tick <= 40)
            old++;
    }
    expect(fresh == 3 && old == 0, "recording over a span replaces it");

    // Wrap: recording across the pattern end replaces both sides.
    list.reset(1);
    list.record(mv(186, kMoveParam, 0x02, 1), len);
    list.record(mv(2, kMoveParam, 0x02, 1), len);
    list.endRecording();
    list.record(mv(180, kMoveParam, 0x02, 9), len);
    list.record(mv(4, kMoveParam, 0x02, 9), len);
    bool wrapOk = list.count() == 2 && list.at(0).tick == 4 && list.at(1).tick == 180;
    expect(wrapOk, "recording across the wrap replaces both ends");

    // Inserting behind the cursor while playing doesn't replay it or skip anything after it.
    list.reset(1);
    list.record(mv(10, kMoveHold, 0, 1), len);
    list.record(mv(50, kMoveHold, 0, 0), len);
    list.endRecording();
    seen = 0;
    list.advance(20, [&](const PerformMove&) { seen++; });
    list.record(mv(15, kMoveMute, 1, 1), len);
    list.advance(60, [&](const PerformMove& m) { seen += m.kind == kMoveMute ? 100 : 1; });
    expect(seen == 2, "a move recorded live isn't replayed on the same pass");

    // A pad release ends its gesture: the next press doesn't wipe what came between.
    list.reset(1);
    list.record(mv(10, kMoveFxSet, 4, 30, 1), len);
    list.record(mv(20, kMoveFxClear, 4, 0, 1), len);
    list.record(mv(40, kMoveFxSet, 4, 30, 1), len);
    expect(list.count() == 3, "FX release ends the gesture");

    expect(list.validate(), "recorded list validates");
    gMovesFile.ev[0].tick = 500;
    expect(!list.validate(), "unsorted file rejected");
}

// -- real-time .ptfx adapter ---------------------------------------------------------------------
// A stand-in plugin compiled natively: the adapter only sees three entry points and a header, so
// this exercises everything but the ARM code loading (which needs the device).
namespace testplugin
{
const PtfxHostApi* host = nullptr;
float gain = 1.0f;
int mode = 0;
bool sawHistory = false;
int32_t fileResult = 0;
float tempo = 0.0f;

void init(void* scratch, uint32_t, const PtfxHostApi* h)
{
    host = h;
    gain = 1.0f;
    mode = 0;
    fileResult = h->read_file("/anything", scratch, 4); // must fail for a real-time plugin
}
void setParam(uint8_t i, float v)
{
    if (i == 0)
        gain = v * 0.01f;
    else if (i == 1)
        mode = (int)v;
}
int32_t process(const int16_t** in, int16_t** out, uint32_t n, uint8_t channels)
{
    uint32_t len = 0, wp = 0;
    sawHistory = host->get_history(&len, &wp) != nullptr && len > 0;
    tempo = host->get_tempo();
    for (uint8_t c = 0; c < channels; c++)
        for (uint32_t i = 0; i < n; i++)
            out[c][i] = (int16_t)((float)in[c][i] * gain * (mode ? -1.0f : 1.0f));
    return (int32_t)n;
}
} // namespace testplugin

const uint8_t kPluginCode[] = "Soft\0Hard\0"; // the list items, as they'd sit in the payload
uint32_t gFakeCycles = 0;
uint32_t gCycleStep = 0;
bool gOffline = false;
PtfxModule* gPlugin = nullptr;

uint32_t fakeCycles()
{
    gFakeCycles += gCycleStep;
    return gFakeCycles;
}

PtfxHeader testHeader()
{
    PtfxHeader h;
    memset(&h, 0, sizeof(h));
    h.magic = PTFX_MAGIC;
    h.format_version = 1;
    h.flags = PTFX_FLAG_REALTIME | PTFX_FLAG_STEREO | PTFX_FLAG_HISTORY;
    strcpy(h.display_name, "Test gain");
    h.num_params = 2;
    h.scratch_size = 64;
    h.code_size = sizeof(kPluginCode);
    PtfxParamDef& g = h.params[0];
    memcpy(g.label, "Gain", 5);
    g.min_val = 0.0f;
    g.max_val = 100.0f;
    g.default_val = 50.0f;
    g.step = 1.0f;
    memcpy(g.unit, " %", 3);
    g.display_type = PARAM_FLOAT;
    PtfxParamDef& m = h.params[1];
    memcpy(m.label, "Mode", 5);
    m.unit[0] = 0; // items at payload offset 0
    m.unit[1] = 0;
    m.unit[2] = 2; // two of them
    m.display_type = PARAM_LIST;
    return h;
}

Module* testResolver(const char* name, void* storage, size_t bytes, int, PerformEngine& e, void*)
{
    if (strcmp(name, "gain.ptfx") != 0 || bytes < sizeof(PtfxModule))
        return nullptr;
    PtfxHeader h = testHeader();
    void* tables = e.arenaAlloc(PtfxModule::tablesBytes(h), 4);
    PtfxEntryPoints entry;
    entry.init = testplugin::init;
    entry.setParam = testplugin::setParam;
    entry.process = testplugin::process;
    PtfxClock clock;
    clock.cycles = fakeCycles;
    clock.budgetCycles = 1000;
    clock.offline = &gOffline;
    gPlugin = new (storage) PtfxModule();
    return gPlugin->setup(h, name, kPluginCode, entry, tables, clock) ? gPlugin : nullptr;
}

void testPtfx()
{
    gEngine.setResolver(testResolver, nullptr);
    gEngine.loadDefaults();
    for (int s = 0; s < kSlots; s++)
        gEngine.setSlotModule(s, nullptr);
    gEngine.setSlotModule(0, "gain.ptfx");
    gEngine.settings().slots[0].input = kInputBusA;
    gEngine.settings().enabled = 1;
    gCycleStep = 0;
    gOffline = false;
    expect(gEngine.configure(1), "a plugin slot configures");
    const ModuleInfo* info = gEngine.slotInfo(0);
    expect(info && strcmp(info->name, "Test gain") == 0 && strcmp(info->id, "gain.ptfx") == 0,
           "plugin name and id come from the header and file");
    expect(info && strcmp(info->params[0].label, "Gain") == 0 && strcmp(info->params[0].unit, "%") == 0,
           "plugin parameter label and unit");
    expect(info && info->params[1].type == ParamType::kList && strcmp(info->params[1].unit, "Soft|Hard") == 0 &&
             info->params[1].max == 1.0f,
           "plugin list items read from the payload");
    expect(info && info->wantsHistory, "history flag reaches the engine");
    expect(testplugin::fileResult == -1, "file calls fail for a real-time plugin");

    Result r = render(50, nullptr);
    expect(r.peak > 100, "plugin slot produces sound");
    expect(fabsf(testplugin::gain - 0.5f) < 1e-6f, "plugin gets its default parameter");
    expect(testplugin::sawHistory, "plugin sees its input history");
    expect(testplugin::tempo == 120.0f, "plugin sees the tempo");
    gEngine.setParam(0, 1, 1.0f);
    render(2, nullptr);
    expect(testplugin::mode == 1, "parameter changes reach the plugin");

    // Rendering offline never bypasses, however slow.
    gCycleStep = 5000;
    gOffline = true;
    render(PtfxModule::kOverrunBlocks * 2, nullptr);
    expect(!gPlugin->bypassed(), "offline render isn't timed");

    // Over budget in real time: bypassed after kOverrunBlocks blocks, silent from then on.
    gOffline = false;
    render(PtfxModule::kOverrunBlocks, nullptr);
    expect(gPlugin->bypassed(), "a slow plugin gets bypassed");
    gCycleStep = 0;
    for (int s = 1; s < kSlots; s++)
        expect(gEngine.settings().slots[s].module[0] == 0, "only the plugin slot is in use");
    expect(render(20, nullptr).peak == 0, "a bypassed plugin passes silence");

    // Rebuilding the slot gives it another chance.
    gEngine.configure(1);
    expect(!gPlugin->bypassed() && render(20, nullptr).peak > 100, "reconfigure clears the bypass");

    gEngine.setResolver(nullptr, nullptr);
}

int main(int argc, char** argv)
{
    gPrint = argc > 1 && strcmp(argv[1], "--print-goldens") == 0;
    gEngine.attachArena(gArena, kArenaBytes);
    gEngine.setTempo(120.0f);

    // Each module alone on bus A.
    struct
    {
        const char* id;
        const char* name;
        uint32_t golden;
    } solos[] = {
        { "grain", "GRAIN", GOLDEN_GRAIN },
        { "filter", "FILTER", GOLDEN_FILTER },
        { "delay", "DELAY", GOLDEN_DELAY },
        { "reverb", "REVERB", GOLDEN_REVERB },
    };
    for (auto& s : solos)
    {
        soloModule(s.id, kInputBusA);
        expect(gEngine.configure(1), s.id);
        Result r = render(700, nullptr);
        check(s.name, r.hash, s.golden);
        expect(r.peak > 100, "module produces sound");
    }

    const uint32_t modGoldens[7] = { GOLDEN_MOD_0, GOLDEN_MOD_1, GOLDEN_MOD_2, GOLDEN_MOD_3,
                                     GOLDEN_MOD_4, GOLDEN_MOD_5, GOLDEN_MOD_6 };
    for (int t = 0; t < ModModule::kTypeCount; t++)
    {
        soloModule("mod", kInputBusAB);
        gEngine.configure(1); // applies the module's defaults, so Type is set after
        gEngine.setParam(0, ModModule::kType, (float)t);
        gEngine.setParam(0, ModModule::kMix, 100.0f);
        Result r = render(400, nullptr);
        char name[16];
        snprintf(name, sizeof(name), "MOD_%d", t);
        check(name, r.hash, modGoldens[t]);
    }

    // Grain on a chained (private) history.
    soloModule("filter", kInputBusA);
    gEngine.setSlotModule(1, "grain");
    gEngine.settings().slots[1].input = kInputChain;
    expect(gEngine.configure(1), "grain on a chain gets a private history");
    expect(render(300, nullptr).peak > 100, "chained grain produces sound");

    // The starter chain with the live controls.
    gEngine.loadDefaults();
    gEngine.settings().enabled = 1;
    expect(gEngine.configure(1), "starter chain fits the arena");
    printf("     starter chain uses %u of %u arena bytes\n", gEngine.arenaUsed(), gEngine.arenaSize());
    Result chain = render(1000, chainScript);
    check("CHAIN", chain.hash, GOLDEN_CHAIN);

    // Same chain again with the same seed renders the same audio (bounce determinism).
    gEngine.loadDefaults();
    gEngine.settings().enabled = 1;
    gEngine.configure(1);
    expect(render(1000, chainScript).hash == chain.hash, "same seed, same render");

    gEngine.loadDefaults();
    gEngine.settings().enabled = 1;
    gEngine.configure(1);
    Result movers = render(800, moverScript);
    check("MOVERS", movers.hash, GOLDEN_MOVERS);

    // Automation overrides the saved value without changing it; a touch takes the control back.
    gEngine.loadDefaults();
    gEngine.settings().enabled = 1;
    gEngine.configure(1);
    gEngine.setAutomation(1, FilterModule::kCutoff, 20.0f);
    render(4, nullptr);
    expect(gEngine.liveParam(1, FilterModule::kCutoff) == 20.0f, "automation drives the parameter");
    expect(gEngine.settings().slots[1].params[FilterModule::kCutoff] == 100.0f, "automation leaves the saved value");
    gEngine.touch(1, FilterModule::kCutoff);
    gEngine.setAutomation(1, FilterModule::kCutoff, 30.0f);
    render(4, nullptr);
    expect(gEngine.liveParam(1, FilterModule::kCutoff) == 100.0f, "a touched control ignores replay");
    render(400, nullptr);
    gEngine.setAutomation(1, FilterModule::kCutoff, 30.0f);
    render(2, nullptr);
    expect(gEngine.liveParam(1, FilterModule::kCutoff) == 30.0f, "replay resumes after the touch times out");
    gEngine.clearAutomation();
    render(2, nullptr);
    expect(gEngine.liveParam(1, FilterModule::kCutoff) == 100.0f, "clearing automation snaps back");

    testMoves();
    testPtfx();

    // Disabled is silent.
    gEngine.settings().enabled = 0;
    expect(render(10, nullptr).peak == 0, "disabled engine is silent");

    // Four delays can't all fit; the ones that don't say so.
    gEngine.loadDefaults();
    for (int s = 0; s < kSlots; s++)
    {
        gEngine.setSlotModule(s, "delay");
        gEngine.settings().slots[s].input = kInputBusA;
    }
    gEngine.settings().enabled = 1;
    expect(!gEngine.configure(1), "over-full arena reports failure");
    expect(gEngine.slotStatus(0) == SlotStatus::kOk && gEngine.slotStatus(3) == SlotStatus::kNoMemory,
           "slots that don't fit report no memory");
    expect(render(300, nullptr).peak > 0, "the slots that fit still play");

    // A saved module that can't be found is reported, not crashed on.
    gEngine.loadDefaults();
    gEngine.setSlotModule(2, "gone.ptfx");
    gEngine.settings().enabled = 1;
    gEngine.configure(1);
    expect(gEngine.slotStatus(2) == SlotStatus::kMissing, "missing module reported");

    // Settings validation rejects junk.
    gEngine.loadDefaults();
    expect(gEngine.validateSettings(), "defaults validate");
    gEngine.settings().slots[1].input = 9;
    expect(!gEngine.validateSettings(), "bad input rejected");
    gEngine.loadDefaults();
    gEngine.settings().slots[0].params[3] = NAN;
    expect(!gEngine.validateSettings(), "NaN parameter rejected");

    if (!gPrint)
        printf(gFailures ? "%d FAILED\n" : "all passed\n", gFailures);
    return gFailures ? 1 : 0;
}
