// The two pages that treat a loop the way a tracker treats a pattern.
//
// StepsPage is the Note, FX 1 and FX 2 keys: a loop is eight steps, and a step holds a note
// and two effects that act only while the loop is passing through it. ScenePage is the Song
// key: eight snapshots of everything but the audio, launched on the bar line.
#ifndef LOOPER_STEP_PAGES_H_
#define LOOPER_STEP_PAGES_H_

#include "Pages.h"

namespace looper
{
class StepsPage final : public Page
{
  public:
    void init(HomePage* home) { home_ = home; }
    const char* title() const override;
    void show(Lane lane) { lane_ = lane; }
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    bool hasLoop(Ui&) const;
    HomePage* home_ = nullptr;
    Lane lane_ = kLaneNote;
    int step_ = 0;
};

// One loop, large: the selected track on its own, with its steps written out underneath and a
// zoom that measures the audio it shows. Selecting another track (a pad, Up / Down) moves the
// focus with it.
class FocusPage final : public Page
{
  public:
    void init(HomePage* home) { home_ = home; }
    const char* title() const override { return "Loop"; }
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    HomePage* home_ = nullptr;
    bool speedFocus_ = false;
    int zoom_ = 0; // the window is 1 / (1 << zoom_) of the loop
    uint8_t bars_[HomePage::kBars] = {};
    uint32_t builtSerial_ = ~0u, builtStart_ = ~0u, builtFrames_ = 0, builtMs_ = 0;
    int builtTrack_ = -1;
    bool builtWave_ = false;
};

class ScenePage final : public Page
{
  public:
    const char* title() const override { return "Scenes"; }
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    int cursor_ = 0; // the scene last touched: what Delete clears
};

// Perform, laid out like the Tracker's own but turned on its side: a row is an effect, its
// eight right-hand pads are eight values of it, and its four left-hand pads are the loops it
// acts on. Two rows can work two loops each and leave the others alone.
class PerformPage final : public Page
{
  public:
    const char* title() const override { return "Perform"; }
    void leave(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool pad(Ui&, int row, int column, bool down) override;
    bool padLeds(Ui&, uint8_t level[kTracks][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t[kTracks][8]) override {}

  private:
    static constexpr int kRows = 4;
    uint8_t active(int row) const { return held_[row] != 0 ? held_[row] : latched_[row]; }
    void sync(Ui&);
    void setKind(Ui&, int row, int kind);
    void letGo(Ui&, bool latchedToo);

    int row_ = 0;
    uint8_t kind_[kRows] = { kPunchRepeat, kPunchPitch, kPunchFilter, kPunchEcho };
    uint8_t loops_[kRows] = { 0xF, 0xF, 0xF, 0xF }; // a bit per loop the row acts on
    uint8_t held_[kRows] = {};                      // the cell under a finger, 1..8, or 0
    uint8_t latched_[kRows] = {};                   // the cell left on
    uint32_t order_[kRows] = {}; // when the row's value was last set: the latest wins
    uint32_t clock_ = 0;
    bool latch_ = false; // pads stay on until pressed again, as on the Tracker
    uint8_t sent_[kTracks][kPunchKindCount] = {};
};

} // namespace looper

#endif
