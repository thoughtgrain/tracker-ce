#ifndef AUDIOENGINE_PERFORMENGINE_DSP_H_
#define AUDIOENGINE_PERFORMENGINE_DSP_H_

// Small DSP building blocks shared by the engine's modules, and published in the SDK so a
// plugin author can build from the same parts (§4.7). Single precision only: both CPUs have
// single-precision FPUs, and core/ builds with -fno-builtin, so the math calls here are real
// calls; they're used per block, not per sample, wherever that's possible.

#include <math.h>
#include <stdint.h>

namespace perform
{
namespace dsp
{

constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;

inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// Linear ramp across one 128-sample block, so per-block parameter changes don't zipper.
inline float rampAt(float from, float to, int n) { return from + (to - from) * ((float)n * (1.0f / 128.0f)); }

inline int16_t toInt16(float v)
{
    if (v > 32767.0f)
        return 32767;
    if (v < -32768.0f)
        return -32768;
    return (int16_t)v;
}

// Cheap soft clip, about tanh for |x| < 1.5 and limited to +-1.
inline float softClip(float x)
{
    if (x > 1.5f)
        return 1.0f;
    if (x < -1.5f)
        return -1.0f;
    return x - (x * x * x) * (4.0f / 27.0f);
}

// xorshift32: deterministic for a given seed, so a bounce of the same selection repeats.
struct Random
{
    uint32_t state = 0x12345678u;
    void seed(uint32_t s) { state = s ? s : 0x9E3779B9u; }
    uint32_t next()
    {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }
    // 0..1
    float uni() { return (float)(next() >> 8) * (1.0f / 16777216.0f); }
    // -1..1
    float bi() { return uni() * 2.0f - 1.0f; }
};

// Phase-accumulator LFO, -1..1. Shapes match MoverShape.
struct Lfo
{
    float phase = 0.0f; // 0..1
    float held = 0.0f;
    float prevHeld = 0.0f;

    // Advances by `cycles` (fraction of a cycle) and returns the value at the new phase.
    float advance(float cycles, uint8_t shape, Random& rnd)
    {
        phase += cycles;
        if (phase >= 1.0f)
        {
            phase -= (float)(int)phase;
            prevHeld = held;
            held = rnd.bi();
        }
        return value(shape);
    }

    float value(uint8_t shape) const
    {
        switch (shape)
        {
            case 0: return sinf(kTwoPi * phase);
            case 1: return phase < 0.5f ? (4.0f * phase - 1.0f) : (3.0f - 4.0f * phase);
            case 2: return 2.0f * phase - 1.0f;
            case 3: return 1.0f - 2.0f * phase;
            case 4: return phase < 0.5f ? 1.0f : -1.0f;
            case 5: return held;
            default: // smooth random: cosine glide from the previous held value
            {
                float t = 0.5f - 0.5f * cosf(kPi * phase);
                return prevHeld + (held - prevHeld) * t;
            }
        }
    }
};

// One-pole low-pass, used for tone controls, smoothing and envelope followers.
struct OnePole
{
    float z = 0.0f;
    float a = 1.0f; // 0..1, 1 = no filtering
    void setCutoff(float hz, float sampleRate)
    {
        float x = expf(-kTwoPi * clampf(hz, 1.0f, sampleRate * 0.49f) / sampleRate);
        a = 1.0f - x;
    }
    float process(float in)
    {
        z += a * (in - z);
        return z;
    }
};

// Topology-preserving state-variable filter (Zavalishin). Coefficients are set per block.
struct Svf
{
    float ic1 = 0.0f, ic2 = 0.0f;
    float g = 0.1f, k = 1.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;

    void set(float cutoffHz, float resonance01, float sampleRate)
    {
        float fc = clampf(cutoffHz, 20.0f, sampleRate * 0.45f);
        g = tanf(kPi * fc / sampleRate);
        k = 2.0f - 1.96f * clampf(resonance01, 0.0f, 1.0f);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    // mode: 0 low, 1 band, 2 high, 3 notch
    float process(float v0, int mode)
    {
        float v3 = v0 - ic2;
        float v1 = a1 * ic1 + a2 * v3;
        float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        switch (mode)
        {
            case 0: return v2;
            case 1: return v1;
            case 2: return v0 - k * v1 - v2;
            default: return v0 - k * v1;
        }
    }

    void reset() { ic1 = ic2 = 0.0f; }
};

// Fractional read from a float delay line of `length` samples (any length), linear interpolation.
inline float readFrac(const float* buf, uint32_t length, uint32_t writePos, float delaySamples)
{
    float rp = (float)writePos - delaySamples;
    while (rp < 0.0f)
        rp += (float)length;
    uint32_t i0 = (uint32_t)rp;
    float frac = rp - (float)i0;
    if (i0 >= length)
        i0 -= length;
    uint32_t i1 = i0 + 1;
    if (i1 >= length)
        i1 = 0;
    return buf[i0] + (buf[i1] - buf[i0]) * frac;
}

// Tempo-synced length in samples for a note division index:
// 0 1/32, 1 1/16T, 2 1/16, 3 1/16D, 4 1/8T, 5 1/8, 6 1/8D, 7 1/4T, 8 1/4, 9 1/4D, 10 1/2, 11 1 bar
inline float divisionBeats(int idx)
{
    static const float beats[12] = { 0.125f,     1.0f / 6.0f, 0.25f, 0.375f, 1.0f / 3.0f, 0.5f,
                                     0.75f,      2.0f / 3.0f, 1.0f,  1.5f,   2.0f,        4.0f };
    if (idx < 0)
        idx = 0;
    if (idx > 11)
        idx = 11;
    return beats[idx];
}

} // namespace dsp
} // namespace perform

#endif
