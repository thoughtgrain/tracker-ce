// Every knob a track has, in one table. The engine reads the values, the pages draw the
// names and the pads step through them, so a parameter is added here and nowhere else.
//
// Values are 0..max integers (mostly 0..100, the way the Tracker shows them). The ids are
// stored in project files: add new ones at the end of their group's range, never reorder.
#ifndef LOOPER_PARAMS_H_
#define LOOPER_PARAMS_H_

#include <cstdint>

namespace looper
{
// A track's chain, in signal order. Mix comes last and Motion modulates the others.
enum Device : uint8_t
{
    kDevTape,
    kDevGrain,
    kDevFilter,
    kDevColor,
    kDevEcho,
    kDevMotion,
    kDevMix,
    kDeviceCount
};

enum Param : uint8_t
{
    kTapeSpeed, // 0..160: -2x .. +2x in steps of 0.025; 80 = stopped, 120 = as recorded
    kTapeSlice, // 0 off, 1..5: repeat 1/2, 1/4, 1/8, 1/16, 1/32 of the loop
    kTapeWow,   // tape wobble depth
    kGrainMix,  // 0 = the tape alone, 100 = grains alone
    kGrainSize, // 20..400 ms
    kGrainDensity,
    kGrainSpread, // how far from the playhead grains start
    kGrainPitch,  // 0..48: -24..+24 semitones
    kFilterCutoff,
    kFilterReso,
    kFilterMode, // 0 low-pass, 1 band-pass, 2 high-pass
    kColorDrive,
    kColorCrush,
    kColorTilt, // 50 = flat; below darker, above brighter
    kEchoMix,
    kEchoTime, // 0..7: 1/16, 1/8, 3/16, 1/4, 3/8, 1/2, 3/4, 1 bar
    kEchoFeedback,
    kEchoTone,
    kMotionRate,
    kMotionDepth,
    kMotionShape,  // 0 sine, 1 triangle, 2 steps (random), 3 drift (smoothed random)
    kMotionTarget, // 0 off, then kMotionTargets[]
    kLevel,
    kPan, // 50 = centre
    kSpaceSend,
    kTapeDirection, // Direction below: which way the loop runs against the bar clock
    kTapeLive,      // 1 = with no loop on it, the track plays the input through its chain
    kParamCount
};

struct ParamInfo
{
    const char* name;
    Device device;
    uint8_t def;
    uint8_t max;
};

// Which way a loop runs. Stored in project files: add at the end.
enum Direction : uint8_t
{
    kDirForward,
    kDirReverse,
    kDirPingPong, // forwards, then back the way it came
    kDirRandom,   // every step of the bar plays a step of the loop picked at random
    kDirectionCount
};

// What Motion can move. Index 0 is "off".
constexpr Param kMotionTargets[] = { kParamCount, kFilterCutoff, kTapeSpeed, kGrainSpread,
                                     kGrainPitch, kPan,          kEchoMix,   kLevel,
                                     kColorCrush, kGrainSize };
constexpr int kMotionTargetCount = sizeof(kMotionTargets) / sizeof(kMotionTargets[0]);

constexpr ParamInfo kParams[kParamCount] = {
    { "Speed", kDevTape, 120, 160 },    { "Slice", kDevTape, 0, 5 },
    { "Wow", kDevTape, 0, 100 },        { "Mix", kDevGrain, 0, 100 },
    { "Size", kDevGrain, 40, 100 },     { "Density", kDevGrain, 50, 100 },
    { "Spread", kDevGrain, 20, 100 },   { "Pitch", kDevGrain, 24, 48 },
    { "Cutoff", kDevFilter, 100, 100 }, { "Reso", kDevFilter, 0, 100 },
    { "Mode", kDevFilter, 0, 2 },       { "Drive", kDevColor, 0, 100 },
    { "Crush", kDevColor, 0, 100 },     { "Tilt", kDevColor, 50, 100 },
    { "Mix", kDevEcho, 0, 100 },        { "Time", kDevEcho, 3, 7 },
    { "Feedback", kDevEcho, 40, 100 },  { "Tone", kDevEcho, 60, 100 },
    { "Rate", kDevMotion, 30, 100 },    { "Depth", kDevMotion, 0, 100 },
    { "Shape", kDevMotion, 0, 3 },      { "Target", kDevMotion, 0, kMotionTargetCount - 1 },
    { "Level", kDevMix, 80, 100 },      { "Pan", kDevMix, 50, 100 },
    { "Space", kDevMix, 0, 100 },       { "Direction", kDevTape, 0, 3 },
    { "Source", kDevTape, 0, 1 },
};

constexpr const char* kDeviceNames[kDeviceCount] = { "Tape",  "Grain",  "Filter", "Color",
                                                     "Echo",  "Motion", "Mix" };

// Settings shared by all tracks (Engine::kSetGlobal).
enum Global : uint8_t
{
    kTempo,      // 40..240 bpm; only sets the bar while no loop exists
    kMetronome,  // 0 off, 1 on: click, a one-bar count-in and whole-bar first takes
    kClickLevel, // 0..100
    kInputGain,  // 0..100, 50 = unity
    kMonitor,    // 0 off, 1 on: the input goes to the output
    kSpaceSize,  // reverb decay
    kSpaceDamp,
    kSpaceReturn,
    kMasterLevel,
    kLatency,   // frames an overdub is placed back by (the codec's round trip)
    kLaneStyle, // how the one-loop page draws it: 0 rounded bars, 1 the waveform (not the engine's)
    kGlobalCount
};

struct GlobalInfo
{
    const char* name;
    int16_t def;
    int16_t min;
    int16_t max;
};

constexpr GlobalInfo kGlobals[kGlobalCount] = {
    { "Tempo", 120, 40, 240 }, { "Metronome", 0, 0, 1 }, { "Click", 60, 0, 100 },
    { "Input", 50, 0, 100 },   { "Monitor", 1, 0, 1 },   { "Size", 60, 0, 100 },
    { "Damp", 40, 0, 100 },    { "Return", 80, 0, 100 }, { "Master", 80, 0, 100 },
    { "Latency", 0, 0, 2000 }, { "Lanes", 1, 0, 1 },
};

// -- step locks --------------------------------------------------------------------------------
// A loop is laid out as eight steps, the same eighths the pad strip shows, and each step can
// hold what a tracker row holds: a note and two effects. They sit on top of the knobs and the
// recorded audio and only act while the bar clock is inside their step.
constexpr int kSteps = 8;

enum Lane : uint8_t
{
    kLaneNote, // 0 = empty, else 1 + (semitones + 24): the tape runs at that pitch for the step
    kLaneFx1,  // 0 = empty, else StepFx << 8 | value
    kLaneFx2,
    kLanes
};

// Stored in project files: add at the end, never reorder.
enum StepFx : uint8_t
{
    kFxNone,
    kFxReverse, // the step plays backwards
    kFxRepeat,  // value 1..4: the first 1/2, 1/4, 1/8, 1/16 of the step, repeated
    kFxCutoff,  // the rest set a knob for the length of the step, value 0..100
    kFxCrush,
    kFxDrive,
    kFxEcho,
    kFxSpace,
    kFxLevel,
    kFxCount
};

struct StepFxInfo
{
    const char* name;  // on a screen key
    const char* brief; // in a step's cell
    uint8_t def;
    uint8_t min;
    uint8_t max;
    Param param; // the knob it sets, or kParamCount for the two that move the tape
};

constexpr StepFxInfo kStepFx[kFxCount] = {
    { "", "", 0, 0, 0, kParamCount },
    { "Reverse", "Rev", 0, 0, 0, kParamCount },
    { "Repeat", "Rpt", 2, 1, 4, kParamCount },
    { "Cutoff", "Cut", 30, 0, 100, kFilterCutoff },
    { "Crush", "Crs", 60, 0, 100, kColorCrush },
    { "Drive", "Drv", 60, 0, 100, kColorDrive },
    { "Echo", "Ech", 80, 0, 100, kEchoMix },
    { "Space", "Spc", 80, 0, 100, kSpaceSend },
    { "Level", "Lvl", 0, 0, 100, kLevel },
};

constexpr int kNoteRange = 24; // semitones either way
constexpr uint16_t noteWord(int semitones)
{
    return (uint16_t)(1 + semitones + kNoteRange);
}
constexpr int noteOf(uint16_t word)
{
    return (int)word - 1 - kNoteRange;
}
constexpr uint16_t fxWord(StepFx type, int value)
{
    return (uint16_t)(type << 8 | (value & 0xFF));
}

// -- punches ----------------------------------------------------------------------------------
// What a hand can do to one loop while a pad is held: bits of a track's punch mask
// (Engine::kSetPunch). They sit on top of the knobs and the step locks and are never stored,
// so this order is free to change. Two banks of eight, a strip each: the tape, then the chain.
enum Punch : uint8_t
{
    kPunchReverse, // every step plays backwards, the steps still in order
    kPunchHalf,    // every step at half speed, an octave down
    kPunchDouble,  // every step at double speed, an octave up, running on into the next
    kPunchRepeat2, // the step under the head when it's pressed is held, and its first half,
    kPunchRepeat4, // quarter
    kPunchRepeat8, // or eighth repeats
    kPunchWow,     // the tape wobbles
    kPunchCut,     // silence, with the echo and reverb left ringing
    kPunchGrain,   // grains instead of the tape
    kPunchShimmer, // grains an octave up
    kPunchFilter,  // the filter closed
    kPunchCrush,
    kPunchDrive,
    kPunchEcho,  // into the echo
    kPunchRegen, // the echo feeding itself: it holds what's in it
    kPunchSpace, // into the reverb
    kPunchCount
};
constexpr int kPunchBank = 8;
constexpr const char* kPunchNames[kPunchCount] = { "Reverse", "Half",    "Double", "Rpt 1/2",
                                                   "Rpt 1/4", "Rpt 1/8", "Wow",    "Cut",
                                                   "Grain",   "Shimmer", "Filter", "Crush",
                                                   "Drive",   "Echo",    "Regen",  "Space" };
constexpr const char* kPunchBankNames[2] = { "Tape", "Chain" };

// The knobs a punch takes hold of, and where it puts them (0..1 of the knob's range).
struct PunchKnob
{
    Punch punch;
    Param param;
    float value;
};
constexpr PunchKnob kPunchKnobs[] = {
    { kPunchWow, kTapeWow, 0.8f },         { kPunchCut, kLevel, 0.0f },
    { kPunchGrain, kGrainMix, 1.0f },      { kPunchShimmer, kGrainMix, 1.0f },
    { kPunchShimmer, kGrainPitch, 0.75f }, { kPunchFilter, kFilterCutoff, 0.22f },
    { kPunchCrush, kColorCrush, 0.8f },    { kPunchDrive, kColorDrive, 0.85f },
    { kPunchEcho, kEchoMix, 0.85f },       { kPunchRegen, kEchoFeedback, 0.97f },
    { kPunchRegen, kEchoMix, 0.7f },       { kPunchSpace, kSpaceSend, 0.85f },
};

// -- scenes ------------------------------------------------------------------------------------
constexpr int kScenes = 8;
constexpr uint8_t kNoScene = 0xFF;

} // namespace looper

#endif
