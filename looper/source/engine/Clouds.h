// Clouds as the shared effect: Mutable Instruments' granular processor, taken from Emilie
// Gillet's own source (third_party/mutable, MIT) and run on what the loops send.
//
// It is the granular mode only: the recording buffer, the grain player, the diffuser Texture
// turns into past three quarters and the feedback path. Its reverb is left out: the looper
// has one, and the cloud is sent on into that. Clouds' three other modes
// (stretch, looping delay, spectral) aren't here: the spectral one needs an FFT this processor
// has no time for next to four loops. The module resamples to 32 kHz and back; this runs the
// same code at the looper's rate, so a grain of a given Size is a little shorter than on the
// module.
//
// Everything here runs in the audio interrupt except init().
#ifndef LOOPER_CLOUDS_H_
#define LOOPER_CLOUDS_H_

#include <cstdint>

namespace looper
{
class Clouds
{
  public:
    // The recording: three seconds, mono. The grains are placed in the stereo field one by
    // one, so the cloud is stereo though the memory isn't.
    static constexpr int32_t kSamples = 131072;
    static constexpr uint32_t kDiffuserFloats = 2048;
    static constexpr uint32_t kBytes = kSamples * 2 + kDiffuserFloats * 4;
    // The most grains at once. The module allows 32 on a mono buffer with a processor to
    // itself; here four loops come first. By the cost estimate (make cost) a block with 20 of
    // them on top of four loops doesn't fit on the original Tracker; 10 does, with the echo
    // and the reverb running beside it.
    static constexpr int kGrains = 10;
    // The recording's loudness as the page draws it: a cell is kCellSamples of it.
    static constexpr int kCells = 64;
    static constexpr int32_t kCellSamples = kSamples / kCells;

    struct Settings
    {
        float position = 0.0f; // 0 = what was just heard, 1 = the oldest sound in the buffer
        float size = 0.5f;
        float pitch = 0.0f;   // semitones
        float density = 0.7f; // below the middle grains come evenly, above it at random
        float texture = 0.5f; // the grain's window; past three quarters, the diffuser
        float feedback = 0.0f;
        float spread = 0.5f;
        bool freeze = false;
    };

    void init(uint8_t* memory, float sampleRate); // kBytes of it, 4-byte aligned
    // Forget what was recorded (a new project).
    void clear();
    // kBlock frames in, the cloud written to `left` and `right`.
    void process(const float* inLeft,
                 const float* inRight,
                 float* left,
                 float* right,
                 const Settings& settings);
    // Where the recording is being written, in cells, and each cell's loudness 0..255.
    int headCell() const;
    uint8_t cell(int index) const { return cells_[index]; }

  private:
    struct State;
    State* state_ = nullptr;
    uint8_t* memory_ = nullptr;
    float sampleRate_ = 44100.0f;
    uint8_t cells_[kCells] = {};
    float cellPeak_ = 0.0f;
    bool diffusing_ = false;
};
} // namespace looper

#endif
