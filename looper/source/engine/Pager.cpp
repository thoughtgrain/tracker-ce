#include "Pager.h"

#include <cstring>

namespace looper
{
namespace
{
// Never more than a track's table holds, whatever a view says.
inline uint32_t chunksOf(uint32_t frames)
{
    const uint32_t n = frames == 0 ? 0 : ((frames - 1) >> kChunkShift) + 1;
    return n > kMaxChunks ? kMaxChunks : n;
}
} // namespace

void Pager::init(Engine* engine, ReelStore* store)
{
    engine_ = engine;
    for (int t = 0; t < kTracks; t++)
        generation_[t] = engine->track(t).generation.load();
    setStore(store);
}

void Pager::setStore(ReelStore* store)
{
    store_ = store;
    engine_->setPaging(store != nullptr);
}

void Pager::forgetCard()
{
    memset(onCard_, 0, sizeof(onCard_));
}

bool Pager::reverse(int track) const
{
    return engine_->track(track).backward.load(std::memory_order_relaxed);
}

bool Pager::headReady(int track) const
{
    const TrackView& view = engine_->track(track);
    const uint32_t n = chunksOf(view.length.load());
    if (n == 0)
        return true;
    const uint32_t head = (view.position.load() >> kChunkShift) % n;
    const bool back = reverse(track);
    for (uint32_t k = 0; k <= kAhead && k < n; k++)
    {
        if (engine_->chunkOf(track, back ? (head + n - k) % n : (head + k) % n) == kNoChunk)
            return false;
    }
    return true;
}

uint32_t Pager::away(int track) const
{
    const TrackView& view = engine_->track(track);
    const TrackState state = view.state.load();
    if (state == TrackState::kEmpty || state == TrackState::kLoading)
        return 0;
    uint32_t n = chunksOf(view.length.load());
    if (state == TrackState::kRecording && n > 0)
        n--; // the chunk being written may not exist yet
    uint32_t count = 0;
    for (uint32_t c = 0; c < n; c++)
        count += engine_->chunkOf(track, c) == kNoChunk ? 1 : 0;
    return count;
}

bool Pager::borrow(uint16_t& poolChunk, uint32_t nowMs)
{
    if (spare_ == kNoChunk)
        engine_->claim(spare_);
    if (spare_ != kNoChunk)
    {
        poolChunk = spare_;
        spare_ = kNoChunk;
        return true;
    }
    // One request at a time, with time for the audio side to answer it.
    if (nowMs - lendAskedMs_ >= 6 && engine_->queueRoom() > 8)
    {
        lendAskedMs_ = nowMs;
        engine_->post(Engine::kLend);
    }
    return false;
}

bool Pager::copyOut(int track, uint32_t frame, int16_t* dest, uint32_t frames)
{
    bool ok = true;
    while (frames > 0)
    {
        const uint32_t c = frame >> kChunkShift, at = frame & kChunkMask;
        const uint32_t n = frames < kChunkFrames - at ? frames : kChunkFrames - at;
        // Read the table once: if the chunk is let go of right after, its memory still holds
        // the audio until this same loop wipes it.
        const uint16_t chunk = engine_->chunkOf(track, c);
        if (chunk != kNoChunk)
            memcpy(dest, engine_->chunkMemory(chunk) + 2 * at, n * 4);
        else if (store_ == nullptr || !store_->read(track, c * kChunkBytes + at * 4, dest, n * 4))
        {
            memset(dest, 0, n * 4);
            ok = false;
        }
        dest += 2 * n;
        frame += n;
        frames -= n;
    }
    return ok;
}

// Brings in the missing chunk a head will reach soonest.
bool Pager::pageIn(uint32_t nowMs)
{
    int bestTrack = -1;
    uint32_t bestChunk = 0, bestRank = ~0u;
    for (int t = 0; t < kTracks; t++)
    {
        const TrackView& view = engine_->track(t);
        const TrackState state = view.state.load();
        if (state != TrackState::kPlaying && state != TrackState::kOverdubbing && state != TrackState::kStopped)
            continue;
        const uint32_t n = chunksOf(view.length.load());
        if (n == 0)
            continue;
        const uint32_t head = (view.position.load() >> kChunkShift) % n;
        const bool back = reverse(t);
        for (uint32_t k = 0; k <= kAhead && k < n; k++)
        {
            const uint32_t c = back ? (head + n - k) % n : (head + k) % n;
            if (engine_->chunkOf(t, c) != kNoChunk)
                continue;
            // A stopped track waits behind the ones that are sounding.
            const uint32_t rank = k + (state == TrackState::kStopped ? kAhead + 1 : 0);
            if (rank < bestRank)
            {
                bestRank = rank;
                bestTrack = t;
                bestChunk = c;
            }
            break;
        }
    }
    starved_ = false;
    if (bestTrack < 0)
        return false;

    uint16_t chunk;
    if (engine_->queueRoom() < 8)
        return false;
    if (!borrow(chunk, nowMs))
    {
        starved_ = true;
        return false;
    }
    if (!store_->read(bestTrack, bestChunk * kChunkBytes, engine_->chunkMemory(chunk), kChunkBytes))
    {
        // The card went away or the file is short: silence is better than what the memory
        // happened to hold.
        memset(engine_->chunkMemory(chunk), 0, kChunkBytes);
        failures_++;
    }
    reads_++;
    if (!engine_->post(Engine::kInstall, (uint8_t)bestTrack, (int32_t)bestChunk, chunk))
        spare_ = chunk; // queue full: the read is repeated next pass
    return true;
}

// Frees memory: copies the chunk that will be needed last to the card if the card's copy is
// stale, and asks the engine to let go of it once it isn't.
bool Pager::makeRoom(uint32_t nowMs)
{
    int bestTrack = -1;
    uint32_t bestChunk = 0, bestScore = 0;
    bool anyUndo = false;
    for (int t = 0; t < kTracks; t++)
    {
        const TrackView& view = engine_->track(t);
        const TrackState state = view.state.load();
        const uint32_t frames = view.length.load();
        if (state == TrackState::kEmpty || state == TrackState::kCountIn)
            continue;

        if (state == TrackState::kLoading)
        {
            // Being filled from a file: every chunk it has is complete.
            for (uint32_t c = 0; c < kMaxChunks; c++)
            {
                if (engine_->chunkOf(t, c) != kNoChunk && bestScore < 1)
                {
                    bestScore = 1;
                    bestTrack = t;
                    bestChunk = c;
                }
            }
            continue;
        }
        if (state == TrackState::kRecording)
        {
            // A first take: oldest first, never the first chunk or the newest two.
            const uint32_t writing = frames >> kChunkShift;
            for (uint32_t c = 1; c + 2 <= writing && c < kMaxChunks; c++)
            {
                const uint32_t score = writing - c + 1;
                if (engine_->chunkOf(t, c) != kNoChunk && score > bestScore)
                {
                    bestScore = score;
                    bestTrack = t;
                    bestChunk = c;
                    break; // the lowest c is the oldest
                }
            }
            continue;
        }
        const uint32_t n = chunksOf(frames);
        if (n <= kAhead + 3)
            continue; // short enough to live in memory whole
        const uint32_t head = (view.position.load() >> kChunkShift) % n;
        const bool back = reverse(t);
        for (uint32_t c = 0; c < n; c++)
        {
            if (engine_->chunkOf(t, c) == kNoChunk)
                continue;
            if (engine_->hasUndo(t, c))
            {
                anyUndo = true;
                continue;
            }
            // How many chunks until the head gets here, the way it's moving.
            const uint32_t distance = back ? (head + n - c) % n : (c + n - head) % n;
            if (distance <= kAhead + 1 || distance >= n - 2)
                continue;
            if (distance > bestScore)
            {
                bestScore = distance;
                bestTrack = t;
                bestChunk = c;
            }
        }
    }

    if (bestTrack < 0)
    {
        // Nothing can go, and the usual reason is a long overdub's undo. Memory for playing
        // comes before undo.
        if (anyUndo && nowMs - dropAskedMs_ >= 500)
        {
            dropAskedMs_ = nowMs;
            for (int t = 0; t < kTracks; t++)
                engine_->post(Engine::kDropUndo, (uint8_t)t);
        }
        return false;
    }

    if (engine_->isDirty(bestTrack, bestChunk) || !onCard(bestTrack, bestChunk))
    {
        const uint16_t chunk = engine_->chunkOf(bestTrack, bestChunk);
        if (chunk == kNoChunk)
            return false;
        engine_->clearDirty(bestTrack, bestChunk);
        if (store_->write(bestTrack, bestChunk * kChunkBytes, engine_->chunkMemory(chunk), kChunkBytes))
        {
            setOnCard(bestTrack, bestChunk, true);
        }
        else
        {
            engine_->markDirty(bestTrack, bestChunk);
            failures_++;
        }
        writes_++;
        return true;
    }
    // Clean and on the card. One request per audio block is all the engine can answer.
    if (nowMs - evictAskedMs_ >= 3 && engine_->queueRoom() > 8)
    {
        evictAskedMs_ = nowMs;
        engine_->post(Engine::kEvict, (uint8_t)bestTrack, (int32_t)bestChunk);
    }
    return false;
}

bool Pager::update(uint32_t nowMs)
{
    if (store_ == nullptr)
        return false;
    for (int t = 0; t < kTracks; t++)
    {
        const uint32_t generation = engine_->track(t).generation.load();
        if (generation != generation_[t])
        {
            generation_[t] = generation;
            memset(onCard_ + (uint32_t)t * kRow, 0, kRow);
            store_->discard(t);
        }
    }
    if (pageIn(nowMs))
        return true;
    if (starved_ || engine_->poolFree() < kLowWater)
        return makeRoom(nowMs);
    return false;
}

} // namespace looper
