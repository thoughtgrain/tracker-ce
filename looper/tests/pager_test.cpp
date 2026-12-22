// Pager tests. Two engines get the same input and the same commands. One has room for
// everything; the other has 18 seconds of memory, a pager and a pretend card. If paging is
// right, nobody can hear the difference: the outputs must match sample for sample.
//
//   make -C looper test
#include "engine/Pager.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

using namespace looper;

namespace
{
int gFailures = 0;
int gChecks = 0;

#define CHECK(cond)                                                              \
    do                                                                           \
    {                                                                            \
        gChecks++;                                                               \
        if (!(cond))                                                             \
        {                                                                        \
            gFailures++;                                                         \
            printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                        \
    } while (0)

// The card: a growing byte array per track.
class MemStore final : public ReelStore
{
  public:
    bool read(int track, uint32_t offset, void* dest, uint32_t bytes) override
    {
        if (offset + bytes > data[track].size())
            return false;
        memcpy(dest, data[track].data() + offset, bytes);
        readBytes += bytes;
        return true;
    }
    bool write(int track, uint32_t offset, const void* source, uint32_t bytes) override
    {
        if (data[track].size() < offset + bytes)
            data[track].resize(offset + bytes);
        memcpy(data[track].data() + offset, source, bytes);
        writtenBytes += bytes;
        return true;
    }
    void discard(int track) override { data[track].clear(); }

    std::vector<uint8_t> data[kTracks];
    uint64_t readBytes = 0, writtenBytes = 0;
};

// Input that never repeats, so audio put back in the wrong place can't pass for right.
int16_t inputAt(uint64_t frame, int channel)
{
    uint32_t x = (uint32_t)(frame * 2654435761u) ^ (uint32_t)(frame >> 7) ^ (channel ? 0x5bd1e995u : 0);
    x ^= x >> 15;
    x *= 0x2c1b3c6du;
    x ^= x >> 12;
    // A slow wave plus noise: loud enough to see, with headroom for an overdub on top.
    const int wave = (int)((frame / 3) % 4000) - 2000;
    return (int16_t)(wave + (int)(x % 2001) - 1000);
}

struct Twin
{
    static constexpr uint32_t kSmallChunks = 48; // 17.8 s

    std::vector<uint8_t> bigMemory, smallMemory;
    Engine* big;
    Engine* small;
    Pager pager;
    MemStore card;
    uint64_t frame = 0;
    uint64_t blocks = 0;
    bool silent = false;
    uint64_t compared = 0, different = 0;
    bool compare = true;

    Twin()
        : bigMemory(31 * 1024 * 1024), smallMemory(Engine::reservedBytes() + kSmallChunks * kChunkBytes),
          big(new Engine), small(new Engine)
    {
        big->init(bigMemory.data(), (uint32_t)bigMemory.size());
        small->init(smallMemory.data(), (uint32_t)smallMemory.size());
        while (big->service() || small->service())
        {
        }
        pager.init(small, &card);
        post(Engine::kSetGlobal, 0, kMonitor, 0);
        run(1);
    }
    ~Twin()
    {
        delete big;
        delete small;
    }

    void post(Engine::Command c, int track = 0, int a = 0, int b = 0)
    {
        big->post(c, (uint8_t)track, a, b);
        small->post(c, (uint8_t)track, a, b);
    }
    uint32_t nowMs() const { return (uint32_t)(blocks * kBlock * 1000 / 44100); }

    void run(int count)
    {
        int16_t in[kBlock * 2], l[2][kBlock], r[2][kBlock];
        for (int b = 0; b < count; b++)
        {
            for (int i = 0; i < kBlock; i++)
            {
                in[2 * i] = silent ? 0 : inputAt(frame + i, 0);
                in[2 * i + 1] = silent ? 0 : inputAt(frame + i, 1);
            }
            frame += kBlock;
            blocks++;
            big->render(in, l[0], r[0]);
            small->render(in, l[1], r[1]);
            // The main loop gets a few passes per audio block on the device.
            for (int pass = 0; pass < 3; pass++)
            {
                big->service();
                small->service();
                pager.update(nowMs());
            }
            if (compare)
            {
                compared += kBlock;
                if (memcmp(l[0], l[1], sizeof(l[0])) != 0 || memcmp(r[0], r[1], sizeof(r[0])) != 0)
                    different += kBlock;
            }
        }
    }
    void seconds(double s) { run((int)(s * 44100.0 / kBlock)); }
    // Starts counting differences afresh.
    void mark() { compared = different = 0; }
};

void testLongTake()
{
    printf("a take three times the size of memory, played, overdubbed and reversed\n");
    Twin t;
    t.post(Engine::kRecord, 0);
    t.seconds(55.0);
    CHECK(t.pager.away(0) > 0); // it really has gone to the card while still recording
    t.post(Engine::kRecord, 0);
    t.run(4);
    CHECK(t.big->track(0).state.load() == TrackState::kPlaying);
    CHECK(t.small->track(0).state.load() == TrackState::kPlaying);
    const uint32_t length = t.big->track(0).length.load();
    CHECK(length == t.small->track(0).length.load());
    CHECK(length > 50 * 44100u);
    printf("  loop %.1f s, memory %.1f s, %u chunks on the card, %llu KB written\n", length / 44100.0,
           Twin::kSmallChunks * kChunkFrames / 44100.0, (unsigned)t.pager.away(0),
           (unsigned long long)(t.card.writtenBytes / 1024));

    // Two full turns of the loop.
    t.silent = true;
    t.mark();
    t.seconds(2.0 * length / 44100.0 + 1.0);
    CHECK(t.different == 0);
    CHECK(t.small->track(0).underruns.load() == 0);
    printf("  playback: %llu of %llu frames differ, %u underruns\n", (unsigned long long)t.different,
           (unsigned long long)t.compared, (unsigned)t.small->track(0).underruns.load());

    // What a save would write: the whole loop, wherever each piece is.
    {
        std::vector<int16_t> a(length * 2), b(length * 2);
        t.big->readFrames(0, 0, a.data(), length);
        CHECK(t.pager.copyOut(0, 0, b.data(), length));
        CHECK(a == b);
    }

    // An overdub longer than memory. The big engine keeps its undo; the small one can't,
    // and has to carry on recording anyway.
    t.silent = false;
    t.mark();
    t.post(Engine::kRecord, 0);
    t.seconds(30.0);
    CHECK(t.small->track(0).state.load() == TrackState::kOverdubbing);
    t.post(Engine::kRecord, 0);
    t.silent = true;
    t.seconds(1.0);
    CHECK(t.small->track(0).state.load() == TrackState::kPlaying);
    CHECK(t.big->track(0).undo.load() == 1);
    CHECK(t.small->track(0).undo.load() == 0);
    t.seconds(length / 44100.0 + 1.0);
    CHECK(t.different == 0);
    CHECK(t.small->track(0).underruns.load() == 0);
    printf("  overdub: %llu of %llu frames differ, %u underruns\n", (unsigned long long)t.different,
           (unsigned long long)t.compared, (unsigned)t.small->track(0).underruns.load());
    {
        std::vector<int16_t> a(length * 2), b(length * 2);
        t.big->readFrames(0, 0, a.data(), length);
        CHECK(t.pager.copyOut(0, 0, b.data(), length));
        CHECK(a == b);
    }

    // Backwards: the pager has to fetch on the other side of the head.
    t.mark();
    t.post(Engine::kSetParam, 0, kTapeSpeed, 40);
    t.seconds(25.0);
    CHECK(t.different == 0);
    CHECK(t.small->track(0).underruns.load() == 0);
    printf("  reverse: %llu of %llu frames differ, %u underruns\n", (unsigned long long)t.different,
           (unsigned long long)t.compared, (unsigned)t.small->track(0).underruns.load());

    // Double speed forwards.
    t.mark();
    t.post(Engine::kSetParam, 0, kTapeSpeed, 160);
    t.seconds(25.0);
    CHECK(t.different == 0);
    CHECK(t.small->track(0).underruns.load() == 0);
    printf("  double speed: %llu of %llu frames differ, %u underruns\n", (unsigned long long)t.different,
           (unsigned long long)t.compared, (unsigned)t.small->track(0).underruns.load());

    // A jump lands on audio that's on the card: a gap is allowed, and it must end.
    t.post(Engine::kSetParam, 0, kTapeSpeed, 120);
    t.seconds(3.0);
    t.post(Engine::kJump, 0, 5);
    t.seconds(1.0);
    const uint32_t gaps = t.small->track(0).underruns.load();
    t.mark();
    t.seconds(10.0);
    CHECK(t.different == 0);
    CHECK(t.small->track(0).underruns.load() == gaps);
    printf("  jump: a gap of %u blocks (%.0f ms), then identical again\n", (unsigned)gaps, gaps * kBlock / 44.1);

    // Clearing gives everything back, on the card too.
    t.post(Engine::kClear, 0);
    t.seconds(2.0);
    CHECK(t.small->poolFree() == Twin::kSmallChunks);
    CHECK(t.card.data[0].empty());
}

void testSecondTrackAndLoad()
{
    printf("a long loop loaded piece by piece beside a recorded one\n");
    Twin t;
    // A short recorded loop first: it sets the bar.
    t.post(Engine::kRecord, 0);
    t.seconds(4.0);
    t.post(Engine::kRecord, 0);
    t.run(4);
    const uint32_t bar = t.big->view().barFrames.load();
    CHECK(bar > 0 && bar == t.small->view().barFrames.load());

    // Forty seconds of "file" for track 2. The big engine takes it whole; the small one is
    // fed a chunk at a time through borrowed memory, the way a project loads.
    const uint32_t frames = (40 * 44100u / bar) * bar;
    std::vector<int16_t> file(frames * 2);
    for (uint32_t f = 0; f < frames; f++)
    {
        file[2 * f] = inputAt(1000000 + f, 0);
        file[2 * f + 1] = inputAt(1000000 + f, 1);
    }
    t.silent = true;
    t.big->post(Engine::kReserve, 1, (int32_t)frames);
    t.small->post(Engine::kAdopt, 1);
    t.run(2);
    CHECK(t.big->track(1).state.load() == TrackState::kLoading);
    CHECK(t.small->track(1).state.load() == TrackState::kLoading);
    CHECK(t.big->loadWrite(1, 0, file.data(), frames));
    uint32_t done = 0;
    int guard = 0;
    while (done < frames && guard++ < 200000)
    {
        uint16_t chunk;
        if (t.pager.borrow(chunk, t.nowMs()))
        {
            const uint32_t n = frames - done < kChunkFrames ? frames - done : kChunkFrames;
            int16_t* memory = t.small->chunkMemory(chunk);
            memset(memory, 0, kChunkBytes);
            memcpy(memory, file.data() + 2 * done, n * 4);
            t.small->markDirty(1, done >> kChunkShift);
            CHECK(t.small->post(Engine::kInstall, 1, (int32_t)(done >> kChunkShift), chunk));
            done += n;
        }
        t.run(1);
    }
    CHECK(done == frames);
    // Both become loops in the same audio block, so they sit at the same place in the bar.
    t.post(Engine::kLoaded, 1, (int32_t)frames, 0);
    t.run(2);
    t.post(Engine::kPlayStop, 1);
    t.run(2);
    CHECK(t.big->track(1).state.load() == TrackState::kPlaying);
    CHECK(t.small->track(1).state.load() == TrackState::kPlaying);
    CHECK(t.pager.away(1) > 0);

    t.mark();
    t.seconds(2.0 * frames / 44100.0);
    CHECK(t.different == 0);
    CHECK(t.small->track(1).underruns.load() == 0);
    printf("  %.0f s loaded into %.1f s of memory: %llu of %llu frames differ, %u underruns\n", frames / 44100.0,
           Twin::kSmallChunks * kChunkFrames / 44100.0, (unsigned long long)t.different,
           (unsigned long long)t.compared, (unsigned)t.small->track(1).underruns.load());
    printf("  card traffic: %llu KB written, %llu KB read\n", (unsigned long long)(t.card.writtenBytes / 1024),
           (unsigned long long)(t.card.readBytes / 1024));
}

void testNoCardNoChange()
{
    printf("without a card the engine is left alone\n");
    std::vector<uint8_t> memory(Engine::reservedBytes() + 8 * kChunkBytes);
    Engine engine;
    engine.init(memory.data(), (uint32_t)memory.size());
    while (engine.service())
    {
    }
    Pager pager;
    pager.init(&engine, nullptr);
    CHECK(!pager.enabled());
    int16_t in[kBlock * 2] = {}, l[kBlock], r[kBlock];
    engine.post(Engine::kRecord, 0);
    for (int b = 0; b < 2000; b++)
    {
        engine.render(in, l, r);
        engine.service();
        CHECK(!pager.update((uint32_t)(b * 3)));
    }
    // Memory ran out at 8 chunks and the take closed itself, as it always did.
    CHECK(engine.track(0).state.load() == TrackState::kPlaying);
    CHECK(engine.track(0).length.load() <= 8 * kChunkFrames);
}
} // namespace

int main()
{
    testLongTake();
    testSecondTrackAndLoad();
    testNoCardNoChange();
    printf("%d checks, %d failed\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
