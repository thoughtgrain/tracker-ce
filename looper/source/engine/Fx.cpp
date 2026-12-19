#include "Fx.h"

namespace looper
{
namespace
{
constexpr float kPi = 3.14159265f;

// sin(2*pi*x) for x in 0..1, a parabola pair with one correction pass. Within 0.1 %.
inline float sinUnit(float x)
{
    x -= (float)(int)x;
    float y = x < 0.5f ? x : x - 1.0f; // -0.5..0.5
    y = 8.0f * y * (1.0f - 2.0f * (y < 0.0f ? -y : y));
    return y * (0.775f + 0.225f * (y < 0.0f ? -y : y));
}
} // namespace

float pitchRatio(float semitones)
{
    // 2^x = 2^int * 2^frac, with a cubic for the fractional octave.
    float octaves = semitones * (1.0f / 12.0f);
    int whole = (int)octaves;
    if (octaves < 0.0f && (float)whole != octaves)
        whole--;
    const float f = octaves - (float)whole;
    float ratio = 1.0f + f * (0.693147f + f * (0.240227f + f * 0.0555041f + f * f * 0.0112f));
    if (whole >= 0)
        ratio *= (float)(1u << whole);
    else
        ratio /= (float)(1u << (-whole));
    return ratio;
}

// -- Filter ------------------------------------------------------------------------------------
void Filter::set(float cutoff, float reso, int mode)
{
    mode_ = mode;
    // Wide open low-pass (or fully closed high-pass) with no resonance does nothing: skip it.
    bypass_ = reso <= 0.001f && ((mode == 0 && cutoff >= 0.999f) || (mode == 2 && cutoff <= 0.001f));
    if (bypass_)
        return;
    // 30 Hz .. 18 kHz on an exponential scale: 2^(cutoff * 9.23) * 30
    const float hz = 30.0f * pitchRatio(cutoff * 110.7f);
    const float w = kPi * (hz < 18000.0f ? hz : 18000.0f) / kSampleRate;
    // tan(w) for w up to ~1.28, from its series; no tanf in the interrupt.
    const float w2 = w * w;
    g_ = w * (1.0f + w2 * (0.333333f + w2 * (0.133333f + w2 * (0.0539683f + w2 * 0.0218695f))));
    k_ = 2.0f - 1.96f * reso;
    a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
    a2_ = g_ * a1_;
    a3_ = g_ * a2_;
}

void Filter::process(float* left, float* right)
{
    if (bypass_)
        return;
    float* channels[2] = { left, right };
    for (int ch = 0; ch < 2; ch++)
    {
        float ic1 = ic1_[ch], ic2 = ic2_[ch];
        float* data = channels[ch];
        for (int i = 0; i < kBlock; i++)
        {
            const float v0 = data[i];
            const float v3 = v0 - ic2;
            const float v1 = a1_ * ic1 + a2_ * v3;
            const float v2 = ic2 + a2_ * ic1 + a3_ * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            data[i] = mode_ == 0 ? v2 : (mode_ == 1 ? v1 : v0 - k_ * v1 - v2);
        }
        // Resonance near the top can ring up on hot input; keep the state finite and sane.
        ic1_[ch] = clampf(ic1, -8.0f, 8.0f);
        ic2_[ch] = clampf(ic2, -8.0f, 8.0f);
    }
}

// -- Color -------------------------------------------------------------------------------------
void Color::set(float drive, float crush, float tilt)
{
    drive_ = drive > 0.001f;
    pre_ = 1.0f + drive * drive * 15.0f;
    // Keep the loudness roughly where it was: louder going in, quieter coming out.
    post_ = 1.0f / (1.0f + drive * 2.2f);
    crush_ = crush > 0.001f;
    hold_ = 1.0f + crush * crush * 47.0f; // hold each sample for up to 48 frames
    tilt_ = tilt < 0.49f || tilt > 0.51f;
    const float t = (tilt - 0.5f) * 2.0f; // -1 dark .. +1 bright
    lowGain_ = 1.0f - 0.6f * t;
    highGain_ = 1.0f + 1.4f * t;
    if (highGain_ < 0.0f)
        highGain_ = 0.0f;
}

void Color::process(float* left, float* right)
{
    if (drive_)
    {
        for (int i = 0; i < kBlock; i++)
        {
            left[i] = softClip(left[i] * pre_) * post_;
            right[i] = softClip(right[i] * pre_) * post_;
        }
    }
    if (crush_)
    {
        for (int i = 0; i < kBlock; i++)
        {
            phase_ += 1.0f;
            if (phase_ >= hold_)
            {
                phase_ -= hold_;
                heldL_ = left[i];
                heldR_ = right[i];
            }
            left[i] = heldL_;
            right[i] = heldR_;
        }
    }
    if (tilt_)
    {
        constexpr float kCoef = 0.105f; // one-pole split around 780 Hz
        for (int i = 0; i < kBlock; i++)
        {
            lpL_ += kCoef * (left[i] - lpL_);
            lpR_ += kCoef * (right[i] - lpR_);
            left[i] = lpL_ * lowGain_ + (left[i] - lpL_) * highGain_;
            right[i] = lpR_ * lowGain_ + (right[i] - lpR_) * highGain_;
        }
    }
}

// -- Echo --------------------------------------------------------------------------------------
void Echo::set(float mix, float delayFrames, float feedback, float tone)
{
    target_ = mix;
    wantDelay_ = clampf(delayFrames, 64.0f, (float)(kFrames - 2 * kBlock));
    feedback_ = feedback * 0.95f;
    toneCoef_ = 0.05f + 0.95f * tone * tone;
    if (mix > 0.0f)
        tail_ = 2400; // about 7 s of blocks: long enough for any feedback setting to fade
}

void Echo::process(float* left, float* right)
{
    if (line_ == nullptr)
        return;
    if (mix_ <= 0.0f && target_ <= 0.0f)
    {
        if (tail_ == 0)
            return;
        tail_--;
    }
    const float mixStep = (target_ - mix_) * (1.0f / kBlock);
    constexpr float kScale = 1.0f / 32768.0f;
    for (int i = 0; i < kBlock; i++)
    {
        // Glide towards the wanted time: the read head speeds up or slows down, like tape.
        delay_ += (wantDelay_ - delay_) * 0.0004f;
        const float readAt = (float)write_ - delay_;
        const int whole = (int)readAt - (readAt < 0.0f ? 1 : 0);
        const float frac = readAt - (float)whole;
        const uint32_t a = (uint32_t)whole & (kFrames - 1);
        const uint32_t b = (a + 1) & (kFrames - 1);
        float aL, aR, bL, bR;
        loadFrame(line_ + 2 * a, aL, aR);
        loadFrame(line_ + 2 * b, bL, bR);
        float wetL = (aL + (bL - aL) * frac) * kScale;
        float wetR = (aR + (bR - aR) * frac) * kScale;

        lpL_ += toneCoef_ * (wetL - lpL_);
        lpR_ += toneCoef_ * (wetR - lpR_);
        mix_ += mixStep;
        // The input feeds the line scaled by the mix, so turning the mix down lets the
        // repeats ring out instead of cutting them.
        const float inL = softClip(left[i] * mix_ + lpL_ * feedback_);
        const float inR = softClip(right[i] * mix_ + lpR_ * feedback_);
        storeFrame(line_ + 2 * write_, (int16_t)(inL * 32767.0f), (int16_t)(inR * 32767.0f));
        write_ = (write_ + 1) & (kFrames - 1);

        left[i] += wetL;
        right[i] += wetR;
    }
    mix_ = target_;
}

// -- Motion ------------------------------------------------------------------------------------
float Motion::next(float rate, int shape)
{
    // One step per audio block. 0.05 Hz .. 12 Hz, exponential.
    const float hz = 0.05f * pitchRatio(rate * 94.9f);
    phase_ += hz * ((float)kBlock / kSampleRate);
    const bool wrapped = phase_ >= 1.0f;
    if (wrapped)
    {
        phase_ -= 1.0f;
        from_ = held_;
        held_ = rng_.bipolar();
    }
    switch (shape)
    {
        case 1: return phase_ < 0.5f ? 4.0f * phase_ - 1.0f : 3.0f - 4.0f * phase_;
        case 2: return held_;
        case 3: {
            // Ease from the last random value to the next one: a slow wander.
            const float t = phase_ * phase_ * (3.0f - 2.0f * phase_);
            return from_ + (held_ - from_) * t;
        }
        default: return sinUnit(phase_);
    }
}

// -- Space -------------------------------------------------------------------------------------
void Space::init(float* memory)
{
    // Mutually prime lengths so the echoes don't line up; they add up to under kMemoryFloats.
    static constexpr uint32_t kLineLengths[4] = { 3041, 3539, 4127, 4759 };
    static constexpr uint32_t kDiffuserLengths[2] = { 211, 337 };
    float* next = memory;
    for (int i = 0; i < 4; i++)
    {
        lines_[i] = { next, kLineLengths[i], 0 };
        next += kLineLengths[i];
    }
    for (int i = 0; i < 2; i++)
    {
        diffusers_[i] = { next, kDiffuserLengths[i], 0 };
        next += kDiffuserLengths[i];
    }
}

void Space::set(float size, float damp)
{
    feedback_ = 0.55f + 0.43f * size; // decay from about half a second to about twenty
    damp_ = 0.05f + 0.75f * damp;
}

void Space::process(const float* inLeft, const float* inRight, float* left, float* right, float gain)
{
    // With nothing coming in and the tail gone, skip the work.
    float energy = 0.0f;
    for (int i = 0; i < kBlock; i += 16)
        energy += inLeft[i] * inLeft[i] + inRight[i] * inRight[i];
    if (energy > 1e-9f)
    {
        silent_ = false;
        quiet_ = 0;
    }
    else if (!silent_ && ++quiet_ > 8000) // ~23 s: longer than the longest decay
    {
        silent_ = true;
    }
    if (silent_)
        return;

    // Everything the loop touches is copied out of the object first. The lines are plain
    // float memory, so the compiler has to assume a write to one could change a position or
    // a filter state, and would otherwise reload them all after every store.
    Line lines[4] = { lines_[0], lines_[1], lines_[2], lines_[3] };
    Line diffusers[2] = { diffusers_[0], diffusers_[1] };
    float lp[4] = { lp_[0], lp_[1], lp_[2], lp_[3] };
    const float keep = 1.0f - damp_;
    // Each line is fed by a mix of all four (a Hadamard matrix): dense without building up.
    const float s = 0.5f * feedback_;
    float loudest = 0.0f;
    for (int i = 0; i < kBlock; i++)
    {
        float in = (inLeft[i] + inRight[i]) * 0.5f;
        for (int d = 0; d < 2; d++)
        {
            Line& ap = diffusers[d];
            const float delayed = ap.data[ap.pos];
            const float fed = in - 0.6f * delayed;
            ap.data[ap.pos] = fed;
            if (++ap.pos >= ap.length)
                ap.pos = 0;
            in = delayed + 0.6f * fed;
        }

        float out[4];
        for (int l = 0; l < 4; l++)
        {
            lp[l] += keep * (lines[l].data[lines[l].pos] - lp[l]);
            out[l] = lp[l];
        }
        const float mix[4] = { (out[0] + out[1] + out[2] + out[3]) * s, (out[0] - out[1] + out[2] - out[3]) * s,
                               (out[0] + out[1] - out[2] - out[3]) * s, (out[0] - out[1] - out[2] + out[3]) * s };
        for (int l = 0; l < 4; l++)
        {
            Line& line = lines[l];
            line.data[line.pos] = in + mix[l];
            if (++line.pos >= line.length)
                line.pos = 0;
        }
        const float wetL = out[0] + out[2], wetR = out[1] + out[3];
        const float size = (wetL < 0.0f ? -wetL : wetL) + (wetR < 0.0f ? -wetR : wetR);
        loudest = size > loudest ? size : loudest;
        left[i] += wetL * gain;
        right[i] += wetR * gain;
    }
    for (int l = 0; l < 4; l++)
    {
        lines_[l].pos = lines[l].pos;
        lp_[l] = lp[l];
    }
    diffusers_[0].pos = diffusers[0].pos;
    diffusers_[1].pos = diffusers[1].pos;

    // The reverb used to run for 23 seconds after the last send whatever was left in it. On
    // the original Tracker that's a sixth of the processor for silence, so it now rests once
    // its tail has been under a third of one 16-bit step for longer than its longest line
    // (so nothing louder is still on its way round).
    if (energy > 1e-9f || loudest > 1e-5f)
        faint_ = 0;
    else if (++faint_ > 64)
        silent_ = true;
}

} // namespace looper
