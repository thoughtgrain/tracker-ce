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

} // namespace looper

#endif
