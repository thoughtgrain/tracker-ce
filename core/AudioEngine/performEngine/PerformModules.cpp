#include "PerformModules.h"

#include <new>
#include <string.h>

// Everything in process() runs in the audio interrupt: no allocation, no double, and math calls
// (powf, tanf, sinf) only once per block, never per sample. Parameters arrive through setParam()
// from the same interrupt (the engine resolves movers and throws there), so they're plain floats.

namespace perform
{

using namespace dsp;

namespace
{
constexpr float kToFloat = 1.0f / 32768.0f;

inline float pct(float v) { return v * 0.01f; }

inline float readLine16(const int16_t* buf, uint32_t mask, uint32_t w, float d)
{
    uint32_t i = (uint32_t)d;
    float f = d - (float)i;
    float a = buf[(w - i) & mask];
    float b = buf[(w - i - 1) & mask];
    return a + (b - a) * f;
}

constexpr uint16_t bit(int i) { return (uint16_t)(1u << i); }
} // namespace

// =============================================================================================
// Grain
// =============================================================================================
static const ParamDesc kGrainParams[] = {
    { "Size", 10, 1000, 80, 5, "ms", ParamType::kFloat },
    { "Density", 0, 100, 40, 1, "%", ParamType::kFloat },
    { "Pitch", -24, 24, 0, 1, "st", ParamType::kInt },
    { "Spray", 0, 100, 20, 1, "%", ParamType::kFloat },
    { "Scan", 0, 100, 10, 1, "%", ParamType::kFloat },
    { "Feedbk", 0, 100, 0, 1, "%", ParamType::kFloat },
    { "Mix", 0, 100, 100, 1, "%", ParamType::kFloat },
    { "Freeze", 0, 1, 0, 1, "Off|On", ParamType::kList },
};

// Every Grain throw also pushes Mix to 100 %, so a slot left at Mix 0 sits dormant (dry) until a
// pad throws it in, which is how the default chain uses it.
#define GRAIN_MIX bit(GrainModule::kMix)
static const ThrowPreset kGrainThrows[kThrows] = {
    { "Freeze", bit(GrainModule::kFreeze) | GRAIN_MIX, { 0, 0, 0, 0, 0, 0, 100, 1 } },
    { "Tiny", bit(GrainModule::kSize) | bit(GrainModule::kDensity) | GRAIN_MIX, { 15, 90, 0, 0, 0, 0, 100 } },
    { "Cloud",
      bit(GrainModule::kSize) | bit(GrainModule::kDensity) | bit(GrainModule::kSpray) | GRAIN_MIX,
      { 400, 70, 0, 80, 0, 0, 100 } },
    { "Up", bit(GrainModule::kPitch) | GRAIN_MIX, { 0, 0, 12, 0, 0, 0, 100 } },
    { "Down", bit(GrainModule::kPitch) | GRAIN_MIX, { 0, 0, -12, 0, 0, 0, 100 } },
    { "Fifth", bit(GrainModule::kPitch) | GRAIN_MIX, { 0, 0, 7, 0, 0, 0, 100 } },
    { "Scatter", bit(GrainModule::kSpray) | GRAIN_MIX, { 0, 0, 0, 100, 0, 0, 100 } },
    { "Rewind", bit(GrainModule::kScan) | GRAIN_MIX, { 0, 0, 0, 0, 100, 0, 100 } },
    { "Swell", bit(GrainModule::kFeedback) | GRAIN_MIX, { 0, 0, 0, 0, 0, 70, 100 } },
    { "Stutter",
      bit(GrainModule::kSize) | bit(GrainModule::kDensity) | bit(GrainModule::kSpray) | bit(GrainModule::kFreeze) | GRAIN_MIX,
      { 40, 100, 0, 0, 0, 0, 100, 1 } },
};
#undef GRAIN_MIX

const ModuleInfo GrainModule::kInfo = {
    "grain", "Grain", GrainModule::kNumParams, kGrainParams,
    GrainModule::kFeedbackLength * sizeof(int16_t), true, GrainModule::kFreeze, kGrainThrows,
};

void GrainModule::init(void* scratch, uint32_t scratchBytes, uint32_t seed)
{
    fb_ = scratchBytes >= kFeedbackLength * sizeof(int16_t) ? (int16_t*)scratch : nullptr;
    fbWrite_ = 0;
    active_ = 0;
    spawnAcc_ = 0.0f;
    rnd_.seed(seed);
    for (int i = 0; i < kEnvSize; i++)
        env_[i] = 0.5f - 0.5f * cosf(kTwoPi * (float)i / (float)kEnvSize);
    for (int i = 0; i < kNumParams; i++)
        p_[i] = kGrainParams[i].def;
    prevMix_ = pct(p_[kMix]);
}

void GrainModule::setParam(uint8_t index, float value)
{
    if (index < kNumParams)
        p_[index] = value;
}

void GrainModule::spawn(const ProcessContext& ctx, int offsetInBlock)
{
    const HistoryRing* h = ctx.history;
    if (h == nullptr || h->data == nullptr || h->length == 0)
        return;

    int slot = -1;
    for (int i = 0; i < kGrains; i++)
    {
        if ((active_ & (1u << i)) == 0)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return;

    Grain& g = grains_[slot];
    const float sr = ctx.sampleRate;
    const float ratio = powf(2.0f, p_[kPitch] * (1.0f / 12.0f));
    const float length = clampf(p_[kSize] * sr * 0.001f, 64.0f, sr);

    const bool fromFeedback = fb_ != nullptr && p_[kFeedback] > 0.0f && rnd_.uni() < pct(p_[kFeedback]) * 0.8f;
    const bool frozen = fromFeedback ? false : h->frozen;
    const float avail = fromFeedback ? (float)kFeedbackLength : (float)h->length;
    const uint32_t head = fromFeedback ? fbWrite_ : h->writePos - (uint32_t)(kBlock - offsetInBlock);

    // A grain must neither overtake the write head (reading data not written yet) nor fall
    // behind the oldest sample (reading data being overwritten), for its whole life.
    float minBack = frozen ? length * ratio : (ratio > 1.0f ? length * (ratio - 1.0f) : 0.0f);
    minBack += 4.0f;
    float maxBack = avail - (ratio < 1.0f && !frozen ? length * (1.0f - ratio) : 0.0f) - (float)kBlock - 8.0f;
    if (frozen)
        maxBack = avail - (float)kBlock - 8.0f;
    if (maxBack <= minBack)
        return;

    const float scanRange = clampf(2.5f * sr, 0.0f, maxBack - minBack);
    const float sprayRange = clampf(1.0f * sr, 0.0f, maxBack - minBack);
    float back = minBack + pct(p_[kScan]) * scanRange + rnd_.uni() * pct(p_[kSpray]) * sprayRange;
    back = clampf(back, minBack, maxBack);

    g.idx = head - (uint32_t)back;
    g.frac = 0.0f;
    g.ratio = ratio;
    g.length = (uint32_t)length;
    g.age = 0;
    g.fromFeedback = fromFeedback ? 1 : 0;
    float pan = rnd_.bi() * pct(p_[kSpray]);
    g.gainL = pan > 0.0f ? 1.0f - pan : 1.0f;
    g.gainR = pan < 0.0f ? 1.0f + pan : 1.0f;
    active_ |= 1u << slot;
}

PERFORM_HOT void GrainModule::process(const int16_t* inL,
                                      const int16_t* inR,
                                      int16_t* outL,
                                      int16_t* outR,
                                      const ProcessContext& ctx)
{
    if (ctx.requestFreeze)
        *ctx.requestFreeze = p_[kFreeze] > 0.5f;

    const HistoryRing* h = ctx.history;
    const float sr = ctx.sampleRate;
    const float mix = pct(p_[kMix]);
    const float density = pct(p_[kDensity]);
    const float rateHz = 1.0f + 79.0f * density * density;
    const float spawnInc = rateHz / sr;
    const float sizeSec = p_[kSize] * 0.001f;
    const float overlap = rateHz * sizeSec;
    const float norm = overlap > 1.0f ? 1.0f / sqrtf(overlap) : 1.0f;
    const float feedback = pct(p_[kFeedback]);
    const uint32_t fbMask = kFeedbackLength - 1;
    const uint32_t hMask = (h && h->length) ? h->length - 1 : 0;

    for (int n = 0; n < kBlock; n++)
    {
        spawnAcc_ += spawnInc;
        if (spawnAcc_ >= 1.0f)
        {
            spawnAcc_ -= 1.0f;
            spawn(ctx, n);
        }

        float accL = 0.0f, accR = 0.0f;
        uint32_t bits = active_;
        while (bits)
        {
            int i = __builtin_ctz(bits);
            bits &= bits - 1;
            Grain& g = grains_[i];
            const int16_t* src = g.fromFeedback ? fb_ : h->data;
            const uint32_t mask = g.fromFeedback ? fbMask : hMask;
            float s0 = src[g.idx & mask];
            float s1 = src[(g.idx + 1) & mask];
            float v = (s0 + (s1 - s0) * g.frac) * env_[(g.age * kEnvSize) / g.length];
            accL += v * g.gainL;
            accR += v * g.gainR;
            g.frac += g.ratio;
            int adv = (int)g.frac;
            g.idx += (uint32_t)adv;
            g.frac -= (float)adv;
            if (++g.age >= g.length)
                active_ &= ~(1u << i);
        }
        accL *= norm;
        accR *= norm;

        if (fb_)
        {
            fb_[fbWrite_ & fbMask] = toInt16(0.5f * (accL + accR) * feedback);
            fbWrite_++;
        }

        float m = rampAt(prevMix_, mix, n);
        outL[n] = toInt16((float)inL[n] * (1.0f - m) + accL * m);
        outR[n] = toInt16((float)inR[n] * (1.0f - m) + accR * m);
    }
    prevMix_ = mix;
}

// =============================================================================================
// Filter
// =============================================================================================
static const ParamDesc kFilterParams[] = {
    { "Type", 0, 3, 0, 1, "Low|Band|High|Notch", ParamType::kList },
    { "Cutoff", 0, 100, 70, 1, "%", ParamType::kFloat },
    { "Reso", 0, 100, 20, 1, "%", ParamType::kFloat },
    { "Drive", 0, 100, 0, 1, "%", ParamType::kFloat },
    { "Follow", -100, 100, 0, 1, "%", ParamType::kFloat },
    { "Rate", 0, 7, 0, 1, "Off|4 bar|2 bar|1 bar|1/2|1/4|1/8|1/16", ParamType::kList },
    { "Mix", 0, 100, 100, 1, "%", ParamType::kFloat },
};

static const ThrowPreset kFilterThrows[kThrows] = {
    { "Close", bit(FilterModule::kCutoff), { 0, 15 } },
    { "Open", bit(FilterModule::kCutoff), { 0, 100 } },
    { "Scream", bit(FilterModule::kResonance) | bit(FilterModule::kDrive), { 0, 0, 92, 70 } },
    { "Band", bit(FilterModule::kType) | bit(FilterModule::kResonance), { 1, 0, 60 } },
    { "Thin", bit(FilterModule::kType) | bit(FilterModule::kCutoff), { 2, 75 } },
    { "Notch", bit(FilterModule::kType) | bit(FilterModule::kResonance), { 3, 0, 40 } },
    { "Wah", bit(FilterModule::kFollow) | bit(FilterModule::kResonance), { 0, 0, 70, 0, 90 } },
    { "Duck", bit(FilterModule::kFollow), { 0, 0, 0, 0, -90 } },
    { "Wobble", bit(FilterModule::kRate) | bit(FilterModule::kResonance), { 0, 0, 60, 0, 0, 6 } },
    { "Crunch", bit(FilterModule::kDrive), { 0, 0, 0, 100 } },
};

const ModuleInfo FilterModule::kInfo = {
    "filter", "Filter", FilterModule::kNumParams, kFilterParams, 0, false, -1, kFilterThrows,
};

void FilterModule::init(void*, uint32_t, uint32_t)
{
    for (int i = 0; i < kNumParams; i++)
        p_[i] = kFilterParams[i].def;
    svf_[0].reset();
    svf_[1].reset();
    env_ = 0.0f;
    lfoPhase_ = 0.0f;
    prevMix_ = pct(p_[kMix]);
    prevDrive_ = 1.0f;
}

void FilterModule::setParam(uint8_t index, float value)
{
    if (index < kNumParams)
        p_[index] = value;
}

PERFORM_HOT void FilterModule::process(const int16_t* inL,
                                       const int16_t* inR,
                                       int16_t* outL,
                                       int16_t* outR,
                                       const ProcessContext& ctx)
{
    const float sr = ctx.sampleRate;

    // Envelope follower, per block: fast attack, ~35 ms release.
    int peak = 0;
    for (int n = 0; n < kBlock; n++)
    {
        int a = inL[n] < 0 ? -inL[n] : inL[n];
        int b = inR[n] < 0 ? -inR[n] : inR[n];
        if (a > peak)
            peak = a;
        if (b > peak)
            peak = b;
    }
    float pk = (float)peak * kToFloat;
    env_ = pk > env_ ? env_ + (pk - env_) * 0.5f : env_ * 0.92f;

    float octaves = pct(p_[kFollow]) * 5.0f * env_;
    int rate = (int)p_[kRate];
    if (rate > 0)
    {
        static const float beats[7] = { 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f };
        int idx = rate > 7 ? 6 : rate - 1;
        float cycleSamples = beats[idx] * 60.0f / ctx.tempoBpm * sr;
        lfoPhase_ += (float)kBlock / cycleSamples;
        lfoPhase_ -= (float)(int)lfoPhase_;
        octaves += 1.5f * sinf(kTwoPi * lfoPhase_);
    }

    float cutoff = 20.0f * powf(900.0f, pct(p_[kCutoff])) * powf(2.0f, octaves);
    svf_[0].set(cutoff, pct(p_[kResonance]) * 0.98f, sr);
    svf_[1].g = svf_[0].g;
    svf_[1].k = svf_[0].k;
    svf_[1].a1 = svf_[0].a1;
    svf_[1].a2 = svf_[0].a2;
    svf_[1].a3 = svf_[0].a3;

    const int mode = (int)p_[kType];
    const float mix = pct(p_[kMix]);
    const float drive = 1.0f + pct(p_[kDrive]) * 7.0f;
    const bool mono = inL == inR;

    for (int n = 0; n < kBlock; n++)
    {
        float m = rampAt(prevMix_, mix, n);
        float d = rampAt(prevDrive_, drive, n);
        float xl = (float)inL[n] * kToFloat;
        float yl = d > 1.0f ? softClip(xl * d) : xl;
        yl = svf_[0].process(yl, mode);
        outL[n] = toInt16((xl * (1.0f - m) + yl * m) * 32768.0f);
        if (mono)
        {
            outR[n] = outL[n];
            continue;
        }
        float xr = (float)inR[n] * kToFloat;
        float yr = d > 1.0f ? softClip(xr * d) : xr;
        yr = svf_[1].process(yr, mode);
        outR[n] = toInt16((xr * (1.0f - m) + yr * m) * 32768.0f);
    }
    if (mono)
    {
        svf_[1].ic1 = svf_[0].ic1;
        svf_[1].ic2 = svf_[0].ic2;
    }
    prevMix_ = mix;
    prevDrive_ = drive;
}

// =============================================================================================
// Mod
// =============================================================================================
static const ParamDesc kModParams[] = {
    { "Type", 0, 6, 0, 1, "Chorus|Flange|Vibrato|Phaser|Ring|Crush|Noise", ParamType::kList },
    { "Rate", 0, 100, 30, 1, "%", ParamType::kFloat },
    { "Depth", 0, 100, 50, 1, "%", ParamType::kFloat },
    { "Shape", 0, 6, 0, 1, "Sine|Tri|Ramp|Saw|Square|S+H|Drift", ParamType::kList },
    { "Color", 0, 100, 30, 1, "%", ParamType::kFloat },
    { "Stereo", 0, 100, 50, 1, "%", ParamType::kFloat },
    { "Mix", 0, 100, 50, 1, "%", ParamType::kFloat },
};

static const ThrowPreset kModThrows[kThrows] = {
    { "Wide", bit(ModModule::kStereo) | bit(ModModule::kDepth), { 0, 0, 80, 0, 0, 100 } },
    { "Fast", bit(ModModule::kRate), { 0, 85 } },
    { "Slow", bit(ModModule::kRate), { 0, 10 } },
    { "Deep", bit(ModModule::kDepth), { 0, 0, 100 } },
    { "Jet", bit(ModModule::kType) | bit(ModModule::kColor), { ModModule::kFlange, 0, 0, 0, 90 } },
    { "Vibe", bit(ModModule::kType) | bit(ModModule::kDepth) | bit(ModModule::kMix), { ModModule::kVibrato, 0, 70, 0, 0, 0, 100 } },
    { "Bell", bit(ModModule::kType) | bit(ModModule::kColor) | bit(ModModule::kMix), { ModModule::kRing, 0, 0, 0, 60, 0, 100 } },
    { "Lo-fi",
      bit(ModModule::kType) | bit(ModModule::kColor) | bit(ModModule::kDepth) | bit(ModModule::kMix),
      { ModModule::kCrush, 0, 50, 0, 70, 0, 100 } },
    { "Hiss", bit(ModModule::kType) | bit(ModModule::kDepth) | bit(ModModule::kMix), { ModModule::kNoise, 0, 80, 0, 0, 0, 100 } },
    { "Phase", bit(ModModule::kType) | bit(ModModule::kColor) | bit(ModModule::kDepth), { ModModule::kPhaser, 0, 90, 0, 70 } },
};

const ModuleInfo ModModule::kInfo = {
    "mod", "Mod", ModModule::kNumParams, kModParams, 2 * ModModule::kLineLength * sizeof(float), false, -1, kModThrows,
};

void ModModule::init(void* scratch, uint32_t scratchBytes, uint32_t seed)
{
    if (scratchBytes >= 2 * kLineLength * sizeof(float))
    {
        line_[0] = (float*)scratch;
        line_[1] = line_[0] + kLineLength;
    }
    else
    {
        line_[0] = line_[1] = nullptr;
    }
    write_ = 0;
    rnd_.seed(seed);
    for (int i = 0; i < kNumParams; i++)
        p_[i] = kModParams[i].def;
    prevMix_ = pct(p_[kMix]);
    lastType_ = 0xff;
    lfo_ = Lfo();
    lastLfo_[0] = lastLfo_[1] = 0.0f;
}

void ModModule::setParam(uint8_t index, float value)
{
    if (index < kNumParams)
        p_[index] = value;
}

PERFORM_HOT void ModModule::processLine(const int16_t* in, int16_t* out, int ch, float lfo0, float lfo1, float mix0, float mix1)
{
    float* line = line_[ch];
    const int type = (int)p_[kType];
    const float depth = pct(p_[kDepth]);
    float base, range, fb;
    switch (type)
    {
        case kChorus:
            base = 0.015f;
            range = 0.008f * depth;
            fb = pct(p_[kColor]) * 0.5f;
            break;
        case kFlange:
            base = 0.001f;
            range = 0.004f * depth;
            fb = pct(p_[kColor]) * 0.95f;
            break;
        default: // vibrato
            base = 0.005f;
            range = 0.004f * depth;
            fb = 0.0f;
            break;
    }
    const float sr = 44100.0f;
    uint32_t w = write_;
    for (int n = 0; n < kBlock; n++)
    {
        float lfo = rampAt(lfo0, lfo1, n);
        float d = (base + range * 0.5f * (1.0f + lfo)) * sr;
        if (d < 1.0f)
            d = 1.0f;
        float x = (float)in[n] * kToFloat;
        float r = readFrac(line, kLineLength, w, d);
        line[w] = softClip(x + r * fb);
        w = (w + 1) & (kLineLength - 1);
        float m = rampAt(mix0, mix1, n);
        out[n] = toInt16((x * (1.0f - m) + r * m) * 32768.0f);
    }
}

PERFORM_HOT void ModModule::processPhaser(const int16_t* in, int16_t* out, int ch, float lfo0, float lfo1, float mix0, float mix1)
{
    const float depth = pct(p_[kDepth]);
    const float sr = 44100.0f;
    float f0 = 200.0f * powf(20.0f, depth * (0.5f + 0.5f * lfo0));
    float f1 = 200.0f * powf(20.0f, depth * (0.5f + 0.5f * lfo1));
    float t0 = tanf(kPi * f0 / sr), t1 = tanf(kPi * f1 / sr);
    float a0 = (t0 - 1.0f) / (t0 + 1.0f), a1 = (t1 - 1.0f) / (t1 + 1.0f);
    const float fb = pct(p_[kColor]) * 0.7f;
    float* s = ap_[ch];
    for (int n = 0; n < kBlock; n++)
    {
        float a = rampAt(a0, a1, n);
        float x = (float)in[n] * kToFloat;
        float y = x + fbState_[ch] * fb;
        for (int k = 0; k < 4; k++)
        {
            float o = a * y + s[k];
            s[k] = y - a * o;
            y = o;
        }
        fbState_[ch] = y;
        float m = rampAt(mix0, mix1, n);
        out[n] = toInt16((x * (1.0f - m) + y * m) * 32768.0f);
    }
}

PERFORM_HOT void ModModule::processRing(const int16_t* in, int16_t* out, int ch, float lfo0, float mix0, float mix1)
{
    const float sr = 44100.0f;
    float f = 20.0f * powf(100.0f, pct(p_[kColor])) * powf(2.0f, pct(p_[kDepth]) * lfo0);
    float w = kTwoPi * f / sr;
    float c = cosf(w), s = sinf(w);
    float re = carrierRe_[ch], im = carrierIm_[ch];
    // Renormalise once a block so the rotation doesn't drift in amplitude.
    float mag = re * re + im * im;
    float corr = (3.0f - mag) * 0.5f;
    re *= corr;
    im *= corr;
    for (int n = 0; n < kBlock; n++)
    {
        float x = (float)in[n] * kToFloat;
        float nre = re * c - im * s;
        im = re * s + im * c;
        re = nre;
        float m = rampAt(mix0, mix1, n);
        out[n] = toInt16((x * (1.0f - m) + x * re * m) * 32768.0f);
    }
    carrierRe_[ch] = re;
    carrierIm_[ch] = im;
}

PERFORM_HOT void ModModule::processCrush(const int16_t* in, int16_t* out, int ch, float lfo0, float mix0, float mix1)
{
    float bits = 16.0f - pct(p_[kColor]) * 14.0f;
    float q = powf(2.0f, bits - 1.0f);
    float hold = 1.0f + pct(p_[kDepth]) * (0.5f + 0.5f * lfo0) * 31.0f;
    for (int n = 0; n < kBlock; n++)
    {
        float x = (float)in[n] * kToFloat;
        crushCount_[ch] += 1.0f;
        if (crushCount_[ch] >= hold)
        {
            crushCount_[ch] -= hold;
            crushHold_[ch] = x;
        }
        float h = crushHold_[ch] * q;
        float y = (float)(int)(h + (h >= 0.0f ? 0.5f : -0.5f)) / q;
        float m = rampAt(mix0, mix1, n);
        out[n] = toInt16((x * (1.0f - m) + y * m) * 32768.0f);
    }
}

PERFORM_HOT void ModModule::processNoise(const int16_t* in, int16_t* out, int ch, float lfo0, float lfo1, float mix0, float mix1)
{
    int peak = 0;
    for (int n = 0; n < kBlock; n++)
    {
        int a = in[n] < 0 ? -in[n] : in[n];
        if (a > peak)
            peak = a;
    }
    float pk = (float)peak * kToFloat;
    env_[ch] = pk > env_[ch] ? env_[ch] + (pk - env_[ch]) * 0.6f : env_[ch] * 0.9f;
    noiseTone_[ch].setCutoff(200.0f * powf(80.0f, pct(p_[kColor])), 44100.0f);
    const float depth = pct(p_[kDepth]);
    for (int n = 0; n < kBlock; n++)
    {
        float lfo = rampAt(lfo0, lfo1, n);
        float amp = depth * env_[ch] * (0.5f + 0.5f * lfo);
        float x = (float)in[n] * kToFloat;
        float y = x + noiseTone_[ch].process(rnd_.bi()) * amp;
        float m = rampAt(mix0, mix1, n);
        out[n] = toInt16((x * (1.0f - m) + y * m) * 32768.0f);
    }
}

PERFORM_HOT void ModModule::process(const int16_t* inL,
                                    const int16_t* inR,
                                    int16_t* outL,
                                    int16_t* outR,
                                    const ProcessContext& ctx)
{
    const uint8_t type = (uint8_t)p_[kType];
    if (type != lastType_)
    {
        fbState_[0] = fbState_[1] = 0.0f;
        memset(ap_, 0, sizeof(ap_));
        lastType_ = type;
    }

    // One LFO value per block edge, ramped across the block: sinf per sample is too costly.
    float hz = 0.05f * powf(240.0f, pct(p_[kRate]));
    uint8_t shape = (uint8_t)p_[kShape];
    float endL = lfo_.advance(hz * (float)kBlock / ctx.sampleRate, shape, rnd_);
    Lfo shifted = lfo_;
    shifted.phase += pct(p_[kStereo]) * 0.5f;
    if (shifted.phase >= 1.0f)
        shifted.phase -= 1.0f;
    float endR = shifted.value(shape);

    const float mix = pct(p_[kMix]);
    const float lfoEnd[2] = { endL, endR };
    const int16_t* in[2] = { inL, inR };
    int16_t* out[2] = { outL, outR };

    for (int ch = 0; ch < 2; ch++)
    {
        float l0 = lastLfo_[ch], l1 = lfoEnd[ch];
        switch (type)
        {
            case kChorus:
            case kFlange:
            case kVibrato:
                if (line_[ch])
                    processLine(in[ch], out[ch], ch, l0, l1, prevMix_, mix);
                else
                    memcpy(out[ch], in[ch], kBlock * sizeof(int16_t));
                break;
            case kPhaser: processPhaser(in[ch], out[ch], ch, l0, l1, prevMix_, mix); break;
            case kRing: processRing(in[ch], out[ch], ch, l0, prevMix_, mix); break;
            case kCrush: processCrush(in[ch], out[ch], ch, l0, prevMix_, mix); break;
            default: processNoise(in[ch], out[ch], ch, l0, l1, prevMix_, mix); break;
        }
        lastLfo_[ch] = l1;
    }
    write_ = (write_ + kBlock) & (kLineLength - 1);
    prevMix_ = mix;
}

// =============================================================================================
// Delay
// =============================================================================================
static const ParamDesc kDelayParams[] = {
    { "Time", 0, 11, 6, 1, "1/32|1/16T|1/16|1/16D|1/8T|1/8|1/8D|1/4T|1/4|1/4D|1/2|1 bar", ParamType::kList },
    { "Feedbk", 0, 100, 45, 1, "%", ParamType::kFloat },
    { "Rate", 0, 100, 25, 1, "%", ParamType::kFloat },
    { "Depth", 0, 100, 10, 1, "%", ParamType::kFloat },
    { "Tone", -100, 100, -20, 1, "%", ParamType::kFloat },
    { "Spread", 0, 100, 50, 1, "%", ParamType::kFloat },
    { "Mix", 0, 100, 100, 1, "%", ParamType::kFloat },
    { "Freeze", 0, 1, 0, 1, "Off|On", ParamType::kList },
};

static const ThrowPreset kDelayThrows[kThrows] = {
    { "Stutter", bit(DelayModule::kTime) | bit(DelayModule::kFeedback), { 0, 85 } },
    { "Wash", bit(DelayModule::kFeedback) | bit(DelayModule::kTone), { 0, 95, 0, 0, -70 } },
    { "Ping", bit(DelayModule::kSpread) | bit(DelayModule::kFeedback), { 0, 70, 0, 0, 0, 100 } },
    { "Tape", bit(DelayModule::kRate) | bit(DelayModule::kDepth), { 0, 0, 30, 80 } },
    { "Bright", bit(DelayModule::kTone), { 0, 0, 0, 0, 80 } },
    { "Dark", bit(DelayModule::kTone), { 0, 0, 0, 0, -90 } },
    { "Half", bit(DelayModule::kTime), { 10 } },
    { "Dub", bit(DelayModule::kTime) | bit(DelayModule::kFeedback) | bit(DelayModule::kTone), { 8, 88, 0, 0, -50 } },
    { "Warp", bit(DelayModule::kRate) | bit(DelayModule::kDepth), { 0, 0, 90, 100 } },
    { "Freeze", bit(DelayModule::kFreeze), { 0, 0, 0, 0, 0, 0, 0, 1 } },
};

const ModuleInfo DelayModule::kInfo = {
    "delay", "Delay", DelayModule::kNumParams, kDelayParams, 2 * DelayModule::kLineLength * sizeof(int16_t), false,
    DelayModule::kFreeze, kDelayThrows,
};

void DelayModule::init(void* scratch, uint32_t scratchBytes, uint32_t seed)
{
    if (scratchBytes >= 2 * kLineLength * sizeof(int16_t))
    {
        line_[0] = (int16_t*)scratch;
        line_[1] = line_[0] + kLineLength;
    }
    else
    {
        line_[0] = line_[1] = nullptr;
    }
    write_ = 0;
    primed_ = false;
    rnd_.seed(seed);
    wow_ = Lfo();
    lastWow_ = 0.0f;
    for (int i = 0; i < kNumParams; i++)
        p_[i] = kDelayParams[i].def;
    prevMix_ = pct(p_[kMix]);
    prevIn_ = 1.0f;
    for (int i = 0; i < 2; i++)
    {
        lp_[i] = OnePole();
        hp_[i] = OnePole();
    }
}

void DelayModule::setParam(uint8_t index, float value)
{
    if (index < kNumParams)
        p_[index] = value;
}

PERFORM_HOT void DelayModule::process(const int16_t* inL,
                                      const int16_t* inR,
                                      int16_t* outL,
                                      int16_t* outR,
                                      const ProcessContext& ctx)
{
    if (line_[0] == nullptr)
    {
        memcpy(outL, inL, kBlock * sizeof(int16_t));
        memcpy(outR, inR, kBlock * sizeof(int16_t));
        return;
    }
    const float sr = ctx.sampleRate;
    const uint32_t mask = kLineLength - 1;
    const bool freeze = p_[kFreeze] > 0.5f;

    float target = divisionBeats((int)p_[kTime]) * 60.0f / ctx.tempoBpm * sr;
    target = clampf(target, (float)kBlock, (float)(kLineLength - 1024));
    if (!primed_)
    {
        delay_ = target;
        primed_ = true;
    }

    const float fb = freeze ? 1.0f : pct(p_[kFeedback]) * 0.98f;
    const float inGain = freeze ? 0.0f : 1.0f;
    const float tone = pct(p_[kTone]);
    if (!freeze)
    {
        lp_[0].setCutoff(tone < 0.0f ? 18000.0f * powf(800.0f / 18000.0f, -tone) : 18000.0f, sr);
        hp_[0].setCutoff(tone > 0.0f ? 20.0f * powf(100.0f, tone) : 20.0f, sr);
        lp_[1].a = lp_[0].a;
        hp_[1].a = hp_[0].a;
    }

    float wowHz = 0.1f * powf(80.0f, pct(p_[kRate]));
    float wowEnd = wow_.advance(wowHz * (float)kBlock / sr, kMoverSine, rnd_);
    float depth = pct(p_[kDepth]);
    float wowSamples = depth * depth * 300.0f;
    const float spread = pct(p_[kSpread]);
    const float mix = pct(p_[kMix]);

    uint32_t w = write_;
    for (int n = 0; n < kBlock; n++)
    {
        delay_ += (target - delay_) * 0.0008f;
        float d = delay_ + wowSamples * rampAt(lastWow_, wowEnd, n);
        if (d < 2.0f)
            d = 2.0f;
        float tapL = readLine16(line_[0], mask, w, d) * kToFloat;
        float tapR = readLine16(line_[1], mask, w, d) * kToFloat;
        float g = rampAt(prevIn_, inGain, n);
        float x = ((float)inL[n] + (float)inR[n]) * 0.5f * kToFloat * g;

        float fl = tapL * (1.0f - spread) + tapR * spread;
        float fr = tapR * (1.0f - spread) + tapL * spread;
        if (!freeze)
        {
            fl = lp_[0].process(fl);
            fl -= hp_[0].process(fl);
            fr = lp_[1].process(fr);
            fr -= hp_[1].process(fr);
        }
        float wl = softClip(x + fl * fb);
        float wr = softClip(x * (1.0f - spread) + fr * fb);
        line_[0][w] = toInt16(wl * 32767.0f);
        line_[1][w] = toInt16(wr * 32767.0f);
        w = (w + 1) & mask;

        float m = rampAt(prevMix_, mix, n);
        outL[n] = toInt16((float)inL[n] * (1.0f - m) + tapL * 32768.0f * m);
        outR[n] = toInt16((float)inR[n] * (1.0f - m) + tapR * 32768.0f * m);
    }
    write_ = w;
    lastWow_ = wowEnd;
    prevMix_ = mix;
    prevIn_ = inGain;
}

// =============================================================================================
// Reverb: 4-line feedback delay network with modulated reads, behind 4 allpass diffusers.
// =============================================================================================
static const ParamDesc kReverbParams[] = {
    { "Size", 0, 100, 50, 1, "%", ParamType::kFloat },
    { "Decay", 0, 100, 50, 1, "%", ParamType::kFloat },
    { "Diffuse", 0, 100, 60, 1, "%", ParamType::kFloat },
    { "Rate", 0, 100, 30, 1, "%", ParamType::kFloat },
    { "Depth", 0, 100, 20, 1, "%", ParamType::kFloat },
    { "Tone", 0, 100, 65, 1, "%", ParamType::kFloat },
    { "Mix", 0, 100, 100, 1, "%", ParamType::kFloat },
    { "Freeze", 0, 1, 0, 1, "Off|On", ParamType::kList },
};

static const ThrowPreset kReverbThrows[kThrows] = {
    { "Freeze", bit(ReverbModule::kFreeze), { 0, 0, 0, 0, 0, 0, 0, 1 } },
    { "Huge", bit(ReverbModule::kSize) | bit(ReverbModule::kDecay), { 100, 90 } },
    { "Small", bit(ReverbModule::kSize) | bit(ReverbModule::kDecay), { 10, 20 } },
    { "Dark", bit(ReverbModule::kTone), { 0, 0, 0, 0, 0, 10 } },
    { "Bright", bit(ReverbModule::kTone), { 0, 0, 0, 0, 0, 100 } },
    { "Swirl", bit(ReverbModule::kRate) | bit(ReverbModule::kDepth), { 0, 0, 0, 70, 100 } },
    { "Long", bit(ReverbModule::kDecay), { 0, 100 } },
    { "Dense", bit(ReverbModule::kDiffuse), { 0, 0, 100 } },
    { "Room", bit(ReverbModule::kSize) | bit(ReverbModule::kDecay) | bit(ReverbModule::kDiffuse), { 25, 35, 80 } },
    { "Bloom", bit(ReverbModule::kSize) | bit(ReverbModule::kDecay) | bit(ReverbModule::kDiffuse), { 80, 80, 100 } },
};

const ModuleInfo ReverbModule::kInfo = {
    "reverb", "Reverb", ReverbModule::kNumParams, kReverbParams,
    (4 * ReverbModule::kLineLength + 4 * ReverbModule::kApLength) * sizeof(float), false, ReverbModule::kFreeze, kReverbThrows,
};

namespace
{
const float kFdnBase[4] = { 1557.0f, 1617.0f, 1491.0f, 1422.0f };
const uint32_t kApTaps[4] = { 142, 107, 379, 277 };
} // namespace

void ReverbModule::init(void* scratch, uint32_t scratchBytes, uint32_t)
{
    const uint32_t need = (4 * kLineLength + 4 * kApLength) * sizeof(float);
    float* base = scratchBytes >= need ? (float*)scratch : nullptr;
    for (int i = 0; i < 4; i++)
    {
        line_[i] = base ? base + i * kLineLength : nullptr;
        ap_[i] = base ? base + 4 * kLineLength + i * kApLength : nullptr;
        damp_[i] = OnePole();
        lastMod_[i] = 0.0f;
    }
    write_ = apWrite_ = 0;
    lfoPhase_ = 0.0f;
    for (int i = 0; i < kNumParams; i++)
        p_[i] = kReverbParams[i].def;
    dirty_ = true;
    prevMix_ = pct(p_[kMix]);
    prevIn_ = 1.0f;
    for (int i = 0; i < 4; i++)
        len_[i] = 0.0f;
}

void ReverbModule::setParam(uint8_t index, float value)
{
    if (index < kNumParams && p_[index] != value)
    {
        p_[index] = value;
        dirty_ = true;
    }
}

void ReverbModule::updateCoefficients(const ProcessContext& ctx)
{
    const float sr = ctx.sampleRate;
    const float scale = 0.25f + pct(p_[kSize]) * 4.25f;
    const float rt60 = 0.3f * powf(66.0f, pct(p_[kDecay]));
    for (int i = 0; i < 4; i++)
    {
        lenTarget_[i] = clampf(kFdnBase[i] * scale, 64.0f, (float)kLineLength - 128.0f);
        if (len_[i] == 0.0f)
            len_[i] = lenTarget_[i];
        gain_[i] = powf(10.0f, -3.0f * lenTarget_[i] / (rt60 * sr));
        damp_[i].setCutoff(1000.0f * powf(18.0f, pct(p_[kTone])), sr);
    }
    apGain_ = 0.75f * pct(p_[kDiffuse]);
    dirty_ = false;
}

PERFORM_HOT void ReverbModule::process(const int16_t* inL,
                                       const int16_t* inR,
                                       int16_t* outL,
                                       int16_t* outR,
                                       const ProcessContext& ctx)
{
    if (line_[0] == nullptr)
    {
        memcpy(outL, inL, kBlock * sizeof(int16_t));
        memcpy(outR, inR, kBlock * sizeof(int16_t));
        return;
    }
    if (dirty_)
        updateCoefficients(ctx);

    const bool freeze = p_[kFreeze] > 0.5f;
    const float inGain = freeze ? 0.0f : 1.0f;
    const float mix = pct(p_[kMix]);
    const uint32_t mask = kLineLength - 1;
    const uint32_t apMask = kApLength - 1;

    // Glide lengths a little each block, so Size moves sound like a room stretching, not clicks.
    for (int i = 0; i < 4; i++)
        len_[i] += (lenTarget_[i] - len_[i]) * 0.08f;

    float hz = 0.05f * powf(80.0f, pct(p_[kRate]));
    lfoPhase_ += hz * (float)kBlock / ctx.sampleRate;
    lfoPhase_ -= (float)(int)lfoPhase_;
    float modAmt = pct(p_[kDepth]) * 24.0f;
    float modEnd[4];
    for (int i = 0; i < 4; i++)
        modEnd[i] = modAmt * sinf(kTwoPi * (lfoPhase_ + 0.25f * (float)i));

    float g[4];
    for (int i = 0; i < 4; i++)
        g[i] = freeze ? 1.0f : gain_[i];

    for (int n = 0; n < kBlock; n++)
    {
        float x = ((float)inL[n] + (float)inR[n]) * 0.25f * kToFloat * rampAt(prevIn_, inGain, n);

        for (int k = 0; k < 4; k++)
        {
            float d = ap_[k][(apWrite_ - kApTaps[k]) & apMask];
            float v = x - apGain_ * d;
            ap_[k][apWrite_ & apMask] = v;
            x = d + apGain_ * v;
        }
        apWrite_++;

        float r[4], f[4];
        for (int i = 0; i < 4; i++)
        {
            r[i] = readFrac(line_[i], kLineLength, write_, len_[i] + rampAt(lastMod_[i], modEnd[i], n) + 2.0f);
            f[i] = freeze ? r[i] : damp_[i].process(r[i]);
        }
        float s = 0.5f * (f[0] + f[1] + f[2] + f[3]);
        for (int i = 0; i < 4; i++)
            line_[i][write_] = ((i & 1) ? -x : x) + g[i] * (f[i] - s);
        write_ = (write_ + 1) & mask;

        float m = rampAt(prevMix_, mix, n);
        float wl = (r[0] + r[2]) * 32768.0f;
        float wr = (r[1] + r[3]) * 32768.0f;
        outL[n] = toInt16((float)inL[n] * (1.0f - m) + wl * m);
        outR[n] = toInt16((float)inR[n] * (1.0f - m) + wr * m);
    }
    for (int i = 0; i < 4; i++)
        lastMod_[i] = modEnd[i];
    prevMix_ = mix;
    prevIn_ = inGain;
}

// =============================================================================================
// Registry
// =============================================================================================
namespace
{
const ModuleInfo* const kBuiltins[] = { &GrainModule::kInfo, &FilterModule::kInfo, &ModModule::kInfo, &DelayModule::kInfo,
                                        &ReverbModule::kInfo };
}

int builtinCount() { return (int)(sizeof(kBuiltins) / sizeof(kBuiltins[0])); }

const ModuleInfo& builtinInfo(int index) { return *kBuiltins[index]; }

int findBuiltin(const char* id)
{
    for (int i = 0; i < builtinCount(); i++)
    {
        if (strcmp(kBuiltins[i]->id, id) == 0)
            return i;
    }
    return -1;
}

Module* createBuiltin(int index, void* storage)
{
    switch (index)
    {
        case 0: return new (storage) GrainModule();
        case 1: return new (storage) FilterModule();
        case 2: return new (storage) ModModule();
        case 3: return new (storage) DelayModule();
        case 4: return new (storage) ReverbModule();
        default: return nullptr;
    }
}

} // namespace perform
