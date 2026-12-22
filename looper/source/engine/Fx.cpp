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
void Echo::set(float mix, float delayFrames, float feedback, float tone, float spread, float lowCut)
{
    target_ = mix;
    wantDelay_ = clampf(delayFrames, 64.0f, (float)(kFrames - 2 * kBlock));
    feedback_ = feedback * 0.95f;
    toneCoef_ = 0.05f + 0.95f * tone * tone;
    spread_ = spread;
    // A one-pole high-pass in the feedback, 20 Hz .. 2 kHz.
    cutCoef_ =
      lowCut > 0.001f ? 2.0f * kPi * 20.0f * pitchRatio(lowCut * 80.0f) / kSampleRate : 0.0f;
    if (mix > 0.0f)
        tail_ = 2400; // about 7 s of blocks: long enough for any feedback setting to fade
}

// The echo with Spread or Low cut up. The right side is read up to 20 ms early, so the
// repeats open out across the stereo; the repeats cross sides by as much as Spread, until at
// the top the sound goes in on the left and bounces; and Low cut thins what's fed back.
void Echo::processWide(float* left, float* right)
{
    const float mixStep = (target_ - mix_) * (1.0f / kBlock);
    constexpr float kScale = 1.0f / 32768.0f;
    const float early = spread_ * 0.020f * kSampleRate;
    const float cross = spread_, keep = 1.0f - spread_;
    // Gathering both sides onto the left would make the echo louder: hold its level.
    const float trim = 1.0f - 0.293f * spread_;
    for (int i = 0; i < kBlock; i++)
    {
        delay_ += (wantDelay_ - delay_) * 0.0004f;
        float wet[2];
        for (int side = 0; side < 2; side++)
        {
            float back = delay_ - (side == 1 ? early : 0.0f);
            if (back < 32.0f)
                back = 32.0f;
            const float readAt = (float)write_ - back;
            const int whole = (int)readAt - (readAt < 0.0f ? 1 : 0);
            const float frac = readAt - (float)whole;
            const uint32_t a = (uint32_t)whole & (kFrames - 1);
            const uint32_t b = (a + 1) & (kFrames - 1);
            float aL, aR, bL, bR;
            loadFrame(line_ + 2 * a, aL, aR);
            loadFrame(line_ + 2 * b, bL, bR);
            wet[side] =
              side == 0 ? (aL + (bL - aL) * frac) * kScale : (aR + (bR - aR) * frac) * kScale;
        }
        lpL_ += toneCoef_ * (wet[0] - lpL_);
        lpR_ += toneCoef_ * (wet[1] - lpR_);
        hpL_ += cutCoef_ * (lpL_ - hpL_);
        hpR_ += cutCoef_ * (lpR_ - hpR_);
        const float backL = lpL_ - hpL_, backR = lpR_ - hpR_;
        mix_ += mixStep;
        const float inL = softClip((left[i] + cross * right[i]) * trim * mix_ +
                                   (backL * keep + backR * cross) * feedback_);
        const float inR =
          softClip(right[i] * keep * trim * mix_ + (backR * keep + backL * cross) * feedback_);
        storeFrame(line_ + 2 * write_, (int16_t)(inL * 32767.0f), (int16_t)(inR * 32767.0f));
        write_ = (write_ + 1) & (kFrames - 1);
        left[i] += wet[0];
        right[i] += wet[1];
    }
    mix_ = target_;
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
    if (spread_ > 0.001f || cutCoef_ > 0.0f)
    {
        processWide(left, right);
        return;
    }
    hpL_ = hpR_ = 0.0f;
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
            next = memory;
        lines_[i] = { next, kLineLengths[i], 0 };
        next += kLineLengths[i];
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
