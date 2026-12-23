// Typing a name on the pads: a project, a loop, an effect preset.
#pragma once

#include "Ui.h"

namespace looper
{
// The grid is the keyboard, four rows of twelve, drawn on screen as it lies under the hands
// the way the tracker firmware does it. The name is typed straight into the buffer it was
// given a copy of, and only OK writes it back.
class NamePage final : public Page
{
  public:
    // `target` holds the name now and gets the new one (room for `most` letters and a 0).
    void begin(const char* title, char* target, int most);
    const char* title() const override { return title_; }
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool pad(Ui&, int row, int column, bool down) override;
    bool padLeds(Ui&, uint8_t level[kTracks][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t[kTracks][8]) override {}

  private:
    void type(char letter);
    void rub();
    void done(Ui&, bool keep);
    char title_[24] = "Name";
    char text_[20] = "";
    char* target_ = nullptr;
    int most_ = 12;
    bool small_ = false; // lower case
    int8_t pressed_ = -1;
};
} // namespace looper
