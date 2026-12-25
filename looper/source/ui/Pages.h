// The looper's pages. Each owns its own keys, drawing and pad strip; App routes between them.
#ifndef LOOPER_PAGES_H_
#define LOOPER_PAGES_H_

#include "Ui.h"

namespace looper
{
void loopLeds(Ui&, uint8_t level[kTracks][8]);
// The loop's two points (the Edit page's Start and End), in kTrimUnits. Whichever is set
// first, the stretch between them is never empty on the way.
void setTrim(Ui&, int track, uint32_t from, uint32_t to);
uint32_t trimPoint(const Ui&, int track, int which); // 0 start, 1 end

// Four lanes: the loops themselves.
class HomePage final : public Page
{
  public:
    static constexpr int kLaneWidth = 680, kLaneHeight = 64, kLaneStride = kLaneWidth / 8;
    static constexpr uint32_t kLaneBytes = kLaneStride * kLaneHeight;
    static constexpr uint32_t kScratchBytes = kLaneBytes; // one waveform picture at a time

    void init(uint8_t* scratch) { bits_ = scratch; }
    const char* title() const override { return "Loops"; }
    // Two pads of a row held: the loop plays the span between them. These are what it was
    // playing before, to go back to: `back_` when a held span is let go, `before_` when a
    // kept one is.
    struct Span
    {
        uint32_t from = 0, to = kTrimUnits;
    };
    void enter(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
    const char* pairHelp(Ui&) override
    {
        return "Two pads in a row: play just that span. With Shift it stays";
    }
    // Clear is a two-press action wherever it's asked for (Delete, the screen key).
    bool clearPressed(Ui&, int track, bool all);
    void recordPressed(Ui&, int track);
    // Steps through a track's directions: forwards, reverse, ping-pong, random.
    static void directionPressed(Ui&, int track);
    // Turns a track with no loop into a live one (the input through its chain) and back.
    static void livePressed(Ui&, int track);
    static constexpr int kWaveX = 112;
    static constexpr int kBars = 64; // eight to a step
    // The same heights as one line: the loop's outline above the middle and its mirror
    // below, the way the Motion page draws a shape. `bars` is kBars heights of `full` at most.
    static void
    drawOutline(Gfx&, int x, int middle, int width, int half, int full, const uint8_t* bars);

    // Two pictures of any stretch of a loop, for the one-loop page. measureBars gives kBars
    // heights (0 .. kLaneHeight / 2 - 1); measureWave fills a kLaneWidth x kLaneHeight one-bit
    // bitmap with the waveform, lowest to highest sample per column.
    static void measureBars(const Engine&,
                            int track,
                            uint32_t start,
                            uint32_t frames,
                            uint32_t length,
                            uint8_t* out);
    static void measureWave(const Engine&,
                            int track,
                            uint32_t start,
                            uint32_t frames,
                            uint32_t length,
                            uint8_t* bits);
    uint8_t* scratch() const { return bits_; }

  private:
    uint8_t padsDown_[kTracks] = {};
    bool spanHeld_[kTracks] = {}, spanKept_[kTracks] = {}, haveBefore_[kTracks] = {};
    Span back_[kTracks], before_[kTracks];
    uint32_t span(Ui&, int track) const;
    void refreshBars(Ui&);

    uint8_t bars_[kTracks][kBars] = {}; // half heights in pixels
    uint32_t serial_[kTracks] = { ~0u, ~0u, ~0u, ~0u };
    uint32_t span_[kTracks] = {};
    uint32_t builtMs_[kTracks] = {};
    uint8_t style_ = 0xFF;              // the lane style the rows were last measured for
    uint8_t live_[kTracks][kBars] = {}; // a live track's last few seconds of level
    uint32_t liveMs_ = 0;

    uint8_t* bits_ = nullptr;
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
    const char* title() const override
    {
        return fx_ < 0 ? kDeviceNames[device_] : (fx_ == 0 ? "FX 1" : "FX 2");
    }
    void show(Device device)
    {
        device_ = device;
        fx_ = -1;
        held_ = -1;
    }
    // One of the loop's two effect slots: its first column chooses the effect, the rest are
    // that effect's knobs. Asked for again, an effect with a second page turns to it.
    void showFx(Ui& ui, int slot, bool again)
    {
        second_ = again && fx_ == slot ? !second_ : false;
        fx_ = (int8_t)slot;
        held_ = -1;
        followFx(ui);
    }
    Device device() const { return device_; }
    static bool fxOwns(uint8_t kind, int param);
    bool onFx() const { return fx_ >= 0; }
    void attach(HomePage* home) { home_ = home; }
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    bool values(Ui&, char text[8][14]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
    // The whole row is the knob here: twelve places, low to high.
    bool ownsLeft(Ui&) override { return true; }
    bool left(Ui&, int track, int column, bool down) override;
    void leftLeds(Ui&, uint8_t level[kTracks][4]) override;
    bool leftHelp(Ui&, int row, char names[4][12]) override;
    const char* pairHelp(Ui&) override;

  private:
    bool place(Ui&, int track, int at, bool down); // a pad of the row, 0..11
    void placeLeds(Ui&, uint8_t level[kTracks][12]);
    static int placeValue(Param id, int at);
    uint16_t placesDown_[kTracks] = {};
    int columns(Param out[8]) const;
    Param selected() const;
    void followFx(Ui&);
    // The effect slot on show, or -1 for a device of the chain; and its second page.
    int8_t fx_ = -1;
    bool second_ = false;
    uint8_t kind_ = kFxOff; // what that slot holds on the selected loop
    // The Grain pages' pad mode: the pads hold each loop's grains to an eighth of it.
    bool pinMode_ = false;
    int8_t pinned_[kTracks] = { -1, -1, -1, -1 };
    bool pinLatched_[kTracks] = {};
    bool frozen_[kTracks] = {};
    static Device fxDevice(uint8_t kind);
    void applyPreset(Ui&, int track, int preset);
    // Your own presets: Shift + a pad loads one, or saves the loop's settings into an empty
    // slot and asks for its name. Shift + Delete empties the one last touched.
    void userPreset(Ui&, int track, int slot);
    bool deleteUserPreset(Ui&, Button, bool down);
    int8_t userSlot_ = -1;
    bool naming_ = false;
    static int fxKnobs(uint8_t kind);
    void drawMotion(Ui&, int top, int height);
    void drawLinks(Ui&, int top, int height);
    void drawGrains(Ui&, int top, int height);
    // The loop's own waveform across the picture, as the Loops page draws it.
    void drawWave(Ui&, int top, int height, uint32_t colour);
    void drawShape(Ui&, int top, int height);
    void drawRing(Ui&, int top, int height);
    void drawChorus(Ui&, int top, int height);
    void drawRoute(Ui&, int top, int height);
    HomePage* home_ = nullptr;
    int8_t waveTrack_ = -1;
    uint32_t waveSerial_ = 0, waveLength_ = 0, waveMs_ = 0;
    void drawFilter(Ui&, int top, int height);
    void drawTremolo(Ui&, int top, int height);
    // The Motion page's picture of the shapes that don't repeat: the wave, a sample a frame.
    static constexpr int kTrace = 172;
    int8_t trace_[kTrace] = {};
    int traceAt_ = 0, traceTrack_ = -1, traceShape_ = -1;
    // Whether the loop on show has Motion on Follow: its Follows knob is only there then.
    bool follow_ = false;
    // The Motion page's first column isn't a knob: it's the list of the loop's modulators.
    static constexpr Param kSlotColumn = kParamCount;
    // The modulator on show on the Motion page, and the one a held knob's key links.
    uint8_t slot_ = 0;
    // The screen key being held, or -1: turning the encoder while one is held sets how far
    // the modulator moves that knob instead of turning the knob.
    int8_t held_ = -1;
    // The modulator page's two keys for what the modulator moves: 0 neither has the encoder,
    // 1 the list of knobs does, 2 the depth on the knob under the cursor does.
    int8_t link_ = 0;
    uint8_t target_ = 0;
    int targets(Ui&, Param* out) const;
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
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    bool values(Ui&, char text[8][14]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    const char* title_;
    const Global* ids_;
    int count_;
    int column_ = 0;
};

// The Master key's pages: what the four loops share. The echo, the reverb, and the Mod send's
// effect (one of the Mod module's seven, or Clouds). Each has a picture of what it does
// across the top and the master level on the last key, in the same place on all of them.
class MasterPage final : public Page
{
  public:
    enum View : uint8_t
    {
        kEcho,
        kSpace,
        kMod,
        kMore, // Clouds' second page
        kViewCount
    };
    const char* title() const override;
    void show(View view) { view_ = view; }
    // Master pressed again: the next of the pages.
    void next(Ui&);
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    bool values(Ui&, char text[8][14]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    void ids(Ui&, Global out[8]) const;
    void drawEcho(Ui&, int top, int height);
    void drawSpace(Ui&, int top, int height);
    void drawMod(Ui&, int top, int height);
    void drawClouds(Ui&, int top, int height);
    View view_ = kEcho;
    uint8_t column_[kViewCount] = {};
};

} // namespace looper

#endif
