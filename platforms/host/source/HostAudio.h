// The audio "interrupt" and where its output goes.
//
// Each block is what platforms/imx/source/PlatformTrackerIMX.cpp does in its two DMA callbacks:
// the input buffers first (silence, and no USB audio), then the 128 output frames. The output
// is kept for WAV recordings and, in the window, handed to the audio device.
#ifndef HOST_AUDIO_H_
#define HOST_AUDIO_H_

#include <cstdint>
#include <string>
#include <vector>

class Tracker;

namespace hostAudio
{
void init(Tracker* tracker);
void renderBlock(); // the interrupt body; hostRuntime calls it

// The last block, interleaved L/R (for the window's audio device).
const int16_t* lastBlock();

// WAV capture of everything rendered from now until stopRecording().
void startRecording();
bool stopRecording(const std::string& path); // false if the file can't be written
bool isRecording();
// What's "plugged into" the line input: a sine at `hz` (the right channel a fifth above, so
// stereo mistakes show), or silence for 0. `level` is 0..1 of full scale.
void setInputTone(float hz, float level);
// Something that looks and sounds like playing rather than a test tone, at 120 bpm:
// "beat" is a kick, snare and hat pattern, "pluck" a decaying arpeggio. Anything else is off.
void setInputPattern(const char* name, float level);
// Peak level of the last block, 0..32768 (the headless runner prints it).
int peak();
} // namespace hostAudio

#endif
