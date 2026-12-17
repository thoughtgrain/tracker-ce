// PTFX_NAME: Tempo Gate
// PTFX_AUTHOR: thoughtgrain
// PTFX_FLAGS: EFFECT, STEREO, IMX_ONLY, REALTIME
// PTFX_SCRATCH: 0

// A tempo-synced trance gate, as a Perform engine module (PTFX_FLAG_REALTIME).
//
// It's the smallest useful example of the real-time contract:
//  - process_block runs every 128 samples inside the audio interrupt, so it only does math. No
//    file calls (they fail anyway), no loops that depend on anything but `samples`, no double.
//  - Tempo comes from the host (get_tempo), and the gate's phase is worked out from the engine's
//    block counter, so it lands on the beat and a bounce renders the same every time.
//  - Parameters are what the engine page shows as bars. Each one is also a move, mover and
//    throw target, so keep them meaningful over their whole range.
//
// Build: python3 editor-fx-sdk/ptfx_builder.py editor-fx-sdk/engine/tempo_gate.c \
//          -o System/Effects/Engine/tempo_gate.ptfx
// Then copy it to /System/Effects/Engine on the card and pick it in Perform > Engine.

#include "tracker_plugin.h"

const PluginParam PLUGIN_PARAMS[5] = {
    PTFX_PARAM_LIST("Rate", 1, "1/4|1/8|1/16|1/8T|1/16T"),
    PTFX_PARAM_FLOAT("Depth", 0.0f, 100.0f, 100.0f, 1.0f, "%"),
    PTFX_PARAM_FLOAT("Length", 5.0f, 95.0f, 50.0f, 1.0f, "%"),
    PTFX_PARAM_FLOAT("Smooth", 0.0f, 100.0f, 20.0f, 1.0f, "%"),
    PTFX_PARAM_FLOAT("Swing", 0.0f, 50.0f, 0.0f, 1.0f, "%"),
};

// Steps per beat for each Rate item.
static const float kStepsPerBeat[5] = { 1.0f, 2.0f, 4.0f, 3.0f, 6.0f };

static const PtfxHostApi* s_host = 0;
static int s_rate = 1;
static float s_depth = 1.0f;
static float s_length = 0.5f;
static float s_smooth = 0.2f;
static float s_swing = 0.0f;
static float s_level = 1.0f; // the gate's smoothed gain, carried across blocks

void plugin_init(void* scratch_mem, uint32_t scratch_size, const PtfxHostApi* host)
{
    (void)scratch_mem;
    (void)scratch_size;
    s_host = host;
    s_level = 1.0f;
}

void plugin_set_param(uint8_t index, float value)
{
    switch (index)
    {
        case 0: s_rate = (int)(value + 0.5f); break;
        case 1: s_depth = value * 0.01f; break;
        case 2: s_length = value * 0.01f; break;
        case 3: s_smooth = value * 0.01f; break;
        case 4: s_swing = value * 0.01f; break;
        default: break;
    }
    if (s_rate < 0)
        s_rate = 0;
    if (s_rate > 4)
        s_rate = 4;
}

int32_t plugin_process_block(const int16_t** in, int16_t** out, uint32_t samples, uint8_t channels)
{
    if (!s_host)
        return 0;
    if (!s_host->get_tempo || !s_host->get_block_counter)
    {
        // Not running in the engine (or an older firmware): pass through.
        for (uint8_t ch = 0; ch < channels; ch++)
            s_host->memcpy(out[ch], in[ch], samples * sizeof(int16_t));
        return (int32_t)samples;
    }

    const float sampleRate = (float)s_host->sample_rate;
    const float bpm = s_host->get_tempo();
    const float stepSamples = sampleRate * 60.0f / (bpm * kStepsPerBeat[s_rate]);
    // Position in samples since the engine started; the block counter wraps after days.
    const float start = (float)(s_host->get_block_counter() % 65536u) * (float)samples;
    // One-pole smoothing, from instant (0 %) to about 10 ms (100 %).
    const float coef = 1.0f - s_smooth * 0.995f;

    for (uint32_t i = 0; i < samples; i++)
    {
        float pos = (start + (float)i) / stepSamples;
        int step = (int)pos;
        float phase = pos - (float)step;
        // Swing pushes every second step later by up to half a step.
        if (step & 1)
            phase -= s_swing * 0.5f;
        float target = (phase >= 0.0f && phase < s_length) ? 1.0f : 1.0f - s_depth;
        s_level += (target - s_level) * coef;
        for (uint8_t ch = 0; ch < channels; ch++)
            out[ch][i] = (int16_t)((float)in[ch][i] * s_level);
    }
    return (int32_t)samples;
}
