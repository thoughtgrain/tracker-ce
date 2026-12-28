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
    kDevFilter2, // the filter's second page; added last so the numbers above stay put
    kDevGrain2,
    kDevNone, // an effect slot with nothing in it
    kDevLofi,
    kDevTrem,
    kDevChorus,
    kDevFold,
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
    kEchoMix,   // the loop's send to the shared echo (it was a mix when each loop had its own)
    kEchoTime,  // 0..7: 1/16, 1/8, 3/16, 1/4, 3/8, 1/2, 3/4, 1 bar
    kEchoFeedback,
    kEchoTone,
    kMotionRate,
    kMotionDepth,  // not read any more: a project from before the four modulators carries it
    kMotionShape,  // 0 sine, 1 triangle, 2 steps (random), 3 drift (smoothed random), 4 square,
                   // 5 ramp, 6 follow (the loop's own loudness)
    kMotionTarget, // 0 off, then kMotionTargets[]
    kLevel,
    kPan, // 50 = centre
    kSpaceSend,
    kTapeDirection, // Direction below: which way the loop runs against the bar clock
    kTapeLive,      // with no loop on it the track plays something else through its effects:
                    // 1 the input, 2 the other loops, 3 both
    kModSend,       // into the shared modulation effect (chorus, flanger, phaser...)
    kRecordFrom,    // RecordFrom below: what a take or an overdub on this track records
    kFilterRing,    // 0 = the filter alone, 100 = the bank of tuned resonators alone
    kFilterDecay,   // how long the resonators ring: 30 ms .. 4 s
    kFilterPitch,   // 0..48: the bank's root, -24..+24 semitones from C2
    kFilterScale,   // RingScale below: how the eight resonators are tuned above the root
    kFilterSlope, // 50 = the Mode as it is; below morphs towards low-pass, above towards high-pass
    kFilterTilt,  // 50 = even; below the low resonators ring louder and longer, above the high ones
    kFilterWaves, // a wave of loudness travelling up through the resonators
    kFilterNoise, // each resonator's loudness wandering at random
    kFilterRate,  // how fast Waves and Noise move: 0.25 .. 16 Hz
    kGrainCount,  // how many of the engine's kGrainPool grains this loop may have at once
    kGrainContour,    // 50 = a round grain; below it strikes and decays, above it's flat-topped
    kGrainWarp,       // the place grains are taken from drifts, smoothly and at random
    kGrainPattern,    // a fixed run of octaves and fifths the grains step through
    kGrainDetune,     // each grain a little off pitch, flat to the left and sharp to the right
    kColorCompress,   // one knob: the threshold comes down and the ratio goes up together
    kColorNoise,      // noise that follows how loud the loop is, added before the drive
    kColorNoiseDecay, // how long the noise hangs on after the sound: 20 ms .. 4 s
    kColorNoiseTone,  // where the noise's band sits, dark to bright
    kEchoSpread,      // the right side's echo comes early, and the repeats cross sides: ping-pong
    kEchoLowCut,      // takes the bottom off each repeat, so they thin as they go
    kMotionTarget2,   // a second knob for the same motion, from kMotionTargets[]
    kMotionSync,      // 0 free (Rate), then once a bar, 1/2, 1/4, 1/8, 1/16
    // What the Follow shape listens to: 0 this loop after its effects, 1..4 a loop, 5 the
    // input, 6 this loop's tape before its effects, 7 the whole mix.
    kMotionSource,
    kMotionRise, // Follow: how slowly it comes up
    kMotionFall, // Follow: how slowly it lets go
    // Modulators 2 to 4 of a loop: the same six knobs as the first (kMotionShape, kMotionRate,
    // kMotionSync, kMotionSource, kMotionRise, kMotionFall), in ModField order. modParam()
    // below finds any of them.
    kMod2Type,
    kMod2Rate,
    kMod2Sync,
    kMod2Source,
    kMod2Rise,
    kMod2Fall,
    kMod3Type,
    kMod3Rate,
    kMod3Sync,
    kMod3Source,
    kMod3Rise,
    kMod3Fall,
    kMod4Type,
    kMod4Rate,
    kMod4Sync,
    kMod4Source,
    kMod4Rise,
    kMod4Fall,
    // What the loop's two effect slots hold (FxKind below). The loop runs through FX 1 and
    // then FX 2, and nothing else: two effects a loop is what four loops can carry.
    kFx1Type,
    kFx2Type,
    // Tremolo: the loop's loudness moved in time with the bar.
    kTremDepth,
    kTremRate,  // 0..5: once a bar, 1/2, 1/4, 1/8, 1/16, 1/32
    kTremShape, // 0 sine, 1 gate, 2 falling ramp (plucks), 3 rising ramp (swells)
    kTremWidth, // how far apart the two sides move: 100 is side to side
    // The loop's two loop points (the Edit page): the part of the recording that plays. A
    // point is a coarse knob in 192nds of the loop, so a sixteenth is twelve of them, and a
    // fine one in 200ths of that: 38,400 places along the loop (trimFrames below).
    kTrimStart,
    kTrimStartFine,
    kTrimEnd,
    kTrimEndFine,
    // Chorus: two delay lines a loop, their length swept. Mix 50 is the classic half and half.
    kChorusMix,
    kChorusRate,
    kChorusDepth,
    kChorusModel,    // 0 chorus, 1 ensemble, 2 flanger, 3 cross
    kChorusFeedback, // 50 is none; below it the repeats come back upside down
    kChorusTime,
    kGrainSmear, // the grains through a diffuser: how much of them comes out smeared
    // Fold: a wavefolder. What goes past full scale is turned back instead of clipped.
    kFoldAmount,
    kFoldBias, // off centre, so the two halves fold differently: even harmonics
    kFoldTone,
    kFoldMix,
    // Grain: longer, gentler fades on every grain, so a cloud swells instead of ticking.
    kGrainSoften,
    kParamCount
};

// A loop has four modulators. Each is pointed at knobs one by one, with a depth of its own on
// each (-100..100, saved as "m" lines): a loop can have kModLinks of those in all.
constexpr int kModSlots = 4;
constexpr int kModLinks = 24;
enum ModField : uint8_t
{
    kLfoType,
    kLfoRate,
    kLfoSync,
    kLfoSource,
    kLfoRise,
    kLfoFall,
    kLfoFieldCount
};
inline Param modParam(int slot, int field)
{
    constexpr Param kFirst[kLfoFieldCount] = { kMotionShape,  kMotionRate, kMotionSync,
                                               kMotionSource, kMotionRise, kMotionFall };
    return slot == 0 ? kFirst[field] : (Param)(kMod2Type + (slot - 1) * kLfoFieldCount + field);
}
// A modulator's knob as the first modulator's, for whoever names or formats it.
inline Param modBase(Param id)
{
    return id >= kMod2Type && id <= kMod4Fall ? modParam(0, (id - kMod2Type) % kLfoFieldCount) : id;
}
// The knobs a modulator can move: the ones the engine reads once a block as an amount.
inline bool modulatable(Param id)
{
    switch (id)
    {
        case kTapeSpeed:
        case kTapeWow:
        case kGrainMix:
        case kGrainSize:
        case kGrainDensity:
        case kGrainSpread:
        case kGrainPitch:
        case kGrainContour:
        case kTremDepth:
        case kChorusMix:
        case kGrainSmear:
        case kGrainSoften:
        case kFoldAmount:
        case kFoldBias:
        case kFoldMix:
        case kChorusRate:
        case kChorusDepth:
        case kChorusFeedback:
        case kGrainWarp:
        case kGrainDetune:
        case kFilterCutoff:
        case kFilterReso:
        case kFilterRing:
        case kFilterDecay:
        case kFilterSlope:
        case kFilterTilt:
        case kFilterWaves:
        case kFilterNoise:
        case kFilterRate:
        case kColorDrive:
        case kColorCrush:
        case kColorTilt:
        case kColorCompress:
        case kColorNoise:
        case kColorNoiseDecay:
        case kColorNoiseTone:
        case kEchoMix:
        case kLevel:
        case kPan:
        case kSpaceSend:
        case kModSend: return true;
        default: return false;
    }
}

struct ParamInfo
{
    const char* name;
    Device device;
    uint8_t def;
    uint8_t max;
};

// What an effect slot holds. Stored in project files: add at the end.
enum FxKind : uint8_t
{
    kFxOff,
    kFxFilter, // the filter and its bank of resonators
    kFxGrain,
    kFxColor, // Drive: drive, tilt and compression
    kFxRing,  // the bank of tuned resonators
    kFxLofi,  // crush and noise
    kFxTrem,
    kFxChorus,
    kFxFold,
    kFxKindCount
};
constexpr const char* kFxNames[kFxKindCount] = { "Off",   "Filter",  "Grain",  "Drive", "Resonator",
                                                 "Lo-fi", "Tremolo", "Chorus", "Fold" };

// What a track records. Stored in project files: add at the end.
enum RecordFrom : uint8_t
{
    kFromInput, // the line input
    kFromLoops, // the other loops as they sound: through their chains, with Space and Mod
    kFromBoth,  // the input and the other loops together
    kRecordFromCount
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
constexpr Param kMotionTargets[] = { kParamCount, kFilterCutoff, kTapeSpeed,  kGrainSpread,
                                     kGrainPitch, kPan,          kEchoMix,    kLevel,
                                     kColorCrush, kGrainSize,    kFilterRing, kFilterSlope,
                                     kColorDrive, kSpaceSend,    kModSend,    kGrainMix };
// Their names in the list: several devices have a Mix, a Pitch and a Spread.
constexpr const char* kMotionTargetNames[] = { "Off",      "Cutoff",  "Speed", "Spread",
                                               "Gr pitch", "Pan",     "Echo",  "Level",
                                               "Crush",    "Gr size", "Ring",  "Slope",
                                               "Drive",    "Space",   "Mod",   "Grain" };
constexpr int kMotionTargetCount = sizeof(kMotionTargets) / sizeof(kMotionTargets[0]);

constexpr ParamInfo kParams[kParamCount] = {
    { "Speed", kDevTape, 120, 160 },
    { "Slice", kDevTape, 0, 5 },
    { "Wow", kDevTape, 0, 100 },
    { "Mix", kDevGrain, 0, 100 },
    { "Size", kDevGrain, 40, 100 },
    { "Density", kDevGrain, 50, 100 },
    { "Spread", kDevGrain, 20, 100 },
    { "Pitch", kDevGrain, 24, 48 },
    { "Cutoff", kDevFilter, 100, 100 },
    { "Reso", kDevFilter, 0, 100 },
    { "Mode", kDevFilter, 0, 2 },
    { "Drive", kDevColor, 0, 100 },
    { "Crush", kDevLofi, 0, 100 },
    { "Tilt", kDevColor, 50, 100 },
    { "Echo", kDevMix, 0, 100 },
    { "Time", kDevEcho, 3, 7 },
    { "Feedback", kDevEcho, 40, 100 },
    { "Tone", kDevEcho, 60, 100 },
    { "Rate", kDevMotion, 30, 100 },
    { "Depth", kDevMotion, 0, 100 },
    { "Type", kDevMotion, 0, 6 },
    { "Target", kDevMotion, 0, kMotionTargetCount - 1 },
    { "Level", kDevMix, 80, 100 },
    { "Pan", kDevMix, 50, 100 },
    { "Space", kDevMix, 0, 100 },
    { "Direction", kDevTape, 0, 3 },
    { "Source", kDevTape, 0, 3 },
    { "Mod", kDevMix, 0, 100 },
    { "Rec from", kDevTape, 0, 2 },
    { "Ring", kDevFilter2, 0, 100 },
    { "Decay", kDevFilter2, 30, 100 },
    { "Pitch", kDevFilter2, 24, 48 },
    { "Scale", kDevFilter2, 0, 5 },
    { "Slope", kDevFilter, 50, 100 },
    { "Tilt", kDevFilter2, 50, 100 },
    { "Waves", kDevFilter2, 0, 100 },
    { "Noise", kDevFilter2, 0, 100 },
    { "Rate", kDevFilter2, 30, 100 },
    { "Grains", kDevGrain, 8, 64 },
    { "Contour", kDevGrain, 50, 100 },
    { "Warp", kDevGrain2, 0, 100 },
    { "Pattern", kDevGrain2, 0, 100 },
    { "Detune", kDevGrain2, 0, 100 },
    { "Compress", kDevColor, 0, 100 },
    { "Noise", kDevLofi, 0, 100 },
    { "N decay", kDevLofi, 40, 100 },
    { "N tone", kDevLofi, 50, 100 },
    { "Spread", kDevEcho, 0, 100 },
    { "Low cut", kDevEcho, 0, 100 },
    { "Target 2", kDevMotion, 0, kMotionTargetCount - 1 },
    { "Sync", kDevMotion, 0, 5 },
    { "Follows", kDevMotion, 0, 7 },
    { "Rise", kDevMotion, 5, 100 },
    { "Fall", kDevMotion, 30, 100 },
    { "Type", kDevMotion, 0, 6 },
    { "Rate", kDevMotion, 30, 100 },
    { "Sync", kDevMotion, 0, 5 },
    { "Follows", kDevMotion, 0, 7 },
    { "Rise", kDevMotion, 5, 100 },
    { "Fall", kDevMotion, 30, 100 },
    { "Type", kDevMotion, 0, 6 },
    { "Rate", kDevMotion, 30, 100 },
    { "Sync", kDevMotion, 0, 5 },
    { "Follows", kDevMotion, 0, 7 },
    { "Rise", kDevMotion, 5, 100 },
    { "Fall", kDevMotion, 30, 100 },
    { "Type", kDevMotion, 0, 6 },
    { "Rate", kDevMotion, 30, 100 },
    { "Sync", kDevMotion, 0, 5 },
    { "Follows", kDevMotion, 0, 7 },
    { "Rise", kDevMotion, 5, 100 },
    { "Fall", kDevMotion, 30, 100 },
    { "Effect", kDevNone, kFxFilter, kFxKindCount - 1 },
    { "Effect", kDevNone, kFxGrain, kFxKindCount - 1 },
    { "Depth", kDevTrem, 0, 100 },
    { "Rate", kDevTrem, 3, 5 },
    { "Shape", kDevTrem, 0, 3 },
    { "Width", kDevTrem, 0, 100 },
    { "Start", kDevNone, 0, 192 },
    { "Start", kDevNone, 0, 199 },
    { "End", kDevNone, 192, 192 },
    { "End", kDevNone, 0, 199 },
    { "Mix", kDevChorus, 0, 100 },
    { "Rate", kDevChorus, 30, 100 },
    { "Depth", kDevChorus, 40, 100 },
    { "Model", kDevChorus, 0, 3 },
    { "Feedback", kDevChorus, 50, 100 },
    { "Time", kDevChorus, 40, 100 },
    { "Smear", kDevGrain2, 0, 100 },
    { "Fold", kDevFold, 0, 100 },
    { "Bias", kDevFold, 0, 100 },
    { "Tone", kDevFold, 100, 100 },
    { "Mix", kDevFold, 100, 100 },
    { "Soften", kDevGrain2, 0, 100 },
};

// Loop points: where along a loop of `length` frames a point's two knobs put it.
constexpr uint32_t kTrimUnits = 192 * 200;
inline uint32_t trimUnits(int coarse, int fine)
{
    const uint32_t units = (uint32_t)coarse * 200u + (uint32_t)fine;
    return units > kTrimUnits ? kTrimUnits : units;
}
inline uint32_t trimFrames(uint32_t length, uint32_t units)
{
    return (uint32_t)((uint64_t)length * units / kTrimUnits);
}
// The shortest stretch the loop points may leave playing.
constexpr uint32_t kTrimMinFrames = 512;

constexpr const char* kDeviceNames[kDeviceCount] = { "Tape",    "Grain",  "Filter", "Drive",
                                                     "Echo",    "Motion", "Mix",    "Resonator",
                                                     "Grain 2", "Off",    "Lo-fi",  "Tremolo",
                                                     "Chorus",  "Fold" };

// All the grains there are, shared by the four loops: each loop's Grains knob is its share.
constexpr int kGrainPool = 64;

// The order the chain pages come in, which is the order the sound runs through them.
// The echo isn't one of them any more: it's a shared effect the loops send to, like Space.
constexpr int kChainCount = 3;
constexpr Device kChainOrder[kChainCount] = { kDevTape, kDevMotion, kDevMix };
// A device with two pages is one stop on the chain: the first page of the two.
inline Device chainGroup(Device d)
{
    return d == kDevGrain2 ? kDevGrain : d;
}
inline Device chainStep(Device from, int step)
{
    int at = 0;
    while (at < kChainCount - 1 && kChainOrder[at] != from)
        at++;
    return kChainOrder[(at + step + kChainCount) % kChainCount];
}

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
    kLaneStyle, // how a loop is drawn: 0 rounded bars, 1 the waveform, 2 its outline as a line (not
                // the engine's)
    // The shared modulation effect: the tracker firmware's own Mod module, on a send.
    kModType, // chorus, flanger, vibrato, phaser, ring, crush, noise, Clouds (kModClouds)
    kModRate,
    kModDepth,
    kModReturn,
    // What's on the input: 0 the line-in jack, 1 the Tracker's FM radio. The radio comes in on
    // the same codec input through a switch on the board, so it's one or the other. (The UI's:
    // the engine only ever sees "the input".)
    kInputSource,
    kRadioFreq,  // the station, in units of 10 kHz: 9870 is 98.70 MHz
    kTrackCount, // how many of the four loops are in use, 1..4
    // The shared echo, which the loops send to and which runs on into Space.
    kSharedEchoTime,     // 0..7: 1/16, 1/8, 3/16, 1/4, 3/8, 1/2, 3/4, 1 bar
    kSharedEchoFeedback, // 0..100
    kSharedEchoTone,     // 0..100: how dark each repeat gets
    kEchoWash,           // 0..100: how much of the echo goes on into the reverb
    kSpaceShimmer,       // 0..100: the reverb feeding itself an octave up
    kMidiClockOut,       // send clock, Start and Stop on the MIDI jack and USB
    kMidiTransportIn,    // Start, Continue and Stop coming in run the transport
    kMidiNotesIn,        // notes work the loops, program changes launch scenes
    kMidiChannel,        // 0 = any channel, else 1..16, for the notes and program changes
    kSceneMorph, // how long a launched scene takes to arrive: 0 at once, else 1, 2, 4, 8 bars
    // Clouds, when it is the Mod send's effect (kModType == kModClouds).
    kCloudPosition, // 0 = what was just heard, 100 = the oldest sound in Clouds' recording
    kCloudSize,
    kCloudPitch,   // 0..48: -24..+24 semitones
    kCloudDensity, // 50 = none; below it grains come evenly, above it at random
    kCloudTexture, // the grain's window, and past 75 the diffuser
    kCloudFeedback,
    kCloudReverb, // how much of the cloud goes on into the shared reverb
    kCloudSpread,
    kCloudFreeze, // 1: the recording stops taking in sound and the grains play what it holds
    // The rest of the Mod module's knobs. Their defaults are the module's own, so a project
    // from before they were on the page sounds as it did.
    kModShape,  // the sweep: sine, triangle, ramp, saw, square, steps, drift
    kModColor,  // by type: feedback (chorus, flanger, phaser), pitch (ring), bits (crush), tone
                // (noise)
    kModStereo, // how far apart the two sides sweep
    // 0: recording starts when Rec is pressed (after the count-in, if there is one). 1..6:
    // it waits for the input to pass a level, -48 dB up to -18 dB in steps of 6.
    kRecThreshold,
    // The FM band, channel spacing and de-emphasis the radio uses: 0 Europe (87.5 to 108 MHz,
    // 100 kHz, 50 us), 1 the Americas (200 kHz, 75 us), 2 Australia (200 kHz, 50 us), 3 Japan
    // (76 to 108 MHz, 100 kHz, 50 us). The values are Radio::Region's.
    kRadioRegion,
    // A footswitch on MIDI: the controller number that works Rec on the selected loop, as the
    // Rec button does. 0: none.
    kPedalCc,
    kGlobalCount
};

struct GlobalInfo
{
    const char* name;
    int16_t def;
    int16_t min;
    int16_t max;
};

// The Mod send's effects are the tracker firmware's Mod module's seven types, and after them
// Clouds: Mutable Instruments' granular processor in the same place.
constexpr int kModClouds = 7;

constexpr GlobalInfo kGlobals[kGlobalCount] = {
    { "Tempo", 120, 40, 240 },
    { "Metronome", 0, 0, 1 },
    { "Click", 60, 0, 100 },
    { "Input", 50, 0, 100 },
    { "Monitor", 1, 0, 1 },
    { "Size", 60, 0, 100 },
    { "Damp", 40, 0, 100 },
    { "Return", 80, 0, 100 },
    { "Master", 80, 0, 100 },
    { "Latency", 0, 0, 2000 },
    { "Lanes", 1, 0, 2 },
    { "Mod", 0, 0, kModClouds },
    { "Mod rate", 30, 0, 100 },
    { "Mod depth", 50, 0, 100 },
    { "Mod level", 80, 0, 100 },
    { "Source", 0, 0, 1 },
    { "Station", 8750, 7600, 10800 },
    { "Loops", 4, 1, 4 },
    { "Time", 3, 0, 7 },
    { "Feedback", 40, 0, 100 },
    { "Tone", 60, 0, 100 },
    { "Wash", 30, 0, 100 },
    { "Shimmer", 0, 0, 100 },
    { "Clock out", 1, 0, 1 },
    { "Transport", 1, 0, 1 },
    { "Notes in", 1, 0, 1 },
    { "Channel", 0, 0, 16 },
    { "Morph", 0, 0, 4 },
    { "Position", 20, 0, 100 },
    { "Size", 50, 0, 100 },
    { "Pitch", 24, 0, 48 },
    { "Density", 72, 0, 100 },
    { "Texture", 50, 0, 100 },
    { "Feedback", 0, 0, 100 },
    { "To Space", 30, 0, 100 },
    { "Spread", 60, 0, 100 },
    { "Freeze", 0, 0, 1 },
    { "Shape", 0, 0, 6 },
    { "Colour", 30, 0, 100 },
    { "Stereo", 50, 0, 100 },
    { "Rec waits", 0, 0, 6 },
    { "Region", 0, 0, 3 },
    { "Pedal CC", 0, 0, 127 },
};

// The settings that belong to this Tracker and the room it's in rather than to a song. They
// are kept in a file of their own on the card (MachineSettings), a project neither saves over
// them nor brings its own, and New leaves them alone.
constexpr Global kMachineGlobals[] = { kInputSource,  kRadioFreq,       kRadioRegion, kInputGain,
                                       kMonitor,      kClickLevel,      kLatency,     kLaneStyle,
                                       kMidiClockOut, kMidiTransportIn, kMidiNotesIn, kMidiChannel,
                                       kRecThreshold, kPedalCc };
constexpr int kMachineGlobalCount = sizeof(kMachineGlobals) / sizeof(kMachineGlobals[0]);
constexpr bool isMachineGlobal(Global id)
{
    for (Global g : kMachineGlobals)
        if (g == id)
            return true;
    return false;
}

// -- step locks --------------------------------------------------------------------------------
// A loop is laid out as eight steps, the same eighths the pad strip shows, and each step can
// hold what a tracker row holds: a note and two effects. They sit on top of the knobs and the
// recorded audio and only act while the bar clock is inside their step.
constexpr int kSteps = 8;
// A loop has this many patterns: each is a whole set of its steps, and one of them plays.
constexpr int kPatterns = 8;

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
    // The step overdubs: what Rec would record goes onto the loop for as long as steps with
    // this lock last. Value 1: once, then it's spent until the loop's pattern is picked again
    // or the lock is rewritten. Value 2: on every pass.
    kFxRec,
    kFxCount
};
constexpr int kStepFxKeys = 8; // the ones a screen key writes; Rec is written with Rec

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
    { "Rec", "Rec", 1, 1, 2, kParamCount },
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
// A lock can be left to chance. The top three bits of a step's word, which no note or effect
// reaches, say how often it fires: 0 always (so every word written before this is unchanged),
// then an eighth less likely for each one more. The dice are thrown as the step is entered.
constexpr int kChanceShift = 13;
constexpr int kChanceMax = 7;
constexpr int lockOf(int word)
{
    return word & ((1 << kChanceShift) - 1);
}
constexpr int chanceOf(int word)
{
    return (word >> kChanceShift) & kChanceMax;
}
constexpr uint16_t withChance(int word, int chance)
{
    return (uint16_t)(lockOf(word) == 0 ? 0 : lockOf(word) | chance << kChanceShift);
}
constexpr uint8_t kChancePercent[kChanceMax + 1] = { 100, 88, 75, 63, 50, 38, 25, 13 };

// -- punches ----------------------------------------------------------------------------------
// What a hand does to a loop from the Perform page: an effect, at one of eight values, for as
// long as it's on (Engine::kSetPunch). A loop can have one value of each effect at a time.
// Punches sit on top of the knobs and the step locks. A scene stores the ones that are on and
// a project stores which effect each Perform column has, both by these numbers, so this enum
// only grows at the end, and an effect's eight values keep their order.
enum PunchKind : uint8_t
{
    kPunchRepeat, // the step under the head is kept and part of it repeats; or steps reversed
    kPunchPitch,  // every step retouched at a pitch, restarting on each step
    kPunchFilter,
    kPunchEcho,
    kPunchSpace,
    kPunchGrain, // grains instead of the tape, at a pitch
    kPunchCrush,
    kPunchDrive,
    kPunchWow,
    kPunchLevel,
    kPunchPan,
    kPunchMod, // into the shared modulation effect
    kPunchKindCount
};
constexpr int kPunchValues = 8;

struct PunchInfo
{
    const char* name;
    // On the Perform page a column holds four values: the first four or the last four, each
    // half under its own name.
    const char* half[2];
    const char* labels[kPunchValues];
    // The knob the effect takes hold of and where each value puts it (0..1 of its range), and
    // a second knob for the effects that need two (below 0: leave it alone). Repeat and Pitch
    // move the tape instead: their numbers are read by Engine::readStep.
    Param param;
    float values[kPunchValues];
    Param param2;
    float values2[kPunchValues];
};

constexpr PunchInfo kPunches[kPunchKindCount] = {
    // Values 1..4: the first 1/2 .. 1/16 of the step repeats. 5: steps play backwards.
    // 6..8: both.
    { "Repeat",
      { "Repeat", "Reverse" },
      { "1/2", "1/4", "1/8", "1/16", "Rev", "Rev 1/2", "Rev 1/4", "Rev 1/8" },
      kParamCount,
      {},
      kParamCount,
      {} },
    // Semitones.
    { "Pitch",
      { "Pitch -", "Pitch +" },
      { "-12", "-7", "-5", "-3", "+3", "+5", "+7", "+12" },
      kParamCount,
      { -12, -7, -5, -3, 3, 5, 7, 12 },
      kParamCount,
      {} },
    { "Filter",
      { "Filter", "Filter lo" },
      { "80", "65", "50", "40", "30", "22", "15", "8" },
      kFilterCutoff,
      { 0.80f, 0.65f, 0.50f, 0.40f, 0.30f, 0.22f, 0.15f, 0.08f },
      kParamCount,
      {} },
    // Throws at six depths, then the echo feeding itself: holding what's in it.
    { "Echo",
      { "Echo", "Echo hold" },
      { "30", "45", "60", "75", "90", "100", "Regen", "Hold" },
      kEchoMix,
      { 0.30f, 0.45f, 0.60f, 0.75f, 0.90f, 1.0f, 0.70f, 0.70f },
      kEchoFeedback,
      { -1, -1, -1, -1, -1, -1, 0.93f, 0.985f } },
    { "Space",
      { "Space", "Space +" },
      { "30", "40", "50", "60", "70", "80", "90", "100" },
      kSpaceSend,
      { 0.30f, 0.40f, 0.50f, 0.60f, 0.70f, 0.80f, 0.90f, 1.0f },
      kParamCount,
      {} },
    { "Grain",
      { "Grain -", "Grain +" },
      { "-12", "-7", "-5", "0", "+5", "+7", "+12", "+24" },
      kGrainMix,
      { 1, 1, 1, 1, 1, 1, 1, 1 },
      kGrainPitch,
      { 0.25f, 17.0f / 48.0f, 19.0f / 48.0f, 0.5f, 29.0f / 48.0f, 31.0f / 48.0f, 0.75f, 1.0f } },
    { "Crush",
      { "Crush", "Crush +" },
      { "30", "40", "50", "60", "70", "80", "90", "100" },
      kColorCrush,
      { 0.30f, 0.40f, 0.50f, 0.60f, 0.70f, 0.80f, 0.90f, 1.0f },
      kParamCount,
      {} },
    { "Drive",
      { "Drive", "Drive +" },
      { "30", "40", "50", "60", "70", "80", "90", "100" },
      kColorDrive,
      { 0.30f, 0.40f, 0.50f, 0.60f, 0.70f, 0.80f, 0.90f, 1.0f },
      kParamCount,
      {} },
    { "Wow",
      { "Wow", "Wow +" },
      { "20", "30", "40", "50", "60", "70", "85", "100" },
      kTapeWow,
      { 0.20f, 0.30f, 0.40f, 0.50f, 0.60f, 0.70f, 0.85f, 1.0f },
      kParamCount,
      {} },
    // 80 is the level as recorded; Cut leaves the echo and reverb ringing.
    { "Level",
      { "Level -", "Level +" },
      { "Cut", "20", "35", "50", "65", "80", "90", "100" },
      kLevel,
      { 0.0f, 0.20f, 0.35f, 0.50f, 0.65f, 0.80f, 0.90f, 1.0f },
      kParamCount,
      {} },
    { "Pan",
      { "Pan L", "Pan R" },
      { "L", "L70", "L40", "L15", "R15", "R40", "R70", "R" },
      kPan,
      { 0.0f, 0.15f, 0.30f, 0.42f, 0.58f, 0.70f, 0.85f, 1.0f },
      kParamCount,
      {} },
    { "Mod",
      { "Mod", "Mod +" },
      { "30", "40", "50", "60", "70", "80", "90", "100" },
      kModSend,
      { 0.30f, 0.40f, 0.50f, 0.60f, 0.70f, 0.80f, 0.90f, 1.0f },
      kParamCount,
      {} },
};

// -- scenes ------------------------------------------------------------------------------------
constexpr int kScenes = 8;

// MIDI clock out, 24 a beat.
constexpr int kClocksPerBar = 96;

// Where in a block the next clock falls, in frames from the block's start, or -1 if none
// does. pos is how far into the bar the block starts. Clock k of a bar belongs at the frame
// k * bar / 96, rounded down; a block gets the one whose frame is inside it.
inline int clockOffset(uint32_t pos, uint32_t bar, int block)
{
    if (bar == 0)
        return -1;
    const uint64_t k = ((uint64_t)pos * kClocksPerBar + bar - 1) / bar;
    const uint64_t at = k * bar / kClocksPerBar;
    return at < (uint64_t)pos + (uint64_t)block ? (int)(at - pos) : -1;
}

constexpr uint8_t kNoScene = 0xFF;

} // namespace looper

#endif
