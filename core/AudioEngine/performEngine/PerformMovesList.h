#ifndef AUDIOENGINE_PERFORMENGINE_MOVESLIST_H_
#define AUDIOENGINE_PERFORMENGINE_MOVESLIST_H_

// Perform moves as data (plan §5): a pattern's recorded gestures as a tick-sorted list of
// 8-byte events, with the recording rules (merge, replace what you play over) and a replay
// cursor. Platform-free so tests/perform-engine can check it; the firmware glue in
// PerformMoves.cpp adds locking, files and the sequencer hook.

#include <stdint.h>

namespace perform
{

// 1/12 of a step: globalPos * 12 + (uStep - 1) / 4. A 128-step pattern is 1536 ticks.
constexpr int kTicksPerStep = 12;
constexpr int kMaxMoves = 1024;

enum MoveKind : uint8_t
{
    kMoveNone = 0,
    kMoveFxSet = 1,   // target: Perform FX id, value: FX value, tracks: track bits
    kMoveFxClear = 2, // target: Perform FX id, tracks: track bits
    kMoveParam = 3,   // target: slot << 4 | param, value: value * 10
    kMoveThrow = 4,   // target: slot, value: throw index, or -1 for release
    kMoveHold = 5,    // target: slot, value: 0/1
    kMoveMute = 6,    // target: slot, value: 0/1
    kMoveSend = 7,    // target: bus << 4 | source, value: percent
};

struct PerformMove
{
    uint16_t tick;
    uint8_t kind;
    uint8_t target;
    int16_t value;
    uint16_t tracks;
};
static_assert(sizeof(PerformMove) == 8, "PerformMove is stored in files");

constexpr uint32_t kMovesMagic = 0x53564D50; // "PMVS"
constexpr uint16_t kMovesVersion = 1;

struct MovesFile
{
    uint32_t magic;
    uint16_t version;
    uint16_t count;
    uint16_t pattern;
    uint16_t reserved[3];
    PerformMove ev[kMaxMoves];
};
static_assert(sizeof(MovesFile) == 16 + 8 * kMaxMoves, "MovesFile layout");

class MovesList
{
  public:
    void attach(MovesFile* file) { f_ = file; }
    MovesFile* file() const { return f_; }
    void reset(uint16_t pattern); // empty list for a pattern
    bool validate() const;        // after reading a file
    uint16_t count() const { return f_ ? f_->count : 0; }
    const PerformMove& at(int i) const { return f_->ev[i]; }

    // -- recording (the caller locks out the reader) ------------------------------------------
    // Records one gesture at `tick` in a pattern `patternTicks` long. Events of the same key
    // (kind + target, and per track for FX) between the last time this key was recorded and
    // now are replaced, so playing over a move rewrites it instead of layering on it.
    bool record(const PerformMove& m, uint16_t patternTicks);
    void endRecording(); // forget the recorded spans (next pass starts fresh)
    void removeKind(uint8_t kind); // drop every event of a kind

    // -- replay ---------------------------------------------------------------------------------
    // Calls fn(event) for every event between the last tick seen and `tick`. After restart(),
    // the first call catches up on everything up to `tick`. A tick lower than the last one
    // means the pattern wrapped.
    template <typename Fn> void advance(uint16_t tick, Fn&& fn)
    {
        if (f_ == nullptr)
            return;
        if (restart_ || tick < lastTick_)
            cursor_ = 0;
        restart_ = false;
        while (cursor_ < f_->count && f_->ev[cursor_].tick <= tick)
            fn(f_->ev[cursor_++]);
        lastTick_ = tick;
    }
    void restart() { restart_ = true; }

  private:
    struct Key
    {
        uint8_t kind;
        uint8_t target;
        uint16_t track; // one bit for FX, 0 otherwise
        uint16_t lastTick;
        uint8_t used;
        uint8_t age;
    };
    static constexpr int kKeys = 24;

    static bool sameKey(uint8_t kindA, uint8_t kindB);
    Key* findKey(const PerformMove& m, uint16_t track);
    Key* newKey(const PerformMove& m, uint16_t track);
    void removeSpan(const PerformMove& m, uint16_t track, uint16_t from, uint16_t to, uint16_t patternTicks);
    void removeAt(int i);
    bool insert(const PerformMove& m);

    MovesFile* f_ = nullptr;
    Key keys_[kKeys] = {};
    uint8_t keyClock_ = 0;
    uint16_t cursor_ = 0;
    uint16_t lastTick_ = 0;
    bool restart_ = true;
};

} // namespace perform

#endif
