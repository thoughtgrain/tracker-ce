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

// Perform: the strips are hands on the loops. Each row's eight pads are eight things to do
// to that loop for as long as the pad is held (Params.h, Punch); Shift + pad leaves it on.
// Left and Right swap the eight: the tape's, or the chain's.
class PerformPage final : public Page
{
  public:
    const char* title() const override { return "Perform"; }
    void leave(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool strip(Ui&, int track, int step, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    void send(Ui&, int track);
    void letGo(Ui&);
    int bank_ = 0;                   // which eight the strips are: 0 the tape, 1 the chain
    uint16_t held_[kTracks] = {};    // pads down now
    uint16_t latched_[kTracks] = {}; // left on with Shift or a screen key
};

} // namespace looper

#endif
