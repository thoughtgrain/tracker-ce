#include "Engine.h"

namespace looper
{
namespace
{
constexpr uint32_t kBlendFrames = 256;  // 5.8 ms: the loop end runs into the live input
constexpr uint32_t kDeclickFrames = 64; // 1.5 ms: bridges a jump of the tape head
constexpr float kRampStep = 1.0f / 128.0f; // punch in and out, play and stop: 2.9 ms
constexpr uint32_t kPeakCells = kMaxFrames >> Engine::kPeakShift;
constexpr uint32_t kEchoBytes = Echo::kFrames * 2 * sizeof(int16_t);
constexpr uint32_t kSpaceBytes = Space::kMemoryFloats * sizeof(float);
constexpr int64_t kOne = (int64_t)1 << 32;

// A float as 32.32 fixed point, rounded towards zero like the cast it replaces. The cast
// itself, float to a 64-bit integer, is a library call on the Tracker's processor that does
// its work in software double precision: a few hundred cycles, which per frame was most of
// the cost of a loop off its recorded speed. Two 32-bit conversions are a few cycles.
inline int64_t fixed32(float value)
{
    const bool negative = value < 0.0f;
    const float size = negative ? -value : value;
    const uint32_t whole = (uint32_t)size;
    const uint32_t part = (uint32_t)((size - (float)whole) * 4294967296.0f);
    const int64_t fixed = (int64_t)(((uint64_t)whole << 32) | part);
    return negative ? -fixed : fixed;
}

inline int16_t saturate(int32_t v)
{
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}

// One frame of an overdub going onto the tape. Up to three quarters of full scale it's a
// plain sum. Past that the sum is pressed into the room that's left instead of being cut
// flat at the top, which is what layer on layer used to end in. It never pulls down what was
// already there: silence overdubbed on a loud loop leaves it bit for bit.
inline int16_t layer(int32_t old, int32_t add)
{
    constexpr int32_t kKnee = 24576, kRoom = 32767 - kKnee;
    const int32_t sum = old + add;
    const int32_t size = sum < 0 ? -sum : sum;
    if (size <= kKnee)
        return (int16_t)sum;
    const int32_t was = old < 0 ? -old : old;
    const bool sameSide = (sum ^ old) >= 0;
    if (sameSide && size <= was)
        return (int16_t)sum; // coming back down: exact
    const int32_t over = size - kKnee;
    int32_t out = kKnee + kRoom * over / (kRoom + over);
    if (sameSide && out < was)
        out = was;
    return saturate(sum < 0 ? -out : out);
}

inline uint8_t peakOf(int16_t l, int16_t r)
{
    const int a = l < 0 ? -(int)l : l;
    const int b = r < 0 ? -(int)r : r;
    const int m = a > b ? a : b;
    return (uint8_t)(m >= 32640 ? 255 : m >> 7);
}

inline float parabolaSine(float phase) // phase 0..1
{
    float y = phase < 0.5f ? phase : phase - 1.0f;
    return 8.0f * y * (1.0f - 2.0f * (y < 0.0f ? -y : y));
}
} // namespace

// The modulation module's two delay lines: 16 KB, as the module itself says.
static uint32_t modBytes()
{
    return (perform::ModModule::kInfo.scratchBytes + 3u) & ~3u;
}

void Engine::captureStart()
{
    captureOn_.store(false);
    captureRead_.store(captureWrite_.load());
    captureLost_.store(0);
    captureOn_.store(true);
}

uint32_t Engine::captureTake(int16_t* dest, uint32_t most)
{
    const uint32_t from = captureRead_.load(std::memory_order_relaxed);
    uint32_t have = captureWrite_.load(std::memory_order_acquire) - from;
    if (have > most)
        have = most;
    for (uint32_t i = 0; i < have; i++)
    {
        const int16_t* frame = capture_ + 2 * ((from + i) & (kCaptureFrames - 1));
        dest[2 * i] = frame[0];
        dest[2 * i + 1] = frame[1];
    }
    captureRead_.store(from + have, std::memory_order_release);
    return have;
}

// One block of a scene's glide: every knob that's on its way moves to where it should be by
// now. Runs only while a morph is in progress.
void Engine::morphStep()
{
    morphLeft_ = morphLeft_ > (uint32_t)kBlock ? morphLeft_ - kBlock : 0;
    const float along = 1.0f - (float)morphLeft_ / (float)morphTotal_;
    const Scene& scene = scenes_[morphScene_];
    for (int i = 0; i < kTracks; i++)
    {
        for (int p = 0; p < kParamCount; p++)
        {
            if (!morphing_[i][p])
                continue;
            const float from = (float)morphFrom_[i][p];
            const float to = (float)scene.params[i][p].load(std::memory_order_relaxed);
            params_[i][p].store((uint8_t)(from + (to - from) * along + 0.5f),
                                std::memory_order_relaxed);
        }
    }
    // The screen's copy of the knobs follows a few times a second, and once more at the end.
    if (morphLeft_ == 0 || (morphLeft_ / kBlock) % 32 == 0)
        view_.settingsSerial.fetch_add(1);
}

uint32_t Engine::reservedBytes()
{
    return kTracks * kPeakCells + kEchoBytes + kSpaceBytes + modBytes() + kPreviewFrames * 4 +
           kCaptureFrames * 4 + Clouds::kBytes;
}

void Engine::init(uint8_t* memory, uint32_t bytes)
{
    // Set here as well as where they're declared: nothing sounds if these start as zeroes.
    for (int g = 0; g < kGrainPool; g++)
        grains_[g].owner = -1;
    grainsActive_ = 0;
    grainCeiling_.store(kGrainPool, std::memory_order_relaxed);
    ringBands_.store(Ring::kBands, std::memory_order_relaxed);
    lean_.store(0, std::memory_order_relaxed);
    uint8_t* next = memory;
    memset(next, 0, reservedBytes());
    for (int i = 0; i < kTracks; i++)
    {
        peaks_[i] = next;
        next += kPeakCells;
    }
    for (int i = 0; i < kTracks; i++)
    {
    }
    echo_.init(reinterpret_cast<int16_t*>(next));
    next += kEchoBytes;
    for (uint32_t i = 0; i < Space::kFastFloats; i++)
        spaceFast_[i] = 0.0f;
    space_.init(spaceFast_, reinterpret_cast<float*>(next));
    next += kSpaceBytes;
    mod_.init(next, modBytes(), 0x4D4F4421u);
    next += modBytes();
    preview_ = reinterpret_cast<int16_t*>(next);
    next += kPreviewFrames * 4;
    previewWrite_.store(0);
    previewRead_.store(0);
    previewDrop_.store(false);
    capture_ = reinterpret_cast<int16_t*>(next);
    next += kCaptureFrames * 4;
    captureOn_.store(false);
    clouds_.init(next, kSampleRate);
    next += Clouds::kBytes;
    pool_.init(next, bytes - reservedBytes());

    for (int i = 0; i < kTracks; i++)
    {
        tracks_[i].tape.reset();
        tracks_[i].rng.s = 0x9E3779B9u * (uint32_t)(i + 1);
        for (int p = 0; p < kParamCount; p++)
            params_[i][p].store(kParams[p].def);
        for (int m = 0; m < kModSlots; m++)
        {
            // Each its own run of chance, so two on Drift don't drift together.
            tracks_[i].motion[m].seed(0x85EBCA6Bu * (uint32_t)(i * kModSlots + m + 1));
            for (int p = 0; p < kParamCount; p++)
                mods_[i][m][p].store(0);
        }
        rescan_[i].store(0);
        for (uint32_t c = 0; c < kMaxChunks; c++)
            dirty_[i][c].store(0);
        for (int n = 0; n < kSteps * kLanes; n++)
        {
            steps_[i][n / kLanes][n % kLanes].store(0);
            for (int k = 0; k < kPatterns; k++)
                bank_[i][k][n / kLanes][n % kLanes].store(0);
        }
    }
    for (int g = 0; g < kGlobalCount; g++)
        globals_[g].store(kGlobals[g].def);
    for (Scene& scene : scenes_)
    {
        scene.used.store(0);
        for (int i = 0; i < kTracks; i++)
        {
            scene.flags[i].store(0);
            scene.pattern[i].store(0);
            for (int p = 0; p < kParamCount; p++)
                scene.params[i][p].store(kParams[p].def);
            for (int n = 0; n < kSteps * kLanes; n++)
                scene.steps[i][n / kLanes][n % kLanes].store(0);
            for (int k = 0; k < kPunchKindCount; k++)
                scene.punch[i][k].store(0);
        }
        scene.punched.store(0);
    }
    for (TrackView& v : views_)
        for (int k = 0; k < kPunchKindCount; k++)
            v.punchAt[k].store(0);
}

bool Engine::post(Command command, uint8_t track, int32_t a, int32_t b)
{
    const uint32_t w = queueWrite_.load(std::memory_order_relaxed);
    if (w - queueRead_.load(std::memory_order_acquire) >= kQueue)
    {
        view_.dropped.fetch_add(1);
        return false;
    }
    queue_[w & (kQueue - 1)] = { (uint8_t)command, track, a, b };
    queueWrite_.store(w + 1, std::memory_order_release);
    return true;
}

bool Engine::service()
{
    bool busy = pool_.service();
    for (int i = 0; i < kTracks; i++)
    {
        if (rescan_[i].load() == 0)
            continue;
        // Rebuild the peaks from the audio, 32 cells (a chunk's worth) a pass.
        const uint32_t length = views_[i].length.load();
        const uint32_t cells = (length + kPeakFrames - 1) >> kPeakShift;
        uint32_t cell = rescanCell_[i];
        for (int n = 0; n < 32 && cell < cells; n++, cell++)
        {
            const int16_t* frame = frameAt(tracks_[i].tape, cell << kPeakShift);
            if (frame == nullptr)
                continue; // that part is on the card: its picture stays as it was
            uint8_t peak = 0;
            {
                // A cell never crosses a chunk, so this run is contiguous. Every 4th frame
                // is plenty for a picture.
                for (uint32_t f = 0; f < kPeakFrames; f += 4)
                {
                    const uint8_t v = peakOf(frame[2 * f], frame[2 * f + 1]);
                    if (v > peak)
                        peak = v;
                }
            }
            peaks_[i][cell] = peak;
        }
        if (cell >= cells)
        {
            rescanCell_[i] = 0;
            rescan_[i].store(0);
        }
        else
        {
            rescanCell_[i] = cell;
        }
        views_[i].peakSerial.fetch_add(1);
        busy = true;
    }
    return busy;
}

int16_t* Engine::frameAt(const Tape& tape, uint32_t frame) const
{
    const uint16_t c = tape.chunk[frame >> kChunkShift];
    if (c == kNoChunk)
        return nullptr;
    return pool_.data(c) + 2 * (frame & kChunkMask);
}

bool Engine::readFrames(int track, uint32_t start, int16_t* dest, uint32_t frames) const
{
    const Tape& tape = tracks_[track].tape;
    while (frames > 0)
    {
        const uint32_t room = kChunkFrames - (start & kChunkMask);
        const uint32_t n = frames < room ? frames : room;
        const int16_t* src = frameAt(tape, start);
        if (src != nullptr)
            memcpy(dest, src, n * 4);
        else
            memset(dest, 0, n * 4);
        dest += 2 * n;
        start += n;
        frames -= n;
    }
    return true;
}

bool Engine::loadWrite(int track, uint32_t start, const int16_t* frames, uint32_t count)
{
    if (views_[track].state.load() != TrackState::kLoading)
        return false;
    Tape& tape = tracks_[track].tape;
    while (count > 0)
    {
        const uint32_t room = kChunkFrames - (start & kChunkMask);
        const uint32_t n = count < room ? count : room;
        int16_t* dest = frameAt(tape, start);
        if (dest == nullptr)
            return false;
        memcpy(dest, frames, n * 4);
        markDirty(track, start >> kChunkShift);
        frames += 2 * n;
        start += n;
        count -= n;
    }
    return true;
}

// -- commands ----------------------------------------------------------------------------------
void Engine::drain()
{
    uint32_t r = queueRead_.load(std::memory_order_relaxed);
    const uint32_t w = queueWrite_.load(std::memory_order_acquire);
    while (r != w)
    {
        handle(queue_[r & (kQueue - 1)]);
        r++;
    }
    queueRead_.store(r, std::memory_order_release);
}

bool Engine::anyLoop() const
{
    for (int i = 0; i < kTracks; i++)
    {
        if (tracks_[i].length > 0)
            return true;
    }
    return false;
}

void Engine::setBar(uint32_t frames)
{
    barFrames_ = frames;
    if (frames > 0)
        view_.tempoTenths.store((uint16_t)(kSampleRate * 2400.0f / (float)frames + 0.5f));
}

void Engine::handle(const Message& m)
{
    if (m.command == kSetGlobal)
    {
        if (m.a >= 0 && m.a < kGlobalCount)
        {
            const GlobalInfo& info = kGlobals[m.a];
            const int32_t v = m.b < info.min ? info.min : (m.b > info.max ? info.max : m.b);
            globals_[m.a].store((int16_t)v);
            if (m.a == kTempo && !anyLoop())
            {
                view_.tempoTenths.store((uint16_t)(v * 10));
                if (barFromTempo_)
                    barFrames_ = (uint32_t)(kSampleRate * 240.0f / (float)v + 0.5f);
            }
        }
        return;
    }
    if (m.command == kTransport)
    {
        if (running_)
        {
            running_ = false;
            startHere_ = false;
            for (int i = 0; i < kTracks; i++)
            {
                Track& t = tracks_[i];
                if (t.state == TrackState::kRecording || t.state == TrackState::kCountIn)
                    clear(i);
                else if (t.state == TrackState::kOverdubbing)
                    t.dubbing = false;
                t.spotArmed = t.waitSound = false;
                // Stopped, a loop waits where it will start: bar 1. (It's what the screen
                // should show, and it lets a long loop's opening be fetched from the card
                // before Play is pressed.)
                if (t.length > 0)
                {
                    t.position = t.startPhase;
                    t.head = (int64_t)t.position << 32;
                    t.declick = kDeclickFrames;
                }
            }
        }
        else if (startHere_)
        {
            // A spot was picked while stopped: the loops are already there.
            startHere_ = false;
            running_ = true;
            for (int i = 0; i < kTracks; i++)
                tracks_[i].waitSound = false; // started by hand instead of by sound
        }
        else
        {
            running_ = true;
            clock_ = 0;
            barPosition_ = 0;
            for (int i = 0; i < kTracks; i++)
            {
                tracks_[i].position = tracks_[i].startPhase;
                tracks_[i].pongBack = false;
                tracks_[i].declick = kDeclickFrames;
            }
        }
        return;
    }
    if (m.command == kLend)
    {
        const uint16_t c = pool_.take();
        if (c != kNoChunk && !lent_.push(c))
            pool_.give(c);
        return;
    }
    if (m.command == kClearAll)
    {
        for (int i = 0; i < kTracks; i++)
            clear(i);
        return;
    }
    if (m.command == kNewProject)
    {
        for (int i = 0; i < kTracks; i++)
            resetLoop(i);
        cloudsWas_ = false; // Clouds forgets its recording too
        for (int k = 0; k < kScenes; k++)
            scenes_[k].used.store(0);
        pendingScene_ = kNoScene;
        morphLeft_ = 0;
        view_.scene.store(kNoScene);
        view_.settingsSerial.fetch_add(1);
        return;
    }
    if (m.command == kResetLoop)
    {
        if (m.track < kTracks)
        {
            resetLoop(m.track);
            view_.settingsSerial.fetch_add(1);
        }
        return;
    }
    if (m.command == kSceneBlend)
    {
        const int a = m.a & 15, b = (m.a >> 4) & 15;
        if (a < kScenes && b < kScenes && a != b && scenes_[a].used.load() != 0 &&
            scenes_[b].used.load() != 0)
            blendScenes(a, b, m.b < 0 ? 0 : (m.b > 100 ? 100 : m.b));
        return;
    }
    if (m.command == kSceneStore || m.command == kSceneLaunch || m.command == kSceneClear)
    {
        if (m.a < 0 || m.a >= kScenes)
            return;
        Scene& scene = scenes_[m.a];
        if (m.command == kSceneClear)
        {
            scene.used.store(0);
            if (pendingScene_ == m.a)
                pendingScene_ = kNoScene;
            if (view_.scene.load() == m.a)
                view_.scene.store(kNoScene);
        }
        else if (m.command == kSceneLaunch)
        {
            if (scene.used.load() != 0)
                pendingScene_ = (uint8_t)m.a;
        }
        else
        {
            for (int i = 0; i < kTracks; i++)
            {
                const Track& t = tracks_[i];
                const bool playing =
                  t.state == TrackState::kPlaying || t.state == TrackState::kOverdubbing;
                scene.flags[i].store(
                  (uint8_t)((playing ? Scene::kPlaying : 0) | (t.muted ? Scene::kMuted : 0)));
                for (int p = 0; p < kParamCount; p++)
                    scene.params[i][p].store(params_[i][p].load(std::memory_order_relaxed));
                // What Perform has on is part of the scene: a pad under a finger counts, as it
                // is what's being heard.
                for (int k = 0; k < kPunchKindCount; k++)
                    scene.punch[i][k].store(t.punch[k], std::memory_order_relaxed);
                for (int n = 0; n < kSteps * kLanes; n++)
                    scene.steps[i][n / kLanes][n % kLanes].store(
                      steps_[i][n / kLanes][n % kLanes].load());
                scene.pattern[i].store(pattern_[i]);
            }
            scene.punched.store(1);
            scene.used.store(1);
            blendSide_ = kNoScene;
            view_.scene.store((uint8_t)m.a);
        }
        return;
    }
    if (m.track >= kTracks)
        return;
    Track& t = tracks_[m.track];

    // A track being filled by the main loop only answers to the commands that end that.
    if (t.state == TrackState::kLoading)
    {
        if (m.command == kLoaded)
        {
            const uint32_t length = (uint32_t)m.a;
            if (length < kMinTakeFrames)
            {
                clear(m.track);
                return;
            }
            const uint32_t last = (length - 1) >> kChunkShift;
            for (uint32_t c = last + 1; c < kMaxChunks; c++)
            {
                pool_.give(t.tape.chunk[c]);
                t.tape.chunk[c] = kNoChunk;
            }
            t.length = length;
            // In step with the bar clock, as if it had been playing since the transport
            // started: a copied or loaded loop lines up with the ones already running.
            t.position = (uint32_t)(clock_ % length);
            t.startPhase = 0;
            t.head = (int64_t)t.position << 32;
            t.locked = true;
            t.state = TrackState::kStopped;
            rescan_[m.track].store(1);
            if (barFrames_ == 0 || !anyOtherLoop(m.track))
            {
                // A file that comes with no bar of its own sets it the way a free first take
                // does: it is 1, 2, 4... bars, whichever puts the tempo in a playable range.
                // (A four-second break is two bars at 120, not one at 60.)
                uint32_t bars = 1;
                while (m.b <= 0 && bars < 64 &&
                       kSampleRate * 240.0f * (float)bars / (float)length < 75.0f)
                    bars *= 2;
                setBar(m.b > 0 ? (uint32_t)m.b : length / bars);
            }
        }
        else if (m.command == kClear)
        {
            clear(m.track);
        }
        else if (m.command == kInstall)
        {
            const uint32_t c = (uint32_t)m.a;
            if (c < kMaxChunks && t.tape.chunk[c] == kNoChunk)
                t.tape.chunk[c] = (uint16_t)m.b;
            else
                pool_.give((uint16_t)m.b);
        }
        else if (m.command == kEvict)
        {
            const uint32_t c = (uint32_t)m.a;
            if (c < kMaxChunks && !isDirty(m.track, c))
            {
                pool_.give(t.tape.chunk[c]);
                t.tape.chunk[c] = kNoChunk;
            }
        }
        return;
    }
    if (m.command == kInstall && t.state == TrackState::kEmpty)
    {
        pool_.give((uint16_t)m.b); // the track was cleared while its audio was being read
        return;
    }

    switch (m.command)
    {
        case kRecord: record(m.track); break;
        case kPlayStop:
            if (t.state == TrackState::kPlaying || t.state == TrackState::kOverdubbing)
            {
                t.dubbing = false;
                t.state = TrackState::kStopped;
            }
            else if (t.state == TrackState::kStopped)
            {
                t.state = TrackState::kPlaying;
            }
            break;
        case kMute: t.muted = !t.muted; break;
        case kSetPunch:
            if (m.a >= 0 && m.a < kPunchKindCount && m.b >= 0 && m.b <= kPunchValues)
            {
                t.punch[m.a] = (uint8_t)m.b;
                t.punched = (uint16_t)(m.b != 0 ? t.punched | 1 << m.a : t.punched & ~(1 << m.a));
                views_[m.track].punchAt[m.a].store((uint8_t)m.b, std::memory_order_relaxed);
            }
            break;
        case kClear: clear(m.track); break;
        case kUndo:
            if (t.undoValid && !t.dubbing && t.dubGain <= 0.0f)
            {
                for (uint32_t c = 0; c < kMaxChunks; c++)
                {
                    if (t.tape.undo[c] != kNoChunk)
                    {
                        const uint16_t swap = t.tape.chunk[c];
                        t.tape.chunk[c] = t.tape.undo[c];
                        t.tape.undo[c] = swap;
                        markDirty(m.track, c); // the card's copy is of the other one
                    }
                }
                t.undone = !t.undone;
                t.declick = kDeclickFrames;
                rescan_[m.track].store(1);
            }
            break;
        case kSeek:
            if (t.length > 0 && t.state != TrackState::kRecording && m.a >= 0)
            {
                seek(m.track, (uint32_t)m.a);
                startHere_ = !running_;
            }
            break;
        case kRecordAt:
            if (t.length > 0 && m.a >= 0 && t.direction != kDirRandom && t.sliceLength == 0 &&
                (t.state == TrackState::kPlaying || t.state == TrackState::kStopped))
            {
                const bool wait = globals_[kRecThreshold].load() != 0;
                // By sound: the loops stand at the spot until something is played. Otherwise
                // they start a bar before it (a short loop: once round) and the click counts
                // the bar in.
                const uint32_t lead =
                  wait ? 0 : (barFrames_ != 0 ? barFrames_ : (uint32_t)(2 * kSampleRate));
                const uint32_t spot = (uint32_t)m.a % t.length;
                seek(m.track, (spot + t.length - lead % t.length) % t.length);
                t.spot = spot;
                t.spotLead = lead;
                t.spotArmed = true;
                t.waitSound = wait;
                t.state = TrackState::kPlaying;
                running_ = !wait;
                startHere_ = wait;
            }
            break;
        case kJump:
            if (t.length > 0 && m.a >= 0 && m.a < 8 && t.state != TrackState::kRecording)
            {
                const uint32_t eighth = t.length / 8;
                if (eighth > 0)
                {
                    t.position = (uint32_t)m.a * eighth + t.position % eighth;
                    t.startPhase = (t.position + t.length - (uint32_t)(clock_ % t.length)) % t.length;
                    t.declick = kDeclickFrames;
                }
            }
            break;
        case kSetParam:
            if (m.a >= 0 && m.a < kParamCount)
            {
                const int32_t max = kParams[m.a].max;
                params_[m.track][m.a].store((uint8_t)(m.b < 0 ? 0 : (m.b > max ? max : m.b)));
                // A knob turned by hand while a scene is gliding in is the hand's from then on.
                morphing_[m.track][m.a] = false;
            }
            break;
        case kGrainFreeze:
            if (m.track < kTracks)
            {
                Track& frozen = tracks_[m.track];
                frozen.grainFrozen = m.a != 0;
                frozen.grainHold = frozen.head >> 32;
            }
            break;
        case kGrainPin:
            if (m.track < kTracks)
                tracks_[m.track].grainPin = (int8_t)(m.a >= 0 && m.a < 8 ? m.a : -1);
            break;
        case kSetMod:
            if (m.a >= 0 && m.a < kModSlots * kParamCount &&
                modulatable((Param)(m.a % kParamCount)))
            {
                const int32_t depth = m.b < -100 ? -100 : (m.b > 100 ? 100 : m.b);
                mods_[m.track][m.a / kParamCount][m.a % kParamCount].store((int8_t)depth);
                linkMods(m.track);
            }
            break;
        case kSetStep:
            if (m.a >= 0 && m.a < kSteps * kLanes)
            {
                steps_[m.track][m.a / kLanes][m.a % kLanes].store((uint16_t)m.b);
                bank_[m.track][pattern_[m.track]][m.a / kLanes][m.a % kLanes].store((uint16_t)m.b);
                t.recSpent = (uint8_t)(t.recSpent & ~(1 << (m.a / kLanes)));
            }
            break;
        case kSetBankStep:
            if (m.a >= 0 && m.a < kPatterns * kSteps * kLanes)
            {
                const int k = m.a / (kSteps * kLanes), n = m.a % (kSteps * kLanes);
                bank_[m.track][k][n / kLanes][n % kLanes].store((uint16_t)m.b);
                if (k == pattern_[m.track])
                    steps_[m.track][n / kLanes][n % kLanes].store((uint16_t)m.b);
            }
            break;
        case kSetChain:
            if (m.a >= 0 && m.b > m.a && m.b < kPatterns && t.length > 0)
            {
                chainFrom_[m.track] = (uint8_t)m.a;
                chainTo_[m.track] = (uint8_t)m.b;
                // It starts from the first of them, on the bar line like any pattern picked.
                if (!running_ || barFrames_ == 0)
                    usePattern(m.track, m.a);
                else
                    patternNext_[m.track] = (uint8_t)(m.a == pattern_[m.track] ? 0xFF : m.a);
            }
            break;
        case kBounce:
            // The whole of a bounce in one go: the take starts now, in step with the loops it
            // is recording, and closes itself after the bars asked for.
            if (t.state == TrackState::kEmpty && running_ && barFrames_ != 0 && m.a > 0)
            {
                record(m.track);
                uint32_t bars = (uint32_t)m.a;
                while (bars > 1 && bars * barFrames_ > kMaxFrames - kChunkFrames)
                    bars--;
                if (t.state == TrackState::kRecording)
                    t.target = bars * barFrames_;
            }
            break;
        case kSetPattern:
            chainTo_[m.track] = 0xFF; // a pattern picked by hand ends a run of them
            if (m.a >= 0 && m.a < kPatterns)
            {
                // On the bar line, like a scene; with nothing running there is no line to
                // wait for.
                if (!running_ || barFrames_ == 0 || m.b != 0) // b: now (a project loading)
                    usePattern(m.track, m.a);
                else
                    patternNext_[m.track] = (uint8_t)(m.a == pattern_[m.track] ? 0xFF : m.a);
            }
            break;
        case kCopyPattern:
            if (m.a >= 0 && m.a < kPatterns && m.b >= 0 && m.b < kPatterns && m.a != m.b)
            {
                for (int n = 0; n < kSteps * kLanes; n++)
                    bank_[m.track][m.b][n / kLanes][n % kLanes].store(
                      bank_[m.track][m.a][n / kLanes][n % kLanes].load());
                if (m.b == pattern_[m.track])
                    usePattern(m.track, m.b);
            }
            break;
        case kAdopt:
            if (t.state == TrackState::kEmpty)
            {
                dropRing(t);
                t.state = TrackState::kLoading;
            }
            break;
        case kInstall: {
            const uint32_t c = (uint32_t)m.a;
            if (t.length > 0 && c <= (t.length - 1) >> kChunkShift && t.tape.chunk[c] == kNoChunk)
                t.tape.chunk[c] = (uint16_t)m.b;
            else
                pool_.give((uint16_t)m.b);
            break;
        }
        case kEvict: {
            const uint32_t c = (uint32_t)m.a;
            if (c >= kMaxChunks || t.tape.chunk[c] == kNoChunk || t.tape.undo[c] != kNoChunk || isDirty(m.track, c))
                break;
            if (t.state == TrackState::kRecording)
            {
                // Only what the take has left well behind: the chunk being written and the
                // one before it stay (the loop point is blended from them), and so does the
                // first, which that blend writes to.
                if (c == 0 || c + 2 > t.recorded >> kChunkShift)
                    break;
            }
            else if (t.length > 0)
            {
                // Never the audio under the head or the write position, or next to them.
                const uint32_t n = ((t.length - 1) >> kChunkShift) + 1;
                const uint32_t heads[2] = { (uint32_t)(t.head >> 32) >> kChunkShift, t.position >> kChunkShift };
                bool near = t.blend > 0 && c == 0;
                for (uint32_t h : heads)
                    near = near || c == h || c == (h + 1) % n || c == (h + n - 1) % n;
                if (near)
                    break;
            }
            else
            {
                break;
            }
            pool_.give(t.tape.chunk[c]);
            t.tape.chunk[c] = kNoChunk;
            break;
        }
        case kDropUndo:
            if (!t.dubbing && t.dubGain <= 0.0f && t.fixCount == 0)
                dropUndo(t);
            break;
        case kReserve:
            if (t.state == TrackState::kEmpty)
            {
                const uint32_t frames = (uint32_t)m.a;
                const uint32_t chunks = (frames + kChunkFrames - 1) >> kChunkShift;
                if (frames == 0 || chunks > kMaxChunks || chunks > pool_.ready())
                    break; // the view stays kEmpty: the caller sees it didn't fit
                dropRing(t);
                for (uint32_t c = 0; c < chunks; c++)
                    t.tape.chunk[c] = pool_.take();
                t.state = TrackState::kLoading;
            }
            break;
        default: break;
    }
}

bool Engine::anyOtherLoop(int index) const
{
    for (int i = 0; i < kTracks; i++)
    {
        if (i != index && tracks_[i].length > 0)
            return true;
    }
    return false;
}

void Engine::record(int index)
{
    Track& t = tracks_[index];
    if (index >= activeTracks() && t.state == TrackState::kEmpty)
        return; // switched off by the Loops setting
    if (t.spotArmed)
    {
        // Rec again before the spot is reached: called off.
        t.spotArmed = t.waitSound = false;
        return;
    }
    switch (t.state)
    {
        case TrackState::kEmpty: {
            // One first take at a time: until it closes there is no bar for a second one.
            for (int i = 0; i < kTracks; i++)
            {
                if (i != index && tracks_[i].length == 0 &&
                    (tracks_[i].state == TrackState::kRecording || tracks_[i].state == TrackState::kCountIn))
                    return;
            }
            const bool first = !anyLoop();
            dropRing(t); // the take gets a tape of its own
            t.recorded = 0;
            t.target = 0;
            t.peakNow = 0;
            // Rec waits: the take starts when the input is heard instead of now. (Only when
            // it's the input being recorded: the other loops are never silent on cue.)
            const bool wait =
              globals_[kRecThreshold].load() != 0 &&
              params_[index][kRecordFrom].load(std::memory_order_relaxed) % kRecordFromCount !=
                kFromLoops;
            if (first)
            {
                running_ = true;
                clock_ = 0;
                barPosition_ = 0;
                barFromTempo_ = globals_[kMetronome].load() != 0;
                if (barFromTempo_)
                    setBar((uint32_t)(kSampleRate * 240.0f / (float)globals_[kTempo].load() + 0.5f));
                else
                    barFrames_ = 0;
                if (barFromTempo_ && !wait)
                {
                    t.countIn = barFrames_;
                    t.state = TrackState::kCountIn;
                    return;
                }
            }
            else if (!running_)
            {
                return; // the other loops are stopped: there's no bar line to record against
            }
            if (wait)
            {
                t.waitSound = true;
                t.countIn = 0;
                t.state = TrackState::kCountIn;
                return;
            }
            t.state = TrackState::kRecording;
            break;
        }
        case TrackState::kCountIn: clear(index); break;
        case TrackState::kRecording: {
            if (t.target != 0)
                break; // already closing
            if (t.recorded < kMinTakeFrames)
            {
                clear(index);
                break;
            }
            if (barFrames_ == 0)
            {
                closeTake(index, t.recorded, 0);
                break;
            }
            // Whole bars: the nearest bar line, so a press a little late doesn't add a bar.
            uint32_t bars = (t.recorded + barFrames_ / 2) / barFrames_;
            if (bars == 0)
                bars = 1;
            const uint32_t target = bars * barFrames_;
            if (target > kMaxFrames - kChunkFrames)
            {
                closeTake(index, (t.recorded / barFrames_) * barFrames_, 0);
            }
            else if (target <= t.recorded)
            {
                closeTake(index, target, 0);
            }
            else
            {
                t.target = target;
            }
            break;
        }
        case TrackState::kStopped:
            if (!running_)
                break;
            t.state = TrackState::kPlaying;
            startOverdub(t);
            break;
        case TrackState::kPlaying: startOverdub(t); break;
        case TrackState::kOverdubbing: t.dubbing = false; break;
        default: break;
    }
}

// Ends the first take. `length` is at most what was recorded; `offset` is the frame of the
// current block at which the take reached that length (0 when a command ends it).
void Engine::closeTake(int index, uint32_t length, uint32_t offset)
{
    Track& t = tracks_[index];
    if (length < kMinTakeFrames)
    {
        clear(index);
        return;
    }
    if (barFrames_ == 0)
    {
        // A free first take sets the bar: the whole take is 1, 2, 4... bars, whichever
        // puts the tempo nearest a playable range.
        uint32_t bars = 1;
        while (bars < 64 && kSampleRate * 240.0f * (float)bars / (float)length < 75.0f)
            bars *= 2;
        setBar(length / bars);
        length = barFrames_ * bars;
        barPosition_ = (uint32_t)(clock_ % barFrames_);
    }
    const uint32_t over = t.recorded - length;

    // The frames recorded past the end are what really came next: blend them into the start
    // so the loop point has no step. Whatever is missing of the blend is done live, against
    // the input, as the loop plays its first frames.
    uint32_t blended = over < kBlendFrames ? over : kBlendFrames;
    for (uint32_t i = 0; i < blended; i++)
    {
        int16_t* head = frameAt(t.tape, i);
        const int16_t* tail = frameAt(t.tape, length + i);
        if (head == nullptr || tail == nullptr)
            break;
        const int32_t w = (int32_t)(i * 256 / kBlendFrames);
        head[0] = (int16_t)((head[0] * w + tail[0] * (256 - w)) >> 8);
        head[1] = (int16_t)((head[1] * w + tail[1] * (256 - w)) >> 8);
    }
    t.blend = kBlendFrames - blended;

    markDirty(index, 0);
    const uint32_t last = (length - 1) >> kChunkShift;
    for (uint32_t c = last + 1; c <= t.recorded >> kChunkShift && c < kMaxChunks; c++)
    {
        pool_.give(t.tape.chunk[c]);
        t.tape.chunk[c] = kNoChunk;
    }
    if ((length & (kPeakFrames - 1)) != 0)
        peaks_[index][length >> kPeakShift] = t.peakNow;

    t.length = length;
    // Frame `offset` of this block is loop position `over`.
    t.position = (over % length + length - offset % length) % length;
    t.startPhase = (t.position + length - (uint32_t)(clock_ % length)) % length;
    t.head = (int64_t)t.position << 32;
    t.target = 0;
    t.playGain = 0.0f;
    t.state = TrackState::kPlaying;
    views_[index].peakSerial.fetch_add(1);
}

// Moves every loop so that this one is at `frame`: the bar clock is set, and each loop is
// where it would be at that point of it. They stay in step with each other, which a jump of
// one loop alone wouldn't keep.
void Engine::seek(int index, uint32_t frame)
{
    const Track& from = tracks_[index];
    if (from.length == 0)
        return;
    const uint32_t length = from.length;
    clock_ = (frame % length + length - from.startPhase % length) % length;
    barPosition_ = barFrames_ != 0 ? (uint32_t)(clock_ % barFrames_) : 0;
    for (int i = 0; i < kTracks; i++)
    {
        Track& t = tracks_[i];
        if (t.length == 0 || t.state == TrackState::kRecording)
            continue;
        t.position = (uint32_t)((t.startPhase + clock_) % t.length);
        t.head = (int64_t)t.position << 32;
        t.pongBack = false;
        t.declick = kDeclickFrames;
        t.dubAtValid = false;
    }
}

void Engine::startOverdub(Track& t)
{
    // Off the recorded speed, backwards or ping-pong, the overdub is written where the head
    // is (writeAtHead). A slice and Random throw the head about, and what's kept for undo is
    // one run of tape, so those two still have to be off to start one.
    if (t.direction == kDirRandom || t.sliceLength != 0 || t.length == 0)
        return;
    t.dubAtValid = false;
    for (uint32_t c = 0; c < kMaxChunks; c++)
    {
        if (t.tape.undo[c] != kNoChunk)
        {
            pool_.give(t.tape.undo[c]);
            t.tape.undo[c] = kNoChunk;
        }
    }
    t.undoValid = false;
    t.undone = false;
    t.fixCount = 0;
    t.undoCount = 0;
    t.undoStarted = false;
    t.undoLost = false;
    t.dubbing = true;
    t.state = TrackState::kOverdubbing;
}

// The overdub is over. Chunks it only partly covered hold a partly saved copy; note them so
// the rest gets copied (fixUndoEdges) before undo may swap whole chunks.
void Engine::finishUndo(Track& t)
{
    t.fixCount = 0;
    t.fixCursor = 0;
    if (t.undoLost)
    {
        t.undoLost = false;
        t.undoCount = 0;
        return;
    }
    if (t.undoCount == 0)
        return;
    if (t.undoCount < t.length)
    {
        const uint32_t first = t.undoStart >> kChunkShift;
        const uint32_t end = (t.undoStart + t.undoCount) % t.length;
        const uint32_t lastChunk = end >> kChunkShift;
        if (t.tape.undo[first] != kNoChunk)
            t.fixChunk[t.fixCount++] = first;
        if (lastChunk != first && t.tape.undo[lastChunk] != kNoChunk)
            t.fixChunk[t.fixCount++] = lastChunk;
    }
    if (t.fixCount == 0)
        t.undoValid = true;
}

void Engine::fixUndoEdges(Track& t)
{
    constexpr uint32_t kFramesPerBlock = 2048;
    const uint32_t chunk = t.fixChunk[t.fixCount - 1];
    const int16_t* base = pool_.data(t.tape.chunk[chunk]);
    int16_t* undo = pool_.data(t.tape.undo[chunk]);
    const uint32_t stop = t.fixCursor + kFramesPerBlock;
    for (uint32_t f = t.fixCursor; f < stop; f++)
    {
        const uint32_t frame = (chunk << kChunkShift) + f;
        if (frame >= t.length)
            break;
        // Frames the overdub passed were saved as it went; the others are copied now.
        const uint32_t distance = frame >= t.undoStart ? frame - t.undoStart : frame + t.length - t.undoStart;
        if (distance >= t.undoCount)
        {
            undo[2 * f] = base[2 * f];
            undo[2 * f + 1] = base[2 * f + 1];
        }
    }
    t.fixCursor = stop;
    if (stop >= kChunkFrames)
    {
        t.fixCursor = 0;
        if (--t.fixCount == 0)
            t.undoValid = true;
    }
}

void Engine::dropUndo(Track& t)
{
    for (uint32_t c = 0; c < kMaxChunks; c++)
    {
        if (t.tape.undo[c] != kNoChunk)
        {
            pool_.give(t.tape.undo[c]);
            t.tape.undo[c] = kNoChunk;
        }
    }
    t.undoValid = t.undone = false;
    t.undoCount = 0;
}

void Engine::clear(int index)
{
    Track& t = tracks_[index];
    for (uint32_t c = 0; c < kMaxChunks; c++)
    {
        if (t.tape.chunk[c] != kNoChunk)
        {
            pool_.give(t.tape.chunk[c]);
            t.tape.chunk[c] = kNoChunk;
        }
        if (t.tape.undo[c] != kNoChunk)
        {
            pool_.give(t.tape.undo[c]);
            t.tape.undo[c] = kNoChunk;
        }
    }
    t.state = TrackState::kEmpty;
    t.spotArmed = t.waitSound = false;
    t.ringLength = 0; // its chunks went back with the rest
    t.ringHeld = false;
    t.length = t.position = t.startPhase = t.recorded = t.target = t.blend = 0;
    t.head = 0;
    t.sliceLength = 0;
    t.locked = t.baseLocked = true;
    t.stepNow = 0xFF;
    t.pongBack = false;
    t.freeSign = 1.0f;
    t.randClock = 0xFF;
    // Locks belong to the audio they were set on, so they go with it.
    bool hadLocks = false;
    for (int n = 0; n < kSteps * kLanes; n++)
    {
        hadLocks = steps_[index][n / kLanes][n % kLanes].exchange(0) != 0 || hadLocks;
        for (int k = 0; k < kPatterns; k++)
            hadLocks = bank_[index][k][n / kLanes][n % kLanes].exchange(0) != 0 || hadLocks;
    }
    hadLocks = hadLocks || pattern_[index] != 0;
    pattern_[index] = 0;
    patternNext_[index] = 0xFF;
    chainTo_[index] = 0xFF;
    if (hadLocks)
        view_.settingsSerial.fetch_add(1);
    t.dubbing = false;
    t.dubGain = 0.0f;
    t.playGain = 0.0f;
    t.undoValid = t.undone = false;
    t.undoCount = 0;
    t.fixCount = 0;
    dropGrains((int)(&t - tracks_));
    views_[index].peakSerial.fetch_add(1);
    views_[index].generation.fetch_add(1);
    if (!anyLoop())
    {
        barFrames_ = 0;
        barFromTempo_ = false;
        clock_ = 0;
        barPosition_ = 0;
        running_ = true;
        view_.tempoTenths.store((uint16_t)(globals_[kTempo].load() * 10));
    }
}

// -- audio -------------------------------------------------------------------------------------
float Engine::value(int track, Param id) const
{
    float v = (float)params_[track][id].load(std::memory_order_relaxed) / (float)kParams[id].max;
    // A step lock replaces the knob for the length of its step; the second effect lane wins.
    const Track& t = tracks_[track];
    if (id == t.lockParam[1])
        v = t.lockValue[1];
    else if (id == t.lockParam[0])
        v = t.lockValue[0];
    // A punch replaces both: it's the hand on the knob.
    if (t.punched != 0)
    {
        for (int k = 0; k < kPunchKindCount; k++)
        {
            const uint8_t at = t.punch[k];
            if (at == 0)
                continue;
            const PunchInfo& info = kPunches[k];
            if (info.param == id)
                v = info.values[at - 1];
            else if (info.param2 == id && info.values2[at - 1] >= 0.0f)
                v = info.values2[at - 1];
        }
    }
    if (t.linkCount != 0)
        v = clampf(v + t.modOffset[id], 0.0f, 1.0f);
    return v;
}

// The modulators' links on a loop, gathered into the short list the block walks. Run when a
// link changes, which is a hand on a knob or a project loading: never per block.
void Engine::linkMods(int index)
{
    Track& t = tracks_[index];
    for (int p = 0; p < kParamCount; p++)
        t.modOffset[p] = 0.0f;
    t.linkCount = 0;
    for (int m = 0; m < kModSlots; m++)
    {
        for (int p = 0; p < kParamCount && t.linkCount < kModLinks; p++)
        {
            const int8_t depth = mods_[index][m][p].load(std::memory_order_relaxed);
            if (depth != 0)
                t.links[t.linkCount++] = { (uint8_t)m, (uint8_t)p, (float)depth * 0.005f };
        }
    }
}

// Whether the tape is being read: a loop that's playing, or a live track's ring.
bool Engine::reading(const Track& t) const
{
    return t.ring ||
           (running_ && (t.state == TrackState::kPlaying || t.state == TrackState::kOverdubbing));
}

// -- a live track's ring -----------------------------------------------------------------------
// The longest ring: sixteen chunks, 5.9 s. A longer bar is halved until it fits, so the ring
// is always a bar or a whole fraction of one and its eight steps stay on the beat.
constexpr uint32_t kRingChunks = 16;

void Engine::dropRing(Track& t)
{
    if (t.ringLength == 0)
        return;
    for (uint32_t c = 0; c <= kRingChunks; c++)
    {
        pool_.give(t.tape.chunk[c]);
        t.tape.chunk[c] = kNoChunk;
    }
    t.ringLength = 0;
    t.ringHeld = false;
    dropGrains((int)(&t - tracks_));
}

// Writes this block of input over the oldest audio in the ring. Chunks are taken as the
// ring first comes round to them; with the pool empty that part of the ring stays silent.
void Engine::writeRing(Track& t, const float* inL, const float* inR)
{
    uint32_t bar = barFrames_ != 0
                     ? barFrames_
                     : (uint32_t)(kSampleRate * 240.0f / (float)globals_[kTempo].load());
    while (bar > kRingChunks * kChunkFrames)
        bar /= 2;
    if (bar < 4 * (uint32_t)kBlock)
        bar = 4 * (uint32_t)kBlock;
    if (bar != t.ringLength)
    {
        dropRing(t);
        t.ringLength = bar;
        t.ringPos = 0;
    }
    // On the bar while there is one, so the ring's steps are the bar's.
    if (running_ && barFrames_ != 0)
        t.ringPos = barPosition_ % t.ringLength;
    uint32_t at = t.ringPos;
    for (int i = 0; i < kBlock; i++)
    {
        uint16_t& chunk = t.tape.chunk[at >> kChunkShift];
        if (chunk == kNoChunk)
            chunk = pool_.take();
        if (chunk != kNoChunk)
        {
            int16_t* frame = pool_.data(chunk) + 2 * (at & kChunkMask);
            frame[0] = saturate((int32_t)(inL[i] * 32767.0f));
            frame[1] = saturate((int32_t)(inR[i] * 32767.0f));
        }
        if (++at >= t.ringLength)
            at = 0;
    }
}

// Where on the tape the bar clock's position is, for the track's direction. Every direction is
// a way of reading the same clock, so no direction can drift: reverse mirrors the position,
// ping-pong mirrors every other pass, and random plays, for each step of the bar, a step of
// the loop picked at random.
void Engine::readDirection(int index)
{
    Track& t = tracks_[index];
    // (A live track's ring is read the way it's written.)
    t.direction = t.ring ? (uint8_t)kDirForward
                         : params_[index][kTapeDirection].load(std::memory_order_relaxed);
    t.playPos = t.position;
    t.playSign = 1;
    t.randEntered = false;
    if (t.length == 0)
        return;
    const uint32_t last = t.length - 1;
    const uint32_t position = t.position > last ? last : t.position;
    if (t.direction == kDirReverse || (t.direction == kDirPingPong && t.pongBack))
    {
        t.playPos = last - position;
        t.playSign = -1;
    }
    else if (t.direction == kDirRandom)
    {
        const uint32_t clockStep = (uint32_t)((uint64_t)position * kSteps / t.length);
        if (clockStep != t.randClock)
        {
            t.randClock = (uint8_t)clockStep;
            t.randEntered = true;
            t.randStep = (uint8_t)(t.rng.next() % kSteps);
        }
        const uint32_t from = (uint32_t)((uint64_t)clockStep * t.length / kSteps);
        const uint32_t to =
          (uint32_t)((uint64_t)t.randStep * t.length / kSteps) + (position - from);
        t.playPos = to > last ? last : to;
    }
}

// Which step of the loop the bar clock is in, and what that step's locks ask for. Once a
// block, before anything reads a knob: a step starts on a block boundary, 3 ms at the latest.
void Engine::readStep(int index)
{
    Track& t = tracks_[index];
    t.lockParam[0] = t.lockParam[1] = kParamCount;
    t.stepEntered = t.stepRetouch = t.stepReverse = false;
    t.stepRepeat = 0;
    t.stepRatio = 1.0f;
    const bool playing = reading(t);
    if (!playing || t.length < (uint32_t)kSteps)
    {
        t.stepNow = 0xFF;
        t.punchStep = 0xFF;
        t.recStep = false;
        return;
    }
    // The step is a place on the tape, not a time in the bar: backwards, or shuffled, a lock
    // still acts on the audio it was written on.
    uint32_t step = (uint32_t)((uint64_t)t.playPos * kSteps / t.length);
    // A held Repeat keeps the step it was pressed on, locks and all, until it's let go.
    // Repeat's values: 1..4 a part of the step, 5 the steps reversed, 6..8 both.
    const uint8_t repeatAt = t.punch[kPunchRepeat];
    const uint8_t punchRepeat = repeatAt == 0 ? 0 : (repeatAt <= 4 ? repeatAt : repeatAt - 5);
    if (punchRepeat == 0)
        t.punchStep = 0xFF;
    else if (t.punchStep == 0xFF)
        t.punchStep = (uint8_t)step;
    else
        step = t.punchStep;
    t.stepEntered = step != t.stepNow;
    t.stepNow = (uint8_t)step;
    t.stepStart = (uint32_t)((uint64_t)step * t.length / kSteps);
    t.stepLength = (uint32_t)((uint64_t)(step + 1) * t.length / kSteps) - t.stepStart;

    // Twelve ratios and a shift: no powf in the interrupt. `n` is semitones + 24, 0..48.
    static constexpr float kSemitone[12] = { 1.0f,       1.0594631f, 1.1224620f, 1.1892071f,
                                             1.2599210f, 1.3348399f, 1.4142136f, 1.4983071f,
                                             1.5874011f, 1.6817928f, 1.7817974f, 1.8877486f };
    auto ratioOf = [](int n) { return kSemitone[n % 12] * 0.25f * (float)(1 << (n / 12)); };
    // A lock left to chance: one throw a lane as the step is entered, kept for the step.
    if (t.stepEntered)
    {
        t.stepChance = 0;
        for (int lane = 0; lane < kLanes; lane++)
        {
            const int chance = chanceOf(steps_[index][step][lane].load(std::memory_order_relaxed));
            if (chance == 0 || (int)((t.rng.next() >> 16) & 7) >= chance)
                t.stepChance = (uint8_t)(t.stepChance | 1 << lane);
        }
    }
    const uint16_t note =
      (t.stepChance & 1) != 0
        ? (uint16_t)lockOf(steps_[index][step][kLaneNote].load(std::memory_order_relaxed))
        : 0;
    if (note != 0 && note <= 2 * kNoteRange + 1 && noteOf(note) != 0)
    {
        t.stepRatio = ratioOf(noteOf(note) + kNoteRange);
        t.stepRetouch = true;
    }
    bool rec = false, recOnce = false;
    for (int lane = 0; lane < 2; lane++)
    {
        const uint16_t word =
          (t.stepChance & (2 << lane)) != 0
            ? (uint16_t)lockOf(steps_[index][step][kLaneFx1 + lane].load(std::memory_order_relaxed))
            : 0;
        const uint8_t type = (uint8_t)(word >> 8), amount = (uint8_t)word;
        if (type == kFxReverse)
        {
            t.stepReverse = t.stepRetouch = true;
        }
        else if (type == kFxRepeat)
        {
            t.stepRepeat = amount < 1 ? 1 : (amount > 4 ? 4 : amount);
        }
        else if (type == kFxRec)
        {
            rec = true;
            recOnce = recOnce || amount != 2;
        }
        else if (type > kFxNone && type < kFxCount)
        {
            t.lockParam[lane] = kStepFx[type].param;
            t.lockValue[lane] = (float)(amount > 100 ? 100 : amount) * 0.01f;
        }
    }
    // A Rec lock is read as its step is entered and holds for the step: an overdub begins on
    // the first locked step and ends with the first step that has none, so a run of them is
    // one overdub, and one undo. A hand that stops it mid-step isn't overruled until the next
    // locked step comes round.
    if (t.stepEntered)
    {
        const uint8_t bit = (uint8_t)(1 << step);
        t.recStep = rec && running_ && (!recOnce || (t.recSpent & bit) == 0);
        if (t.recStep && recOnce)
            t.recSpent = (uint8_t)(t.recSpent | bit);
        if (t.recStep && t.state == TrackState::kPlaying)
        {
            startOverdub(t);
            t.recByLock = t.state == TrackState::kOverdubbing;
        }
        else if (!t.recStep && t.recByLock)
        {
            if (t.state == TrackState::kOverdubbing)
                t.dubbing = false;
            t.recByLock = false;
        }
    }
    if (repeatAt >= 5)
        t.stepReverse = t.stepRetouch = true;
    if (t.punch[kPunchPitch] != 0)
    {
        t.stepRatio *=
          ratioOf((int)kPunches[kPunchPitch].values[t.punch[kPunchPitch] - 1] + kNoteRange);
        t.stepRetouch = true;
    }
    if (punchRepeat != 0)
        t.stepRepeat = punchRepeat;
}

void Engine::usePattern(int track, int pattern)
{
    pattern_[track] = (uint8_t)pattern;
    tracks_[track].recSpent = 0; // a pattern picked is a pattern armed
    for (int n = 0; n < kSteps * kLanes; n++)
        steps_[track][n / kLanes][n % kLanes].store(
          bank_[track][pattern][n / kLanes][n % kLanes].load(std::memory_order_relaxed),
          std::memory_order_relaxed);
    view_.settingsSerial.fetch_add(1);
}

// Between two scenes by hand. Every knob that's an amount sits where the position puts it
// between A's value and B's, at once: the hand on the dial is the timing, not the bar line.
// What is a choice (an effect, a direction, mute, playing, the Perform punches, the pattern)
// can't be part-way, so it is A's below the middle and B's from the middle on, and changes
// only when the dial crosses it. The pattern still waits for the bar line, as it always does.
void Engine::blendScenes(int a, int b, int position)
{
    const Scene& from = scenes_[a];
    const Scene& to = scenes_[b];
    const bool second = position >= 50;
    const int sideIndex = second ? b : a;
    const Scene& side = scenes_[sideIndex];
    const bool crossed = blendSide_ != sideIndex;
    const float along = (float)position * 0.01f;
    pendingScene_ = kNoScene; // a launch still waiting for its bar line is overtaken
    morphLeft_ = 0;           // and so is a glide in progress
    for (int i = 0; i < kTracks; i++)
    {
        Track& t = tracks_[i];
        for (int p = 0; p < kParamCount; p++)
        {
            const float x = (float)from.params[i][p].load(std::memory_order_relaxed);
            const float y = (float)to.params[i][p].load(std::memory_order_relaxed);
            if (kParams[p].max == 100 || p == kTapeSpeed)
                params_[i][p].store((uint8_t)(x + (y - x) * along + 0.5f),
                                    std::memory_order_relaxed);
            else if (crossed)
                params_[i][p].store(side.params[i][p].load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
        }
        if (!crossed)
            continue;
        if (side.punched.load(std::memory_order_relaxed) != 0)
        {
            t.punched = 0;
            for (int k = 0; k < kPunchKindCount; k++)
            {
                const uint8_t at = side.punch[i][k].load(std::memory_order_relaxed);
                t.punch[k] = at <= kPunchValues ? at : 0;
                if (t.punch[k] != 0)
                    t.punched = (uint16_t)(t.punched | 1 << k);
                views_[i].punchAt[k].store(t.punch[k], std::memory_order_relaxed);
            }
        }
        const uint8_t pattern = side.pattern[i].load() % kPatterns;
        chainTo_[i] = 0xFF;
        if (!running_ || barFrames_ == 0)
        {
            patternNext_[i] = 0xFF;
            usePattern(i, pattern);
        }
        else
            patternNext_[i] = (uint8_t)(pattern == pattern_[i] ? 0xFF : pattern);
        const uint8_t flags = side.flags[i].load();
        t.muted = (flags & Scene::kMuted) != 0;
        if (t.state == TrackState::kStopped && (flags & Scene::kPlaying) != 0)
            t.state = TrackState::kPlaying;
        else if ((t.state == TrackState::kPlaying || t.state == TrackState::kOverdubbing) &&
                 (flags & Scene::kPlaying) == 0)
        {
            t.dubbing = false;
            t.state = TrackState::kStopped;
        }
    }
    if (crossed && side.punched.load(std::memory_order_relaxed) != 0)
        view_.punchSerial.fetch_add(1, std::memory_order_relaxed);
    blendSide_ = (uint8_t)sideIndex;
    view_.scene.store((uint8_t)sideIndex);
    view_.settingsSerial.fetch_add(1);
}

void Engine::applyScene(int index)
{
    const Scene& scene = scenes_[index];
    blendSide_ = kNoScene;
    // Morph needs a bar to count in: with nothing running the scene is in at once.
    const int bars = globals_[kSceneMorph].load();
    const uint32_t morph =
      bars > 0 && running_ && barFrames_ != 0 ? barFrames_ << (bars > 4 ? 3 : bars - 1) : 0;
    morphLeft_ = morphTotal_ = morph;
    morphScene_ = (uint8_t)index;
    for (int i = 0; i < kTracks; i++)
    {
        Track& t = tracks_[i];
        for (int p = 0; p < kParamCount; p++)
        {
            const uint8_t to = scene.params[i][p].load(std::memory_order_relaxed);
            const uint8_t from = params_[i][p].load(std::memory_order_relaxed);
            // With Morph on, the knobs that are amounts glide to the scene's values over
            // its bars. What is a choice (an effect, a mode, a direction) changes on the one.
            const bool glides =
              morph != 0 && from != to && (kParams[p].max == 100 || p == kTapeSpeed);
            morphing_[i][p] = glides;
            morphFrom_[i][p] = from;
            if (!glides)
                params_[i][p].store(to, std::memory_order_relaxed);
        }
        // The scene names the loop's pattern, and the pattern is played as it is now: what
        // was written on it since the scene was stored is heard, as in a tracker's song.
        patternNext_[i] = 0xFF;
        chainTo_[i] = 0xFF; // a scene names one pattern a loop
        usePattern(i, scene.pattern[i].load() % kPatterns);
        // The scene's punches go on with it, on the bar line like everything that's a choice.
        // They are on or off, so there is nothing to glide during a morph.
        if (scene.punched.load(std::memory_order_relaxed) != 0)
        {
            t.punched = 0;
            for (int k = 0; k < kPunchKindCount; k++)
            {
                const uint8_t at = scene.punch[i][k].load(std::memory_order_relaxed);
                t.punch[k] = at <= kPunchValues ? at : 0;
                if (t.punch[k] != 0)
                    t.punched = (uint16_t)(t.punched | 1 << k);
                views_[i].punchAt[k].store(t.punch[k], std::memory_order_relaxed);
            }
        }
        const uint8_t flags = scene.flags[i].load();
        t.muted = (flags & Scene::kMuted) != 0;
        // Only loops change between playing and stopped; a take in progress is left alone.
        if (t.state == TrackState::kStopped && (flags & Scene::kPlaying) != 0)
        {
            t.state = TrackState::kPlaying;
        }
        else if ((t.state == TrackState::kPlaying || t.state == TrackState::kOverdubbing) &&
                 (flags & Scene::kPlaying) == 0)
        {
            t.dubbing = false;
            t.state = TrackState::kStopped;
        }
    }
    if (scene.punched.load(std::memory_order_relaxed) != 0)
        view_.punchSerial.fetch_add(1, std::memory_order_relaxed);
    view_.scene.store((uint8_t)index);
    view_.settingsSerial.fetch_add(1);
}

// Recording, the live half of the loop-point blend, and overdubbing: everything that writes
// to the tape. Runs before the tape is read for this block.
void Engine::writeInput(int index, const float* inL, const float* inR, uint32_t back)
{
    Track& t = tracks_[index];

    if (t.state == TrackState::kRecording)
    {
        for (uint32_t i = 0; i < (uint32_t)kBlock; i++)
        {
            if (t.target != 0 && t.recorded >= t.target)
            {
                closeTake(index, t.target, i);
                break;
            }
            const uint32_t p = t.recorded;
            if ((p & kChunkMask) == 0)
            {
                const uint16_t c = p < kMaxFrames ? pool_.take() : kNoChunk;
                if (c == kNoChunk)
                {
                    // Out of memory or at the longest loop: end the take here, on a bar
                    // line if there is one behind us.
                    uint32_t length = p;
                    if (barFrames_ != 0 && p >= barFrames_)
                        length = (p / barFrames_) * barFrames_;
                    closeTake(index, length, i);
                    break;
                }
                t.tape.chunk[p >> kChunkShift] = c;
            }
            if (i == 0 || (p & kChunkMask) == 0)
                markDirty(index, p >> kChunkShift);
            int16_t* frame = frameAt(t.tape, p);
            frame[0] = saturate((int32_t)(inL[i] * 32767.0f));
            frame[1] = saturate((int32_t)(inR[i] * 32767.0f));
            const uint8_t v = peakOf(frame[0], frame[1]);
            if (v > t.peakNow)
                t.peakNow = v;
            if ((p & (kPeakFrames - 1)) == kPeakFrames - 1)
            {
                peaks_[index][p >> kPeakShift] = t.peakNow;
                t.peakNow = 0;
            }
            t.recorded = p + 1;
        }
        views_[index].peakSerial.fetch_add(1);
        if (t.state == TrackState::kRecording)
            return;
    }

    if (t.length == 0 || !running_)
        return;

    if (t.blend > 0)
    {
        uint32_t lp = (t.position + t.length - back % t.length) % t.length;
        for (int i = 0; i < kBlock && t.blend > 0; i++)
        {
            if (lp < kBlendFrames)
            {
                int16_t* frame = frameAt(t.tape, lp);
                if (frame != nullptr)
                {
                    markDirty(index, 0);
                    const float w = (float)lp * (1.0f / kBlendFrames);
                    frame[0] = saturate((int32_t)((float)frame[0] * w + inL[i] * 32767.0f * (1.0f - w)));
                    frame[1] = saturate((int32_t)((float)frame[1] * w + inR[i] * 32767.0f * (1.0f - w)));
                }
                t.blend--;
            }
            if (++lp >= t.length)
                lp = 0;
        }
    }

    if (!t.dubbing && t.dubGain <= 0.0f)
        return;

    // With the tape at its recorded speed and running forwards the write follows the bar
    // clock, frame for frame. Any other way, it follows the head.
    if (!t.baseLocked || t.direction != kDirForward || t.sliceLength != 0)
    {
        writeAtHead(index, inL, inR, back);
        return;
    }
    t.dubAtValid = false;

    // An overdub lands where it was played against: back by the codec's round trip.
    // A resample didn't go through the codec: it belongs exactly where the loops were.
    const uint32_t latency = (back != 0 ? back : (uint32_t)globals_[kLatency].load()) % t.length;
    uint32_t w = (t.position + t.length - latency) % t.length;
    bool wrote = false;
    for (int i = 0; i < kBlock; i++)
    {
        t.dubGain += t.dubbing ? kRampStep : -kRampStep;
        if (t.dubGain >= 1.0f)
            t.dubGain = 1.0f;
        if (t.dubGain <= 0.0f)
        {
            t.dubGain = 0.0f;
            if (t.state == TrackState::kOverdubbing)
                t.state = TrackState::kPlaying;
            finishUndo(t);
            break;
        }
        const uint32_t c = w >> kChunkShift;
        int16_t* frame = frameAt(t.tape, w);
        if (frame != nullptr)
        {
            const bool saved = keepUnder(t, w, frame);
            if (saved)
            {
                markDirty(index, c);
                frame[0] = layer(frame[0], (int32_t)(inL[i] * t.dubGain * 32767.0f));
                frame[1] = layer(frame[1], (int32_t)(inR[i] * t.dubGain * 32767.0f));
                const uint8_t v = peakOf(frame[0], frame[1]);
                uint8_t& cell = peaks_[index][w >> kPeakShift];
                if (v > cell)
                {
                    cell = v;
                    wrote = true;
                }
            }
        }
        if (++w >= t.length)
            w = 0;
    }
    if (wrote)
        views_[index].peakSerial.fetch_add(1);
}

// Keeps what is under a frame the overdub is about to write on, for undo. What's kept is one
// run of tape, grown a frame at a time from either end: a head that turns round goes back over
// frames already kept, and one that carries on the other way adds to the front of the run.
// False: there was no memory for it, and the overdub has been stopped.
bool Engine::keepUnder(Track& t, uint32_t w, const int16_t* now)
{
    if (t.undoCount >= t.length)
        return true; // the whole loop is kept already, or this pass can't be undone
    if (!t.undoStarted)
    {
        t.undoStarted = true;
        t.undoStart = w;
    }
    const uint32_t along = w >= t.undoStart ? w - t.undoStart : w + t.length - t.undoStart;
    if (along < t.undoCount)
        return true;
    const bool front = along != t.undoCount;
    if (front && along != t.length - 1)
    {
        // The head jumped (a slice, a throw to another step): the run would have a hole in
        // it. The overdub goes on; this pass just can't be undone.
        dropUndo(t);
        t.undoLost = true;
        t.undoCount = t.length;
        return true;
    }
    const uint32_t c = w >> kChunkShift;
    if (t.tape.undo[c] == kNoChunk)
        t.tape.undo[c] = pool_.take();
    if (t.tape.undo[c] == kNoChunk && paging_)
    {
        // A loop longer than memory can't keep a whole pass of what was underneath.
        dropUndo(t);
        t.undoLost = true;
        t.undoCount = t.length;
        return true;
    }
    if (t.tape.undo[c] == kNoChunk)
    {
        // No memory to keep what's underneath: stop rather than lose the undo.
        t.dubbing = false;
        t.dubGain = 0.0f;
        return false;
    }
    int16_t* keep = pool_.data(t.tape.undo[c]) + 2 * (w & kChunkMask);
    keep[0] = now[0];
    keep[1] = now[1];
    if (front)
        t.undoStart = w;
    t.undoCount++;
    return true;
}

// An overdub with the tape off its recorded speed, or running backwards: sound on sound, the
// way a tape machine does it. What comes in is written where the head is, at the head's speed
// and in its direction, so at half speed a second of playing covers half a second of tape and
// is an octave up when the loop goes back to x1.00. Every frame the write passes gets one
// value, drawn between the two input samples either side of it, so there are no holes at
// double speed and nothing is added twice at half.
void Engine::writeAtHead(int index, const float* inL, const float* inR, uint32_t back)
{
    Track& t = tracks_[index];
    const int64_t span = t.dubSpan, low = t.dubLow;
    if (span <= 0)
        return;
    const auto wrap = [low, span](int64_t at)
    {
        if (at >= low + span)
            at -= span;
        else if (at < low)
            at += span;
        return at;
    };
    // It lands where it was played against: back along the head's path by the codec's round
    // trip. (Once a block, so a division of 64 bits is affordable here.)
    const int64_t latency = back != 0 ? back : (uint32_t)globals_[kLatency].load();
    int64_t target = t.head - latency * t.dubStep;
    target = low + (((target - low) % span) + span) % span;
    // The write has its own place on the tape and is steered to the target over a block. When
    // the speed changes, the target moves by the latency's worth of the change; steering
    // keeps the write in one piece through that, where a jump would leave a gap.
    constexpr int64_t kSteer = (int64_t)2048 << 32;
    int64_t step = t.dubStep;
    int64_t apart = target - t.dubAt;
    if (apart > span / 2)
        apart -= span;
    else if (apart < -span / 2)
        apart += span;
    if (!t.dubAtValid || apart > kSteer || apart < -kSteer)
    {
        t.dubAt = target;
        t.dubAtValid = true;
        t.dubPrevL = inL[0] * t.dubGain;
        t.dubPrevR = inR[0] * t.dubGain;
        for (int side = 0; side < 2; side++)
        {
            for (int stage = 0; stage < 2; stage++)
                t.dubLp[side][stage][0] = t.dubLp[side][stage][1] = 0.0f;
        }
    }
    else
    {
        step += apart / kBlock;
    }
    // Slower than recorded, the tape takes fewer frames than came in, and what's above half
    // that rate would fold over when the loop is sped back up: 15 kHz played over a half-speed
    // loop left -9 dB of aliasing behind a single pole. A fourth-order low-pass just under the
    // tape's own limit takes it off and leaves what's below alone. The coefficients cost a
    // tanf, so they're kept until the speed changes.
    const int32_t step20 = (int32_t)(step >> 12);
    const float rate = (float)(step20 < 0 ? -step20 : step20) * (1.0f / 1048576.0f);
    const bool soften = rate < 0.97f;
    if (soften && step20 != t.dubLpStep)
    {
        t.dubLpStep = step20;
        const float g = tanf(3.14159265f * 0.45f * (rate < 0.02f ? 0.02f : rate));
        static constexpr float kDamp[2] = { 1.84776f, 0.76537f }; // 1/Q of the two stages
        for (int stage = 0; stage < 2; stage++)
        {
            const float a1 = 1.0f / (1.0f + g * (g + kDamp[stage]));
            t.dubLpA[stage][0] = a1;
            t.dubLpA[stage][1] = g * a1;
            t.dubLpA[stage][2] = g * g * a1;
        }
    }

    bool wrote = false;
    int64_t at = t.dubAt;
    // Everything a frame needs is worked out in 32 bits: the head is at most a few frames
    // from the write within a sample, and the stretch of tape is under 2^32 frames long.
    const uint32_t lowFrame = (uint32_t)(low >> 32), spanFrames = (uint32_t)(span >> 32);
    const float perStep = step20 != 0 ? 1.0f / (float)step20 : 0.0f;
    // The chunk being written, looked up when the write crosses into another one.
    uint32_t chunkNow = ~0u;
    int16_t* chunkData = nullptr;
    for (int i = 0; i < kBlock; i++)
    {
        t.dubGain += t.dubbing ? kRampStep : -kRampStep;
        if (t.dubGain >= 1.0f)
            t.dubGain = 1.0f;
        if (t.dubGain <= 0.0f)
        {
            t.dubGain = 0.0f;
            if (t.state == TrackState::kOverdubbing)
                t.state = TrackState::kPlaying;
            finishUndo(t);
            t.dubAtValid = false;
            break;
        }
        float in[2] = { inL[i] * t.dubGain, inR[i] * t.dubGain };
        if (soften)
        {
            for (int side = 0; side < 2; side++)
            {
                for (int stage = 0; stage < 2; stage++)
                {
                    float* z = t.dubLp[side][stage];
                    const float* a = t.dubLpA[stage];
                    const float v3 = in[side] - z[1];
                    const float v1 = a[0] * z[0] + a[1] * v3;
                    const float v2 = z[1] + a[1] * z[0] + a[2] * v3;
                    z[0] = 2.0f * v1 - z[0];
                    z[1] = 2.0f * v2 - z[1];
                    in[side] = v2;
                }
            }
        }
        const float l = in[0], r = in[1];
        const int64_t to = at + step;
        if (step20 != 0)
        {
            // The whole frames between here and there: after `at` up to `to` going up the
            // tape, from `to` up to before `at` going down it. `gap` is how far the first of
            // them is from `at`, in 2^-20 of a frame, and each one after is a frame further.
            const bool up = step > 0;
            const uint32_t part = (uint32_t)at >> 12; // how far `at` is past its frame
            int32_t n = up ? (int32_t)(at >> 32) + 1 : (int32_t)(-((-at) >> 32)) - 1;
            const int32_t last = up ? (int32_t)(to >> 32) : (int32_t)(-((-to) >> 32));
            int32_t gap =
              up ? (int32_t)(0x100000u - part) : -(int32_t)(part != 0 ? part : 0x100000u);
            const float dl = l - t.dubPrevL, dr = r - t.dubPrevR;
            for (; up ? n <= last : n >= last; n += up ? 1 : -1, gap += up ? 0x100000 : -0x100000)
            {
                uint32_t frame = (uint32_t)n;
                if (n < (int32_t)lowFrame)
                    frame += spanFrames;
                else if (frame >= lowFrame + spanFrames)
                    frame -= spanFrames;
                if (frame >= t.length)
                    continue;
                const uint32_t c = frame >> kChunkShift;
                if (c != chunkNow)
                {
                    chunkNow = c;
                    chunkData = frameAt(t.tape, c << kChunkShift);
                    if (chunkData != nullptr)
                        markDirty(index, c);
                }
                if (chunkData == nullptr)
                    continue;
                int16_t* out = chunkData + 2 * (frame & kChunkMask);
                if (!keepUnder(t, frame, out))
                    break;
                const float along = (float)gap * perStep;
                out[0] = layer(out[0], (int32_t)((t.dubPrevL + dl * along) * 32767.0f));
                out[1] = layer(out[1], (int32_t)((t.dubPrevR + dr * along) * 32767.0f));
                const uint8_t v = peakOf(out[0], out[1]);
                uint8_t& cell = peaks_[index][frame >> kPeakShift];
                if (v > cell)
                {
                    cell = v;
                    wrote = true;
                }
            }
        }
        t.dubPrevL = l;
        t.dubPrevR = r;
        at = wrap(to);
        if (!t.dubbing && t.dubGain <= 0.0f)
            break; // keepUnder ran out of memory and stopped it
    }
    t.dubAt = at;
    if (wrote)
        views_[index].peakSerial.fetch_add(1);
}

void Engine::sampleAt(const Track& t, int64_t at, float& left, float& right) const
{
    const uint32_t whole = (uint32_t)(at >> 32);
    const float frac = (float)((uint32_t)at >> 8) * (1.0f / 16777216.0f);
    const int16_t* a = frameAt(t.tape, whole);
    // The frame after is nearly always the next one in the same chunk: one look-up, not two.
    const int16_t* b = a != nullptr && (whole & kChunkMask) != kChunkMask && whole + 1 < t.length
                         ? a + 2
                         : frameAt(t.tape, whole + 1 >= t.length ? 0 : whole + 1);
    if (a == nullptr || b == nullptr)
    {
        left = right = 0.0f;
        return;
    }
    constexpr float kScale = 1.0f / 32768.0f;
    float aL, aR, bL, bR;
    loadFrame(a, aL, aR);
    loadFrame(b, bL, bR);
    left = (aL + (bL - aL) * frac) * kScale;
    right = (aR + (bR - aR) * frac) * kScale;
}

// A loop back to how it starts: empty, and every knob, effect, modulator and step pattern
// with it. One command, because a knob at a time would be more than the queue holds.
void Engine::resetLoop(int i)
{
    clear(i);
    for (int p = 0; p < kParamCount; p++)
    {
        params_[i][p].store(kParams[p].def, std::memory_order_relaxed);
        morphing_[i][p] = false;
        for (int slot = 0; slot < kModSlots; slot++)
            mods_[i][slot][p].store(0, std::memory_order_relaxed);
    }
    for (int n = 0; n < kSteps * kLanes; n++)
    {
        steps_[i][n / kLanes][n % kLanes].store(0, std::memory_order_relaxed);
        for (int k = 0; k < kPatterns; k++)
            bank_[i][k][n / kLanes][n % kLanes].store(0, std::memory_order_relaxed);
    }
    pattern_[i] = 0;
    patternNext_[i] = 0xFF;
    chainTo_[i] = 0xFF;
}

// The same read through four frames instead of two (a Catmull-Rom curve). With the tape off
// its recorded speed every output sample falls between frames, and a straight line between
// two of them dulls the top and leaves images of it: at half speed a 6 kHz tone came out
// with -26 dB of what wasn't the tone. At a chunk's edge and the loop's ends it's the
// straight line again, for one frame in sixteen thousand.
void Engine::sampleCubic(const Track& t, int64_t at, float& left, float& right) const
{
    const uint32_t whole = (uint32_t)(at >> 32);
    const uint32_t in = whole & kChunkMask;
    if (in == 0 || in + 2 > kChunkMask || whole + 2 >= t.length)
    {
        sampleAt(t, at, left, right);
        return;
    }
    const int16_t* p = frameAt(t.tape, whole - 1);
    if (p == nullptr)
    {
        left = right = 0.0f;
        return;
    }
    const float f = (float)((uint32_t)at >> 8) * (1.0f / 16777216.0f);
    float l0, r0, l1, r1, l2, r2, l3, r3;
    loadFrame(p, l0, r0);
    loadFrame(p + 2, l1, r1);
    loadFrame(p + 4, l2, r2);
    loadFrame(p + 6, l3, r3);
    constexpr float kScale = 1.0f / 32768.0f;
    const float lA = 0.5f * (l2 - l0), lB = l0 - 2.5f * l1 + 2.0f * l2 - 0.5f * l3,
                lC = 0.5f * (l3 - l0) + 1.5f * (l1 - l2);
    const float rA = 0.5f * (r2 - r0), rB = r0 - 2.5f * r1 + 2.0f * r2 - 0.5f * r3,
                rC = 0.5f * (r3 - r0) + 1.5f * (r1 - r2);
    left = (((lC * f + lB) * f + lA) * f + l1) * kScale;
    right = (((rC * f + rB) * f + rA) * f + r1) * kScale;
}

// Reads the loop at the tape head into left/right and moves the head on by one block.
void Engine::readTape(int index, float* left, float* right)
{
    Track& t = tracks_[index];
    const bool playing = reading(t);
    if (t.length == 0 || (!playing && t.playGain <= 0.0f))
    {
        clearBlock(left);
        clearBlock(right);
        t.lastL = t.lastR = 0.0f;
        return;
    }

    // Speed: 0..1 is -2x..+2x. Close enough to the recorded speed counts as exactly it,
    // and the head then follows the bar clock instead of running free.
    float speed = t.ring ? 1.0f : (value(index, kTapeSpeed) - 0.5f) * 4.0f;
    const bool baseLocked = speed > 0.985f && speed < 1.015f;
    t.baseLocked = baseLocked;
    const int sign = t.playSign;
    const bool bounce = t.direction == kDirPingPong;
    if (!baseLocked)
    {
        // Running free, the direction is the way the head is sent rather than a reading of
        // the clock: reverse turns it round, ping-pong turns it at each end, and random
        // throws it to a new step whenever the bar reaches one.
        if (t.direction == kDirReverse)
            speed = -speed;
        else if (bounce)
            speed *= t.freeSign;
        else if (t.direction == kDirRandom && t.randEntered)
        {
            t.head = (int64_t)(uint32_t)((uint64_t)t.randStep * t.length / kSteps) << 32;
            if (t.playGain > 0.0f)
                t.declick = kDeclickFrames;
        }
    }
    // A note or Reverse on this step is a retouch of the tape: the head leaves the bar clock
    // for the length of the step and runs at its own speed, so a pitched-up step runs on into
    // what follows and a pitched-down one doesn't get to its end. When the step is over the
    // head is put back on the clock, and the loop is where it would have been.
    const bool retouch = t.stepRetouch;
    const bool locked = baseLocked && !retouch;
    // Which way a retouched step runs: the loop's way, turned round by a Reverse lock.
    const int touchSign = t.stepReverse ? -sign : sign;
    if (retouch)
    {
        if (baseLocked)
            speed = (float)touchSign * t.stepRatio;
        else
            speed *= t.stepReverse ? -t.stepRatio : t.stepRatio;
    }
    const uint8_t slice = t.ring ? 0 : params_[index][kTapeSlice].load(std::memory_order_relaxed);

    uint32_t windowStart = 0, windowLength = t.length;
    // Loop points: only the stretch between them plays, round and round, still following
    // the bar clock. It's a window on the recording like a slice is, so nothing is cut out
    // of the recording and the points can be moved back at any time.
    bool trimmed = false;
    if (!t.ring)
    {
        const uint32_t from =
          trimFrames(t.length,
                     trimUnits(params_[index][kTrimStart].load(std::memory_order_relaxed),
                               params_[index][kTrimStartFine].load(std::memory_order_relaxed)));
        const uint32_t to =
          trimFrames(t.length,
                     trimUnits(params_[index][kTrimEnd].load(std::memory_order_relaxed),
                               params_[index][kTrimEndFine].load(std::memory_order_relaxed)));
        if ((from > 0 || to < t.length) && to >= from + kTrimMinFrames)
        {
            trimmed = true;
            windowStart = from;
            windowLength = to - from;
        }
    }
    const uint32_t wholeStart = windowStart, wholeLength = windowLength;
    if (slice > 0)
    {
        uint32_t length = wholeLength >> slice;
        if (length < 256)
            length = wholeLength < 256 ? wholeLength : 256;
        if (t.sliceLength != length || t.sliceStart < wholeStart ||
            t.sliceStart + length > wholeStart + wholeLength)
        {
            // The slice starts where the head is now, on the slice grid.
            t.sliceLength = length;
            const uint32_t at = (uint32_t)(t.head >> 32);
            const uint32_t into = at > wholeStart ? at - wholeStart : 0;
            t.sliceStart = wholeStart + (into / length) * length;
            if (t.sliceStart + length > wholeStart + wholeLength)
                t.sliceStart = wholeStart + wholeLength - length;
        }
        windowStart = t.sliceStart;
        windowLength = length;
    }
    else
    {
        t.sliceLength = 0;
    }
    // Repeat: the head is kept inside the first part of the step.
    const bool repeat = t.stepRepeat > 0;
    if (repeat)
    {
        uint32_t length = t.stepLength >> t.stepRepeat;
        if (length < 256)
            length = t.stepLength < 256 ? t.stepLength : 256;
        windowStart = t.stepStart;
        windowLength = length;
    }
    const bool windowed = slice > 0 || repeat || trimmed;

    if (retouch && baseLocked && t.stepEntered)
    {
        // A Reverse lock starts from the far end of the step (or of the repeated part); a
        // note alone starts where the loop is.
        const uint32_t first = repeat ? windowStart : t.stepStart;
        const uint32_t end = first + (repeat ? windowLength : t.stepLength) - 1;
        const uint32_t from = t.stepReverse || repeat ? (touchSign > 0 ? first : end) : t.playPos;
        t.head = (int64_t)from << 32;
        if (t.playGain > 0.0f)
            t.declick = kDeclickFrames;
    }
    if (locked)
    {
        uint32_t want = t.playPos;
        if (repeat)
        {
            // How far into the step the loop is, in the order it's being played.
            // (Round the loop: a held Repeat keeps its step after the clock has left it.)
            const uint32_t into =
              (sign > 0 ? t.playPos + t.length - t.stepStart
                        : t.stepStart + t.stepLength - 1 + t.length - t.playPos) %
              t.length;
            const uint32_t phase = into % windowLength;
            want = sign > 0 ? windowStart + phase : windowStart + windowLength - 1 - phase;
        }
        else if (windowed)
        {
            want = windowStart + t.playPos % windowLength;
        }
        if (t.head != (int64_t)want << 32)
        {
            t.head = (int64_t)want << 32;
            if (t.playGain > 0.0f)
                t.declick = kDeclickFrames;
        }
    }
    t.locked = locked;
    int64_t step = locked ? (sign > 0 ? kOne : -kOne) : fixed32(speed);
    const int64_t low = (int64_t)windowStart << 32;
    const int64_t span = (int64_t)windowLength << 32;
    const int64_t high = low + span;

    const float wow = value(index, kTapeWow);
    const float playTarget = playing ? 1.0f : 0.0f;
    const bool fading = t.playGain != playTarget;

    int64_t head = t.head;
    if (head < low || head >= high)
        head = low;

    // (Forwards only: the copy below runs up the tape and wraps at its end. Random is
    // forwards too, a step at a time.)
    const bool plain = t.direction == kDirForward || t.direction == kDirRandom;
    if (locked && plain && wow <= 0.0f && !windowed && t.declick == 0 && !fading)
    {
        // The common case: straight copies, a chunk-sized run at a time.
        uint32_t at = (uint32_t)(head >> 32);
        constexpr float kScale = 1.0f / 32768.0f;
        int done = 0;
        while (done < kBlock)
        {
            uint32_t run = kChunkFrames - (at & kChunkMask);
            if (run > t.length - at)
                run = t.length - at;
            if (run > (uint32_t)(kBlock - done))
                run = (uint32_t)(kBlock - done);
            const int16_t* src = frameAt(t.tape, at);
            if (src != nullptr)
            {
                for (uint32_t i = 0; i < run; i++)
                {
                    float l, r;
                    loadFrame(src + 2 * i, l, r);
                    left[done + i] = l * kScale;
                    right[done + i] = r * kScale;
                }
            }
            else
            {
                clearBlock(left + done, (int)run);
                clearBlock(right + done, (int)run);
            }
            done += (int)run;
            at += run;
            if (at >= t.length)
                at = 0;
        }
        head = (int64_t)at << 32;
    }
    else
    {
        // Wow and flutter move the read point a little either side of the head.
        float offsetNow = 0.0f, offsetStep = 0.0f;
        if (wow > 0.0f)
        {
            const float before = wow * wow * (40.0f * parabolaSine(t.wowPhase) + 4.0f * parabolaSine(t.flutterPhase));
            t.wowPhase += 0.55f * (float)kBlock / kSampleRate;
            t.flutterPhase += 6.3f * (float)kBlock / kSampleRate;
            if (t.wowPhase >= 1.0f)
                t.wowPhase -= 1.0f;
            if (t.flutterPhase >= 1.0f)
                t.flutterPhase -= 1.0f;
            const float after = wow * wow * (40.0f * parabolaSine(t.wowPhase) + 4.0f * parabolaSine(t.flutterPhase));
            offsetNow = before;
            offsetStep = (after - before) * (1.0f / kBlock);
        }
        const uint32_t edge = windowLength < 128 ? windowLength / 4 : 32;
        // Off its speed (the knob, or a pitched step) the read is through four frames. At
        // x1.00 with wow on, the head is a hair either side of a frame: two are enough.
        const bool cubic = !locked && fineRead_.load(std::memory_order_relaxed) != 0;
        for (int i = 0; i < kBlock; i++)
        {
            int64_t at = wow > 0.0f ? head + fixed32(offsetNow) : head;
            offsetNow += offsetStep;
            if (at >= high)
                at -= span;
            else if (at < low)
                at += span;
            float l, r;
            if (cubic)
                sampleCubic(t, at, l, r);
            else
                sampleAt(t, at, l, r);
            if (windowed)
            {
                // A slice's ends aren't a loop point: fade a few frames either side.
                const uint32_t in = (uint32_t)((at - low) >> 32);
                const uint32_t out = windowLength - 1 - in;
                const uint32_t near = in < out ? in : out;
                if (near < edge)
                {
                    const float g = (float)near / (float)edge;
                    l *= g;
                    r *= g;
                }
            }
            if (t.declick > 0)
            {
                const float w = 1.0f - (float)t.declick * (1.0f / kDeclickFrames);
                l = l * w + t.lastL * (1.0f - w);
                r = r * w + t.lastR * (1.0f - w);
                t.declick--;
            }
            else
            {
                t.lastL = l;
                t.lastR = r;
            }
            if (fading)
            {
                t.playGain += playTarget > t.playGain ? kRampStep : -kRampStep;
                t.playGain = clampf(t.playGain, 0.0f, 1.0f);
            }
            left[i] = l * t.playGain;
            right[i] = r * t.playGain;
            head += step;
            if (bounce && (head >= high || head < low))
            {
                // Ping-pong: the end frame plays twice and the head comes back, which is
                // exactly what the clock's mirrored position does on the next pass.
                head -= step;
                step = -step;
                if (!baseLocked)
                    t.freeSign = -t.freeSign;
            }
            else if (head >= high)
                head -= span;
            else if (head < low)
                head += span;
        }
    }
    t.movingBack = step < 0;
    // For an overdub that follows the head (writeAtHead).
    t.dubStep = step;
    t.dubLow = low;
    t.dubSpan = span;
    if (t.declick == 0)
    {
        t.lastL = left[kBlock - 1];
        t.lastR = right[kBlock - 1];
    }
    t.head = head;
}

void Engine::dropGrains(int index)
{
    for (int g = 0; g < kGrainPool; g++)
    {
        if (grains_[g].owner == index)
        {
            grains_[g].owner = -1;
            grainsActive_--;
        }
    }
    tracks_[index].grainsActive = 0;
}

namespace
{
// Pattern: the run of intervals a loop's grains step through, and how far the knob has to be
// up before each step joins in. Fixed, and different for each loop.
const int8_t kPatternNotes[kTracks][8] = { { 12, 7, -12, 19, 12, 5, 24, -5 },
                                           { 7, 12, 12, -12, 19, 7, -5, 24 },
                                           { -12, 12, 7, 12, 5, 19, 12, 7 },
                                           { 12, -5, 12, 7, 24, 12, -12, 19 } };
const uint8_t kPatternGate[8] = { 45, 10, 80, 30, 60, 20, 90, 70 };
} // namespace

void Engine::addGrains(int index, float mix, float* left, float* right)
{
    Track& t = tracks_[index];
    const bool playing = t.length > 0 && reading(t);
    if (t.grainsActive == 0 && (mix <= 0.0f || !playing))
        return;

    const float size = value(index, kGrainSize);
    const float density = value(index, kGrainDensity);
    const float lengthFrames = (0.020f + 0.380f * size * size) * kSampleRate;
    // This loop's share of the pool, and never more than the whole engine may sound just now.
    int share = params_[index][kGrainCount].load(std::memory_order_relaxed);
    share = share < 1 ? 1 : (share > kGrainPool ? kGrainPool : share);
    const int ceiling = grainCeiling_.load(std::memory_order_relaxed);
    // From a grain every four lengths (gaps) to every grain the loop has, overlapping.
    const float overlap = 0.25f + density * density * ((float)share - 0.25f);

    if (mix > 0.0f && playing)
    {
        const float warp = value(index, kGrainWarp);
        if (warp > 0.0f)
        {
            // Somewhere new to drift to a few times a second, and a slow glide towards it.
            if (--t.warpDue <= 0)
            {
                t.warpAim = t.rng.bipolar();
                t.warpDue = 40 + (int)(t.rng.next() & 63);
            }
            t.warp += 0.03f * (t.warpAim - t.warp);
        }
        t.grainClock += (float)kBlock * overlap / lengthFrames;
        while (t.grainClock >= 1.0f)
        {
            t.grainClock -= 1.0f;
            if (t.grainsActive >= share || grainsActive_ >= ceiling)
                continue;
            for (int g = 0; g < kGrainPool; g++)
            {
                Grain& grain = grains_[g];
                if (grain.owner >= 0)
                    continue;
                const float spread = value(index, kGrainSpread);
                float pitch = value(index, kGrainPitch) * 48.0f - 24.0f;
                float reach = (float)(t.length / 2);
                if (reach > kSampleRate)
                    reach = kSampleRate;
                // Held to a place by a pad (the Grain page), the cloud is made there instead
                // of where the loop is playing: the middle of that eighth of the loop.
                const int64_t from = t.grainPin >= 0
                                       ? (int64_t)t.length * (2 * t.grainPin + 1) / 16
                                       : (t.grainFrozen ? t.grainHold : (t.head >> 32));
                int64_t start =
                  from + (int64_t)(int32_t)(t.rng.bipolar() * spread * spread * reach);
                if (warp > 0.0f)
                    start += (int64_t)(int32_t)(t.warp * warp * reach);
                const int64_t length = t.length;
                start %= length;
                if (start < 0)
                    start += length;
                grain.at = start << 32;
                float pan = 0.5f + t.rng.bipolar() * 0.5f * spread;
                const int pattern =
                  (int)params_[index][kGrainPattern].load(std::memory_order_relaxed);
                if (pattern > 0)
                {
                    if (pattern >= kPatternGate[t.patternStep])
                        pitch += (float)kPatternNotes[index][t.patternStep];
                    t.patternStep = (uint8_t)((t.patternStep + 1) & 7);
                }
                const float detune = value(index, kGrainDetune);
                if (detune > 0.0f)
                {
                    // Up to half a semitone either way, and the same way across the stereo.
                    const float off = t.rng.bipolar() * detune;
                    pitch += off * 0.5f;
                    pan = clampf(pan + off * 0.35f, 0.0f, 1.0f);
                }
                const float speed = (value(index, kTapeSpeed) - 0.5f) * 4.0f;
                grain.step = fixed32(pitchRatio(pitch)) * (speed < 0.0f ? -1 : 1);
                grain.age = 0;
                // Soften squares the window: it then leaves and returns to silence with no
                // slope at all, where the plain one starts off at an angle (the tick). A
                // squared window is narrower, so the grain is made longer to sound as long,
                // and the cloud overlaps more for it.
                grain.soft = value(index, kGrainSoften);
                grain.length = (uint32_t)(lengthFrames * (1.0f + 0.6f * grain.soft));
                grain.panL = 1.0f - pan;
                grain.panR = pan;
                const float contour = value(index, kGrainContour);
                grain.round = contour > 0.495f && contour < 0.505f;
                if (contour <= 0.495f)
                {
                    // A peak that moves towards the front: a strike and a decay.
                    const float peak = 0.01f + contour * 0.98f;
                    grain.up = 1.0f / (peak * lengthFrames);
                    grain.down = 1.0f / ((1.0f - peak) * lengthFrames);
                }
                else
                {
                    // Shorter fades and a flat top.
                    const float fade = 0.5f - (contour - 0.5f) * 0.96f;
                    grain.up = grain.down = 1.0f / (fade * lengthFrames);
                }
                grain.owner = (int8_t)index;
                t.grainsActive++;
                grainsActive_++;
                break;
            }
        }
    }

    float wetL[kBlock], wetR[kBlock];
    clearBlock(wetL);
    clearBlock(wetR);
    constexpr float kScale = 1.0f / 32768.0f;
    constexpr int64_t kOne = (int64_t)1 << 32;
    const int64_t span = (int64_t)t.length << 32;
    for (int g = 0; g < kGrainPool && t.grainsActive != 0; g++)
    {
        Grain& grain = grains_[g];
        if (grain.owner != index)
            continue;
        const float invLength = 1.0f / (float)grain.length;
        const float gainL = grain.panL * kScale, gainR = grain.panR * kScale;
        int i = 0;
        while (i < kBlock && grain.age < grain.length && t.length != 0)
        {
            // Everything below works in runs of frames that sit in one piece of loop memory,
            // so finding the memory is paid once a run and not once a frame.
            const uint32_t whole = (uint32_t)(grain.at >> 32);
            const uint32_t piece = whole >> kChunkShift;
            const int16_t* base = frameAt(t.tape, piece << kChunkShift);
            uint32_t most = (uint32_t)(kBlock - i);
            if (grain.length - grain.age < most)
                most = grain.length - grain.age;
            // The window, stepped a frame at a time from where the grain is now.
            float x = (float)grain.age * invLength;
            float rise = (float)grain.age * grain.up,
                  fall = (float)(grain.length - grain.age) * grain.down;
            const bool round = grain.round;
            const float up = grain.up, down = grain.down;
            const float soft = grain.soft, keep = 1.0f - soft;
            auto window = [&]() -> float
            {
                float w;
                if (round)
                {
                    w = 4.0f * x * (1.0f - x);
                    x += invLength;
                }
                else
                {
                    w = rise < fall ? rise : fall;
                    if (w > 1.0f)
                        w = 1.0f;
                    rise += up;
                    fall -= down;
                }
                return w * (keep + soft * w);
            };
            int done = 0;
            if (grain.step == kOne && (uint32_t)grain.at == 0)
            {
                // At the loop's own pitch a grain sits exactly on its frames: one read each.
                if (t.length - whole < most)
                    most = t.length - whole;
                if (kChunkFrames - (whole & kChunkMask) < most)
                    most = kChunkFrames - (whole & kChunkMask);
                done = (int)most;
                if (base != nullptr)
                {
                    const int16_t* a = base + 2 * (whole & kChunkMask);
                    for (int n = 0; n < done; n++)
                    {
                        float l, r;
                        loadFrame(a + 2 * n, l, r);
                        const float w = window();
                        wetL[i + n] += l * w * gainL;
                        wetR[i + n] += r * w * gainR;
                    }
                }
                grain.at += (int64_t)done << 32;
            }
            else
            {
                // Pitched: two neighbouring frames and the point between them, for as long
                // as both are in this piece.
                int64_t at = grain.at;
                const int64_t step = grain.step;
                while (done < (int)most)
                {
                    const uint32_t w0 = (uint32_t)(at >> 32);
                    if ((w0 >> kChunkShift) != piece || (w0 & kChunkMask) == kChunkMask ||
                        w0 + 1 >= t.length)
                        break;
                    if (base != nullptr)
                    {
                        const int16_t* a = base + 2 * (w0 & kChunkMask);
                        const float frac = (float)((uint32_t)at >> 8) * (1.0f / 16777216.0f);
                        float l, r, bl, br;
                        loadFrame(a, l, r);
                        loadFrame(a + 2, bl, br);
                        const float w = window();
                        wetL[i + done] += (l + (bl - l) * frac) * w * gainL;
                        wetR[i + done] += (r + (br - r) * frac) * w * gainR;
                    }
                    done++;
                    at += step;
                    if (at >= span || at < 0)
                        break;
                }
                if (done == 0)
                {
                    // The one frame at an edge: its neighbour is in another piece, or is
                    // the loop's first frame.
                    float l, r;
                    sampleAt(t, at, l, r);
                    const float w = window();
                    wetL[i] += l * w * grain.panL;
                    wetR[i] += r * w * grain.panR;
                    done = 1;
                    at += step;
                }
                grain.at = at;
            }
            i += done;
            grain.age += (uint32_t)done;
            if (grain.at >= span)
                grain.at -= span;
            else if (grain.at < 0)
                grain.at += span;
        }
        if (grain.age >= grain.length || t.length == 0)
        {
            grain.owner = -1;
            t.grainsActive--;
            grainsActive_--;
        }
    }
    // More overlap is more grains at once: bring the sum back to about one voice.
    // (It was 1.6 over the square root: grains taken from near the same place add up in
    // step, not like a crowd, and a dense cloud came out several times louder than the loop.)
    const float level = overlap < 1.0f ? 1.25f : 1.25f / (1.0f + (overlap - 1.0f) * 0.33f);
    // Smear works on the grains alone, before they join the loop.
    t.smear.process(wetL, wetR, value(index, kGrainSmear));
    const float dry = 1.0f - mix;
    for (int i = 0; i < kBlock; i++)
    {
        left[i] = left[i] * dry + wetL[i] * level * mix * t.playGain;
        right[i] = right[i] * dry + wetR[i] * level * mix * t.playGain;
    }
}

void Engine::click(float* left, float* right)
{
    const bool countIn = [this] {
        for (int i = 0; i < kTracks; i++)
        {
            if (tracks_[i].state == TrackState::kCountIn || tracks_[i].spotArmed)
                return true;
        }
        return false;
    }();
    if (barFrames_ == 0 || !running_ || (globals_[kMetronome].load() == 0 && !countIn))
    {
        clickAge_ = 100000;
        return;
    }
    const uint32_t beat = barFrames_ / 4;
    if (beat == 0)
        return;
    const uint32_t into = barPosition_ % beat;
    const uint32_t trigger = into == 0 ? 0 : beat - into;
    const float level = (float)globals_[kClickLevel].load() * 0.006f;
    for (uint32_t i = 0; i < (uint32_t)kBlock; i++)
    {
        if (i == trigger)
        {
            uint32_t at = barPosition_ + i;
            if (at >= barFrames_)
                at -= barFrames_;
            clickFreq_ = at < 4 ? 1760.0f : 880.0f; // the bar line rings an octave up
            clickAge_ = 0;
            clickPhase_ = 0.0f;
        }
        if (clickAge_ < 1400)
        {
            const float env = 1.0f - (float)clickAge_ * (1.0f / 1400.0f);
            const float s = parabolaSine(clickPhase_) * env * env * level;
            clickPhase_ += clickFreq_ / kSampleRate;
            if (clickPhase_ >= 1.0f)
                clickPhase_ -= 1.0f;
            left[i] += s;
            right[i] += s;
            clickAge_++;
        }
    }
}

void Engine::render(const int16_t* input, int16_t* left, int16_t* right)
{
    drain();
    // A launched scene waits for the bar line, so a change of scene lands on the one.
    if (pendingScene_ != kNoScene &&
        (!running_ || barFrames_ == 0 || barPosition_ < (uint32_t)kBlock))
    {
        applyScene(pendingScene_);
        pendingScene_ = kNoScene;
    }
    for (int i = 0; i < kTracks; i++)
    {
        if (patternNext_[i] != 0xFF &&
            (!running_ || barFrames_ == 0 || barPosition_ < (uint32_t)kBlock))
        {
            usePattern(i, patternNext_[i]);
            patternNext_[i] = 0xFF;
        }
        else if (chainTo_[i] != 0xFF && running_ && barFrames_ != 0 &&
                 barPosition_ < (uint32_t)kBlock && tracks_[i].length != 0 &&
                 (tracks_[i].startPhase + clock_) % tracks_[i].length < barFrames_)
        {
            // A run of patterns: the next one each time the loop comes round to its start
            // (a bar line, since loops are whole bars long).
            const uint8_t at = pattern_[i];
            usePattern(i, at < chainFrom_[i] || at >= chainTo_[i] ? chainFrom_[i] : at + 1);
        }
    }
    if (morphLeft_ != 0)
        morphStep();

    float inL[kBlock], inR[kBlock];
    // Up to 50 the Input knob turns the input down here. Above 50 it's unity here and the
    // panel raises the codec's own gain instead (App::updateInput).
    const int inputKnob = globals_[kInputGain].load();
    const float inputGain = inputKnob < 50 ? (float)inputKnob * 0.02f : 1.0f;
    int inputPeak = 0;
    if (input != nullptr)
    {
        const float scale = inputGain * inputGain * (1.0f / 32768.0f);
        for (int i = 0; i < kBlock; i++)
        {
            inL[i] = (float)input[2 * i] * scale;
            inR[i] = (float)input[2 * i + 1] * scale;
            const int a = input[2 * i] < 0 ? -input[2 * i] : input[2 * i];
            if (a > inputPeak)
                inputPeak = a;
        }
    }
    else
    {
        clearBlock(inL);
        clearBlock(inR);
    }

    // Rec waits: the input has passed the level a waiting loop starts on.
    const int threshold = globals_[kRecThreshold].load();
    const bool heardInput = threshold != 0 && inputPeak > (int)(130 << (threshold - 1));

    // Cleared by hand: "= {}" is a call to the C library's memset (see clearBlock).
    float outL[kBlock], outR[kBlock], sendL[kBlock], sendR[kBlock], echoL[kBlock], echoR[kBlock];
    clearBlock(outL);
    clearBlock(outR);
    clearBlock(echoL);
    clearBlock(echoR);
    clearBlock(sendL);
    clearBlock(sendR);
    bool sending = false;
    float modL[kBlock], modR[kBlock];
    clearBlock(modL);
    clearBlock(modR);
    bool modding = false;
    bool anyLive = false;

    // Tracks recording the other loops instead of the input (Rec from). They're written at
    // the end of the block, once the mix they record exists, so the copy lands on the same
    // frames as what it's a copy of.
    uint8_t resample[kTracks] = {};
    bool resampling = false;
    for (int index = 0; index < kTracks; index++)
    {
        const TrackState state = tracks_[index].state;
        if (state == TrackState::kEmpty || state == TrackState::kCountIn ||
            state == TrackState::kLoading)
            continue;
        resample[index] =
          params_[index][kRecordFrom].load(std::memory_order_relaxed) % kRecordFromCount;
        resampling = resampling || resample[index] != kFromInput;
    }
    bool mixed[kTracks] = {};
    // Tracks with no loop that play the other loops through their own effects (Source). They
    // hear what each loop last put out: this block's for the loops before them, the block
    // before's for the ones after. A track fed this way isn't fed on to another, or two of
    // them would feed each other round in a ring.
    bool fed[kTracks] = {};
    bool feeding = false;
    for (int index = 0; index < activeTracks(); index++)
    {
        fed[index] = params_[index][kTapeLive].load(std::memory_order_relaxed) >= 2 &&
                     tracks_[index].state == TrackState::kEmpty;
        feeding = feeding || fed[index];
    }

    for (int index = 0; index < kTracks; index++)
    {
        Track& t = tracks_[index];
        // A track set to Live plays the input through its chain for as long as it has no
        // loop of its own: empty, counting in, or in the middle of its first take. The take
        // itself is recorded dry, so the loop then plays through the same chain.
        const bool wantLive =
          params_[index][kTapeLive].load(std::memory_order_relaxed) != 0 && index < activeTracks();
        // What this loop put out last block has been heard by whoever is fed from it; if
        // it's silent this block, that's what they hear next.
        if (feeding)
        {
            clearBlock(feedOutL_[index]);
            clearBlock(feedOutR_[index]);
        }
        t.live = false;
        if (t.state == TrackState::kLoading)
            continue;
        if (t.state == TrackState::kCountIn && t.waitSound)
        {
            if (heardInput)
            {
                t.waitSound = false;
                t.state = TrackState::kRecording;
                if (!anyLoop())
                {
                    clock_ = 0;
                    barPosition_ = 0;
                }
            }
        }
        else if (t.state == TrackState::kCountIn)
        {
            if (t.countIn <= (uint32_t)kBlock)
            {
                t.state = TrackState::kRecording;
                clock_ = 0;
                barPosition_ = 0;
            }
            else
            {
                t.countIn -= kBlock;
            }
        }
        else if (t.state != TrackState::kEmpty)
        {
            if (t.spotArmed && t.length > 0)
            {
                if (t.waitSound && heardInput)
                {
                    t.waitSound = false;
                    startHere_ = false;
                    running_ = true;
                }
                // The lead-in is counted down rather than read off the tape, so a loop of
                // exactly a bar goes once round before it. The block that reaches the spot
                // starts the overdub; its gain ramps in.
                if (running_ && !t.waitSound && t.spotLead >= (uint32_t)kBlock)
                {
                    t.spotLead -= kBlock;
                }
                else if (running_ && !t.waitSound)
                {
                    t.spotArmed = false;
                    if (t.state == TrackState::kStopped)
                        t.state = TrackState::kPlaying;
                    if (t.state == TrackState::kPlaying)
                        startOverdub(t);
                }
            }
            if (t.fixCount > 0)
                fixUndoEdges(t);
            if (resample[index] == kFromInput)
                writeInput(index, inL, inR);
        }
        const bool unrecorded = t.state == TrackState::kEmpty || t.state == TrackState::kCountIn ||
                                t.state == TrackState::kRecording;
        if (unrecorded)
        {
            // Switched off, the chain still runs until the echo has rung out.
            if (!wantLive && t.liveGain <= 0.0f)
                continue;
            t.live = wantLive;
            if (wantLive)
                anyLive = true;
        }
        else
        {
            t.liveGain = 0.0f;
        }
        // The modulators: four to a loop, one value each a block, added to every knob one
        // is linked to by that link's own depth. A full depth swings a knob half its travel
        // either way.
        float waves[kModSlots];
        t.tapeFollow = false;
        for (int m = 0; m < kModSlots; m++)
        {
            const auto knob = [&](int field)
            { return (int)params_[index][modParam(m, field)].load(std::memory_order_relaxed); };
            const int shape = knob(kLfoType), sync = knob(kLfoSync);
            float wave;
            if (sync > 0 && barFrames_ != 0)
            {
                // Read off the bar clock: once a bar, then twice, four, eight, sixteen times.
                const uint32_t part = barFrames_ >> (sync > 5 ? 4 : sync - 1);
                wave = t.motion[m].at(part != 0 ? (float)(barPosition_ % part) / (float)part : 0.0f,
                                      shape);
            }
            else
            {
                wave = t.motion[m].next((float)knob(kLfoRate) * 0.01f, shape);
            }
            if (shape == 6)
            {
                // Follow: the knob rises with a loudness. Twice the usual reach, since it
                // only goes one way. What it listens to is chosen: this loop after its
                // effects or before them, another loop (a kick ducking a pad), the input or
                // the whole mix. All of them are meters, which are a block old at most. Rise
                // and Fall slew it: nothing to a second on the way up, 20 ms to 4 s down.
                const int source = knob(kLfoSource);
                uint8_t heard = t.meter;
                if (source >= 1 && source <= kTracks)
                    heard = tracks_[source - 1].meter;
                else if (source == 5)
                    heard = inputPeak_;
                else if (source == 6)
                    heard = t.tapeMeter;
                else if (source == 7)
                    heard = outputPeak_;
                t.tapeFollow = t.tapeFollow || source == 6;
                const float level = (float)heard * (1.0f / 255.0f);
                const float rise = (float)knob(kLfoRise) * 0.01f;
                const float fall = (float)knob(kLfoFall) * 0.01f;
                const float slew = level > t.follow[m] ? 1.0f / (1.0f + rise * rise * 345.0f)
                                                       : 1.0f / (7.0f + fall * fall * 1373.0f);
                t.follow[m] += slew * (level - t.follow[m]);
                wave = t.follow[m] * 2.0f;
            }
            const float shown = shape == 6 ? wave * 63.5f : wave * 127.0f;
            views_[index].motionWave[m].store(
              (int8_t)(shown > 127.0f ? 127.0f : (shown < -127.0f ? -127.0f : shown)),
              std::memory_order_relaxed);
            views_[index].motionPhase[m].store((uint8_t)(t.motion[m].phase() * 255.0f),
                                               std::memory_order_relaxed);
            waves[m] = wave;
        }
        for (int n = 0; n < t.linkCount; n++)
            t.modOffset[t.links[n].param] = 0.0f;
        for (int n = 0; n < t.linkCount; n++)
            t.modOffset[t.links[n].param] += waves[t.links[n].slot] * t.links[n].depth;

        // What the load guard has switched off on this loop: the knobs read as nothing, so
        // the device fades out the way it does when its knob is turned down.
        const int lean = lean_.load(std::memory_order_relaxed);
        const bool ringLean = index >= kTracks - lean;
        const bool grainLean = index >= 2 * kTracks - lean;
        // The loop's two effect slots, in order. Grains are made from the tape, so they
        // join it at once unless the other effect comes first: then they join after it.
        const uint8_t fx1 = params_[index][kFx1Type].load(std::memory_order_relaxed);
        // (There's one of each effect a loop: the same one twice is that one once.)
        const uint8_t second = params_[index][kFx2Type].load(std::memory_order_relaxed);
        const uint8_t fx2 = second == fx1 ? (uint8_t)kFxOff : second;
        bool grainLate = fx2 == kFxGrain && fx1 != kFxOff;
        bool ringGrains = false;
        // A pad on the Perform page brings its effect in for as long as it's held, whether
        // or not the loop has that effect in a slot: after the two that are.
        const auto has = [fx1, fx2](uint8_t kind) { return fx1 == kind || fx2 == kind; };
        const auto pad = [&t](int punch) { return (t.punched & (1 << punch)) != 0; };
        uint8_t order[5] = { fx1, fx2 };
        int stages = 2;
        if (pad(kPunchFilter) && !has(kFxFilter))
            order[stages++] = kFxFilter;
        if (pad(kPunchCrush) && !has(kFxLofi))
            order[stages++] = kFxLofi;
        if (pad(kPunchDrive) && !has(kFxColor))
            order[stages++] = kFxColor;
        const float grainMix =
          (has(kFxGrain) || pad(kPunchGrain)) && !grainLean ? value(index, kGrainMix) : 0.0f;
        float l[kBlock], r[kBlock];
        if (unrecorded)
        {
            t.lockParam[0] = t.lockParam[1] = kParamCount;
            // The input is kept for a bar while the track is live and empty, so the pads
            // that play with tape have the last bar to play with.
            constexpr uint16_t kTapePunches =
              1 << kPunchRepeat | 1 << kPunchPitch | 1 << kPunchWow | 1 << kPunchGrain;
            bool fromRing = false;
            uint32_t readRingAt = 0;
            // What a live track plays: the input, or the other loops, or both.
            float feedL[kBlock], feedR[kBlock];
            const float *srcL = inL, *srcR = inR;
            if (wantLive && t.state == TrackState::kEmpty)
            {
                if (fed[index])
                {
                    const bool withInput =
                      params_[index][kTapeLive].load(std::memory_order_relaxed) == 3;
                    for (int i = 0; i < kBlock; i++)
                    {
                        feedL[i] = withInput ? inL[i] : 0.0f;
                        feedR[i] = withInput ? inR[i] : 0.0f;
                    }
                    for (int other = 0; other < kTracks; other++)
                    {
                        if (other == index || fed[other])
                            continue;
                        for (int i = 0; i < kBlock; i++)
                        {
                            feedL[i] += feedOutL_[other][i];
                            feedR[i] += feedOutR_[other][i];
                        }
                    }
                    srcL = feedL;
                    srcR = feedR;
                }
                // Frozen, a live track takes nothing new in: its last bar stays, for the
                // grains to work on.
                if (!t.grainFrozen)
                    writeRing(t, srcL, srcR);
                const bool held = (t.punched & kTapePunches) != 0;
                const bool grains = t.grainsActive != 0;
                // One block more than the pad is held puts the head back on the input, and
                // grains are left to finish.
                // (Grains need a tape to be taken from: with them turned up, the ring is it.)
                fromRing = held || t.ringHeld || grains || grainMix > 0.0f;
                t.ringHeld = held;
                readRingAt = t.ringPos;
                // (Off the bar, the ring keeps its own time.)
                t.ringPos += kBlock;
                if (t.ringPos >= t.ringLength)
                    t.ringPos -= t.ringLength;
            }
            else
            {
                dropRing(t);
            }
            if (fromRing)
            {
                // Written just now, the ring read at the clock's place is the input itself;
                // read anywhere else it's the last bar. For this block the track is a loop.
                t.ring = true;
                t.length = t.ringLength;
                t.position = readRingAt;
                t.playGain = 1.0f;
                readDirection(index);
                readStep(index);
                readTape(index, l, r);
                // (The ring is only a loop for these few lines, so its grains are made here
                // whichever slot they're in.)
                addGrains(index, grainMix, l, r);
                ringGrains = true;
                t.ring = false;
                t.length = t.position = 0;
                t.playGain = 0.0f;
            }
            else
            {
                t.stepNow = t.punchStep = 0xFF;
                // Where the ring's head would be, so the first block read from it is seamless.
                t.head = (int64_t)t.ringPos << 32; // (already moved on to the next block)
                t.declick = 0;
                memcpy(l, srcL, sizeof(l));
                memcpy(r, srcR, sizeof(r));
            }
            // Faded in and out as Live is switched.
            const float step = ((wantLive ? 1.0f : 0.0f) - t.liveGain) * (1.0f / kBlock);
            for (int i = 0; i < kBlock; i++)
            {
                t.liveGain += step;
                l[i] *= t.liveGain;
                r[i] *= t.liveGain;
            }
            t.liveGain = wantLive ? 1.0f : 0.0f;
        }
        else
        {
            readDirection(index);
            readStep(index);
            readTape(index, l, r);
            if (!grainLate)
                addGrains(index, grainMix, l, r);
        }

        if (t.tapeFollow)
        {
            // Follow is listening to the tape itself: its peak, before any effect.
            float peak = 0.0f;
            for (int i = 0; i < kBlock; i += 2)
            {
                const float m = l[i] < 0.0f ? -l[i] : l[i];
                peak = m > peak ? m : peak;
            }
            const uint8_t now = (uint8_t)(peak >= 1.0f ? 255 : peak * 255.0f);
            t.tapeMeter = now > t.tapeMeter
                            ? now
                            : (uint8_t)(t.tapeMeter - (t.tapeMeter >> 4) - (t.tapeMeter ? 1 : 0));
        }

        const bool silent = !unrecorded && t.playGain <= 0.0f && t.lastL == 0.0f && t.lastR == 0.0f;
        // Grains after the other effect still have to run out when the loop has gone quiet.
        if (silent && grainLate && !ringGrains)
            addGrains(index, grainMix, l, r);
        if (!silent)
        {
            for (int slot = 0; slot < stages; slot++)
            {
                const uint8_t kind = order[slot];
                if (kind == kFxGrain)
                {
                    if (grainLate && !ringGrains)
                        addGrains(index, grainMix, l, r);
                    continue;
                }
                if (kind == kFxColor)
                {
                    t.color.set(value(index, kColorDrive), 0.0f, value(index, kColorTilt));
                    t.color.setMore(value(index, kColorCompress), 0.0f, 0.0f, 0.5f);
                    t.color.process(l, r);
                    continue;
                }
                if (kind == kFxLofi)
                {
                    t.lofi.set(0.0f, value(index, kColorCrush), 0.5f);
                    t.lofi.setMore(0.0f,
                                   value(index, kColorNoise),
                                   value(index, kColorNoiseDecay),
                                   value(index, kColorNoiseTone));
                    t.lofi.process(l, r);
                    continue;
                }
                if (kind == kFxFold)
                {
                    t.fold.set(value(index, kFoldAmount),
                               value(index, kFoldBias),
                               value(index, kFoldTone),
                               value(index, kFoldMix));
                    t.fold.process(l, r);
                    continue;
                }
                if (kind == kFxChorus)
                {
                    t.chorus.set(value(index, kChorusMix),
                                 value(index, kChorusRate),
                                 value(index, kChorusDepth),
                                 params_[index][kChorusModel].load(std::memory_order_relaxed),
                                 value(index, kChorusFeedback) * 2.0f - 1.0f,
                                 value(index, kChorusTime));
                    t.chorus.process(l, r);
                    continue;
                }
                if (kind == kFxTrem)
                {
                    const float depth = value(index, kTremDepth);
                    if (depth <= 0.001f && t.tremL > 0.999f && t.tremR > 0.999f)
                        continue;
                    // In step with the bar while there is one; at two seconds a bar without.
                    const uint32_t bar = barFrames_ > 0 ? barFrames_ : 88235u;
                    const float cycles =
                      (float)(1u << (params_[index][kTremRate].load(std::memory_order_relaxed) %
                                     6));
                    const float step = cycles / (float)bar;
                    if (running_ && barFrames_ > 0)
                    {
                        const float at = (float)barPosition_ * step;
                        t.tremPhase = at - (float)(uint32_t)at;
                    }
                    const uint8_t shape =
                      params_[index][kTremShape].load(std::memory_order_relaxed) & 3;
                    const float apart = value(index, kTremWidth) * 0.5f;
                    float phase = t.tremPhase, gainL = t.tremL, gainR = t.tremR;
                    for (int i = 0; i < kBlock; i++)
                    {
                        float sides[2];
                        for (int side = 0; side < 2; side++)
                        {
                            float p = phase + (side ? apart : 0.0f);
                            p = p >= 1.0f ? p - 1.0f : p;
                            const float open =
                              shape == 0 ? 0.5f + 0.5f * parabolaSine(p + 0.25f >= 1.0f ? p - 0.75f
                                                                                        : p + 0.25f)
                                         : (shape == 1 ? (p < 0.5f ? 1.0f : 0.0f)
                                                       : (shape == 2 ? 1.0f - p : p));
                            sides[side] = 1.0f - depth * (1.0f - open);
                        }
                        // A millisecond of glide, so a gate or a ramp's edge doesn't click.
                        gainL += (sides[0] - gainL) * 0.02f;
                        gainR += (sides[1] - gainR) * 0.02f;
                        l[i] *= gainL;
                        r[i] *= gainR;
                        phase += step;
                        phase = phase >= 1.0f ? phase - 1.0f : phase;
                    }
                    t.tremPhase = phase;
                    t.tremL = gainL;
                    t.tremR = gainR;
                    continue;
                }
                if (kind != kFxFilter && kind != kFxRing)
                    continue;
                // The resonators take which of them are fed from the filter's cutoff when the
                // filter is the loop's other effect; on their own all eight are fed.
                const bool both =
                  fx1 + fx2 == kFxFilter + kFxRing && (fx1 == kFxFilter || fx2 == kFxFilter);
                const float cutoff = kind == kFxRing && !both ? 1.0f : value(index, kFilterCutoff);
                // Mode picks low, band or high; Slope bends on from there, all the way either way.
                const float slope =
                  clampf(0.5f * (float)params_[index][kFilterMode].load(std::memory_order_relaxed) +
                           (value(index, kFilterSlope) - 0.5f) * 2.0f,
                         0.0f,
                         1.0f);
                if (kind == kFxFilter)
                {
                    t.filter.set(cutoff, value(index, kFilterReso), slope);
                    t.filter.process(l, r);
                    continue;
                }
                t.resonators.limit(ringBands_.load(std::memory_order_relaxed));
                t.resonators.set(ringLean ? 0.0f : value(index, kFilterRing),
                                 value(index, kFilterDecay),
                                 (int)params_[index][kFilterPitch].load(std::memory_order_relaxed) -
                                   24,
                                 params_[index][kFilterScale].load(std::memory_order_relaxed),
                                 cutoff,
                                 slope,
                                 value(index, kFilterTilt) * 2.0f - 1.0f,
                                 value(index, kFilterWaves),
                                 value(index, kFilterNoise),
                                 value(index, kFilterRate));
                t.resonators.feed(l, r);
                t.resonators.process(l, r);
            }

            // Level 80 is unity; the pan is a balance, so the centre loses nothing.
            const float level = value(index, kLevel);
            const float pan = value(index, kPan);
            const float gain = t.muted ? 0.0f : level * level * 1.5625f;
            const float wantL = gain * (pan <= 0.5f ? 1.0f : 2.0f - 2.0f * pan);
            const float wantR = gain * (pan >= 0.5f ? 1.0f : 2.0f * pan);
            const float wantSend = value(index, kSpaceSend);
            const float stepL = (wantL - t.gainL) * (1.0f / kBlock);
            const float stepR = (wantR - t.gainR) * (1.0f / kBlock);
            const float stepSend = (wantSend * wantSend - t.send) * (1.0f / kBlock);
            const float wantMod = value(index, kModSend);
            const float stepMod = (wantMod * wantMod - t.modSend) * (1.0f / kBlock);
            const float wantEcho = value(index, kEchoMix);
            const float stepEcho = (wantEcho * wantEcho - t.echoSend) * (1.0f / kBlock);
            float peak = 0.0f;
            for (int i = 0; i < kBlock; i++)
            {
                t.gainL += stepL;
                t.gainR += stepR;
                t.send += stepSend;
                const float a = l[i] * t.gainL;
                const float b = r[i] * t.gainR;
                outL[i] += a;
                outR[i] += b;
                if (resampling)
                {
                    ownL_[index][i] = a;
                    ownR_[index][i] = b;
                }
                // After the loop's effects and before its Level: a loop turned right down
                // is then heard only through the track it feeds.
                if (feeding)
                {
                    feedOutL_[index][i] = t.muted ? 0.0f : l[i];
                    feedOutR_[index][i] = t.muted ? 0.0f : r[i];
                }
                t.modSend += stepMod;
                sendL[i] += a * t.send;
                sendR[i] += b * t.send;
                t.echoSend += stepEcho;
                echoL[i] += a * t.echoSend;
                echoR[i] += b * t.echoSend;
                modL[i] += a * t.modSend;
                modR[i] += b * t.modSend;
                const float m = a < 0.0f ? -a : a;
                if (m > peak)
                    peak = m;
            }
            mixed[index] = resampling;
            if (t.send > 0.0f)
                sending = true;
            if (t.modSend > 0.0f)
                modding = true;
            const uint8_t meter = (uint8_t)(peak >= 1.0f ? 255 : peak * 255.0f);
            if (meter > t.meter)
                t.meter = meter;
        }

        if (running_ && t.length > 0)
        {
            t.position += kBlock;
            if (t.position >= t.length)
            {
                t.position -= t.length;
                t.pongBack = !t.pongBack;
            }
        }
    }

    if (!sending)
    {
        clearBlock(sendL);
        clearBlock(sendR);
    }
    // The shared echo and reverb, one effect with two ways in. A loop's Echo send goes to
    // the echo; the echo's repeats are heard and, by as much as Wash, go on into the reverb
    // with the loops' Space sends. One Return sets how loud the whole of it comes back.
    const float spaceReturn = (float)globals_[kSpaceReturn].load() * 0.01f;
    // Clouds, when it is the Mod send's effect. It runs before the reverb because the cloud
    // can be sent on into it (To Space), the way the echo's repeats are (Wash).
    const bool clouded = globals_[kModType].load() == kModClouds;
    if (clouded)
    {
        if (!cloudsWas_)
            clouds_.clear(); // nothing from the last time it was on
        Clouds::Settings c;
        c.position = (float)globals_[kCloudPosition].load() * 0.01f;
        c.size = (float)globals_[kCloudSize].load() * 0.01f;
        c.pitch = (float)(globals_[kCloudPitch].load() - 24);
        c.density = (float)globals_[kCloudDensity].load() * 0.01f;
        c.texture = (float)globals_[kCloudTexture].load() * 0.01f;
        c.feedback = (float)globals_[kCloudFeedback].load() * 0.01f;
        c.spread = (float)globals_[kCloudSpread].load() * 0.01f;
        c.freeze = globals_[kCloudFreeze].load() != 0;
        if (!modding)
        {
            clearBlock(modL);
            clearBlock(modR);
        }
        float cloudL[kBlock], cloudR[kBlock];
        clouds_.process(modL, modR, cloudL, cloudR, c);
        const float level = (float)globals_[kModReturn].load() * 0.0125f; // 80 is unity
        const float gain = level * level, wash = (float)globals_[kCloudReverb].load() * 0.01f;
        for (int i = 0; i < kBlock; i++)
        {
            outL[i] += cloudL[i] * gain;
            outR[i] += cloudR[i] * gain;
            sendL[i] += cloudL[i] * wash;
            sendR[i] += cloudR[i] * wash;
        }
    }
    cloudsWas_ = clouded;
    {
        static constexpr float kEchoBars[8] = { 0.0625f, 0.125f, 0.1875f, 0.25f,
                                                0.375f,  0.5f,   0.75f,   1.0f };
        const float bar = barFrames_ != 0 ? (float)barFrames_
                                          : kSampleRate * 240.0f / (float)globals_[kTempo].load();
        // The Echo pad's last two values hold what's in the echo: while one is down on any
        // loop the feedback is the pad's.
        float feedback = (float)globals_[kSharedEchoFeedback].load() * 0.01f;
        for (int i = 0; i < kTracks; i++)
        {
            const uint8_t at = tracks_[i].punch[kPunchEcho];
            if (at != 0 && kPunches[kPunchEcho].values2[at - 1] > feedback)
                feedback = kPunches[kPunchEcho].values2[at - 1];
        }
        echo_.set(bar * kEchoBars[globals_[kSharedEchoTime].load() & 7],
                  feedback,
                  (float)globals_[kSharedEchoTone].load() * 0.01f);
        float wetL[kBlock], wetR[kBlock];
        if (echo_.process(echoL, echoR, wetL, wetR))
        {
            const float wash = (float)globals_[kEchoWash].load() * 0.01f;
            const float gain = spaceReturn * spaceReturn * 1.5625f; // Return 80 is unity
            for (int i = 0; i < kBlock; i++)
            {
                sendL[i] += wetL[i] * wash;
                sendR[i] += wetR[i] * wash;
                outL[i] += wetL[i] * gain;
                outR[i] += wetR[i] * gain;
            }
        }
    }
    space_.set((float)globals_[kSpaceSize].load() * 0.01f,
               (float)globals_[kSpaceDamp].load() * 0.01f,
               (float)globals_[kSpaceShimmer].load() * 0.01f);
    space_.process(sendL, sendR, outL, outR, spaceReturn * spaceReturn * 0.6f);

    // The shared modulation effect, all wet: it's a send, so the dry part is the loop itself.
    // It runs on for a while after the last send so a flange can ring out, then rests.
    if (modding)
        modTail_ = 256;
    if (clouded)
        modTail_ = 0;
    if (modTail_ > 0)
    {
        modTail_--;
        int16_t dryL[kBlock], dryR[kBlock], wetL[kBlock], wetR[kBlock];
        for (int i = 0; i < kBlock; i++)
        {
            dryL[i] = saturate((int32_t)(modL[i] * 32767.0f));
            dryR[i] = saturate((int32_t)(modR[i] * 32767.0f));
        }
        mod_.setParam(perform::ModModule::kType, (float)globals_[kModType].load());
        mod_.setParam(perform::ModModule::kRate, (float)globals_[kModRate].load());
        mod_.setParam(perform::ModModule::kDepth, (float)globals_[kModDepth].load());
        mod_.setParam(perform::ModModule::kShape, (float)globals_[kModShape].load());
        mod_.setParam(perform::ModModule::kColor, (float)globals_[kModColor].load());
        mod_.setParam(perform::ModModule::kStereo, (float)globals_[kModStereo].load());
        mod_.setParam(perform::ModModule::kMix, 100.0f);
        perform::ProcessContext context;
        context.history = nullptr;
        context.sampleRate = kSampleRate;
        context.tempoBpm = (float)view_.tempoTenths.load(std::memory_order_relaxed) * 0.1f;
        context.blockCounter = clock_ / (uint32_t)kBlock;
        context.requestFreeze = &modFreeze_;
        mod_.process(dryL, dryR, wetL, wetR, context);
        const float level = (float)globals_[kModReturn].load() * 0.0125f;
        const float gain = level * level * (1.0f / 32768.0f);
        for (int i = 0; i < kBlock; i++)
        {
            outL[i] += (float)wetL[i] * gain;
            outR[i] += (float)wetR[i] * gain;
        }
    }

    // Resampling: everything heard so far is the loops, their sends and nothing else (the
    // dry input and the click come after), so a track recording "Loops" gets that with its
    // own part taken out. Its position has moved on a block since this audio started.
    if (resampling)
    {
        for (int index = 0; index < kTracks; index++)
        {
            if (resample[index] == kFromInput)
                continue;
            float fromL[kBlock], fromR[kBlock];
            const bool both = resample[index] == kFromBoth;
            for (int i = 0; i < kBlock; i++)
            {
                fromL[i] =
                  outL[i] - (mixed[index] ? ownL_[index][i] : 0.0f) + (both ? inL[i] : 0.0f);
                fromR[i] =
                  outR[i] - (mixed[index] ? ownR_[index][i] : 0.0f) + (both ? inR[i] : 0.0f);
            }
            Track& t = tracks_[index];
            const bool taking = t.state == TrackState::kRecording;
            writeInput(index, fromL, fromR, taking ? 0 : (uint32_t)kBlock);
            if (taking && t.state == TrackState::kPlaying)
            {
                // The take closed in this call. closeTake left the head where the rest of
                // this block would play from, and this block is already over.
                t.position = (t.position + kBlock) % t.length;
                t.head = (int64_t)t.position << 32;
            }
        }
    }

    // The dry input, unless a live track is already playing it: that track is the monitor
    // then, and hearing both would double the input.
    const float wantMonitor = globals_[kMonitor].load() != 0 && !anyLive ? 1.0f : 0.0f;
    if (monitorGain_ < 0.0f)
        monitorGain_ = wantMonitor;
    if (wantMonitor > 0.0f || monitorGain_ > 0.0f)
    {
        const float step = (wantMonitor - monitorGain_) * (1.0f / kBlock);
        for (int i = 0; i < kBlock; i++)
        {
            monitorGain_ += step;
            outL[i] += inL[i] * monitorGain_;
            outR[i] += inR[i] * monitorGain_;
        }
        monitorGain_ = wantMonitor;
    }
    // The metronome is for the player, not the recording: while the output is being
    // recorded the click is kept apart and added after the recorder has had its copy.
    const bool capturing = captureOn_.load(std::memory_order_relaxed);
    float clickL[kBlock], clickR[kBlock];
    if (capturing)
    {
        for (int i = 0; i < kBlock; i++)
            clickL[i] = clickR[i] = 0.0f;
        click(clickL, clickR);
    }
    else
    {
        click(outL, outR);
    }

    // A file being auditioned from the sample browser.
    if (previewDrop_.load(std::memory_order_relaxed))
    {
        previewRead_.store(previewWrite_.load());
        previewDrop_.store(false);
    }
    const uint32_t previewAt = previewRead_.load(std::memory_order_relaxed);
    uint32_t previewHave = previewWrite_.load(std::memory_order_acquire) - previewAt;
    if (previewHave != 0)
    {
        if (previewHave > (uint32_t)kBlock)
            previewHave = kBlock;
        for (uint32_t i = 0; i < previewHave; i++)
        {
            const int16_t* frame = preview_ + 2 * ((previewAt + i) & (kPreviewFrames - 1));
            outL[i] += (float)frame[0] * (0.7f / 32768.0f);
            outR[i] += (float)frame[1] * (0.7f / 32768.0f);
        }
        previewRead_.store(previewAt + previewHave, std::memory_order_release);
    }

    const float masterLevel = (float)globals_[kMasterLevel].load() * 0.0125f;
    const float master = masterLevel * masterLevel;
    int outputPeak = 0;
    for (int i = 0; i < kBlock; i++)
    {
        left[i] =
          (int16_t)(outputClip((outL[i] + (capturing ? clickL[i] : 0.0f)) * master) * 32767.0f);
        right[i] =
          (int16_t)(outputClip((outR[i] + (capturing ? clickR[i] : 0.0f)) * master) * 32767.0f);
        const int a = left[i] < 0 ? -left[i] : left[i];
        if (a > outputPeak)
            outputPeak = a;
    }

    if (capturing)
    {
        // What was just made, for the recorder. A full ring means the card has stalled for
        // longer than the ring is: the block is left out and counted, never waited for.
        const uint32_t at = captureWrite_.load(std::memory_order_relaxed);
        if (kCaptureFrames - (at - captureRead_.load(std::memory_order_acquire)) < (uint32_t)kBlock)
        {
            captureLost_.store(captureLost_.load(std::memory_order_relaxed) + 1,
                               std::memory_order_relaxed);
        }
        else
        {
            for (int i = 0; i < kBlock; i++)
            {
                int16_t* frame = capture_ + 2 * ((at + (uint32_t)i) & (kCaptureFrames - 1));
                frame[0] = (int16_t)(outputClip(outL[i] * master) * 32767.0f);
                frame[1] = (int16_t)(outputClip(outR[i] * master) * 32767.0f);
            }
            captureWrite_.store(at + kBlock, std::memory_order_release);
        }
    }

    if (running_)
    {
        clock_ += kBlock;
        if (barFrames_ != 0)
        {
            barPosition_ += kBlock;
            if (barPosition_ >= barFrames_)
                barPosition_ -= barFrames_;
        }
    }

    // Meters fall back slowly so a short peak can be seen.
    const uint8_t in8 = (uint8_t)(inputPeak >> 7);
    inputPeak_ = in8 > inputPeak_ ? in8 : (uint8_t)(inputPeak_ - (inputPeak_ >> 4) - (inputPeak_ ? 1 : 0));
    const uint8_t out8 = (uint8_t)(outputPeak >> 7);
    outputPeak_ = out8 > outputPeak_ ? out8 : (uint8_t)(outputPeak_ - (outputPeak_ >> 4) - (outputPeak_ ? 1 : 0));
    publish();
}

uint32_t Engine::previewWrite(const int16_t* frames, uint32_t count)
{
    // A stop that hasn't happened yet would throw these away with the rest.
    if (preview_ == nullptr || previewDrop_.load())
        return 0;
    const uint32_t at = previewWrite_.load(std::memory_order_relaxed);
    const uint32_t room = kPreviewFrames - (at - previewRead_.load(std::memory_order_acquire));
    if (count > room)
        count = room;
    for (uint32_t i = 0; i < count; i++)
    {
        int16_t* frame = preview_ + 2 * ((at + i) & (kPreviewFrames - 1));
        frame[0] = frames[2 * i];
        frame[1] = frames[2 * i + 1];
    }
    previewWrite_.store(at + count, std::memory_order_release);
    return count;
}

void Engine::publish()
{
    view_.grains.store((uint8_t)grainsActive_, std::memory_order_relaxed);
    for (int n = 0; n < kGrainPool; n++)
    {
        const Grain& grain = grains_[n];
        uint32_t mark = 0xFF000000u;
        if (grain.owner >= 0 && grain.length != 0)
        {
            const Track& t = tracks_[grain.owner];
            const uint32_t loop = t.length != 0 ? t.length : t.ringLength;
            if (loop != 0)
            {
                const uint32_t at = (uint32_t)((uint64_t)(grain.at >> 32) % loop);
                const uint32_t x = (uint32_t)((float)at / (float)loop * 255.0f);
                const uint32_t life = (uint32_t)((float)grain.age / (float)grain.length * 255.0f);
                const float side = grain.panL + grain.panR;
                const uint32_t pan = side > 0.0f ? (uint32_t)(grain.panR / side * 255.0f) : 128u;
                mark = (uint32_t)grain.owner << 24 | (x & 255u) << 16 |
                       (life > 255u ? 255u : life) << 8 | (pan > 255u ? 255u : pan);
            }
        }
        view_.grainMarks[n].store(mark, std::memory_order_relaxed);
    }
    for (int i = 0; i < kTracks; i++)
    {
        Track& t = tracks_[i];
        TrackView& v = views_[i];
        v.state.store(t.state, std::memory_order_relaxed);
        v.length.store(t.state == TrackState::kRecording ? t.recorded : t.length, std::memory_order_relaxed);
        v.position.store((uint32_t)(t.head >> 32), std::memory_order_relaxed);
        v.level.store(t.meter, std::memory_order_relaxed);
        t.meter = (uint8_t)(t.meter - (t.meter >> 4) - (t.meter ? 1 : 0));
        v.undo.store(t.undoValid ? (t.undone ? 2 : 1) : 0, std::memory_order_relaxed);
        v.muted.store(t.muted, std::memory_order_relaxed);
        v.step.store(t.stepNow, std::memory_order_relaxed);
        v.backward.store(t.movingBack, std::memory_order_relaxed);
        v.live.store(t.live, std::memory_order_relaxed);
        v.punch.store(t.punched, std::memory_order_relaxed);
        v.closing.store(t.target != 0, std::memory_order_relaxed);
        v.pattern.store(pattern_[i], std::memory_order_relaxed);
        v.patternNext.store(patternNext_[i], std::memory_order_relaxed);
        v.chainFrom.store(chainFrom_[i], std::memory_order_relaxed);
        v.chainTo.store(chainTo_[i], std::memory_order_relaxed);
        v.countIn.store(t.state == TrackState::kCountIn ? t.countIn : 0, std::memory_order_relaxed);
        v.armed.store(t.waitSound ? 2 : (t.spotArmed ? 1 : 0), std::memory_order_relaxed);
        if (running_ && t.length > 0 && t.playGain > 0.0f && frameAt(t.tape, (uint32_t)(t.head >> 32)) == nullptr)
            v.underruns.fetch_add(1, std::memory_order_relaxed);
    }
    view_.scenePending.store(pendingScene_, std::memory_order_relaxed);
    view_.running.store(running_, std::memory_order_relaxed);
    view_.barFrames.store(barFrames_, std::memory_order_relaxed);
    view_.barPosition.store(barPosition_, std::memory_order_relaxed);
    view_.inputLevel.store(inputPeak_, std::memory_order_relaxed);
    view_.outputLevel.store(outputPeak_, std::memory_order_relaxed);
    view_.freeFrames.store(pool_.ready() * kChunkFrames, std::memory_order_relaxed);
}

} // namespace looper
