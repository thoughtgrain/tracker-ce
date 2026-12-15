#include "SynthStepCapture.h"

#ifdef FEATURE_SYNTH

#include "mtSequencer.h"
#include "mtStructs.h"

namespace synthStepCapture
{
volatile uint8_t levels[kSteps][kQuarters];

namespace
{
static_assert(kSteps == Sequencer::MAXSTEP + 1, "one table row per pattern step");

constexpr int kFirstSynthInstrument = kSampleInstrumentsCount + kMidiInstrumentsCount;
// Sequencer::kuStepsInStep (private): microsteps run 1..48 within a step.
constexpr int kMicrostepsPerQuarter = 48 / kQuarters;

volatile int8_t s_track = -1;
uint8_t s_pattern = 0;
// Interrupt side only: the part last started on the track (it keeps sounding through note-offs, so
// release tails are captured too) and the step quarter the previous block landed in.
int8_t s_part = -1;
int16_t s_lastSlot = -1;
int8_t s_lastTrack = -1;

// The part to measure this block, or -1. Interrupt only.
AUDIO_CORE_RAM int partToMeasure(int& step, int& quarter)
{
    int track = s_track;
    if (track != s_lastTrack)
    {
        // The part belonged to the previous track.
        s_lastTrack = (int8_t)track;
        s_part = -1;
        s_lastSlot = -1;
    }
    if (track < 0 || !sequencer.isPlay())
    {
        s_lastSlot = -1;
        return -1;
    }

    const Sequencer::strPlayer::strPlayerTrack& player = sequencer.ptrPlayer->track[track];
    const int8_t note = player.stepSent.note;
    const int instrument = player.stepSent.instrument;
    if (note >= 0)
    {
        // A sample or MIDI note doesn't stop the synth, but from here on the strip shows the
        // sample, so stop measuring until the next synth note.
        s_part = (instrument >= kFirstSynthInstrument &&
                  instrument < kFirstSynthInstrument + kSynthInstrumentsCount)
                   ? (int8_t)(instrument - kFirstSynthInstrument)
                   : (int8_t)-1;
    }
    if (s_part < 0 || s_part >= kSynthParts)
    {
        return -1;
    }

    step = player.actual_pos;
    if (step < 0 || step >= kSteps)
    {
        return -1;
    }
    quarter = (player.uStep > 0) ? (player.uStep - 1) / kMicrostepsPerQuarter : 0;
    if (quarter >= kQuarters)
    {
        quarter = kQuarters - 1;
    }
    return s_part;
}

// Interrupt only. The first block in a quarter overwrites what the previous pass left there.
AUDIO_CORE_RAM void record(int step, int quarter, uint32_t peak)
{
    uint32_t level = peak >> 7; // 32767 >> 7 = 255, the strip model's full scale
    uint8_t value = (uint8_t)((level > 254) ? 255 : level + 1);
    int16_t slot = (int16_t)(step * kQuarters + quarter);
    if (slot != s_lastSlot || value > levels[step][quarter])
    {
        levels[step][quarter] = value;
    }
    s_lastSlot = slot;
}
} // namespace

void follow(int8_t track, uint8_t pattern)
{
    if (track == s_track && pattern == s_pattern)
    {
        return;
    }
    // Stop the interrupt writing before clearing, so the table can't mix the old and new tracks.
    s_track = -1;
    for (int s = 0; s < kSteps; s++)
    {
        for (int q = 0; q < kQuarters; q++)
        {
            levels[s][q] = 0;
        }
    }
    s_pattern = pattern;
    s_track = track;
}
} // namespace synthStepCapture

AUDIO_CORE_RAM void SynthStepMeter::update(void)
{
    int step = 0;
    int quarter = 0;
    int part = synthStepCapture::partToMeasure(step, quarter);

    // Every input is received and released on every path, or its blocks would stay queued.
    uint32_t peak = 0;
    for (int input = 0; input < kInputs; input++)
    {
        audio_block_t* block = receiveReadOnly(input);
        if (block == nullptr)
        {
            continue; // silence
        }
        if (input / 2 == part)
        {
            const int16_t* p = block->data;
            for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            {
                int32_t v = p[i];
                uint32_t a = (uint32_t)((v < 0) ? -v : v);
                if (a > peak)
                {
                    peak = a;
                }
            }
        }
        release(block);
    }

    if (part >= 0)
    {
        synthStepCapture::record(step, quarter, peak);
    }
}

#endif // FEATURE_SYNTH
