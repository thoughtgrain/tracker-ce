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
    Lane lane() const { return lane_; }
    // The same steps written the way a tracker writes a pattern: a row a step, a column a loop.
    void togglePattern() { pattern_ = !pattern_; }
    bool pattern() const { return pattern_; }
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
    // The left four pads: which of a step's three fields, and all eight steps at once.
    bool ownsLeft(Ui&) override { return true; }
    bool left(Ui&, int track, int column, bool down) override;
    void leftLeds(Ui&, uint8_t level[kTracks][4]) override;
    bool leftHelp(Ui&, int row, char names[4][12]) override;
    const char* pairHelp(Ui&) override
    {
        return "Two pads in a row: those steps together. Copy, then Insert, moves them";
    }

  private:
    bool hasLoop(Ui&) const;
    void drawPattern(Ui&);
    // Two pads held select the steps between them, and what's then written, turned or
    // deleted goes on every one. `step_` is the cursor and one end; `end_` is the other.
    int end_ = 0;
    int first() const { return step_ < end_ ? step_ : end_; }
    int last() const { return step_ < end_ ? end_ : step_; }
    bool chosen(int step) const { return step >= first() && step <= last(); }
    uint8_t padsDown_[kTracks] = {};
    // Steps taken with Copy, all three fields of each, for Insert to put down.
    uint16_t clip_[kSteps][kLanes] = {};
    uint8_t clipCount_ = 0;
    HomePage* home_ = nullptr;
    Lane lane_ = kLaneNote;
    // The pattern is what Note opens: it is how a tracker shows this. Shift + Note is the
    // other view, the steps as lanes along each loop's waveform.
    bool pattern_ = true;
    int step_ = 0;
    void pickPattern(Ui&, int track, int pattern);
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
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    bool encoder(Ui&, int delta) override;
    void leave(Ui&) override { down_ = 0; }

    bool button(Ui&, Button, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    int cursor_ = 0; // the scene last touched: what Delete clears
    // Two scenes held are a pair to morph between by hand: the first one held is A, the
    // second B, and the encoder is how far from A to B. The pair and the place stay after
    // the keys are let go, until a scene is launched or stored.
    uint8_t down_ = 0; // a bit a scene key (or pad) that's down
    int8_t blendA_ = -1, blendB_ = -1;
    int8_t blendAt_ = 0; // 0 = A, 100 = B
    const char* pairHelp(Ui&) override
    {
        return "Two scenes held: the encoder morphs from the first to the second";
    }
    bool blending() const
    {
        return blendA_ >= 0 && (down_ & (1 << blendA_)) != 0 && (down_ & (1 << blendB_)) != 0;
    }
    int8_t armed_ = -1; // the slot whose first store tap has been made
    uint32_t armedMs_ = 0;
};

// Perform, laid out like the Tracker's own: a column of pads is an effect, its four pads are
// four values of it, and each column is pointed at the loops it acts on. Twelve columns, so
// twelve effects under the hands at once.
class PerformPage final : public Page
{
  public:
    const char* title() const override { return "Perform"; }
    // Hands the Ui the columns' effects and loops, so a project can save and load them.
    void share(Ui& ui)
    {
        for (int c = 0; c < kColumns; c++)
            ui.performDefault[c] = choice_[c];
        ui.performChoice = choice_;
        ui.performLoops = loops_;
    }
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
    static constexpr int kColumns = 12, kCells = 4;
    // What a column is: an effect and which half of its eight values, as one number.
    static constexpr int kChoices = kPunchKindCount * 2;
    int kind(int column) const { return choice_[column] / 2; }
    int half(int column) const { return choice_[column] % 2; }
    uint8_t active(int column) const
    {
        return held_[column] != 0 ? held_[column] : latched_[column];
    }
    void sync(Ui&);
    void adopt(Ui&);
    void setChoice(Ui&, int column, int choice);
    void letGo(Ui&, bool latchedToo);

    int column_ = 0;
    uint8_t choice_[kColumns] = {
        kPunchRepeat * 2,    kPunchRepeat * 2 + 1, kPunchPitch * 2,   kPunchPitch * 2 + 1,
        kPunchFilter * 2,    kPunchFilter * 2 + 1, kPunchEcho * 2,    kPunchEcho * 2 + 1,
        kPunchSpace * 2 + 1, kPunchGrain * 2 + 1,  kPunchMod * 2 + 1, kPunchLevel * 2,
    };
    uint8_t loops_[kColumns] = { 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF };
    uint8_t held_[kColumns] = {};    // the value under a finger, 1..8, or 0
    uint8_t latched_[kColumns] = {}; // the value left on
    uint32_t order_[kColumns] = {};  // when the column's value was last set: the latest wins
    uint32_t clock_ = 0;
    bool latch_ = false; // pads stay on until pressed again, as on the Tracker
    uint8_t sent_[kTracks][kPunchKindCount] = {};
    uint32_t seen_ = 0; // the punch and layout serials last taken in (adopt)
};

} // namespace looper

#endif
