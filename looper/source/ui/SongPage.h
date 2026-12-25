// The song: scenes in a list, each for a number of bars, played in order.
#pragma once

#include "Ui.h"

namespace looper
{
// The Tracker's Song page, with scenes where it has patterns. A row is a scene and how many
// bars it lasts; the list plays from the top and goes round. All of it runs in the main
// loop: it watches the bar go by and asks the engine for the next scene a bar ahead, which
// the engine already knows how to bring in on the bar line. Nothing is added to the audio
// interrupt.
class SongPage final : public Page
{
  public:
    const char* title() const override { return "Song"; }
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
    const char* pairHelp(Ui&) override
    {
        return "Two pads in a row: every scene from the first to the second, a row each";
    }

    // Main loop, every pass, whatever page is showing.
    void run(Ui&);
    void stop() { on_ = false; }
    bool playing() const { return on_; }

  private:
    int length(const Ui&) const;
    void start(Ui&);
    bool put(Ui&, int scene);
    uint8_t padsDown_[kTracks] = {};
    int cursor_ = 0;
    bool on_ = false;
    bool queued_ = false; // the next row's scene has been asked for
    int at_ = -1, next_ = 0;
    int barsIn_ = 0;
    uint32_t lastPosition_ = 0;
};
} // namespace looper
