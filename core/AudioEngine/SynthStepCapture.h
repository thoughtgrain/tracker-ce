#ifndef AUDIOENGINE_SYNTHSTEPCAPTURE_H_
#define AUDIOENGINE_SYNTHSTEPCAPTURE_H_

// Captured synth levels for the pattern editor's sample strip (Tracker+ and Tracker Mini).
//
// A synth has no stored waveform to predict from, so while the pattern plays, SynthStepMeter
// measures the synth part that the strip's track is playing, once per audio block, and records the
// loudest block in each quarter of each step. The strip shows that for synth notes: what the track
// sounded like the last time each step played.
//
// The meter's update() runs in the audio interrupt: it reads the sequencer's position, compares
// samples and writes bytes, nothing else. Everything else here is main-loop only.

#ifdef FEATURE_SYNTH

#include <stdint.h>

#include "AudioStream.h"
#include "config.h"

namespace synthStepCapture
{
constexpr int kSteps = 128; // Sequencer::MAXSTEP + 1
constexpr int kQuarters = 4;

// 0 = that quarter hasn't played since the table was cleared; otherwise level + 1, where level is
// 0..254 on the strip model's scale (255 = a full-scale block).
extern volatile uint8_t levels[kSteps][kQuarters];

// Main loop: capture for this track (-1 for none) in this pattern. A different track or pattern
// clears the table, since its levels would belong to other notes.
void follow(int8_t track, uint8_t pattern);
} // namespace synthStepCapture

// Reads the synth's post-fader outputs, left and right for each part: input 2 * part + channel.
class SynthStepMeter : public AudioStream
{
  public:
    SynthStepMeter()
      : AudioStream(kInputs, inputQueueArray)
    {
    }
    void update(void) override;

  private:
    static constexpr int kInputs = 2 * kSynthParts;
    audio_block_t* inputQueueArray[kInputs];
};

#endif // FEATURE_SYNTH

#endif /* AUDIOENGINE_SYNTHSTEPCAPTURE_H_ */
