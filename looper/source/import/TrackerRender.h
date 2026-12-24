// Tracker projects, read and played back offline: one sample track of one pattern rendered to
// stereo audio, which the import page then loads into a loop.
//
// This isn't the tracker's engine. That one is a real-time audio graph tied to the whole
// tracker firmware; what a loop needs is one pass over 128 steps, and it can take as long as
// it likes. So this reads the tracker's own files (project.mt, the .mtp patterns, .pti and
// .mti instruments) and plays them the way the tracker's code does: a track is one voice, a
// note cuts the one before it, and the step effects that shape a sample track are applied.
// The maths (pitch, points, envelope, filter, pan, volume) follows core/libs/Audio/play_memory*,
// effect_envelope, filter_variable and core/AudioEngine/mtAudioEngine. What isn't played is
// counted, so the page can say so: wavetable and granular instruments, the chord, arp and
// random effects, LFOs and the sends.
//
// Main loop only: everything here goes to the card.
#ifndef LOOPER_TRACKER_RENDER_H_
#define LOOPER_TRACKER_RENDER_H_

#include <cstdint>

namespace looper
{
// The card, with the two things a WAV reader doesn't need: reading from anywhere in a file,
// and finding an instrument by the number its name starts with.
class ImportCard
{
  public:
    virtual ~ImportCard() = default;
    virtual bool exists(const char* path) = 0;
    virtual bool open(const char* path) = 0;
    virtual uint32_t size() = 0;
    virtual int32_t readAt(uint32_t at, void* dest, uint32_t bytes) = 0;
    virtual void close() = 0;
    // The file in `dir` named "<number> <anything>.pti" (the number with or without a
    // leading zero). False if there is none.
    virtual bool findNumbered(const char* dir, int number, char* out, int size) = 0;
};

class TrackerRender
{
  public:
    static constexpr int kTracks = 8; // sample tracks of a pattern
    static constexpr int kSteps = 128;
    static constexpr int kInstruments = 48; // sample instruments
    static constexpr int kPatterns = 255;
    static constexpr uint32_t kRate = 44100;
    static constexpr uint32_t kCacheFrames = 4096;
    static constexpr int kPath = 128;

    // What a pattern holds, for the page: which tracks have something a loop can be made of.
    struct PatternInfo
    {
        bool found = false;
        uint8_t steps = 0;             // how long it is
        uint16_t notes[kTracks] = {};  // notes on sample instruments
        uint16_t others[kTracks] = {}; // notes on MIDI or synth instruments
    };

    // What was left out of a render. One bit per kind.
    enum Skipped : uint32_t
    {
        kSkipWavetable = 1u << 0,
        kSkipGranular = 1u << 1,
        kSkipChord = 1u << 2,
        kSkipRandom = 1u << 3,
        kSkipLfo = 1u << 4,
        kSkipSends = 1u << 5,
        kSkipMissing = 1u << 6, // an instrument's file or audio wasn't found
        kSkipTempo = 1u << 7,   // not skipped, but the pattern changes tempo: it won't sit on bars
        kSkipEnvelope = 1u << 8,
    };

    struct Instrument
    {
        char path[kPath];
        uint32_t frames, dataAt;
        float cutoff, resonance, envAmount, envSustain;
        uint16_t start, loop1, loop2, end, glide;
        uint16_t envDelay, envAttack, envHold, envDecay, envRelease;
        uint16_t slices[48];
        int16_t pan;
        int8_t tune, fineTune, tuneResample;
        uint8_t state; // 0 not looked at, 1 ready, 2 can't be played
        uint8_t playMode, filterType, filterOn, volume, overdrive, bitDepth;
        uint8_t sliceCount, selectedSlice, playThru, envOn, envLoop;
        uint8_t channels;    // 1 or 2
        uint8_t interleaved; // a WAV: left and right alternate. A .pti keeps them apart
        uint8_t frameBytes;  // of a WAV: 2, 3 or 4 a sample
    };

    // 4-byte aligned, and stays valid.
    static constexpr uint32_t kWorkBytes = ((kInstruments * sizeof(Instrument) + 3) & ~3u) +
                                           kCacheFrames * 2 * sizeof(int16_t) + kSteps * 8 +
                                           (kSteps + 1) * 4;
    void init(ImportCard* card, uint8_t* work);

    // A project folder ("/Projects/My song"). False if it isn't one.
    bool openProject(const char* folder);
    float tempo() const { return tempo_; }
    const char* projectName() const { return name_; }
    bool patternExists(int number);
    bool inspect(int number, PatternInfo& info);

    // Start rendering a track (0..7) of a pattern (1..255). False if there's nothing to play.
    bool begin(int pattern, int track);
    uint32_t totalFrames() const { return total_; }
    // Up to `frames` stereo frames. `got` can be 0 while the pattern is run through once to
    // find what's still ringing when it comes round. False once it has all been handed over.
    bool render(int16_t* out, uint32_t frames, uint32_t& got);
    uint32_t done() const { return pass_ == 0 ? now_ / 2 : total_ / 2 + now_ / 2; } // of total_
    uint32_t skipped() const { return skipped_; }
    void end();

  private:
    struct Fx
    {
        uint8_t type, value;
    };
    struct Step
    {
        int8_t note;
        uint8_t instrument;
        Fx fx[2];
        int8_t volume, micro;
    };
    bool patternPath(int number, char* out) const;
    bool readTrack(int number, int track, uint8_t* steps, uint8_t& last);
    Step stepAt(int index) const;
    bool timeline(int number);
    bool loadInstrument(int index);
    bool parseWav(Instrument& in);
    int16_t sampleAt(uint32_t frame, int channel);
    void fill(uint32_t base);
    int fxValue(uint8_t type) const;
    void applyStep(int index);
    void trigger(int note, bool rolled);
    void applyLive();
    void noteOff(int kind);
    void setFilter();
    void voice(int16_t* out, uint32_t frames);
    uint32_t nextEvent() const;

    ImportCard* card_ = nullptr;
    Instrument* instruments_ = nullptr;
    int16_t* cache_ = nullptr;   // kCacheFrames left, then kCacheFrames right
    uint8_t* steps_ = nullptr;   // the track being rendered: 128 steps of 8 bytes
    uint32_t* bounds_ = nullptr; // where each step starts, in frames; one more than steps
    char folder_[kPath] = {};
    char name_[34] = {};
    float tempo_ = 130.0f;
    bool interpolate_ = true;
    int tracksInFile_ = 0, stepBytes_ = 8;

    // The render
    uint32_t total_ = 0, now_ = 0, skipped_ = 0;
    int pass_ = 0, step_ = 0, last_ = 0;
    bool stepApplied_ = false;
    uint32_t triggerAt_ = 0, offAt_ = 0, rollAt_ = 0, rollEvery_ = 0, startAt_ = 0;
    int rollKind_ = 0, rollNote_ = 0, rollVolume_ = 0;
    int pendingNote_ = -1, pendingInstrument_ = -1;
    bool stepTimed_ = false;
    uint32_t stepLength_ = 0;
    bool pendingRolled_ = false;
    Fx active_[2] = {};
    int stepVolume_ = -1;
    bool lastChance_ = true;
    uint8_t chanceCount_ = 0;
    uint32_t random_ = 0x2545F491u;

    // The voice
    int cached_ = -1; // instrument whose audio is in the cache
    uint32_t cacheBase_ = 0, cacheCount_ = 0;
    int instrument_ = -1;
    bool sounding_ = false;
    int64_t pos_ = 0, rate_ = 0;
    float ratio_ = 1.0f, ratioTarget_ = 1.0f, ratioStep_ = 0.0f;
    uint32_t ratioLeft_ = 0;
    bool havePrevious_ = false;
    int dir_ = 1, mode_ = 0;
    bool looping_ = false;
    uint32_t regionStart_ = 0, regionEnd_ = 0, loopLow_ = 0, loopHigh_ = 0;
    float gainL_ = 1.0f, gainR_ = 1.0f, gainNowL_ = 0.0f, gainNowR_ = 0.0f;
    float level_ = 0.0f, levelStep_ = 0.0f;
    uint32_t stageLeft_ = 0;
    int stage_ = 0;
    uint32_t fadeLeft_ = 0; // the short fade a cut or a retrigger ends in
    float f_ = 0.0f, damp_ = 1.0f;
    float low_[2] = {}, band_[2] = {};
    bool filterOn_ = false;
    int filterType_ = 0;
    float drive_ = 0.0f;
    int bitMask_ = 0xFFFF;
    int note_ = 60;
};

} // namespace looper

#endif
