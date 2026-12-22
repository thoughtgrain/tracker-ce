// Where loops live: a pool of fixed-size chunks shared by all four tracks.
//
// A track doesn't own a fixed slice of memory. It takes chunks as it records, so one long
// loop and three short ones fit as well as four equal ones. A track's tape is a table of
// chunk numbers; kNoChunk in the table means "not in memory" and reads as silence, which is
// the hook for paging long loops in from the SD card.
//
// Threads: the audio interrupt takes and gives chunks; the main loop zeroes the ones that
// came back and hands them out again. The two sides only meet in two single-producer,
// single-consumer queues, so neither ever waits for the other.
#ifndef LOOPER_TAPE_H_
#define LOOPER_TAPE_H_

#include <atomic>
#include <cstdint>
#include <cstring>

namespace looper
{
constexpr int kTracks = 4;
constexpr int kBlock = 128; // frames per audio block, as the platform delivers them

constexpr uint32_t kChunkShift = 14;
constexpr uint32_t kChunkFrames = 1u << kChunkShift; // 0.37 s
constexpr uint32_t kChunkMask = kChunkFrames - 1;
constexpr uint32_t kChunkBytes = kChunkFrames * 4; // stereo, 16-bit
constexpr uint32_t kMaxChunks = 1024;              // per track: 6 min 20 s
constexpr uint32_t kMaxFrames = kMaxChunks * kChunkFrames;
constexpr uint32_t kMinTakeFrames = 2048; // a shorter take is a slip of the finger
constexpr uint16_t kNoChunk = 0xFFFF;

// One writer, one reader, no locks. Capacity must be a power of two.
template <int N> class ChunkQueue
{
  public:
    bool push(uint16_t v)
    {
        const uint32_t w = write_.load(std::memory_order_relaxed);
        if (w - read_.load(std::memory_order_acquire) >= (uint32_t)N)
            return false;
        items_[w & (N - 1)] = v;
        write_.store(w + 1, std::memory_order_release);
        return true;
    }
    bool pop(uint16_t& v)
    {
        const uint32_t r = read_.load(std::memory_order_relaxed);
        if (r == write_.load(std::memory_order_acquire))
            return false;
        v = items_[r & (N - 1)];
        read_.store(r + 1, std::memory_order_release);
        return true;
    }
    uint32_t count() const
    {
        return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire);
    }

  private:
    uint16_t items_[N];
    std::atomic<uint32_t> write_{ 0 };
    std::atomic<uint32_t> read_{ 0 };
};

class Pool
{
  public:
    // Main loop, before audio starts. Every chunk begins on the "to zero" side.
    void init(uint8_t* memory, uint32_t bytes)
    {
        memory_ = memory;
        total_ = bytes / kChunkBytes;
        if (total_ > kQueue)
            total_ = kQueue;
        for (uint32_t c = 0; c < total_; c++)
            dirty_.push((uint16_t)c);
    }

    // Audio interrupt. A chunk from here is all zeroes.
    uint16_t take()
    {
        uint16_t c = kNoChunk;
        clean_.pop(c);
        return c;
    }
    void give(uint16_t chunk)
    {
        if (chunk != kNoChunk)
            dirty_.push(chunk);
    }

    // Main loop: zeroes one returned chunk. True if there was one.
    bool service()
    {
        uint16_t c;
        if (!dirty_.pop(c))
            return false;
        memset(data(c), 0, kChunkBytes);
        clean_.push(c);
        return true;
    }

    int16_t* data(uint16_t chunk) const
    {
        return reinterpret_cast<int16_t*>(memory_ + (uint32_t)chunk * kChunkBytes);
    }
    uint32_t total() const { return total_; }
    uint32_t ready() const { return clean_.count(); }   // chunks a take can use right now
    uint32_t pending() const { return dirty_.count(); } // still to be zeroed

  private:
    static constexpr uint32_t kQueue = 512;
    uint8_t* memory_ = nullptr;
    uint32_t total_ = 0;
    ChunkQueue<kQueue> clean_;
    ChunkQueue<kQueue> dirty_;
};

// A track's audio: the loop, and what was under the last overdub.
struct Tape
{
    uint16_t chunk[kMaxChunks];
    uint16_t undo[kMaxChunks];

    void reset()
    {
        for (uint32_t i = 0; i < kMaxChunks; i++)
        {
            chunk[i] = kNoChunk;
            undo[i] = kNoChunk;
        }
    }
};

} // namespace looper

#endif
