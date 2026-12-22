// Long loops: the part of a loop the tape head isn't near lives on the SD card.
//
// The Tracker has 16 MB of loop memory, which is about a minute and a half of stereo shared
// by four tracks and their undo. The engine already keeps a loop as a table of 0.37 s chunks;
// the pager moves chunks between memory and a file per track, so that what's in memory is
// what the heads are about to need. Nothing happens until memory runs low: short loops never
// touch the card.
//
// It runs in the main loop, one piece of card work per update(), and talks to the engine the
// way everything else does: commands in, views out. The rules that keep it safe:
//   - A chunk leaves memory only when the card holds an identical copy. Whatever writes to a
//     chunk marks it dirty; the pager clears that mark *before* copying the chunk out, so a
//     write that lands during the copy marks it again and it's copied again.
//   - The audio side has the last word on letting go: it refuses a chunk that is dirty, under
//     or next to a head, or holds undo audio.
//   - A head that reaches audio still on the card plays silence and counts an underrun.
#ifndef LOOPER_PAGER_H_
#define LOOPER_PAGER_H_

#include "Engine.h"

namespace looper
{
// Where chunks go. One stream of bytes per track; offsets are multiples of kChunkBytes for
// whole chunks, anywhere for reads.
class ReelStore
{
  public:
    virtual bool read(int track, uint32_t offset, void* dest, uint32_t bytes) = 0;
    virtual bool write(int track, uint32_t offset, const void* source, uint32_t bytes) = 0;
    // The track was cleared: what's stored for it is no longer anything.
    virtual void discard(int track) = 0;

  protected:
    ~ReelStore() = default;
};

class Pager
{
  public:
    // How many chunks ahead of a head are kept in memory (about 1.1 s at the recorded speed,
    // half that at double speed), and how much free memory the pager tries to keep (about
    // 6 s of recording).
    static constexpr uint32_t kAhead = 3;
    static constexpr uint32_t kLowWater = 16;

    // `store` may be nullptr: no card, no paging, and the engine behaves as it does alone.
    void init(Engine* engine, ReelStore* store);
    void setStore(ReelStore* store);
    // Forget every copy on the card. Only right when nothing is away(): the card is about
    // to be handed to a computer, and what it holds afterwards can't be trusted.
    void forgetCard();
    bool enabled() const { return store_ != nullptr; }

    // Main loop, every pass. True if it read or wrote the card.
    bool update(uint32_t nowMs);

    // A loop's audio wherever it is, for saving and copying.
    bool copyOut(int track, uint32_t frame, int16_t* dest, uint32_t frames);
    // A free chunk of memory for the caller to fill and hand to the engine with kInstall.
    // False when there isn't one yet: ask again next pass.
    bool borrow(uint16_t& poolChunk, uint32_t nowMs);

    uint32_t reads() const { return reads_; }
    uint32_t writes() const { return writes_; }
    uint32_t failures() const { return failures_; }
    // True when everything the head needs for the next second is in memory.
    bool headReady(int track) const;
    // Chunks of this track that are only on the card right now.
    uint32_t away(int track) const;

  private:
    // One bit per chunk: the card holds a copy (which may be stale: see the dirty marks).
    static constexpr uint32_t kRow = kMaxChunks / 8;
    bool onCard(int t, uint32_t c) const { return c < kMaxChunks && ((onCard_[(uint32_t)t * kRow + (c >> 3)] >> (c & 7)) & 1); }
    void setOnCard(int t, uint32_t c, bool on)
    {
        if (t < 0 || t >= kTracks || c >= kMaxChunks)
            return;
        if (on)
            onCard_[(uint32_t)t * kRow + (c >> 3)] |= (uint8_t)(1u << (c & 7));
        else
            onCard_[(uint32_t)t * kRow + (c >> 3)] &= (uint8_t)~(1u << (c & 7));
    }
    bool reverse(int track) const;
    bool pageIn(uint32_t nowMs);
    bool makeRoom(uint32_t nowMs);

    Engine* engine_ = nullptr;
    ReelStore* store_ = nullptr;
    uint8_t onCard_[kTracks * kRow] = {};
    uint32_t generation_[kTracks] = {};
    uint16_t spare_ = kNoChunk; // a borrowed chunk waiting to be filled
    uint32_t lendAskedMs_ = 0, evictAskedMs_ = 0, dropAskedMs_ = 0;
    bool starved_ = false; // a page-in is waiting for memory
    uint32_t reads_ = 0, writes_ = 0, failures_ = 0;
};

} // namespace looper

#endif
