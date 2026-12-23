// Loop templates: a whole four-loop setup called up in one go.
#pragma once

#include "Ui.h"

namespace looper
{
// A template sets every loop's knobs: what's in its two effect slots and how they're set,
// what an empty track plays, and its sends. It touches no audio and no loop points, so it can
// be tried over loops that are already playing.
class TemplatePage final : public Page
{
  public:
    const char* title() const override { return "Templates"; }
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    void apply(Ui&);
    int chosen_ = 0;
};
} // namespace looper
