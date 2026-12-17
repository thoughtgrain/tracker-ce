#include "PerformEngine.h"

#include <string.h>

namespace perform
{

using namespace dsp;

namespace
{
// Mover divisions, in beats: 4 bar, 2 bar, 1 bar, 1/2, 1/4, 1/8, 1/16, 1/4T, 1/8T, 1/16T
const float kMoverBeats[kMoverDivisions] = { 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f, 2.0f / 3.0f, 1.0f / 3.0f, 1.0f / 6.0f };

inline void compilerBarrier() { __asm__ volatile("" ::: "memory"); }

inline int16_t sat16(int32_t v) { return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v)); }

inline bool isFinite(float v) { return v == v && v < 3.0e38f && v > -3.0e38f; }
} // namespace

// ---------------------------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------------------------
void PerformEngine::attachArena(void* memory, uint32_t bytes)
{
    configuring_ = true;
    compilerBarrier();
    destroyModules();
    arena_ = (uint8_t*)memory;
    arenaBytes_ = bytes;
    arenaUsed_ = 0;
}

void PerformEngine::setResolver(ModuleResolver resolver, void* user)
{
    resolver_ = resolver;
    resolverUser_ = user;
}

float PerformEngine::clampParam(const ParamDesc& d, float v)
{
    if (!isFinite(v))
        v = d.def;
    v = clampf(v, d.min, d.max);
    if (d.type != ParamType::kFloat)
        v = (float)(int)(v + (v >= 0.0f ? 0.5f : -0.5f));
    return v;
}

void PerformEngine::setSlotModule(int slot, const char* id)
{
    if (slot < 0 || slot >= kSlots)
        return;
    SlotSettings& ss = settings_.slots[slot];
    memset(ss.module, 0, sizeof(ss.module));
    if (id)
        strncpy(ss.module, id, sizeof(ss.module) - 1);
    memset(ss.params, 0, sizeof(ss.params));
    memset(ss.moverIdx, 0, sizeof(ss.moverIdx));
    memset(ss.moverDepth, 0, sizeof(ss.moverDepth));
    memset(ss.throwMask, 0, sizeof(ss.throwMask));
    memset(ss.throwValues, 0, sizeof(ss.throwValues));
    // Defaults come from the module itself once configure() has built it; a .ptfx only knows
    // its parameters after it's loaded.
    pendingDefaults_[slot] = true;
}

void PerformEngine::loadDefaults()
{
    memset(&settings_, 0, sizeof(settings_));
    settings_.magic = kSettingsMagic;
    settings_.version = kSettingsVersion;
    settings_.enabled = 0;
    settings_.outLevel = 1.0f;
    for (int i = 0; i < kSources; i++)
    {
        settings_.sendA[i] = 100;
        settings_.sendB[i] = 100;
    }
    static const MoverSettings kMoverDefaults[kMovers] = {
        { kMoverSine, 2, { 0, 0 } },
        { kMoverTriangle, 3, { 0, 0 } },
        { kMoverRandomStep, 5, { 0, 0 } },
        { kMoverRandomSmooth, 1, { 0, 0 } },
    };
    memcpy(settings_.movers, kMoverDefaults, sizeof(kMoverDefaults));

    // The starter chain. The delay send feeds bus A, which runs Grain -> Filter -> Delay in
    // series; the reverb send feeds bus B and the Reverb. Grain sits at Mix 0 (dry) until a
    // throw pushes it in, and the Filter starts wide open, so turning the engine on sounds like
    // a delay and a reverb until you start playing it.
    static const char* const kChain[kSlots] = { "grain", "filter", "delay", "reverb" };
    static const uint8_t kInputs[kSlots] = { kInputBusA, kInputChain, kInputChain, kInputBusB };
    for (int s = 0; s < kSlots; s++)
    {
        setSlotModule(s, kChain[s]);
        settings_.slots[s].input = kInputs[s];
        int idx = findBuiltin(kChain[s]);
        const ModuleInfo& info = builtinInfo(idx);
        SlotSettings& ss = settings_.slots[s];
        for (int i = 0; i < info.numParams; i++)
            ss.params[i] = info.params[i].def;
        if (info.throws)
        {
            for (int t = 0; t < kThrows; t++)
            {
                ss.throwMask[t] = info.throws[t].mask;
                memcpy(ss.throwValues[t], info.throws[t].values, sizeof(ss.throwValues[t]));
            }
        }
        pendingDefaults_[s] = false;
    }
    settings_.slots[0].params[GrainModule::kMix] = 0.0f;
    settings_.slots[1].params[FilterModule::kCutoff] = 100.0f;
}

bool PerformEngine::validateSettings() const
{
    const EngineSettings& e = settings_;
    if (e.magic != kSettingsMagic || e.version == 0 || e.version > kSettingsVersion)
        return false;
    if (!isFinite(e.outLevel) || e.outLevel < 0.0f || e.outLevel > 1.5f)
        return false;
    for (int m = 0; m < kMovers; m++)
    {
        if (e.movers[m].shape >= kMoverShapeCount || e.movers[m].division >= kMoverDivisions)
            return false;
    }
    for (int s = 0; s < kSlots; s++)
    {
        const SlotSettings& ss = e.slots[s];
        if (memchr(ss.module, 0, sizeof(ss.module)) == nullptr)
            return false;
        if (ss.input >= kInputCount)
            return false;
        for (int i = 0; i < kMaxParams; i++)
        {
            if (!isFinite(ss.params[i]) || ss.moverIdx[i] > kMovers || ss.moverDepth[i] > 100 || ss.moverDepth[i] < -100)
                return false;
        }
        for (int t = 0; t < kThrows; t++)
        {
            for (int i = 0; i < kMaxParams; i++)
            {
                if (!isFinite(ss.throwValues[t][i]))
                    return false;
            }
        }
    }
    return true;
}

void PerformEngine::destroyModules()
{
    for (int s = 0; s < kSlots; s++)
    {
        if (modules_[s])
            modules_[s]->~Module();
        modules_[s] = nullptr;
        status_[s] = SlotStatus::kEmpty;
        private_[s] = Ring();
    }
    shared_[0] = Ring();
    shared_[1] = Ring();
}

void* PerformEngine::allocate(uint32_t bytes, uint32_t align)
{
    uint32_t start = (arenaUsed_ + (align - 1)) & ~(align - 1);
    if (arena_ == nullptr || start > arenaBytes_ || bytes > arenaBytes_ - start)
        return nullptr;
    arenaUsed_ = start + bytes;
    return arena_ + start;
}

void* PerformEngine::arenaAlloc(uint32_t bytes, uint32_t align)
{
    return allocating_ ? allocate(bytes, align) : nullptr;
}

bool PerformEngine::configure(uint32_t seed)
{
    configuring_ = true;
    compilerBarrier();

    destroyModules();
    arenaUsed_ = 0;
    allocating_ = true;
    rnd_.seed(seed);
    bool allOk = true;

    // 1. Build the module objects. A resolver may take arena memory for plugin code here.
    for (int s = 0; s < kSlots; s++)
    {
        const char* name = settings_.slots[s].module;
        if (name[0] == 0)
            continue;
        int idx = findBuiltin(name);
        Module* m = idx >= 0 ? createBuiltin(idx, storage_[s])
                             : (resolver_ ? resolver_(name, storage_[s], kBuiltinStorageBytes, s, *this, resolverUser_) : nullptr);
        if (m == nullptr)
        {
            status_[s] = SlotStatus::kMissing;
            allOk = false;
            continue;
        }
        modules_[s] = m;
    }

    // 2. Shared bus histories, only for buses a history-reading module listens to directly.
    bool needShared[2] = { false, false };
    for (int s = 0; s < kSlots; s++)
    {
        if (!modules_[s] || !modules_[s]->info().wantsHistory)
            continue;
        uint8_t in = settings_.slots[s].input;
        if (s == 0 && in == kInputChain)
            in = kInputBusA;
        if (in == kInputBusA)
            needShared[0] = true;
        else if (in == kInputBusB)
            needShared[1] = true;
    }
    for (int b = 0; b < 2; b++)
    {
        if (!needShared[b])
            continue;
        shared_[b].data = (int16_t*)allocate(kSharedHistoryLength * sizeof(int16_t), 32);
        shared_[b].length = shared_[b].data ? kSharedHistoryLength : 0;
    }

    // 3. Each slot's scratch, then its private history if it needs one.
    for (int s = 0; s < kSlots; s++)
    {
        Module* m = modules_[s];
        if (!m)
            continue;
        const ModuleInfo& info = m->info();
        uint8_t in = settings_.slots[s].input;
        if (s == 0 && in == kInputChain)
            in = kInputBusA;

        bool fits = true;
        void* scratch = nullptr;
        if (info.scratchBytes)
        {
            scratch = allocate(info.scratchBytes, 32);
            fits = scratch != nullptr;
        }
        if (fits && info.wantsHistory)
        {
            if (in == kInputBusAB || in == kInputChain)
            {
                private_[s].data = (int16_t*)allocate(kPrivateHistoryLength * sizeof(int16_t), 32);
                private_[s].length = private_[s].data ? kPrivateHistoryLength : 0;
                fits = private_[s].data != nullptr;
            }
            else
            {
                fits = shared_[in == kInputBusB ? 1 : 0].data != nullptr;
            }
        }
        if (!fits)
        {
            m->~Module();
            modules_[s] = nullptr;
            private_[s] = Ring();
            status_[s] = SlotStatus::kNoMemory;
            allOk = false;
            continue;
        }

        if (scratch)
            memset(scratch, 0, info.scratchBytes);
        m->init(scratch, info.scratchBytes, seed * 7919u + (uint32_t)s * 104729u + 1u);

        SlotSettings& ss = settings_.slots[s];
        if (pendingDefaults_[s])
        {
            for (int i = 0; i < kMaxParams; i++)
                ss.params[i] = i < info.numParams ? info.params[i].def : 0.0f;
            if (info.throws)
            {
                for (int t = 0; t < kThrows; t++)
                {
                    ss.throwMask[t] = info.throws[t].mask;
                    memcpy(ss.throwValues[t], info.throws[t].values, sizeof(ss.throwValues[t]));
                }
            }
            pendingDefaults_[s] = false;
        }
        for (int i = 0; i < info.numParams; i++)
        {
            ss.params[i] = clampParam(info.params[i], ss.params[i]);
            lastSent_[s][i] = ss.params[i];
            m->setParam((uint8_t)i, ss.params[i]);
        }
        status_[s] = SlotStatus::kOk;
    }
    allocating_ = false;

    for (int b = 0; b < 2; b++)
    {
        if (shared_[b].data)
            memset(shared_[b].data, 0, shared_[b].length * sizeof(int16_t));
    }
    for (int s = 0; s < kSlots; s++)
    {
        if (private_[s].data)
            memset(private_[s].data, 0, private_[s].length * sizeof(int16_t));
        throwIndex_[s] = -1;
        throwLast_[s] = -1;
        throwBlend_[s] = 0.0f;
        slotLevel_[s] = 0.0f;
    }
    for (int m = 0; m < kMovers; m++)
    {
        movers_[m] = Lfo();
        moverValue_[m] = 0.0f;
    }
    blockCounter_ = 0;
    transportBlocks_ = 0;
    fade_ = 0.0f;
    memset(touchedUntil_, 0, sizeof(touchedUntil_));
    clearAutomation();

    compilerBarrier();
    configuring_ = false;
    return allOk;
}

// ---------------------------------------------------------------------------------------------
// Live controls
// ---------------------------------------------------------------------------------------------
void PerformEngine::setParam(int slot, int index, float value)
{
    if (slot < 0 || slot >= kSlots || index < 0 || index >= kMaxParams)
        return;
    const Module* m = modules_[slot];
    if (m && index < m->info().numParams)
        value = clampParam(m->info().params[index], value);
    settings_.slots[slot].params[index] = value;
}

void PerformEngine::throwOn(int slot, int throwIndex)
{
    if (slot >= 0 && slot < kSlots && throwIndex >= 0 && throwIndex < kThrows)
        throwIndex_[slot] = (int8_t)throwIndex;
}

void PerformEngine::throwOff(int slot)
{
    if (slot >= 0 && slot < kSlots)
        throwIndex_[slot] = -1;
}

void PerformEngine::setAutomation(int slot, int index, float value)
{
    if (slot < 0 || slot >= kSlots || index < 0 || index >= kMaxParams || isTouched(slot, index))
        return;
    automation_[slot][index] = value;
    automated_[slot] |= (uint16_t)(1u << index);
}

void PerformEngine::clearAutomation()
{
    for (int s = 0; s < kSlots; s++)
        automated_[s] = 0;
}

void PerformEngine::touch(int slot, int index)
{
    if (slot < 0 || slot >= kSlots || index < 0 || index >= kMaxParams)
        return;
    automated_[slot] &= (uint16_t)~(1u << index);
    touchedUntil_[slot][index] = blockCounter_ + 345; // ~1 s of blocks
}

bool PerformEngine::isTouched(int slot, int index) const
{
    // Signed difference so the comparison survives the counter wrapping.
    return (int32_t)(touchedUntil_[slot][index] - blockCounter_) > 0;
}

void PerformEngine::resetMovers()
{
    for (int m = 0; m < kMovers; m++)
        movers_[m].phase = 0.0f;
    transportBlocks_ = 0; // tempo-synced modules count from the downbeat too
}

// ---------------------------------------------------------------------------------------------
// Audio interrupt
// ---------------------------------------------------------------------------------------------
PERFORM_HOT void PerformEngine::Ring::write(const int16_t* in)
{
    if (data == nullptr || frozen)
        return;
    // Lengths are multiples of the block and writes always start on a block boundary.
    memcpy(data + writePos, in, kBlock * sizeof(int16_t));
    writePos = (writePos + kBlock) & (length - 1);
}

PERFORM_HOT void PerformEngine::runMovers()
{
    const float beatSamples = 60.0f / tempo_ * kSampleRate;
    for (int m = 0; m < kMovers; m++)
    {
        const MoverSettings& ms = settings_.movers[m];
        int div = ms.division < kMoverDivisions ? ms.division : 2;
        float cycles = (float)kBlock / (kMoverBeats[div] * beatSamples);
        moverValue_[m] = movers_[m].advance(cycles, ms.shape, rnd_);
    }
}

PERFORM_HOT void PerformEngine::resolveParams(int slot)
{
    Module* m = modules_[slot];
    const ModuleInfo& info = m->info();
    const SlotSettings& ss = settings_.slots[slot];

    int t = throwIndex_[slot];
    if (t >= 0)
        throwLast_[slot] = (int8_t)t;
    float target = t >= 0 ? 1.0f : 0.0f;
    // ~30 ms slew either way, so a throw swoops in rather than clicks.
    float step = clampf(target - throwBlend_[slot], -0.1f, 0.1f);
    throwBlend_[slot] += step;
    const float blend = throwBlend_[slot];
    const int tl = throwLast_[slot];

    // Hold on a module with no Freeze keeps every parameter where it is right now, movers and
    // throws included, until it's released.
    if (ss.hold && info.holdParam < 0)
        return;

    for (int i = 0; i < info.numParams; i++)
    {
        const ParamDesc& d = info.params[i];
        float v = (automated_[slot] & (1u << i)) ? automation_[slot][i] : ss.params[i];
        if (ss.hold && i == info.holdParam)
            v = d.max;
        uint8_t mi = ss.moverIdx[i];
        if (mi > 0 && mi <= kMovers)
            v += (float)ss.moverDepth[i] * 0.01f * (d.max - d.min) * moverValue_[mi - 1];
        if (tl >= 0 && blend > 0.0f && (ss.throwMask[tl] & (1u << i)))
        {
            float tv = ss.throwValues[tl][i];
            if (d.type == ParamType::kList)
                v = blend > 0.5f ? tv : v;
            else
                v += (tv - v) * blend;
        }
        v = clampParam(d, v);
        if (v != lastSent_[slot][i])
        {
            m->setParam((uint8_t)i, v);
            lastSent_[slot][i] = v;
        }
    }
}

PERFORM_HOT void PerformEngine::process(const int16_t* busA, const int16_t* busB, int16_t* outL, int16_t* outR)
{
    if (configuring_ || !settings_.enabled)
    {
        memset(outL, 0, kBlock * sizeof(int16_t));
        memset(outR, 0, kBlock * sizeof(int16_t));
        return;
    }
    blockCounter_++;
    transportBlocks_++;
    runMovers();

    for (int b = 0; b < 2; b++)
    {
        shared_[b].frozen = shared_[b].freezeRequest;
        shared_[b].freezeRequest = false;
        shared_[b].write(b == 0 ? busA : busB);
    }
    for (int n = 0; n < kBlock; n++)
        mixAB_[n] = sat16((int32_t)busA[n] + (int32_t)busB[n]);

    int32_t* accL = accL_;
    int32_t* accR = accR_;
    memset(accL_, 0, sizeof(accL_));
    memset(accR_, 0, sizeof(accR_));

    for (int s = 0; s < kSlots; s++)
    {
        SlotSettings& ss = settings_.slots[s];
        uint8_t in = ss.input < kInputCount ? ss.input : (uint8_t)kInputBusA;
        if (s == 0 && in == kInputChain)
            in = kInputBusA;

        const int16_t* inL;
        const int16_t* inR;
        switch (in)
        {
            case kInputBusA: inL = inR = busA; break;
            case kInputBusB: inL = inR = busB; break;
            case kInputBusAB: inL = inR = mixAB_; break;
            default:
                inL = slotOut_[s - 1][0];
                inR = slotOut_[s - 1][1];
                break;
        }

        Module* m = modules_[s];
        int16_t* oL = slotOut_[s][0];
        int16_t* oR = slotOut_[s][1];
        if (m == nullptr)
        {
            // An empty slot passes its input on, so a chain through it keeps going.
            memcpy(oL, inL, kBlock * sizeof(int16_t));
            memcpy(oR, inR, kBlock * sizeof(int16_t));
            slotLevel_[s] = 0.0f;
        }
        else
        {
            resolveParams(s);

            HistoryRing hist;
            Ring* ring = nullptr;
            if (m->info().wantsHistory)
            {
                if (in == kInputBusA)
                    ring = &shared_[0];
                else if (in == kInputBusB)
                    ring = &shared_[1];
                else
                {
                    ring = &private_[s];
                    ring->frozen = ring->freezeRequest;
                    ring->freezeRequest = false;
                    if (in == kInputBusAB)
                        ring->write(mixAB_);
                    else
                    {
                        for (int n = 0; n < kBlock; n++)
                            mono_[n] = (int16_t)(((int32_t)inL[n] + (int32_t)inR[n]) >> 1);
                        ring->write(mono_);
                    }
                }
                hist.data = ring->data;
                hist.length = ring->length;
                hist.writePos = ring->writePos;
                hist.frozen = ring->frozen;
            }

            bool freezeRequest = false;
            ProcessContext ctx;
            ctx.history = ring ? &hist : nullptr;
            ctx.sampleRate = kSampleRate;
            ctx.tempoBpm = tempo_;
            ctx.blockCounter = transportBlocks_;
            ctx.requestFreeze = &freezeRequest;
            m->process(inL, inR, oL, oR, ctx);
            if (ring && freezeRequest)
                ring->freezeRequest = true;

            int peak = 0;
            for (int n = 0; n < kBlock; n++)
            {
                int a = oL[n] < 0 ? -oL[n] : oL[n];
                int b = oR[n] < 0 ? -oR[n] : oR[n];
                peak = a > peak ? a : peak;
                peak = b > peak ? b : peak;
            }
            float lvl = (float)peak * (1.0f / 32768.0f);
            slotLevel_[s] = lvl > slotLevel_[s] ? lvl : slotLevel_[s] * 0.9f;
        }

        if (ss.mute)
        {
            memset(oL, 0, kBlock * sizeof(int16_t));
            memset(oR, 0, kBlock * sizeof(int16_t));
        }

        // A slot reaches the output unless the next slot takes it as its input. An empty slot
        // only reaches it when it's passing a chain through.
        bool consumed = s + 1 < kSlots && settings_.slots[s + 1].input == kInputChain;
        bool audible = m != nullptr || in == kInputChain;
        if (!consumed && audible)
        {
            for (int n = 0; n < kBlock; n++)
            {
                accL[n] += oL[n];
                accR[n] += oR[n];
            }
        }
    }

    const float level = clampf(settings_.outLevel, 0.0f, 1.5f) * (1.0f / 32768.0f);
    const float fadeTo = fade_ + 0.125f > 1.0f ? 1.0f : fade_ + 0.125f;
    int peak = 0;
    for (int n = 0; n < kBlock; n++)
    {
        float g = level * rampAt(fade_, fadeTo, n);
        outL[n] = toInt16(softClip((float)accL[n] * g) * 32767.0f);
        outR[n] = toInt16(softClip((float)accR[n] * g) * 32767.0f);
        int a = outL[n] < 0 ? -outL[n] : outL[n];
        peak = a > peak ? a : peak;
    }
    fade_ = fadeTo;
    float lvl = (float)peak * (1.0f / 32768.0f);
    outLevel_ = lvl > outLevel_ ? lvl : outLevel_ * 0.9f;
}

} // namespace perform
