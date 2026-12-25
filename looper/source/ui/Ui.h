// What every page shares: the engine, the drawing layer, which track is selected, and the
// rules of a page.
//
// A page never reads a parameter back from the engine to edit it. The engine only applies a
// change at its next audio block, so the value it shows right after a post is the old one.
// The copies kept here are what the knobs edit; the engine is told, never asked.
#ifndef LOOPER_UI_H_
#define LOOPER_UI_H_

#include "Gfx.h"
#include "engine/Engine.h"

class Platform;

#include "UserPresets.h"

namespace looper
{
// The panel, numbered as the platform reports it.
enum Button : uint8_t
{
    kKey1 = 0, // the eight keys under the screen are 0..7
    kKey8 = 7,
    kBtnParams = 8,
    kBtnPerform,
    kBtnFile,
    kBtnConfig,
    kBtnMaster,
    kBtnSampleLoad,
    kBtnSamplePlay,
    kBtnSampleEdit,
    kBtnSampleRec,
    kBtnSong,
    kBtnNote,
    kBtnInstr,
    // The third and fourth keys of that row. The tracker firmware numbers them the other way
    // round (its FX1 is the fourth); on the panel the third is printed FX1, and here a key
    // does what's printed on it.
    kBtnFx1,
    kBtnFx2,
    kBtnPattern,
    kBtnPlay,
    kBtnCopy,
    kBtnInsert,
    kBtnUp,
    kBtnDelete,
    kBtnRec,
    kBtnShift,
    kBtnLeft,
    kBtnDown,
    kBtnRight,
    kButtonCount
};

constexpr int kPadColumns = 12;
constexpr int kPadRows = 4;
constexpr int kPads = kPadColumns * kPadRows;

// Pad brightness is the only thing a pad can say, so each level means one thing everywhere.
namespace led
{
constexpr uint8_t kOff = 0;
constexpr uint8_t kDim = 3;     // "there is something here"
constexpr uint8_t kLit = 12;    // "this is on"
constexpr uint8_t kBright = 31; // "this is happening now"
} // namespace led

struct Ui
{
    Engine* engine = nullptr;
    Gfx* gfx = nullptr;
    Platform* platform = nullptr;
    int track = 0;
    // Names. A project's is saved with it; a loop's too. Empty is unnamed.
    static constexpr int kProjectName = 14, kLoopName = 10;
    char projectName[kProjectName + 1] = "";
    char loopName[kTracks][kLoopName + 1] = {};
    // Asking for the keyboard: set these and go = kGoName. `named` is set when OK is pressed.
    const char* nameTitle = "Name";
    char* nameTarget = nullptr;
    int nameMost = 12;
    bool named = false;
    void askName(const char* title, char* target, int most)
    {
        nameTitle = title;
        nameTarget = target;
        nameMost = most;
        named = false;
        go = kGoName;
    }
    // The song: rows of a scene (1..8, 0 ends the list) and how many bars it plays for.
    static constexpr int kSongRows = 16;
    uint8_t song[kSongRows] = {};
    uint8_t songBars[kSongRows] = {};
    // A scene was launched by hand (a pad, a MIDI program change): the song gives way.
    volatile bool sceneByHand = false;
    UserPresets* userPresets = nullptr;
    // The Perform page's layout, for the project file: which effect each of its twelve columns
    // has (a PunchKind and which half of its values, as kind * 2 + half) and the loops it is
    // pointed at (a bit a loop). They are the page's own; whoever changes them from outside
    // adds one to performSerial so the page looks again.
    static constexpr int kPerformColumns = 12;
    uint8_t* performChoice = nullptr;
    uint8_t* performLoops = nullptr;
    uint8_t performDefault[kPerformColumns] = {};
    uint32_t performSerial = 0;
    void resetPerformLayout()
    {
        if (performChoice == nullptr || performLoops == nullptr)
            return;
        for (int c = 0; c < kPerformColumns; c++)
        {
            performChoice[c] = performDefault[c];
            performLoops[c] = 0xF;
        }
        performSerial++;
    }
    bool shift = false;
    uint32_t shiftMs = 0; // when Shift went down
    uint32_t nowMs = 0;

    uint8_t params[kTracks][kParamCount];
    // The modulators' links: how far modulator m of a loop moves each knob, -100..100.
    int8_t mods[kTracks][kModSlots][kParamCount] = {};
    int16_t globals[kGlobalCount];
    uint16_t steps[kTracks][kSteps][kLanes]; // step locks, as words (Params.h)
    uint32_t settingsSerial = 0;

    // How long the audio interrupt spent on a block, in microseconds: an average, and the
    // worst since the System page last looked. Written in the interrupt.
    std::atomic<uint32_t> audioUs{ 0 };
    std::atomic<uint32_t> audioPeakUs{ 0 };
    // For the load log: the worst block since its last row, how many blocks have run, and how
    // many of them took longer than a block lasts (each of those is a dropout).
    std::atomic<uint32_t> audioLogPeakUs{ 0 };
    std::atomic<uint32_t> audioBlocks{ 0 };
    std::atomic<uint32_t> audioOver{ 0 };

    // The processor's own RAM, in bytes, where the build can measure it (the device can, the
    // simulator can't). `total` is what the heap and the stack share; `gap` is what lies
    // between them now; `untouched` is what neither has written since start-up, which is the
    // real margin.
    struct Ram
    {
        uint32_t total = 0, heap = 0, gap = 0, untouched = 0;
    };
    bool (*ram)(Ram&) = nullptr;

    // Tracks in use (the Loops setting): rows past this are switched off.
    int trackCount() const
    {
        const int count = globals[kTrackCount];
        return count < 1 ? 1 : (count > kTracks ? kTracks : count);
    }

    char hint[64] = "";
    uint32_t hintUntilMs = 0;

    void reset();
    void setParam(int track, Param id, int value);
    void setMod(int track, int slot, Param id, int depth);
    int modLinks(int track) const; // how many knobs of a loop have a modulator on them
    void setGlobal(Global id, int value);
    void setStep(int track, int step, int lane, int word);
    bool anyLock(int track, int step) const
    {
        return (steps[track][step][0] | steps[track][step][1] | steps[track][step][2]) != 0;
    }
    // The engine changed knobs and locks itself (a scene, a cleared track): take its values.
    void pull();
    // One line across the bottom of the screen for a second and a half: what a key did, or
    // why it did nothing.
    void say(const char* text);
    // The selected loop on its own, or everything back if it already is. Done by muting, so
    // the pads' mute lights show what it did and a mute undoes it.
    void solo();
    // A page asking for another one to be shown; the panel does it on its next pass.
    enum Go : uint8_t
    {
        kGoNowhere,
        kGoMidi,
        kGoInput,
        kGoSamples,
        kGoUsb,
        kGoUsbEnd,
        kGoTemplates,
        kGoFile,
        kGoScenes,
        kGoName, // the keyboard, on what nameTitle, nameTarget and nameMost say
        kGoBack, // from the keyboard, to the page that asked
        kGoHome  // the Loops page
    };
    Go go = kGoNowhere;
    bool blink(uint32_t periodMs) const { return (nowMs % periodMs) < periodMs / 2; }
};

// Writes the value the way the panel shows it ("1/8", "+7 st", "LP", "64").
void formatParam(Param id, int value, char* out, int size);
void formatGlobal(Global id, int value, char* out, int size);
// Which devices of a chain are doing something, in the order T G F C E M.
void chainActivity(const uint8_t* params, bool active[6]);
// A step lock the way its cell shows it ("+7", "Rev", "Cut 30"); empty gives "".
void formatStep(int lane, int word, char* out, int size);

class Page
{
  public:
    virtual ~Page() = default;
    virtual const char* title() const = 0;
    virtual void enter(Ui&) {}
    virtual void leave(Ui&) {} // another page is about to be shown
    // Each returns true if the control did something. False makes the app say so on screen:
    // no control is ever silently dead.
    virtual bool key(Ui&, int index, bool down) = 0; // the eight screen keys, 0..7
    virtual bool button(Ui&, Button, bool) { return false; }
    virtual bool encoder(Ui&, int) { return false; }
    // The right-hand eight pads of each row: that track's strip. (The left four are record,
    // play, mute and undo on the pages the loops are played from; the app handles those.)
    virtual bool strip(Ui&, int, int, bool) { return false; } // track, step 0..7, down
    // A page for editing rather than playing has the left four pads of each row as well:
    // four pads that only ever said Rec, Play, Mute, Undo were a third of the grid spent on
    // what the Rec and Play buttons already do for the selected loop. Mute stays on Shift +
    // the row's first pad; the app does that.
    virtual bool ownsLeft(Ui&) { return false; }
    virtual bool left(Ui&, int, int, bool) { return false; } // track, column 0..3, down
    virtual void leftLeds(Ui&, uint8_t[kTracks][4]) {}
    virtual bool leftHelp(Ui&, int /*row*/, char /*names*/[4][12]) { return false; }
    // What two pads held in one row do here, for the legend. One pad is a point and two are
    // a span on every page that has a use for a span.
    virtual const char* pairHelp(Ui&) { return nullptr; }
    // A page that wants the whole grid, the left four pads of each row included, takes the
    // pad here and lights it in padLeds (twelve levels a row). Perform does: its rows aren't
    // tracks.
    virtual bool pad(Ui&, int, int, bool) { return false; } // row, column 0..11, down
    virtual bool padLeds(Ui&, uint8_t[kTracks][12]) { return false; }
    virtual void draw(Ui&) = 0;                              // between y = 28 and y = 440
    // Text over each screen key ("" for none). `lit` marks keys that show a state as on.
    virtual void labels(Ui&, char text[8][14], bool lit[8]) = 0;
    // A page laid out as a Tracker parameter page returns true and fills in what each key's
    // parameter is set to. The footer then grows to the Tracker's two lines, name over
    // value, and the page draws no lower than y = 424.
    virtual bool values(Ui&, char[8][14]) { return false; }
    virtual void leds(Ui&, uint8_t level[kTracks][8]) = 0;
    // What pads 5-12 of a row do on this page right now, for the legend Shift brings up:
    // a line saying what they are and a word for each. `shifted` asks for what they do
    // with Shift held. False if they do nothing special that way.
    virtual bool padHelp(Ui&,
                         int /*row*/,
                         bool /*shifted*/,
                         char /*what*/[48],
                         char /*names*/[8][12])
    {
        return false;
    }
};

} // namespace looper

#endif
