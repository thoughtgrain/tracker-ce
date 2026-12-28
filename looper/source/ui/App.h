// The looper's main loop: takes what the panel reports, routes it to the page on screen,
// draws the frame and drives the pad lights.
//
// What's the same on every page lives here and nowhere else: the left four pads of each row
// (record, play, mute, undo), the track arrows, Rec, Play, Delete and the page keys. A page
// only ever owns the screen keys, the encoder, Left/Right and the right eight pads.
#ifndef LOOPER_APP_H_
#define LOOPER_APP_H_

#include "BrowserPage.h"
#include "CardReels.h"
#include "CardSource.h"
#include "EditPage.h"
#include "ImportPage.h"
#include "MachineSettings.h"
#include "MidiLink.h"
#include "NamePage.h"
#include "Pages.h"
#include "Project.h"
#include "Recorder.h"
#include "SongPage.h"
#include "StepPages.h"
#include "SystemPages.h"
#include "TemplatePage.h"

#include <atomic>

namespace looper
{
class App
{
  public:
    App();
    // `memory` is the loop RAM: 4-byte aligned, never freed.
    void init(Platform* platform, uint8_t* memory, uint32_t bytes);
    // How this build measures the processor's RAM, if it can. Set before init.
    void setRamProbe(bool (*probe)(Ui::Ram&)) { ui_.ram = probe; }
    void update();

    // Audio interrupt. The block is timed so the System page can say how much of the
    // processor the looper is using: on the original Tracker that's the limit that matters.
    void render(const int16_t* input, int16_t* left, int16_t* right);

    // From the platform's switch and encoder callbacks.
    enum EventKind : uint8_t
    {
        kButtonDown,
        kButtonUp,
        kPadDown,
        kPadUp
    };
    void event(EventKind kind, uint8_t index);
    void turned(int steps) { encoder_.fetch_add(steps, std::memory_order_relaxed); }

  private:
    void show(Page* page);
    void handleButton(Button button, bool down);
    void handlePad(int pad, bool down);
    void updateInput();
    void drawFrame();
    void drawTopBar();
    void drawLabels();
    void drawPadLegend();
    void updateLeds();

    Engine engine_;
    Gfx gfx_;
    Ui ui_;
    Project project_;
    Pager pager_;
    CardReels reels_;
    LoadLog log_;

    HomePage home_;
    ChainPage chain_;
    SettingsPage input_;
    MasterPage master_;
    SettingsPage sync_;
    MachineSettings machine_;
    UsbPage usb_;
    bool usbOn_ = false; // the card is with a computer: nothing here may touch it
    void usbStart();
    void usbEnd();
    MidiLink midi_;
    FilePage file_;
    BrowserPage browser_;
    CardSource sampleCard_;
    SampleFile sample_;
    SystemPage system_;
    StepsPage steps_;
    uint32_t audioSum_ = 0;
    uint8_t shedHold_ = 0, easeHold_ = 0; // blocks counted by the load guard in render()
    ScenePage scenes_;
    PerformPage perform_;
    FocusPage focus_;
    EditPage edit_;
    TemplatePage templates_;
    ImportPage import_;
    NamePage name_;
    bool legendOff_ = false; // Shift was used with a control in this hold
    // Pattern held: the pads pick each loop's pattern, from any page. A tap (no pad in the
    // hold) is still the Loops page. `patternBack_` is the pattern each loop was on before
    // the last pick, which the same pad again goes back to.
    bool patternHeld_ = false, patternUsed_ = false;
    uint32_t patternMs_ = 0;
    uint8_t patternBack_[kTracks] = {};
    void pickPattern(int track, int pattern);
    uint8_t patternPads_[kTracks] = {}; // the pattern pads down in each row while it's held
    // A bounce in one press: Shift + a row's Rec pad on an empty loop records the other
    // loops into it for as long as the longest of them. `bounceFrom_` is what the loop's
    // Rec from was, plus one, to put back when the take has closed; 0 when none is going.
    void bounce(int track);
    uint8_t bounceFrom_[kTracks] = {};
    SongPage song_;
    Recorder recorder_;
    UserPresets userPresets_;
    Page* nameFrom_ = nullptr;
    Page* page_ = nullptr;

    // Panel events wait here for the main loop. One writer at a time: the platform reports
    // switches from its own update, never from two places at once.
    static constexpr uint32_t kEvents = 32;
    std::atomic<uint16_t> events_[kEvents];
    std::atomic<uint32_t> eventWrite_{ 0 };
    uint32_t eventRead_ = 0;
    std::atomic<int> encoder_{ 0 };

    bool radioOn_ = false;
    int region_ = -1; // the region the tuner was last given
    static void powerButton(int down);
    uint32_t powerHeldMs_ = 0;     // when the power button went down, 0 while it is up
    uint32_t powerOffMs_ = 0;      // the pads are out and the power follows; 0 = not switching off
    int codecLevel_ = 0;           // the codec input gain step last set, 0..15
    int tuned_ = -1, wanted_ = -1; // the station the radio is on, and the one last asked for
    int tuneTries_ = 0;            // failed tunes of the station asked for; it stops at three
    uint32_t wantedMs_ = 0;

    uint8_t ledShadow_[kPads];
    uint32_t ledsAtMs_ = 0;
    uint32_t frameAtMs_ = 0;
};

} // namespace looper

#endif
