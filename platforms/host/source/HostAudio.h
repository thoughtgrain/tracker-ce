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
// Peak level of the last block, 0..32768 (the headless runner prints it).
int peak();
} // namespace hostAudio

#endif
