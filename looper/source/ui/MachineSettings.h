#pragma once

#include "Ui.h"

class FileSystem;

namespace looper
{
// The settings that belong to this Tracker and the room it's in, not to a song: what's on the
// input, the radio's region and station, latency, MIDI, how loops are drawn (kMachineGlobals).
// They live in /Loopsie/settings.txt, so they're there at power-on and a project doesn't change
// them. Everything here runs in the main loop: it reads and writes the card.
class MachineSettings
{
  public:
    void init(FileSystem* fs) { fs_ = fs; }
    // At power-on: the file's values into the Ui and the engine. Without a file the defaults
    // stand, and nothing is written until a setting is changed.
    void load(Ui& ui);
    // Each pass: writes the file once a changed setting has rested for two seconds. `cardFree`
    // is false while a computer has the card or a save, load or import is using it.
    void update(Ui& ui, bool cardFree);

  private:
    bool save(const Ui& ui);
    FileSystem* fs_ = nullptr;
    int16_t saved_[kMachineGlobalCount] = {};
    int16_t last_[kMachineGlobalCount] = {}; // as they were last pass, to see a knob still moving
    uint32_t changedMs_ = 0;
    bool waiting_ = false;
    bool failed_ = false; // a write failed: don't retry every pass, wait for the next change
};
} // namespace looper
