// The loop editor: the selected loop's waveform with its two loop points.
#pragma once

#include "Pages.h"
#include "Ui.h"

namespace looper
{
// Only the stretch between the two points plays. Nothing is cut out of the recording (the
// points are two knobs of the loop, kept with the project like the rest), so a trim can
// always be taken back.
class EditPage final : public Page
{
  public:
    void init(HomePage* home) { home_ = home; }
    const char* title() const override { return "Edit"; }
    void enter(Ui&) override { builtSerial_ = ~0u; }
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool button(Ui&, Button, bool down) override;
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
    // The left four pads pick what the encoder and a pad move, and put the points back.
    bool ownsLeft(Ui&) override { return true; }
    bool left(Ui&, int track, int column, bool down) override;
    void leftLeds(Ui&, uint8_t level[kTracks][4]) override;
    bool leftHelp(Ui&, int row, char names[4][12]) override;
    const char* pairHelp(Ui&) override { return "Two pads in a row: Start and End at once"; }

    static uint32_t point(const Ui&, int track, int which); // 0 start, 1 end, in kTrimUnits
    static void setPoint(Ui&, int track, int which, uint32_t units);

  private:
    void view(Ui&, uint32_t& start, uint32_t& span) const;
    HomePage* home_ = nullptr;
    uint8_t marker_ = 0; // which point the encoder moves: start, end, or the spot (2)
    uint8_t padsDown_[kTracks] = {};
    // The spot: a place in each loop to listen from and to overdub from, in the units the
    // loop points use. It belongs to the page; nothing plays differently because of it.
    uint32_t spot_[kTracks] = {};
    uint8_t zoom_ = 0;   // 0 the whole loop, then a quarter and a sixteenth round the point
    bool snap_ = true;   // move in sixteenths of the loop
    uint32_t builtSerial_ = ~0u, builtStart_ = ~0u, builtSpan_ = 0, builtMs_ = 0;
    int builtTrack_ = -1;
};
} // namespace looper
