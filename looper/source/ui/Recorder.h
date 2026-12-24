// Recording what comes out: the master output to a WAV file on the card.
#pragma once

#include "Ui.h"

class FileSystem;

namespace looper
{
// The audio interrupt copies each block it has just made into a ring in the loop memory
// (Engine::capture*), and this takes it from there to /Loopsie/Recordings in the main loop,
// which is the only place the card may be touched. It records what you hear: every loop,
// effect and the input if it's monitored, after the master level.
class Recorder
{
  public:
    static constexpr uint32_t kWorkFrames = 4096;
    static constexpr uint32_t kWorkBytes = kWorkFrames * 4;
    // `work`: kWorkBytes, 4-byte aligned (the card is much slower into anything else).
    void init(Ui* ui, FileSystem* fs, int16_t* work);
    void toggle();
    // Closes the file properly. Safe to call when nothing is recording.
    void stop();
    // Main loop, every pass.
    void update();

    bool on() const { return file_ != nullptr; }
    uint32_t seconds() const { return frames_ / 44100; }
    const char* name() const { return name_; }

  private:
    bool header(uint32_t frames);
    Ui* ui_ = nullptr;
    FileSystem* fs_ = nullptr;
    int16_t* work_ = nullptr;
    void* file_ = nullptr;
    uint32_t frames_ = 0;
    int next_ = 1;
    char name_[24] = {};
};
} // namespace looper
