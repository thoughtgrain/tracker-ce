// The looper's pages. Each owns its own keys, drawing and pad strip; App routes between them.
#ifndef LOOPER_PAGES_H_
#define LOOPER_PAGES_H_

#include "Ui.h"

namespace looper
{
void loopLeds(Ui&, uint8_t level[kTracks][8]);

// Four lanes: the loops themselves.
class HomePage final : public Page
{
  public:
    static constexpr int kLaneWidth = 680, kLaneHeight = 64, kLaneStride = kLaneWidth / 8;
    static constexpr uint32_t kLaneBytes = kLaneStride * kLaneHeight;
    static constexpr uint32_t kScratchBytes = kLaneBytes; // one lane is built at a time

    void init(uint8_t* scratch) { bits_ = scratch; }
    const char* title() const override { return "Loops"; }
    void enter(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
    // Clear is a two-press action wherever it's asked for (Delete, the screen key).
    bool clearPressed(Ui&, int track, bool all);
    void recordPressed(Ui&, int track);
    // The lanes' waveform pictures, for any page that draws them. refreshLanes() rebuilds at
    // most one a frame; drawLane() draws a track's picture in the current colour.
    void refreshLanes(Ui&);
    // In the bars style `bars` is how many to draw (kBars or a whole fraction of it).
    bool drawLane(Ui&, int track, int x, int y, int bars = kBars);
    static bool barsStyle(const Ui& ui) { return ui.globals[kLaneStyle] == 0; }
    static constexpr int kBars = 64; // eight to a step
    static void measureBars(const Engine&,
                            int track,
                            uint32_t start,
                            uint32_t frames,
                            uint32_t length,
                            uint8_t* out);
    // Flips a track's tape direction, keeping its speed.
    static void reversePressed(Ui&, int track);
    static constexpr int kWaveX = 112;

  private:
    void buildLane(Ui&, int track);
    bool buildLaneFromSamples(Ui&, int track, uint32_t length, uint32_t frames);
    uint32_t span(Ui&, int track) const;

    void buildBars(Ui&, int track, uint32_t length, uint32_t frames);
    uint8_t bars_[kTracks][kBars] = {}; // half heights in pixels
    int style_ = -1;
    uint8_t* bits_ = nullptr;
    uint32_t serial_[kTracks] = { ~0u, ~0u, ~0u, ~0u };
    uint32_t span_[kTracks] = {};
    uint32_t builtMs_[kTracks] = {};
    bool tempoFocus_ = false;
    int clearArmed_ = -1; // track, or kTracks for all
    uint32_t clearArmedMs_ = 0;
    uint32_t tapMs_[4] = {};
    int taps_ = 0;
};

// A device of the chain, for all four tracks at once: rows are tracks, columns parameters.
class ChainPage final : public Page
{
  public:
    const char* title() const override { return kDeviceNames[device_]; }
    void show(Device device) { device_ = device; }
    Device device() const { return device_; }
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    int columns(Param out[8]) const;
    Param selected() const;
    Device device_ = kDevTape;
    uint8_t column_[kDeviceCount] = {};
};

// A row of settings shared by all tracks, one per screen key.
class SettingsPage final : public Page
{
  public:
    SettingsPage(const char* title, const Global* ids, int count) : title_(title), ids_(ids), count_(count) {}
    const char* title() const override { return title_; }
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    const char* title_;
    const Global* ids_;
    int count_;
    int column_ = 0;
};

} // namespace looper

#endif
