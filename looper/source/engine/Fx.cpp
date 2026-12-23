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
// How much of the low-pass, band-pass and high-pass outputs a slope is made of.
static void slopeMix(float slope, float& low, float& band, float& high)
{
    slope = clampf(slope, 0.0f, 1.0f);
    low = slope < 0.5f ? 1.0f - 2.0f * slope : 0.0f;
    high = slope > 0.5f ? 2.0f * slope - 1.0f : 0.0f;
    band = 1.0f - low - high;
}

void Filter::set(float cutoff, float reso, float slope)
{
    slopeMix(slope, low_, band_, high_);
    // Wide open low-pass (or fully closed high-pass) with no resonance does nothing: skip it.
    bypass_ =
      reso <= 0.001f && ((low_ >= 1.0f && cutoff >= 0.999f) || (high_ >= 1.0f && cutoff <= 0.001f));
    if (bypass_)
        return;
    // 30 Hz .. 18 kHz on an exponential scale: 2^(cutoff * 9.23) * 30
    const float hz = 30.0f * pitchRatio(cutoff * 110.7f);
    const float w = kPi * (hz < 18000.0f ? hz : 18000.0f) / kSampleRate;
    // tan(w) for w up to ~1.28, from its series; no tanf in the interrupt.
    const float w2 = w * w;
    g_ = w * (1.0f + w2 * (0.333333f + w2 * (0.133333f + w2 * (0.0539683f + w2 * 0.0218695f))));
    k_ = 2.0f - 1.96f * reso;
    // Resonance is a peak 1 / k_ high at the cutoff. The input comes down as it goes up, by
    // most of that (k_ to the 3/4), so a resonant sweep is a colour and not a jump in loudness.
    trim_ = k_ >= 1.0f ? 1.0f : sqrtf(k_) * sqrtf(sqrtf(k_));
    a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
    a2_ = g_ * a1_;
    a3_ = g_ * a2_;
}

void Filter::process(float* left, float* right)
{
    if (bypass_)
        return;
    float* channels[2] = { left, right };
    const int kind = low_ >= 1.0f ? 0 : (band_ >= 1.0f ? 1 : (high_ >= 1.0f ? 2 : 3));
    const float trim = trim_;
    for (int ch = 0; ch < 2; ch++)
    {
        float ic1 = ic1_[ch], ic2 = ic2_[ch];
        float* data = channels[ch];
        for (int i = 0; i < kBlock; i++)
        {
            const float v0 = data[i] * trim;
            const float v3 = v0 - ic2;
            const float v1 = a1_ * ic1 + a2_ * v3;
            const float v2 = ic2 + a2_ * ic1 + a3_ * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            // The three plain shapes stay as cheap as they were; only a slope between two
            // of them pays for the mix.
            data[i] =
              kind == 0
                ? v2
                : (kind == 1 ? v1
                             : (kind == 2 ? v0 - k_ * v1 - v2
                                          : low_ * v2 + band_ * v1 + high_ * (v0 - k_ * v1 - v2)));
        }
        // Resonance near the top can ring up on hot input; keep the state finite and sane.
        ic1_[ch] = clampf(ic1, -8.0f, 8.0f);
        ic2_[ch] = clampf(ic2, -8.0f, 8.0f);
    }
}

// -- Ring --------------------------------------------------------------------------------------
namespace
{
// Semitones above the root for each resonator. The first row is the harmonic series (1..8).
const float kRingScales[Ring::kScales][Ring::kBands] = {
    { 0.0f, 12.0f, 19.02f, 24.0f, 27.86f, 31.02f, 33.69f, 36.0f },
    { 0.0f, 7.0f, 12.0f, 19.0f, 24.0f, 31.0f, 36.0f, 43.0f },
    { 0.0f, 7.0f, 12.0f, 16.0f, 19.0f, 24.0f, 28.0f, 31.0f },
    { 0.0f, 7.0f, 12.0f, 15.0f, 19.0f, 24.0f, 27.0f, 31.0f },
    { 0.0f, 12.0f, 14.0f, 16.0f, 19.0f, 21.0f, 24.0f, 28.0f },
    { 0.0f, 12.0f, 14.0f, 16.0f, 18.0f, 20.0f, 22.0f, 24.0f },
};
constexpr float kRingRootHz = 65.406f; // C2
} // namespace

void Ring::feed(const float* left, const float* right)
{
    if (!on_)
        return;
    for (int i = 0; i < kBlock; i++)
        in_[i] = 0.5f * (left[i] + right[i]);
}

void Ring::set(float amount,
               float decay,
               int pitch,
               int scale,
               float cutoff,
               float slope,
               float tilt,
               float waves,
               float noise,
               float rate)
{
    amount_ = amount;
    const bool on = amount > 0.001f || last_ > 0.001f;
    if (!on)
    {
        if (on_)
        {
            for (int k = 0; k < kBands; k++)
                y1_[k] = y2_[k] = drive_[k] = 0.0f;
        }
        on_ = false;
        return;
    }
    if (!on_)
    {
        for (int k = 0; k < kBands; k++)
            level_[k] = want_[k] = wander_[k] = aim_[k] = 1.0f;
    }
    on_ = true;
    scale = scale < 0 ? 0 : (scale >= kScales ? kScales - 1 : scale);
    if (pitch != pitch_ || scale != scale_ || decay != decay_ || tilt != tilt_)
    {
        // Only when a knob moves: the tuning, ring time and share of each resonator.
        pitch_ = pitch;
        scale_ = scale;
        decay_ = decay;
        tilt_ = tilt;
        for (int k = 0; k < kBands; k++)
        {
            // Tilt leans the bank: towards one end the resonators ring up to four times as
            // long and twice as loud, towards the other as much shorter and quieter.
            const float lean = tilt * ((float)k * (2.0f / (kBands - 1)) - 1.0f);
            // 30 ms .. 3.8 s to fall 60 dB; 1 - r = 1 - exp(-x) from its series, x is small.
            const float seconds = 0.03f * pitchRatio(decay * 84.0f + lean * 24.0f);
            const float x = 6.908f / (seconds * kSampleRate);
            const float gap = x - 0.5f * x * x;
            const float r = 1.0f - gap;
            // A narrow resonator passes little of a broad sound, so make up some of it:
            // between constant peak gain (gap) and constant noise power (sqrt of gap).
            const float root = sqrtf(gap);
            const float makeup = root * sqrtf(root) * 3.0f * pitchRatio(lean * 12.0f);
            hz_[k] = kRingRootHz * pitchRatio((float)pitch + kRingScales[scale][k]);
            const float w = 2.0f * kPi * hz_[k] / kSampleRate; // under 0.5 rad at the top
            const float w2 = w * w;
            const float cosine = 1.0f - w2 * (0.5f - w2 * (0.0416667f - w2 * 0.00138889f));
            const float sine = w * (1.0f - w2 * (0.166667f - w2 * 0.00833333f));
            c1_[k] = 2.0f * r * cosine;
            c2_[k] = r * r;
            norm_[k] = makeup * 2.0f * sine;
        }
    }
    // How much of the loop reaches each resonator: the filter's shape, read at its pitch.
    float low, band, high;
    slopeMix(slope, low, band, high);
    const float fc = 30.0f * pitchRatio(cutoff * 110.7f);
    for (int k = 0; k < kBands; k++)
    {
        const float ratio = hz_[k] / fc, square = ratio * ratio, fourth = square * square;
        const float weight = low / (1.0f + fourth) + high * fourth / (1.0f + fourth) +
                             band * square / (square + (square - 1.0f) * (square - 1.0f));
        drive_[k] = norm_[k] * weight;
    }

    // Waves and Noise move each resonator's loudness on its way out, where a long ring
    // can't smooth the movement away. 0.25 .. 16 Hz.
    moving_ = waves > 0.001f || noise > 0.001f;
    if (!moving_)
    {
        for (int k = 0; k < kBands; k++)
            want_[k] = 1.0f;
        return;
    }
    const float perBlock = 0.25f * pitchRatio(rate * 72.0f) * ((float)kBlock / kSampleRate);
    phase_ += perBlock;
    if (phase_ >= 1.0f)
        phase_ -= 1.0f;
    due_ += perBlock * 2.0f;
    if (due_ >= 1.0f)
    {
        // A new place for every resonator to wander to.
        due_ -= 1.0f;
        for (int k = 0; k < kBands; k++)
            aim_[k] = rng_.unit();
    }
    const float glide = clampf(perBlock * 6.0f, 0.02f, 1.0f);
    for (int k = 0; k < kBands; k++)
    {
        wander_[k] += glide * (aim_[k] - wander_[k]);
        // One wave across the eight, as a triangle: no sine needed for something this slow.
        float at = phase_ - (float)k * (1.0f / kBands);
        if (at < 0.0f)
            at += 1.0f;
        const float dip = at < 0.5f ? 2.0f * at : 2.0f - 2.0f * at;
        want_[k] = (1.0f - waves * dip) * (1.0f - noise * wander_[k]);
    }
}

void Ring::process(float* left, float* right)
{
    if (!on_)
        return;
    float odd[kBlock], even[kBlock];
    for (int i = 0; i < kBlock; i++)
        odd[i] = even[i] = 0.0f;
    for (int k = 0; k < kBands; k++)
    {
        // Two neighbours that are both simply ringing (the usual case) go through the block
        // together: one pass over the input for the pair, half the loop's bookkeeping. One
        // adds to the even sum and one to the odd, each in the order it always did, so the
        // sound is the same to the last bit.
        if ((k & 1) == 0 && !moving_ && k + 1 < limit_ && level_[k] == 1.0f &&
            level_[k + 1] == 1.0f)
        {
            const float a1 = c1_[k], a2 = c2_[k], aDrive = drive_[k];
            const float b1 = c1_[k + 1], b2 = c2_[k + 1], bDrive = drive_[k + 1];
            float ay1 = y1_[k], ay2 = y2_[k], by1 = y1_[k + 1], by2 = y2_[k + 1];
            for (int i = 0; i < kBlock; i++)
            {
                const float in = in_[i];
                const float ya = in * aDrive + a1 * ay1 - a2 * ay2;
                const float yb = in * bDrive + b1 * by1 - b2 * by2;
                ay2 = ay1;
                ay1 = ya;
                by2 = by1;
                by1 = yb;
                even[i] += ya;
                odd[i] += yb;
            }
            y1_[k] = clampf(ay1, -16.0f, 16.0f);
            y2_[k] = clampf(ay2, -16.0f, 16.0f);
            y1_[k + 1] = clampf(by1, -16.0f, 16.0f);
            y2_[k + 1] = clampf(by2, -16.0f, 16.0f);
            k++;
            continue;
        }
        // A resonator the engine has taken away is wanted at nothing: it fades there over
        // this block, and after that it's skipped.
        const bool taken = k >= limit_;
        const float want = taken ? 0.0f : want_[k];
        if (taken && level_[k] == 0.0f)
        {
            y1_[k] = y2_[k] = 0.0f;
            continue;
        }
        const float c1 = c1_[k], c2 = c2_[k], drive = drive_[k];
        float y1 = y1_[k], y2 = y2_[k];
        float* sum = (k & 1) != 0 ? odd : even;
        if (!moving_ && !taken && level_[k] == 1.0f)
        {
            for (int i = 0; i < kBlock; i++)
            {
                const float y = in_[i] * drive + c1 * y1 - c2 * y2;
                y2 = y1;
                y1 = y;
                sum[i] += y;
            }
        }
        else
        {
            // The loudness glides to where it's wanted across the block.
            float level = level_[k];
            const float step = (want - level) * (1.0f / kBlock);
            for (int i = 0; i < kBlock; i++)
            {
                const float y = in_[i] * drive + c1 * y1 - c2 * y2;
                y2 = y1;
                y1 = y;
                level += step;
                sum[i] += y * level;
            }
            level_[k] = want;
        }
        // Hot input on a long ring can build without limit in theory: keep the state sane.
        y1_[k] = clampf(y1, -16.0f, 16.0f);
        y2_[k] = clampf(y2, -16.0f, 16.0f);
    }
    // Alternate resonators lean left and right; the amount glides across the block.
    float amount = last_;
    const float step = (amount_ - last_) * (1.0f / kBlock);
    for (int i = 0; i < kBlock; i++)
    {
        float l = even[i] + 0.4f * odd[i], r = odd[i] + 0.4f * even[i];
        // A loop that sits right on a resonator drives it many times over: round that off
        // so it can never pass one and a half times full scale, and quiet sound barely changes.
        l = l / (1.0f + 0.667f * (l < 0.0f ? -l : l));
        r = r / (1.0f + 0.667f * (r < 0.0f ? -r : r));
        amount += step;
        left[i] += amount * (l - left[i]);
        right[i] += amount * (r - right[i]);
    }
    last_ = amount_;
}

// -- Fold --------------------------------------------------------------------------------------
void Fold::set(float amount, float bias, float tone, float mix)
{
    if (amount != amount_)
    {
        amount_ = amount;
        gain_ = 1.0f + amount * (1.0f + 7.0f * amount);
        // Folded, the wave reaches full scale however loud the loop was. Half of it back is
        // about where a loop sits, so Fold changes the sound more than the level. (On a
        // half-scale tone the first take of this came out 3 dB up.)
        level_ = 0.5f + 0.5f / (gain_ * gain_);
    }
    bias_ = bias * 0.9f;
    tone_ = 0.04f + 0.96f * tone * tone;
    mix_ = amount <= 0.0f && bias <= 0.0f ? 0.0f : mix;
}

// A block whose knobs are standing still, which is nearly all of them. What the block doesn't
// need is left out when it's compiled, not asked about a sample at a time: the DC filter is
// only for Bias, the low-pass only for Tone below the top, the blend only for Mix below full.
template<bool kDc, bool kLow, bool kBlend>
void Fold::steady(float* io, int s)
{
    // The triangle in two multiplies: the quarter-turn scale is in the gain, the 64 turns up
    // and the bias are one offset, and the output level is in the triangle's own numbers.
    const float gain = gain_ * 0.25f, offset = (bias_ + 257.0f) * 0.25f;
    const float top = level_, slope = 4.0f * level_, middle = 2.0f * level_;
    const float tone = tone_, mix = mix_;
    float low = low_[s], dcIn = dcIn_[s], dcOut = dcOut_[s];
    float out = 0.0f;
    for (int i = 0; i < kBlock; i++)
    {
        float turn = io[i] * gain + offset;
        turn -= (float)(int32_t)turn;
        out = top - __builtin_fabsf(slope * turn - middle);
        if (kDc)
        {
            dcOut = out - dcIn + kDcHold * dcOut;
            dcIn = out;
            out = dcOut;
        }
        if (kLow)
        {
            low += tone * (out - low);
            out = low;
        }
        if (kBlend)
            io[i] += mix * (out - io[i]);
        else
            io[i] = out;
    }
    // Left where a block that does need them will pick them up.
    low_[s] = kLow ? low : out;
    dcIn_[s] = dcIn;
    dcOut_[s] = dcOut;
}

template<bool kDc, bool kLow>
void Fold::glide(float* io, int s)
{
    constexpr float kStep = 1.0f / kBlock;
    // The same numbers as a steady block, each with a step a sample.
    float gain = lastGain_ * 0.25f, offset = (lastBias_ + 257.0f) * 0.25f;
    float level = lastLevel_, mix = lastMix_;
    const float gainStep = (gain_ * 0.25f - gain) * kStep;
    const float offsetStep = ((bias_ + 257.0f) * 0.25f - offset) * kStep;
    const float levelStep = (level_ - level) * kStep, mixStep = (mix_ - mix) * kStep;
    const float tone = tone_;
    float low = low_[s], dcIn = dcIn_[s], dcOut = dcOut_[s];
    float out = 0.0f;
    for (int i = 0; i < kBlock; i++)
    {
        gain += gainStep;
        offset += offsetStep;
        level += levelStep;
        mix += mixStep;
        float turn = io[i] * gain + offset;
        turn -= (float)(int32_t)turn;
        out = level - level * __builtin_fabsf(4.0f * turn - 2.0f);
        if (kDc)
        {
            dcOut = out - dcIn + kDcHold * dcOut;
            dcIn = out;
            out = dcOut;
        }
        if (kLow)
        {
            low += tone * (out - low);
            out = low;
        }
        io[i] += mix * (out - io[i]);
    }
    low_[s] = kLow ? low : out;
    dcIn_[s] = dcIn;
    dcOut_[s] = dcOut;
}

void Fold::process(float* left, float* right)
{
    if (mix_ <= 0.0f && lastMix_ <= 0.0f)
    {
        lastGain_ = gain_;
        lastLevel_ = level_;
        lastBias_ = bias_;
        dcOn_ = false;
        return;
    }
    float* side[2] = { left, right };
    // Bias leaves the wave off centre and the DC filter takes that back out. With no Bias
    // the fold is the same both ways up and there's nothing to take out. Once Bias has been
    // used the filter stays in until the effect is next turned off: dropping it while sound
    // is passing would be a step in the bass, which it holds a little ahead of where it was.
    if (!dcOn_ && (bias_ != 0.0f || lastBias_ != 0.0f))
    {
        dcOn_ = true;
        for (int n = 0; n < 2; n++)
            dcIn_[n] = dcOut_[n] = 0.0f;
    }
    const bool dc = dcOn_;
    if (gain_ == lastGain_ && bias_ == lastBias_ && mix_ == lastMix_)
    {
        const bool low = tone_ < 1.0f, blend = mix_ < 1.0f;
        for (int s = 0; s < 2; s++)
        {
            float* io = side[s];
            switch ((dc ? 4 : 0) | (low ? 2 : 0) | (blend ? 1 : 0))
            {
                case 0: steady<false, false, false>(io, s); break;
                case 1: steady<false, false, true>(io, s); break;
                case 2: steady<false, true, false>(io, s); break;
                case 3: steady<false, true, true>(io, s); break;
                case 4: steady<true, false, false>(io, s); break;
                case 5: steady<true, false, true>(io, s); break;
                case 6: steady<true, true, false>(io, s); break;
                default: steady<true, true, true>(io, s); break;
            }
        }
        return;
    }
    // A knob is moving (by hand, or a modulator on Fold). The same loop with four glides in
    // it, and still without the filters this loop isn't using.
    const bool low = tone_ < 1.0f;
    for (int s = 0; s < 2; s++)
    {
        float* io = side[s];
        switch ((dc ? 2 : 0) | (low ? 1 : 0))
        {
            case 0: glide<false, false>(io, s); break;
            case 1: glide<false, true>(io, s); break;
            case 2: glide<true, false>(io, s); break;
            default: glide<true, true>(io, s); break;
        }
    }
    lastGain_ = gain_;
    lastLevel_ = level_;
    lastBias_ = bias_;
    lastMix_ = mix_;
}

// -- Smear -------------------------------------------------------------------------------------
void Smear::process(float* left, float* right, float amount)
{
    if (amount <= 0.001f && last_ <= 0.001f)
    {
        cleared_ = false;
        return;
    }
    if (!cleared_)
    {
        for (int i = 0; i < kTotal; i++)
            line_[i] = 0;
        cleared_ = true;
    }
    // Whole numbers at half scale all the way through, so what an all-pass builds up inside
    // has room and a stage is a handful of integer steps. (In floats, with a conversion each
    // way a stage, four loops of this cost a quarter of the processor.) The gain is 5/8.
    constexpr float kIn = 16384.0f, kOut = 1.0f / 16384.0f;
    float* side[2] = { left, right };
    int16_t* line = line_;
    const float step = (amount - last_) * (1.0f / kBlock);
    for (int s = 0; s < 2; s++)
    {
        float* io = side[s];
        int32_t wet[kBlock];
        for (int i = 0; i < kBlock; i++)
            wet[i] = (int32_t)(io[i] * kIn);
        for (int stage = 0; stage < kStages; stage++)
        {
            const int length = kLength[s][stage];
            int at = at_[s][stage];
            // In runs that end where the line does, so the wrap is asked about once a run.
            int i = 0;
            while (i < kBlock)
            {
                int run = length - at;
                if (run > kBlock - i)
                    run = kBlock - i;
                int16_t* cell = line + at;
                for (int n = 0; n < run; n++)
                {
                    const int32_t in = wet[i + n];
                    const int32_t out = cell[n] - ((in * 5) >> 3);
                    const int32_t store = in + ((out * 5) >> 3);
                    cell[n] = (int16_t)(store > 32767 ? 32767 : (store < -32768 ? -32768 : store));
                    wet[i + n] = out;
                }
                i += run;
                at += run;
                if (at >= length)
                    at = 0;
            }
            at_[s][stage] = (uint16_t)at;
            line += length;
        }
        float mix = last_;
        for (int i = 0; i < kBlock; i++)
        {
            mix += step;
            io[i] += mix * ((float)wet[i] * kOut - io[i]);
        }
    }
    last_ = amount;
}

// -- Chorus ------------------------------------------------------------------------------------
namespace
{
// A sine near enough for sweeping a delay, phase 0..1, -1..1.
inline float sweep(float phase)
{
    phase -= (float)(int)phase;
    const float x = 4.0f * phase - 2.0f;              // -2..2
    const float y = x * (2.0f - (x < 0.0f ? -x : x)); // a parabola each half
    return -y;
}
} // namespace

void Chorus::set(float mix, float rate, float depth, int model, float feedback, float time)
{
    mix_ = mix;
    model_ = (uint8_t)(model < 0 ? 0 : (model > kCross ? kCross : model));
    // 0.05 Hz .. 8 Hz, per block
    step_ = 0.05f * pitchRatio(rate * 88.0f) * ((float)kBlock / kSampleRate);
    // 1 .. 7 ms in the middle of the sweep; the flanger a fifth of that.
    const float scale = model_ == kFlanger ? 0.2f : 1.0f;
    base_ = (44.0f + time * 280.0f) * scale;
    // The sweep is up to 80% of the delay, so it never reaches the write head, and never
    // more than 3 ms: with the delay that keeps every tap inside the line.
    float reach = base_ * 0.8f;
    reach = reach > 132.0f ? 132.0f : reach;
    depth_ = depth * reach;
    feedback_ = feedback * 0.9f;
}

void Chorus::process(float* left, float* right)
{
    if (mix_ <= 0.001f && lastMix_ <= 0.001f)
    {
        cleared_ = false;
        return;
    }
    if (!cleared_)
    {
        // Back on after a rest: what the lines held is from another time.
        for (int i = 0; i < kFrames; i++)
            line_[0][i] = line_[1][i] = 0;
        fbL_ = fbR_ = 0.0f;
        cleared_ = true;
        for (int side = 0; side < 2; side++)
            at_[side][0] = at_[side][1] = base_;
    }
    phase_ += step_;
    phase_ -= (float)(int)phase_;
    phase2_ += step_ * 1.37f;
    phase2_ -= (float)(int)phase2_;
    const int taps = model_ == kEnsemble ? 2 : 1;
    // Where each tap is heading by the end of the block; it glides there a sample at a time.
    float to[2][2], step[2][2];
    for (int side = 0; side < 2; side++)
    {
        const float turn = side ? 0.25f : 0.0f;
        to[side][0] = base_ + depth_ * sweep(phase_ + turn);
        to[side][1] = base_ * 1.15f + depth_ * sweep(phase2_ + turn + 0.5f);
        for (int tap = 0; tap < 2; tap++)
        {
            if (to[side][tap] > (float)(kFrames - 4))
                to[side][tap] = (float)(kFrames - 4);
            step[side][tap] = (to[side][tap] - at_[side][tap]) * (1.0f / kBlock);
        }
    }
    const float level = (taps == 2 ? 0.7f : 1.0f) / 32768.0f;
    const bool cross = model_ == kCross;
    float mix = lastMix_;
    const float mixStep = (mix_ - lastMix_) * (1.0f / kBlock);
    float fbL = fbL_, fbR = fbR_;
    uint32_t write = write_;
    // The taps' places and their glide as 16.16 fixed point: finding a tap's two samples
    // and the point between them is then whole-number work, and only the result becomes a
    // float. (Done in floats, the conversions each way were most of what a chorus cost.)
    uint32_t place[2][2];
    int32_t glide[2][2];
    for (int side = 0; side < 2; side++)
    {
        for (int tap = 0; tap < 2; tap++)
        {
            place[side][tap] = (uint32_t)(at_[side][tap] * 65536.0f);
            glide[side][tap] = (int32_t)(step[side][tap] * 65536.0f);
            at_[side][tap] = to[side][tap];
        }
    }
    constexpr uint32_t kMask = kFrames - 1;
    const auto read = [&](int side, uint32_t& where, int32_t move) -> int32_t
    {
        where += (uint32_t)move;
        const uint32_t whole = where >> 16;
        const int32_t part = (int32_t)(where & 0xFFFF);
        const int32_t a = line_[side][(write - whole) & kMask];
        const int32_t b = line_[side][(write - whole - 1) & kMask];
        return a + (((b - a) * part) >> 16);
    };
    for (int i = 0; i < kBlock; i++)
    {
        const float inL = left[i] + feedback_ * (cross ? fbR : fbL);
        const float inR = right[i] + feedback_ * (cross ? fbL : fbR);
        const int32_t storeL = (int32_t)(inL * 32767.0f), storeR = (int32_t)(inR * 32767.0f);
        line_[0][write] = (int16_t)(storeL > 32767 ? 32767 : (storeL < -32767 ? -32767 : storeL));
        line_[1][write] = (int16_t)(storeR > 32767 ? 32767 : (storeR < -32767 ? -32767 : storeR));
        int32_t wetL = read(0, place[0][0], glide[0][0]);
        int32_t wetR = read(1, place[1][0], glide[1][0]);
        if (taps == 2)
        {
            wetL += read(0, place[0][1], glide[0][1]);
            wetR += read(1, place[1][1], glide[1][1]);
        }
        fbL = (float)wetL * level;
        fbR = (float)wetR * level;
        mix += mixStep;
        left[i] += mix * (fbL - left[i]);
        right[i] += mix * (fbR - right[i]);
        write = (write + 1) & kMask;
    }
    write_ = write;
    fbL_ = fbL;
    fbR_ = fbR;
    lastMix_ = mix_;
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

void Color::setMore(float compress, float noise, float noiseDecay, float noiseTone)
{
    noise_ = noise * noise * 1.5f;
    // How much of the follower is left after a block: gone in 20 ms .. 4 s.
    const float blocks = 0.02f * pitchRatio(noiseDecay * 92.0f) * (kSampleRate / kBlock);
    hang_ = 1.0f - 1.0f / (blocks < 1.0f ? 1.0f : blocks);
    // The noise's band is what gets through one low-pass and not through a lower one:
    // centred 150 Hz .. 9 kHz, about two octaves wide.
    const float hz = 150.0f * pitchRatio(noiseTone * 71.0f);
    wide_ = clampf(2.0f * kPi * hz * 2.0f / kSampleRate, 0.0f, 0.95f);
    narrow_ = clampf(2.0f * kPi * hz * 0.5f / kSampleRate, 0.0f, 0.95f);
    compress_ = compress > 0.001f || gain_ < 0.999f;
    // One knob: the threshold comes down from full scale to a tenth of it while the ratio
    // goes from 1 to 8, and the makeup keeps a full-scale sound at full scale.
    threshold_ = 1.0f - 0.9f * compress;
    ratio_ = 1.0f + 7.0f * compress;
    makeup_ = 1.0f / (threshold_ + (1.0f - threshold_) / ratio_);
}

void Color::process(float* left, float* right)
{
    if (noise_ > 0.0f || follow_ > 0.0005f)
    {
        // The follower jumps up to the loudest sample of the block and falls away at Decay.
        float peak = 0.0f;
        for (int i = 0; i < kBlock; i++)
        {
            const float l = left[i] < 0.0f ? -left[i] : left[i];
            const float r = right[i] < 0.0f ? -right[i] : right[i];
            peak = l > peak ? l : peak;
            peak = r > peak ? r : peak;
        }
        const float from = follow_;
        follow_ = peak > follow_ * hang_ ? peak : follow_ * hang_;
        float level = from * noise_;
        const float step = (follow_ - from) * noise_ * (1.0f / kBlock);
        constexpr float kUnit = 1.0f / 32768.0f;
        float a0 = nA_[0], a1 = nA_[1], b0 = nB_[0], b1 = nB_[1];
        for (int i = 0; i < kBlock; i++)
        {
            // One random word is a sample for each side.
            const uint32_t word = rng_.next();
            const float nl = (float)(int16_t)(word & 0xFFFF) * kUnit;
            const float nr = (float)(int16_t)(word >> 16) * kUnit;
            a0 += wide_ * (nl - a0);
            b0 += narrow_ * (a0 - b0);
            a1 += wide_ * (nr - a1);
            b1 += narrow_ * (a1 - b1);
            level += step;
            left[i] += (a0 - b0) * level;
            right[i] += (a1 - b1) * level;
        }
        nA_[0] = a0;
        nA_[1] = a1;
        nB_[0] = b0;
        nB_[1] = b1;
    }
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
    if (compress_)
    {
        float peak = 0.0f;
        for (int i = 0; i < kBlock; i++)
        {
            const float l = left[i] < 0.0f ? -left[i] : left[i];
            const float r = right[i] < 0.0f ? -right[i] : right[i];
            peak = l > peak ? l : peak;
            peak = r > peak ? r : peak;
        }
        // Above the threshold, what's over it is divided by the ratio. Down fast, back slowly.
        float want = makeup_;
        if (peak > threshold_)
            want *= (threshold_ + (peak - threshold_) / ratio_) / peak;
        const float from = gain_;
        gain_ += (want < gain_ ? 0.6f : 0.04f) * (want - gain_);
        float gain = from;
        const float step = (gain_ - from) * (1.0f / kBlock);
        for (int i = 0; i < kBlock; i++)
        {
            gain += step;
            left[i] *= gain;
            right[i] *= gain;
        }
    }
}

// -- Echo --------------------------------------------------------------------------------------
// One echo for all four loops, on a send. The line is 16-bit and each repeat goes through the
// tone filter and a soft clip on its way back in, so repeats darken and round off the way a
// tape echo's do: that's where its character is, and it's also what keeps it cheap.
void Echo::set(float delayFrames, float feedback, float tone)
{
    wantDelay_ = clampf(delayFrames, 64.0f, (float)(kFrames - 2 * kBlock));
    feedback_ = feedback * 0.95f;
    toneCoef_ = 0.05f + 0.95f * tone * tone;
    // How long the repeats take to fall 60 dB, in blocks, erring long: 6.9 / (1 - feedback)
    // repeats is never fewer than the true count.
    const float repeats = 6.9f / (1.0f - feedback_) + 1.0f;
    const float blocks = repeats * wantDelay_ * (1.0f / kBlock);
    tail_ = blocks > 30000.0f ? 30000u : (uint32_t)blocks + 2;
}

bool Echo::process(const float* inLeft, const float* inRight, float* wetLeft, float* wetRight)
{
    bool heard = false;
    for (int i = 0; i < kBlock && !heard; i += 8)
        heard = inLeft[i] != 0.0f || inRight[i] != 0.0f;
    if (heard)
        quiet_ = 0;
    else if (quiet_ < 0xFFFFFFFFu)
        quiet_++;
    if (line_ == nullptr || quiet_ > tail_)
    {
        for (int i = 0; i < kBlock; i++)
            wetLeft[i] = wetRight[i] = 0.0f;
        lpL_ = lpR_ = 0.0f;
        return false;
    }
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
        const float wetL = (aL + (bL - aL) * frac) * kScale;
        const float wetR = (aR + (bR - aR) * frac) * kScale;
        lpL_ += toneCoef_ * (wetL - lpL_);
        lpR_ += toneCoef_ * (wetR - lpR_);
        const float inL = softClip(inLeft[i] + lpL_ * feedback_);
        const float inR = softClip(inRight[i] + lpR_ * feedback_);
        storeFrame(line_ + 2 * write_, (int16_t)(inL * 32767.0f), (int16_t)(inR * 32767.0f));
        write_ = (write_ + 1) & (kFrames - 1);
        wetLeft[i] = wetL;
        wetRight[i] = wetR;
    }
    return true;
}

// -- Motion ------------------------------------------------------------------------------------
float Motion::next(float rate, int shape)
{
    // One step per audio block. 0.05 Hz .. 12 Hz, exponential.
    const float hz = 0.05f * pitchRatio(rate * 94.9f);
    phase_ += hz * ((float)kBlock / kSampleRate);
    if (phase_ >= 1.0f)
    {
        phase_ -= 1.0f;
        from_ = held_;
        held_ = rng_.bipolar();
    }
    return this->shape(shape);
}

float Motion::at(float phase, int shape)
{
    // The clock came round: a new random value for the shapes that use one.
    if (phase < phase_)
    {
        from_ = held_;
        held_ = rng_.bipolar();
    }
    phase_ = phase;
    return this->shape(shape);
}

float Motion::shape(int shape) const
{
    switch (shape)
    {
        case 2: return held_;
        case 3: {
            // Ease from the last random value to the next one: a slow wander.
            const float t = phase_ * phase_ * (3.0f - 2.0f * phase_);
            return from_ + (held_ - from_) * t;
        }
        default: return curve(phase_, shape);
    }
}

float Motion::curve(float phase, int shape)
{
    switch (shape)
    {
        case 1: return phase < 0.5f ? 4.0f * phase - 1.0f : 3.0f - 4.0f * phase;
        case 4: return phase < 0.5f ? 1.0f : -1.0f;
        case 5: return 2.0f * phase - 1.0f;
        default: return sinUnit(phase);
    }
}

// -- Space -------------------------------------------------------------------------------------
void Space::init(float* fast, float* memory)
{
    // Mutually prime lengths so the echoes don't line up; they add up to under kMemoryFloats.
    static constexpr uint32_t kLineLengths[4] = { 3041, 3539, 4127, 4759 };
    static constexpr uint32_t kDiffuserLengths[2] = { 211, 337 };
    float* next = fast;
    for (int i = 0; i < 2; i++)
    {
        diffusers_[i] = { next, kDiffuserLengths[i], 0 };
        next += kDiffuserLengths[i];
    }
    for (int i = 0; i < 4; i++)
    {
        if (i == 2)
        {
            shift_ = next; // the shimmer's window comes after the two short lines
            next = memory;
        }
        lines_[i] = { next, kLineLengths[i], 0 };
        next += kLineLengths[i];
    }
}

void Space::set(float size, float damp, float shimmer)
{
    feedback_ = 0.55f + 0.43f * size; // decay from about half a second to about twenty
    damp_ = 0.05f + 0.75f * damp;
    // What comes out goes back in an octave up. The lines ring up a held sound by about
    // 1 / (1 - feedback), so the share that goes back shrinks as the room grows: the octave
    // then comes round at a little over half strength at most, which blooms and can't run
    // away however long the reverb is.
    shimmer_ = shimmer * shimmer * 0.5f * (1.0f - feedback_);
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
    // Shimmer. What the lines put out is written into a short window and read back by two
    // heads moving at twice the speed, which is an octave up. A head that runs out of
    // window jumps back, so the two are half a window apart and each fades to nothing
    // where it jumps. Twice the speed lands on whole samples: no interpolation.
    float* const shift = shift_;
    uint32_t shiftAt = shiftAt_;
    float shimmerLp = shimmerLp_, shimmerOut = shimmerOut_;
    const float shimmer = shimmer_;
    constexpr uint32_t kMask = kShiftFloats - 1;
    constexpr float kFade = 2.0f / kShiftFloats;
    for (int i = 0; i < kBlock; i++)
    {
        float in = (inLeft[i] + inRight[i]) * 0.5f + shimmerOut;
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
        if (shimmer > 0.0f)
        {
            shift[shiftAt & kMask] = (wetL + wetR) * 0.5f;
            // How far behind the write head the first read head is: it closes by one a frame.
            const uint32_t behind = kMask - (shiftAt & kMask);
            const float near = (float)behind * kFade;
            const float gain = near <= 1.0f ? near : 2.0f - near;
            const float up = shift[(shiftAt - behind) & kMask] * gain +
                             shift[(shiftAt - behind - kShiftFloats / 2) & kMask] * (1.0f - gain);
            shiftAt++;
            // The octave is bright: take the edge off before it goes round again.
            shimmerLp += 0.45f * (up - shimmerLp);
            shimmerOut = clampf(shimmerLp * shimmer, -2.0f, 2.0f);
        }
        else
        {
            shimmerOut = 0.0f;
        }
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
    shiftAt_ = shiftAt;
    shimmerLp_ = shimmerLp;
    shimmerOut_ = shimmerOut;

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
