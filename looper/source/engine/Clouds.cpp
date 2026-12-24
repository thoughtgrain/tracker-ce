#include "Clouds.h"

#include "Engine.h"

#include <new>

// Mutable Instruments' code is built as it came, warnings and all: it isn't ours to tidy.
// Off the ARM its saturating-arithmetic instructions become plain C (TEST).
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-local-typedefs"
#if !defined(__arm__) && !defined(TEST)
#define TEST
#endif
#include "clouds/dsp/audio_buffer.h"
#include "clouds/dsp/frame.h"
#include "clouds/dsp/fx/diffuser.h"
#include "clouds/dsp/granular_sample_player.h"
#include "clouds/dsp/parameters.h"
#include "stmlib/dsp/filter.h"
// The few of its source files the headers above need, in this one unit so the looper's
// makefiles list one file for all of Clouds.
#include "clouds/dsp/mu_law.cc"
#include "clouds/resources.cc"
#include "stmlib/dsp/units.cc"
#include "stmlib/utils/random.cc"
#pragma GCC diagnostic pop

namespace looper
{
struct Clouds::State
{
    clouds::AudioBuffer<clouds::RESOLUTION_16_BIT> buffer[2]; // the player indexes by channel
    clouds::GranularSamplePlayer player;
    clouds::Diffuser diffuser;
    stmlib::Svf feedbackFilter[2];
    clouds::FloatFrame in[clouds::kMaxBlockSize], out[clouds::kMaxBlockSize],
      back[clouds::kMaxBlockSize];
    float freezeGlide = 0.0f;
    int16_t tail[kCrossFadeSize]; // what the buffer blends back in with when a freeze ends
};

void Clouds::init(uint8_t* memory, float sampleRate)
{
    static_assert((size_t)kBlock % clouds::kMaxBlockSize == 0, "whole Clouds blocks");
    memory_ = memory;
    sampleRate_ = sampleRate;
    // Its grains and filters: a few kilobytes of plain memory, built once here. (The audio it
    // keeps is in the engine's memory.)
    alignas(8) static uint8_t storage[sizeof(State)];
    state_ = new (storage) State;
    clear();
}

void Clouds::clear()
{
    State& s = *state_;
    int16_t* audio = reinterpret_cast<int16_t*>(memory_);
    for (int i = 0; i < kCrossFadeSize; i++)
        s.tail[i] = 0;
    s.buffer[0].Init(audio, kSamples, s.tail);
    s.diffuser.Init(reinterpret_cast<float*>(memory_ + kSamples * 2));
    s.player.Init(1, kGrains);
    for (int i = 0; i < 2; i++)
        s.feedbackFilter[i].Init();
    for (size_t i = 0; i < clouds::kMaxBlockSize; i++)
        s.back[i].l = s.back[i].r = 0.0f;
    s.freezeGlide = 0.0f;
    for (int i = 0; i < kCells; i++)
        cells_[i] = 0;
    cellPeak_ = 0.0f;
}

int Clouds::headCell() const
{
    return (int)(state_->buffer[0].head() / kCellSamples) % kCells;
}

// What follows is GranularProcessor::Process and ProcessGranular from clouds/dsp/
// granular_processor.cc (Emilie Gillet, MIT), cut down to the granular mode on a mono 16-bit
// buffer, with float buses in and out. The dry signal and the reverb are left out: this is a
// send, and its output goes on into the looper's own reverb.
void Clouds::process(const float* inLeft,
                     const float* inRight,
                     float* left,
                     float* right,
                     const Settings& settings)
{
    State& s = *state_;
    clouds::Parameters p{};
    // The module's knobs never quite reach 1.0, and its tables are read one entry past the
    // value: a knob at exactly 1.0 would read past a table's end.
    const auto knob = [](float v) { return v < 0.0f ? 0.0f : (v > 0.999f ? 0.999f : v); };
    p.position = knob(settings.position);
    p.size = knob(settings.size);
    p.pitch = settings.pitch;
    p.density = knob(settings.density);
    p.texture = knob(settings.texture);
    p.stereo_spread = knob(settings.spread);
    p.feedback = knob(settings.feedback);
    p.freeze = settings.freeze;
    p.granular.use_deterministic_seed = p.density < 0.5f;
    if (p.density >= 0.53f)
        p.granular.overlap = (p.density - 0.53f) * 2.12f;
    else if (p.density <= 0.47f)
        p.granular.overlap = (0.47f - p.density) * 2.12f;
    else
        p.granular.overlap = 0.0f;
    p.granular.window_shape = p.texture < 0.75f ? p.texture * 1.333f : 1.0f;
    const float diffusion = p.texture > 0.75f ? (p.texture - 0.75f) * 4.0f : 0.0f;
    const float feedback = p.feedback;

    const size_t size = clouds::kMaxBlockSize;
    for (int at = 0; at < kBlock; at += (int)size)
    {
        for (size_t i = 0; i < size; i++)
        {
            const float mono = (inLeft[at + i] + inRight[at + i]) * 0.5f;
            s.in[i].l = s.in[i].r = mono;
            const float loud = mono < 0.0f ? -mono : mono;
            if (loud > cellPeak_)
                cellPeak_ = loud;
        }
        ONE_POLE(s.freezeGlide, p.freeze ? 1.0f : 0.0f, 0.0005f);
        const float cutoff = (20.0f + 100.0f * feedback * feedback) / sampleRate_;
        s.feedbackFilter[0].set_f_q<stmlib::FREQUENCY_FAST>(cutoff, 1.0f);
        s.feedbackFilter[1].set(s.feedbackFilter[0]);
        s.feedbackFilter[0].Process<stmlib::FILTER_MODE_HIGH_PASS>(
          &s.back[0].l, &s.back[0].l, size, 2);
        s.feedbackFilter[1].Process<stmlib::FILTER_MODE_HIGH_PASS>(
          &s.back[0].r, &s.back[0].r, size, 2);
        const float backGain = feedback * (1.0f - s.freezeGlide);
        for (size_t i = 0; i < size; i++)
        {
            // The buffer is mono, so what comes back is the two sides of the cloud together.
            const float back = (s.back[i].l + s.back[i].r) * 0.5f;
            s.in[i].l +=
              backGain * (stmlib::SoftLimit(backGain * 1.4f * back + s.in[i].l) - s.in[i].l);
            s.in[i].r = s.in[i].l;
        }

        const int32_t before = s.buffer[0].head() / kCellSamples;
        s.buffer[0].WriteFade(&s.in[0].l, (int32_t)size, 2, !p.freeze);
        const int32_t after = s.buffer[0].head() / kCellSamples;
        if (after != before && !p.freeze)
        {
            // A cell of the recording is finished: its loudness, for the page.
            const float level = cellPeak_ * 255.0f * 1.5f;
            cells_[before % kCells] = (uint8_t)(level > 255.0f ? 255.0f : level);
            cellPeak_ = 0.0f;
        }
        s.player.Play(s.buffer, p, &s.out[0].l, size);

        // The diffuser is only heard with Texture in its top quarter. Below that the module
        // still runs it and throws the result away: eight all-passes a sample, a quarter of
        // what Clouds costs here. Left out, and started from silence when it comes back so
        // nothing old rings out of it.
        if (diffusion > 0.0f)
        {
            if (!diffusing_)
                s.diffuser.Init(reinterpret_cast<float*>(memory_ + kSamples * 2));
            diffusing_ = true;
            s.diffuser.set_amount(diffusion);
            s.diffuser.Process(s.out, size);
        }
        else
        {
            diffusing_ = false;
        }
        for (size_t i = 0; i < size; i++)
            s.back[i] = s.out[i];

        // The module's post gain. While frozen it leans on its reverb, which isn't here; the
        // looper's To Space knob is the way to that.
        for (size_t i = 0; i < size; i++)
        {
            left[at + i] = s.out[i].l * 1.2f;
            right[at + i] = s.out[i].r * 1.2f;
        }
    }
}
} // namespace looper
