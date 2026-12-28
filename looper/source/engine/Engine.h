// The looper's audio engine: four stereo tracks on one bar clock, each with its own chain
// (Tape > Grain > Filter > Color > Echo), one shared reverb, a metronome and the input.
//
// Threads. render() runs in the audio interrupt. The main loop talks to it only through
// post(), a single-producer queue drained at the top of each block, and reads the published
// views. A value read back right after a post() is still the old one: draw from the views,
// never from what you just asked for. service() is the main loop's half: it zeroes returned
// memory and rebuilds waveform peaks, a slice at a time.
//
// Time. A loop's length is a whole number of bars and its position advances by exactly the
// block size while the transport runs, so tracks can't drift apart: there is no per-track
// clock to drift. The first take sets the bar (or the tempo does, with the metronome on).
#ifndef LOOPER_ENGINE_H_
#define LOOPER_ENGINE_H_

#include "Clouds.h"
#include "Fx.h"
#include "Params.h"
// The tracker firmware's modulation module (core/AudioEngine/performEngine), used as it is.
#include "PerformModules.h"
#include "Tape.h"

namespace looper
{
enum class TrackState : uint8_t
{
    kEmpty,
    kCountIn,    // the first take is waiting for its bar of click
    kRecording,  // first take; `closing` in the view once the end is decided
    kPlaying,
    kOverdubbing,
    kStopped,
    kLoading, // the main loop is filling the track from a file
};

// What the main loop can see of a track. All written by the audio interrupt.
struct TrackView
{
    std::atomic<TrackState> state{ TrackState::kEmpty };
    std::atomic<uint32_t> length{ 0 };   // frames; while recording, frames so far
    std::atomic<uint32_t> position{ 0 }; // where the tape head reads
    std::atomic<uint32_t> peakSerial{ 0 }; // changes whenever the waveform peaks did
    std::atomic<uint8_t> level{ 0 };     // output meter, 0..255
    std::atomic<uint8_t> undo{ 0 };      // 0 nothing, 1 can undo, 2 can redo
    std::atomic<bool> muted{ false };
    std::atomic<bool> closing{ false };  // recording on to the bar line
    std::atomic<uint32_t> countIn{ 0 };  // frames of count-in left
    // 0, or what the loop is waiting for before it records: 1 the lead-in to its spot, 2 sound
    std::atomic<uint8_t> armed{ 0 };
    std::atomic<uint32_t> generation{ 0 }; // changes when the track is cleared
    std::atomic<uint32_t> underruns{ 0 };  // blocks the head spent on audio still on the card
    std::atomic<uint16_t> punch{ 0 };      // Punch bits held on the track
    // Each Perform effect's value on the track, 1..kPunchValues, or 0 for off. Written when a
    // punch is set and when a scene brings its own, for the Perform page to show.
    std::atomic<uint8_t> punchAt[kPunchKindCount];
    std::atomic<bool> live{ false };       // no loop: the input is playing through the chain
    std::atomic<bool> backward{ false };   // the head is moving towards the loop's start
    std::atomic<uint8_t> step{ 0xFF }; // which step the bar clock is in while playing, else 0xFF
    std::atomic<uint8_t> pattern{ 0 }; // which of its patterns the loop is playing
    std::atomic<uint8_t> patternNext{ 0xFF }; // the one waiting for the bar line, else 0xFF
    // A run of patterns the loop steps through, one each time it comes round; chainTo is
    // 0xFF when there's none.
    std::atomic<uint8_t> chainFrom{ 0 }, chainTo{ 0xFF };
    // The four modulators as they are this block, for the pages that draw them: the wave
    // before any depth scales it (-127..127; Follow is 0..127) and how far round its cycle
    // it is (0..255).
    std::atomic<int8_t> motionWave[kModSlots]{};
    std::atomic<uint8_t> motionPhase[kModSlots]{};
};

struct EngineView
{
    std::atomic<bool> running{ true };
    std::atomic<uint32_t> barFrames{ 0 };   // 0 until something sets the bar
    std::atomic<uint32_t> barPosition{ 0 }; // frames into the current bar
    std::atomic<uint16_t> tempoTenths{ 1200 };
    std::atomic<uint8_t> inputLevel{ 0 };
    std::atomic<uint8_t> outputLevel{ 0 };
    std::atomic<uint32_t> freeFrames{ 0 }; // recording room left in memory
    std::atomic<uint32_t> dropped{ 0 };    // commands lost to a full queue (should stay 0)
    // Changes whenever the engine itself rewrote knobs or step locks (a scene was launched, a
    // track was cleared): the main loop's copies are stale and should be read again.
    std::atomic<uint32_t> settingsSerial{ 0 };
    std::atomic<uint32_t> punchSerial{ 0 };        // changes when a scene sets the Perform punches
    std::atomic<uint8_t> scene{ kNoScene };        // the scene last stored or launched
    std::atomic<uint8_t> scenePending{ kNoScene }; // waiting for the bar line
    std::atomic<uint8_t> grains{ 0 };              // grains sounding now, all loops together
    // Each grain of the pool as the Grain page draws it: 0xFF in the top byte for one that
    // isn't sounding, else the loop it belongs to; then where in that loop it is reading
    // (0..255), how far through its own life it is (0..255), and its place left to right.
    std::atomic<uint32_t> grainMarks[kGrainPool];
};

// A scene: everything about the four tracks except their audio. Written by the audio side when
// a scene is stored and by the main loop when a project loads, hence the atomics.
struct Scene
{
    static constexpr uint8_t kPlaying = 1, kMuted = 2;
    std::atomic<uint8_t> used{ 0 };
    std::atomic<uint8_t> flags[kTracks];
    std::atomic<uint8_t> params[kTracks][kParamCount];
    // The locks as they were when the scene was stored. Only projects from before patterns
    // use them: a scene now says which pattern each loop plays, and the pattern holds them.
    std::atomic<uint16_t> steps[kTracks][kSteps][kLanes];
    std::atomic<uint8_t> pattern[kTracks];
    // The Perform punches that were on when the scene was stored: each effect's value on each
    // loop, 0 for off. `punched` is 0 for a scene from before they were kept, and launching
    // such a scene leaves the punches as they are.
    std::atomic<uint8_t> punched{ 0 };
    std::atomic<uint8_t> punch[kTracks][kPunchKindCount];
};

class Engine
{
  public:
    enum Command : uint8_t
    {
        kRecord,    // track: record, close the take, overdub, stop overdubbing
        kPlayStop,  // track
        kMute,      // track
        kClear,     // track
        kUndo,      // track: undo or redo the last overdub
        kJump,      // track, a = eighth of the loop to jump to, staying in time
        kSetParam,  // track, a = Param, b = value
        kSetGlobal, // a = Global, b = value
        kTransport, // stop everything, or start from bar 1
        kClearAll,
        kReserve, // track, a = frames: take memory for a load; the track becomes kLoading
        kLoaded,  // track, a = length in frames, b = bar length or 0: the load is a loop now
        // Paging (Pager.h): pieces of a loop moving between memory and the card.
        kAdopt,       // track: an empty track becomes kLoading with no memory; kInstall fills it
        kInstall,     // track, a = chunk of the loop, b = pool chunk holding its audio
        kEvict,       // track, a = chunk of the loop to let go of (refused if it's in use)
        kLend,        // hand the main loop one free pool chunk (claim() picks it up)
        kDropUndo,    // track: give up the kept overdub to free its memory
        kSetStep,     // track, a = step * kLanes + lane, b = the lock's word (Params.h), 0 clears
        kSceneStore,  // a = scene: keep the tracks' knobs, locks, mutes and play states
        kSceneLaunch, // a = scene: bring them back at the next bar line
        kSceneClear,  // a = scene
        kSetPunch,    // track, a = PunchKind, b = its value 1..kPunchValues, or 0 for off
        kSetMod,      // track, a = modulator * kParamCount + Param, b = depth -100..100, 0 unlinks
        kGrainPin,    // track, a = the eighth of the loop grains are taken from, or -1: the head
        kGrainFreeze, // track, a = 1: grains stay where the head is now (a live track stops
                      // taking in sound); 0: they follow it again
        kSetPattern,  // track, a = pattern: the loop plays it from the next bar line (b = 1: now)
        kSetBankStep, // track, a = pattern * kSteps * kLanes + step * kLanes + lane, b = the word
        kCopyPattern, // track, a = from, b = to: one of the loop's patterns copied over another
        kSeek,     // track, a = frame of its loop: every loop moves so this one is there. Stopped,
                   // it's where Play will start
        kRecordAt, // track, a = frame of its loop: overdub from there, after a bar's lead-in
                   // (or, with Rec waits on, when the input is heard)
        kNewProject, // every loop cleared and every knob, modulator, lock and scene back to how it
                     // starts
        kResetLoop,  // track: the same for one loop. Its knobs, effects, modulators and step
                     // patterns go back to how they start. Scenes are left alone
        kSceneBlend, // a = scene A | scene B << 4, b = 0..100: by hand between two scenes, now
        kSetChain,   // track, a = first pattern, b = last: one a pass of the loop, round and round
        kBounce,     // track, a = bars: an empty loop records that many bars from now and closes
    };

    // How many of the four tracks are in use (the Loops setting). The ones beyond it take no
    // recording and don't run. This is the number to size per-track budgets from: with two
    // loops in use there is twice the processor for each.
    int activeTracks() const
    {
        const int count = globals_[kTrackCount].load(std::memory_order_relaxed);
        return count < 1 ? 1 : (count > kTracks ? kTracks : count);
    }

    // Bytes of `memory` the engine keeps for itself before the loop pool starts.
    static uint32_t reservedBytes();

    // Main loop, before the first render(). `memory` is 4-byte aligned and stays valid.
    void init(uint8_t* memory, uint32_t bytes);

    // Main loop. False if the queue is full (the command is dropped and counted).
    bool post(Command command, uint8_t track = 0, int32_t a = 0, int32_t b = 0);
    // Room left in the queue: for callers that would rather wait a pass than drop a command.
    uint32_t queueRoom() const { return kQueue - (queueWrite_.load() - queueRead_.load()); }
    // Main loop, every pass. True while there is still background work to do.
    bool service();

    // -- recording the output (the interrupt writes, the main loop takes it to the card) ------
    // A ring of what was just sent to the output, a second and a half long: a card that
    // stalls for longer than that leaves a gap, which is counted.
    static constexpr uint32_t kCaptureFrames = 65536;
    void captureStart();
    void captureStop() { captureOn_.store(false); }
    // Frames of stereo copied to `dest`, oldest first; 0 when there is nothing waiting.
    uint32_t captureTake(int16_t* dest, uint32_t most);
    // Blocks that found the ring full since captureStart().
    uint32_t captureLost() const { return captureLost_.load(); }

    // -- auditioning a file (main loop writes, the interrupt plays) ---------------------------
    // A ring the sample browser fills from the card and the output plays straight, after the
    // loops and their effects and before the master level. Nothing records it.
    static constexpr uint32_t kPreviewFrames = 8192; // 186 ms: a main-loop pass and more
    // Frames of stereo taken, which is fewer than `count` when the ring is full.
    uint32_t previewWrite(const int16_t* frames, uint32_t count);
    uint32_t previewRoom() const
    {
        return kPreviewFrames - (previewWrite_.load() - previewRead_.load());
    }
    bool previewPlaying() const { return previewWrite_.load() != previewRead_.load(); }
    // Throws away what's waiting. The interrupt does the dropping, at its next block.
    void previewStop() { previewDrop_.store(true); }

    // Audio interrupt. `input` is kBlock interleaved stereo frames, or nullptr for silence.
    void render(const int16_t* input, int16_t* left, int16_t* right);
    // Audio interrupt: the most grains that may sound at once, all loops together. Whoever
    // times the audio lowers it when a block runs long, so a cloud thins out instead of the
    // sound breaking up.
    void setGrainCeiling(int grains)
    {
        grainCeiling_.store((uint8_t)(grains < 1 ? 1 : (grains > kGrainPool ? kGrainPool : grains)),
                            std::memory_order_relaxed);
    }
    int grainCeiling() const { return grainCeiling_.load(std::memory_order_relaxed); }
    // The same for the Ring's resonators: how many each loop's bank may run, 4 to 8.
    void setRingBands(int bands)
    {
        ringBands_.store((uint8_t)(bands < Ring::kFewest
                                     ? Ring::kFewest
                                     : (bands > Ring::kBands ? Ring::kBands : bands)),
                         std::memory_order_relaxed);
    }
    int ringBands() const { return ringBands_.load(std::memory_order_relaxed); }
    // The last resort when blocks still run over: whole devices switched off, a loop at a
    // time from loop 4 down. 1..4 is Ring off on that many loops, 5..8 is Grain as well.
    static constexpr int kLeanest = 2 * kTracks;
    void setLean(int steps)
    {
        lean_.store((uint8_t)(steps < 0 ? 0 : (steps > kLeanest ? kLeanest : steps)),
                    std::memory_order_relaxed);
    }
    int lean() const { return lean_.load(std::memory_order_relaxed); }
    // The first thing the load guard gives up, before any grain or device: the four-frame
    // read of a tape that's off its speed goes back to two frames. Duller, never a click.
    void setFineRead(bool on) { fineRead_.store(on ? 1 : 0, std::memory_order_relaxed); }
    bool fineRead() const { return fineRead_.load(std::memory_order_relaxed) != 0; }

    // Main loop, read-only.
    const TrackView& track(int index) const { return views_[index]; }
    const EngineView& view() const { return view_; }
    uint8_t param(int track, Param id) const { return params_[track][id].load(std::memory_order_relaxed); }
    int8_t mod(int track, int slot, Param id) const
    {
        return mods_[track][slot][id].load(std::memory_order_relaxed);
    }
    int16_t global(Global id) const { return globals_[id].load(std::memory_order_relaxed); }
    uint16_t step(int track, int step, int lane) const
    {
        return steps_[track][step][lane].load(std::memory_order_relaxed);
    }
    uint16_t bankStep(int track, int pattern, int step, int lane) const
    {
        return bank_[track][pattern][step][lane].load(std::memory_order_relaxed);
    }
    // Clouds' recording as the page draws it (main loop, read-only).
    const Clouds& clouds() const { return clouds_; }
    // A project load fills scenes from the main loop; nothing else writes them from there.
    Scene& scene(int index) { return scenes_[index]; }
    const Scene& scene(int index) const { return scenes_[index]; }
    // Loudest sample of each waveform cell (kPeakFrames frames), 0..255.
    const uint8_t* peaks(int track) const { return peaks_[track]; }
    static constexpr uint32_t kPeakShift = 9;
    static constexpr uint32_t kPeakFrames = 1u << kPeakShift;

    // Reading a loop out, for saving. Only while the track isn't recording or overdubbing;
    // a playing track's chunk table doesn't change under a reader (don't undo meanwhile).
    bool readFrames(int track, uint32_t start, int16_t* dest, uint32_t frames) const;
    // Filling a loop in. Post kReserve, wait for the track's state to read kLoading, write
    // the audio with loadWrite from the main loop, then post kLoaded.
    bool loadWrite(int track, uint32_t start, const int16_t* frames, uint32_t count);

    // -- for the pager (main loop) ------------------------------------------------------------
    // Which pool chunk holds chunk `c` of a loop, or kNoChunk: inside a loop that means the
    // audio is on the card, not in memory.
    uint16_t chunkOf(int track, uint32_t c) const { return tracks_[track].tape.chunk[c]; }
    bool hasUndo(int track, uint32_t c) const { return tracks_[track].tape.undo[c] != kNoChunk; }
    int16_t* chunkMemory(uint16_t poolChunk) const { return pool_.data(poolChunk); }
    // A pool chunk asked for with kLend, once the audio side has handed it over.
    bool claim(uint16_t& poolChunk) { return lent_.pop(poolChunk); }
    // Set by whatever writes to a loop's chunk; the pager clears it before copying the chunk
    // to the card, so a write that lands during the copy leaves it set again.
    bool isDirty(int track, uint32_t c) const { return dirty_[track][c].load(std::memory_order_relaxed) != 0; }
    void clearDirty(int track, uint32_t c) { dirty_[track][c].store(0, std::memory_order_relaxed); }
    void markDirty(int track, uint32_t c) { dirty_[track][c].store(1, std::memory_order_relaxed); }
    void setPeak(int track, uint32_t cell, uint8_t value) { peaks_[track][cell] = value; }
    uint32_t poolFree() const { return pool_.ready() + pool_.pending(); }
    // With a pager behind it the engine never stops an overdub for lack of undo memory: it
    // gives the undo up and carries on.
    void setPaging(bool on) { paging_ = on; }

  private:
    struct Message
    {
        uint8_t command;
        uint8_t track;
        int32_t a;
        int32_t b;
    };

    struct Grain
    {
        int8_t owner = -1; // the track it belongs to; below 0 it's free
        bool round = true; // the parabola window; otherwise the two slopes below
        int64_t at = 0;    // read position in frames, 32.32
        int64_t step = 0;  // frames per frame, 32.32
        uint32_t age = 0, length = 0;
        float panL = 0.5f, panR = 0.5f;
        float up = 0.0f, down = 0.0f; // window rise and fall, a frame
        float soft = 0.0f; // Soften: how much of the window is squared, which rounds off both ends
    };

    struct Track
    {
        TrackState state = TrackState::kEmpty;
        Tape tape;
        uint32_t length = 0;     // frames in the loop
        uint32_t position = 0;   // the bar clock's place in the loop, at the block's first frame
        uint32_t startPhase = 0; // position when the transport starts from bar 1
        uint32_t recorded = 0;   // frames written in the take so far
        uint32_t target = 0;     // take length once it's decided, else 0
        uint32_t countIn = 0;    // frames of count-in left
        bool waitSound = false;  // recording starts when the input passes the threshold
        bool spotArmed = false;  // an overdub starts when the loop reaches `spot`
        uint32_t spot = 0;
        uint32_t spotLead = 0;   // frames of lead-in left before it
        uint32_t blend = 0;      // frames of the loop start still to blend with the live input

        // tape head
        int64_t head = 0; // frames, 32.32
        uint32_t sliceStart = 0, sliceLength = 0;
        bool locked = true;
        bool baseLocked = true; // the Speed knob is at "as recorded", whatever a step lock is doing

        // direction (readDirection): where on the tape the bar clock's position is, and which
        // way the head moves from there
        uint32_t playPos = 0;
        int playSign = 1;
        uint8_t direction = kDirForward;
        bool pongBack = false; // ping-pong: this pass of the loop runs backwards
        float freeSign = 1.0f; // ping-pong with the head running free: its current way
        uint8_t randClock = 0xFF, randStep = 0;
        bool randEntered = false;
        bool movingBack = false;

        // step locks, worked out once a block from where the bar clock is
        uint8_t stepNow = 0xFF;
        bool stepEntered = false;
        bool stepRetouch = false; // a note or Reverse: the tape runs free for this step
        bool stepReverse = false;
        uint8_t stepRepeat = 0;
        // A Rec lock: whether the step being played asks for an overdub (decided as the step
        // is entered), whether the overdub running is one a lock began, and the steps whose
        // once-only lock has been spent.
        bool recStep = false, recByLock = false;
        uint8_t recSpent = 0;
        uint8_t stepChance = 7; // a bit a lane: this step's lock fired when its dice were thrown
        uint8_t punch[kPunchKindCount] = {}; // each effect's value 1..8 from Perform, 0 = off
        uint16_t punched = 0;                // a bit per effect that's on
        uint8_t punchStep = 0xFF; // the step a held Repeat keeps, 0xFF while none is held
        float stepRatio = 1.0f;
        uint32_t stepStart = 0, stepLength = 0;
        Param lockParam[2] = { kParamCount, kParamCount };
        float lockValue[2] = { 0.0f, 0.0f };
        float lastL = 0.0f, lastR = 0.0f; // what a jump fades out from
        uint32_t declick = 0;
        float wowPhase = 0.0f, flutterPhase = 0.0f;
        float playGain = 0.0f; // fades the tape in and out on play and stop

        // overdub
        float dubGain = 0.0f; // ramps 0..1 at the punch points
        bool dubbing = false; // the gain is heading up, not down
        bool undoStarted = false;
        uint32_t undoStart = 0, undoCount = 0; // the run of frames whose old audio was kept
        bool undoValid = false, undone = false;
        bool undoLost = false; // this overdub ran out of room to keep what was underneath
        // An overdub with the tape off its recorded speed, or running backwards, is written
        // where the head is and at the head's speed. readTape leaves what writeInput needs:
        int64_t dubStep = 0;             // the head's move a sample, 32.32, last block
        int64_t dubLow = 0, dubSpan = 0; // the stretch of tape the head stays in
        int64_t dubAt = 0;               // where the write is, 32.32
        bool dubAtValid = false;
        float dubPrevL = 0.0f, dubPrevR = 0.0f; // the input sample before, for the frames between
        // Slower than recorded, the input's top is taken off before it's written: two
        // two-pole low-passes a side (a fourth-order Butterworth), set from the speed.
        float dubLp[2][2][2] = {}; // side, stage, state
        float dubLpA[2][3] = {};   // stage, coefficients
        int32_t dubLpStep = 0;     // the speed they were worked out for
        uint32_t fixChunk[2] = { 0, 0 };
        int fixCount = 0;
        uint32_t fixCursor = 0;

        uint8_t peakNow = 0;
        uint8_t meter = 0;

        // chain
        // The modulators' links as a short list, rebuilt when one changes, and what they
        // add up to on each knob this block (0 for a knob nothing is linked to).
        struct ModLink
        {
            uint8_t slot, param;
            float depth;
        };
        ModLink links[kModLinks];
        uint8_t linkCount = 0;
        float modOffset[kParamCount] = {};
        bool tapeFollow = false;      // a Follow modulator is listening to the tape
        uint8_t tapeMeter = 0;        // the tape before the effects, for Follow
        float follow[kModSlots] = {}; // Follow: the loudness it listens to, smoothed
        uint8_t grainsActive = 0;
        uint8_t patternStep = 0;
        float grainClock = 0.0f;
        float warp = 0.0f, warpAim = 0.0f;
        int8_t grainPin = -1; // an eighth of the loop the grains are held to, or -1
        bool grainFrozen = false;
        int64_t grainHold = 0; // where the head was when the grains were frozen, in frames
        int warpDue = 0;
        Filter filter;
        Ring resonators;
        Color color;
        Chorus chorus;
        Smear smear;
        Fold fold;
        Color lofi; // the same device again, for the Lo-fi effect's half of its knobs
        float tremL = 1.0f, tremR = 1.0f;
        float tremPhase = 0.0f;
        Motion motion[kModSlots];
        Rng rng;
        float gainL = 0.0f, gainR = 0.0f, send = 0.0f, modSend = 0.0f, echoSend = 0.0f;
        float liveGain = 0.0f; // fades the input in and out of a live track's chain
        // A live track's rolling store: the last bar of input, kept in the (otherwise unused)
        // start of its tape and written over as the sound goes on, so the pads that need
        // tape have some.
        uint32_t ringLength = 0; // frames; 0 = none
        uint32_t ringPos = 0;    // where this block is written
        bool ring = false;       // the tape is being read as the ring, this block
        bool ringHeld = false;   // a tape punch was down last block: one more to put the head back
        bool live = false;
        bool muted = false;
    };

    void drain();
    void handle(const Message& m);
    void record(int index);
    void closeTake(int index, uint32_t length, uint32_t offset);
    void startOverdub(Track& t);
    void seek(int index, uint32_t frame);
    bool keepUnder(Track& t, uint32_t frame, const int16_t* now);
    void writeAtHead(int index, const float* inL, const float* inR, uint32_t back);
    void finishUndo(Track& t);
    void fixUndoEdges(Track& t);
    void clear(int index);
    void setBar(uint32_t frames);
    bool anyLoop() const;
    bool anyOtherLoop(int index) const;
    float value(int track, Param id) const;
    void linkMods(int track);
    void readDirection(int index);
    void dropRing(Track& t);
    void writeRing(Track& t, const float* inL, const float* inR);
    bool reading(const Track& t) const;
    void readStep(int index);
    void applyScene(int scene);
    void blendScenes(int a, int b, int position);

    // `back` is how many frames behind the track's position the audio belongs: 0 for the
    // input (the latency setting is used), a block for a resample written after the block.
    void writeInput(int index, const float* inL, const float* inR, uint32_t back = 0);
    void readTape(int index, float* left, float* right);
    void addGrains(int index, float mix, float* left, float* right);
    void dropGrains(int index);
    void click(float* left, float* right);
    int16_t* frameAt(const Tape& tape, uint32_t frame) const;
    void sampleAt(const Track& t, int64_t at, float& left, float& right) const;
    void resetLoop(int index);
    void sampleCubic(const Track& t, int64_t at, float& left, float& right) const;
    void publish();

    Pool pool_;
    Track tracks_[kTracks];
    Grain grains_[kGrainPool];
    int grainsActive_ = 0;
    std::atomic<uint8_t> grainCeiling_{ kGrainPool };
    std::atomic<uint8_t> ringBands_{ Ring::kBands };
    std::atomic<uint8_t> lean_{ 0 };
    std::atomic<uint8_t> fineRead_{ 1 };
    TrackView views_[kTracks];
    EngineView view_;
    std::atomic<uint8_t> params_[kTracks][kParamCount];
    std::atomic<int8_t> mods_[kTracks][kModSlots][kParamCount];
    std::atomic<int16_t> globals_[kGlobalCount];
    // steps_ is the pattern each loop is playing: always a copy of bank_[track][pattern_[track]],
    // kept apart so the block reads one table whatever the pattern.
    std::atomic<uint16_t> steps_[kTracks][kSteps][kLanes];
    std::atomic<uint16_t> bank_[kTracks][kPatterns][kSteps][kLanes];
    uint8_t pattern_[kTracks] = {};
    uint8_t patternNext_[kTracks] = { 0xFF, 0xFF, 0xFF, 0xFF };
    uint8_t chainFrom_[kTracks] = {}, chainTo_[kTracks] = { 0xFF, 0xFF, 0xFF, 0xFF };
    void usePattern(int track, int pattern);
    Scene scenes_[kScenes];
    uint8_t pendingScene_ = kNoScene;
    perform::ModModule mod_;
    int modTail_ = 0; // blocks the modulation effect still runs for after the last send
    bool modFreeze_ = false;
    // What each track put into the mix this block, kept while a track is recording the
    // others so it can leave itself out.
    float ownL_[kTracks][kBlock], ownR_[kTracks][kBlock];
    // What each loop put out after its effects, for the tracks that play other loops.
    float feedOutL_[kTracks][kBlock] = {}, feedOutR_[kTracks][kBlock] = {};
    float monitorGain_ = -1.0f; // below 0: not set yet, so the first block doesn't fade
    uint8_t* peaks_[kTracks] = {};
    std::atomic<uint8_t> rescan_[kTracks]; // main loop: rebuild this track's peaks
    uint32_t rescanCell_[kTracks] = {};

    Space space_;
    Clouds clouds_;
    bool cloudsWas_ = false; // Clouds was the shared effect last block
    Echo echo_; // one for all the loops, on a send, running on into the reverb
    float spaceFast_[Space::kFastFloats];

    int16_t* preview_ = nullptr;
    // A scene on its way in: the knobs that glide, where each started, and how far along.
    void morphStep();
    uint8_t morphFrom_[kTracks][kParamCount] = {};
    bool morphing_[kTracks][kParamCount] = {};
    uint32_t morphLeft_ = 0, morphTotal_ = 0;
    uint8_t morphScene_ = 0;
    uint8_t blendSide_ = kNoScene; // the scene a blend by hand last took its choices from
    int16_t* capture_ = nullptr;
    std::atomic<uint32_t> captureWrite_{ 0 }, captureRead_{ 0 }, captureLost_{ 0 };
    std::atomic<bool> captureOn_{ false };
    std::atomic<uint32_t> previewWrite_{ 0 }, previewRead_{ 0 };
    std::atomic<bool> previewDrop_{ false };

    // bar clock
    bool running_ = true;
    uint64_t clock_ = 0; // frames since the transport started
    uint32_t barFrames_ = 0;
    uint32_t barPosition_ = 0;
    bool barFromTempo_ = false;
    float clickPhase_ = 0.0f;
    float clickFreq_ = 0.0f;
    uint32_t clickAge_ = 100000;

    // command queue (single producer: the main loop)
    static constexpr uint32_t kQueue = 64;
    Message queue_[kQueue];
    std::atomic<uint32_t> queueWrite_{ 0 };
    std::atomic<uint32_t> queueRead_{ 0 };

    uint8_t inputPeak_ = 0, outputPeak_ = 0;
    bool startHere_ = false; // a seek while stopped: Play starts from there, once

    std::atomic<uint8_t> dirty_[kTracks][kMaxChunks];
    ChunkQueue<8> lent_;
    bool paging_ = false;
    void dropUndo(Track& t);
};

} // namespace looper

#endif
