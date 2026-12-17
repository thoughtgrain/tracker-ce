#include "PerformMoves.h"

#ifdef FEATURE_PERFORM
#include "PerformHost.h"
#include "fileManager.h"
#include "fileTransfer.h"
#include "interruptsControl.h"
#include "mtSequencer.h"
#include "mtStructs.h"
#include "performanceMode/performanceEngine.h"
#include "performanceMode/performanceFx.h"

#include <stdio.h>
#include <string.h>

using namespace perform;

namespace
{
constexpr int kQueueSize = 64; // power of two
constexpr uint16_t kNoPattern = 0xFFFF;
constexpr int kMaxFx = 64;

struct QueueItem
{
    uint8_t kind;
    uint8_t target;
    int16_t value;
    uint16_t tracks;
};

struct MovesMemory
{
    MovesFile buffers[3]; // current, undo, the next pattern while it loads
    QueueItem queue[kQueueSize];
    uint8_t index[32];    // bit per pattern that has a moves file
    uint16_t liveFx[kMaxFx];    // track bits a pad holds right now: replay leaves them alone
    uint16_t appliedFx[kMaxFx]; // track bits replay has set, cleared again on stop
};

MovesMemory* mem = nullptr;
MovesList list;
MovesFile* current = nullptr;
MovesFile* undoCopy = nullptr;
MovesFile* spare = nullptr;

volatile uint16_t queueHead = 0; // written by the interrupt
volatile uint16_t queueTail = 0; // written by the main loop
volatile uint16_t lastTick = 0;
volatile bool ready = false;
volatile bool startPending = true;

bool isArmed = false;
bool undoValid = false;
bool dirty = false;
bool wasPlaying = false;
uint16_t loadedPattern = kNoPattern;

// Main-loop-only bookkeeping lives in SDRAM with the buffers; DTCM is nearly full.
#define liveFx (mem->liveFx)
#define appliedFx (mem->appliedFx)
int8_t replayedThrow[kSlots];
bool liveThrow[kSlots];
// Hold and Mute live in the saved settings; replay remembers what they were so a stop puts them
// back.
uint8_t holdTouched = 0, muteTouched = 0;
uint8_t holdBefore[kSlots], muteBefore[kSlots];

const char kWorkspaceDir[] = "Workspace";
const char kMovesFormat[] = "%s/patterns/moves_%02d.mvs";
const char kIndexFormat[] = "%s/patterns/moves.idx";

void lock() { DISABLE_AUDIO_INTERRUPTS(); }
void unlock() { ENABLE_AUDIO_INTERRUPTS(); }

uint16_t patternTicks() { return (uint16_t)(sequencer.getPatternLength() * kTicksPerStep); }

bool indexBit(uint8_t pattern) { return (mem->index[pattern >> 3] >> (pattern & 7)) & 1; }

void setIndexBit(uint8_t pattern, bool on)
{
    if (on)
        mem->index[pattern >> 3] |= (uint8_t)(1u << (pattern & 7));
    else
        mem->index[pattern >> 3] &= (uint8_t)~(1u << (pattern & 7));
}

FileSystem* fs() { return newFileManager.getFileSystem(); }

bool readIndex(const char* dir, uint8_t* out)
{
    char path[PATCH_SIZE];
    snprintf(path, sizeof(path), kIndexFormat, dir);
    memset(out, 0, 32);
    if (!fs()->exists(path))
        return false;
    auto info = fs()->openFile(path);
    if (!std::get<0>(info))
        return false;
    auto file = std::get<1>(info);
    int read = fs()->readFile(out, 32, file);
    fs()->closeFile(file);
    if (read != 32)
        memset(out, 0, 32);
    return read == 32;
}

void writeIndex(const char* dir, const uint8_t* bits)
{
    char path[PATCH_SIZE];
    snprintf(path, sizeof(path), kIndexFormat, dir);
    auto info = fs()->openFile(path, FileSystem::FileOpenMode::kWriteOpen);
    if (!std::get<0>(info))
        return;
    auto file = std::get<1>(info);
    fs()->writeFile(bits, 32, file);
    fs()->closeFile(file);
}

// Loads a pattern's moves into `dst`; an empty list if there are none or the file is bad.
void loadInto(MovesFile* dst, uint16_t pattern)
{
    MovesList tmp;
    tmp.attach(dst);
    tmp.reset(pattern);
    if (pattern > PATTERN_INDEX_MAX || !indexBit((uint8_t)pattern))
        return;
    char path[PATCH_SIZE];
    snprintf(path, sizeof(path), kMovesFormat, kWorkspaceDir, pattern);
    auto info = fs()->openFile(path);
    if (!std::get<0>(info))
        return;
    auto file = std::get<1>(info);
    int read = fs()->readFile(dst, sizeof(MovesFile), file);
    fs()->closeFile(file);
    if (read < 16 || !tmp.validate() || read < (int)(16 + dst->count * sizeof(PerformMove)) || dst->pattern != pattern)
        tmp.reset(pattern);
}

void push(const PerformMove& m)
{
    uint16_t head = queueHead;
    if ((uint16_t)(head - queueTail) >= kQueueSize)
        return; // full: drop rather than block the interrupt
    QueueItem& q = mem->queue[head & (kQueueSize - 1)];
    q.kind = m.kind;
    q.target = m.target;
    q.value = m.value;
    q.tracks = m.tracks;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    queueHead = (uint16_t)(head + 1);
}

AUDIO_CORE_RAM void dispatch(const PerformMove& m)
{
    PerformEngine* e = performHost::engine();
    const int slot = m.target;
    switch (m.kind)
    {
        case kMoveParam:
            if (e)
                e->setAutomation(m.target >> 4, m.target & 0x0F, (float)m.value * 0.1f);
            break;
        case kMoveThrow:
            if (!e || slot >= kSlots || liveThrow[slot])
                break;
            if (m.value >= 0)
            {
                e->throwOn(slot, m.value);
                replayedThrow[slot] = (int8_t)m.value;
            }
            else if (replayedThrow[slot] >= 0)
            {
                if (e->activeThrow(slot) == replayedThrow[slot])
                    e->throwOff(slot);
                replayedThrow[slot] = -1;
            }
            break;
        case kMoveHold:
        case kMoveMute:
        {
            if (!e || slot >= kSlots)
                break;
            uint8_t bit = (uint8_t)(1u << slot);
            perform::SlotSettings& ss = e->settings().slots[slot];
            uint8_t& flag = m.kind == kMoveHold ? ss.hold : ss.mute;
            uint8_t& touched = m.kind == kMoveHold ? holdTouched : muteTouched;
            uint8_t* before = m.kind == kMoveHold ? holdBefore : muteBefore;
            if (!(touched & bit))
            {
                before[slot] = flag;
                touched |= bit;
            }
            flag = m.value ? 1 : 0;
            break;
        }
        default: push(m); break;
    }
}

void applyQueued(const QueueItem& q)
{
    switch (q.kind)
    {
        case kMoveFxSet:
        case kMoveFxClear:
        {
            if (q.target >= kMaxFx || q.target >= performance.getFxCount())
                return;
            for (int t = 0; t < 16; t++)
            {
                uint16_t bit = (uint16_t)(1u << t);
                if (!(q.tracks & bit) || (liveFx[q.target] & bit))
                    continue;
                if (q.kind == kMoveFxSet)
                {
                    performance.applyFxFromMove(q.target, (uint8_t)t, q.value);
                    appliedFx[q.target] |= bit;
                }
                else
                {
                    performance.clearFxFromMove(q.target, (uint8_t)t);
                    appliedFx[q.target] &= (uint16_t)~bit;
                }
            }
            break;
        }
        case kMoveSend:
            performHost::setSendTrimFromMove((performHost::Bus)(q.target >> 4), q.target & 0x0F, (uint8_t)q.value);
            break;
        default: break;
    }
}

// Playback stopped: undo everything replay put in place, so the stop leaves the project as the
// user set it.
void stopReplay()
{
    for (int fx = 0; fx < kMaxFx && fx < performance.getFxCount(); fx++)
    {
        for (int t = 0; t < 16; t++)
        {
            uint16_t bit = (uint16_t)(1u << t);
            if ((appliedFx[fx] & bit) && !(liveFx[fx] & bit))
                performance.clearFxFromMove((uint8_t)fx, (uint8_t)t);
        }
        appliedFx[fx] = 0;
    }
    PerformEngine* e = performHost::engine();
    if (e)
    {
        e->clearAutomation();
        for (int s = 0; s < kSlots; s++)
        {
            if (replayedThrow[s] >= 0 && e->activeThrow(s) == replayedThrow[s])
                e->throwOff(s);
            replayedThrow[s] = -1;
            if (holdTouched & (1u << s))
                e->settings().slots[s].hold = holdBefore[s];
            if (muteTouched & (1u << s))
                e->settings().slots[s].mute = muteBefore[s];
        }
        holdTouched = muteTouched = 0;
    }
    performHost::restoreSendTrims();
}
} // namespace

namespace performMoves
{

void init()
{
    mem = (MovesMemory*)performHost::movesMemory();
    static_assert(sizeof(MovesMemory) <= PERFORM_MEMORY_SIZE - 24 * 1024, "moves outgrew their carve");
    current = &mem->buffers[0];
    undoCopy = &mem->buffers[1];
    spare = &mem->buffers[2];
    memset(mem->index, 0, sizeof(mem->index));
    list.attach(current);
    list.reset(kNoPattern);
    memset(liveFx, 0, sizeof(liveFx));
    memset(appliedFx, 0, sizeof(appliedFx));
    for (int s = 0; s < kSlots; s++)
    {
        replayedThrow[s] = -1;
        liveThrow[s] = false;
    }
    loadedPattern = kNoPattern;
    ready = true;
}

AUDIO_CORE_RAM void onSequencerTick(uint16_t globalPos, uint8_t uStep)
{
    if (!ready || current->pattern != mtProject.values.actualPattern)
        return;
    uint16_t tick = (uint16_t)(globalPos * kTicksPerStep + (uStep - 1) / 4);
    if (startPending)
    {
        startPending = false;
        list.restart();
        PerformEngine* e = performHost::engine();
        if (e && globalPos == 0)
            e->resetMovers();
    }
    else if (tick == lastTick)
    {
        return;
    }
    lastTick = tick;
    list.advance(tick, dispatch);
}

void update()
{
    if (!ready)
        return;
    const bool playing = sequencer.isPlay();

    // A different pattern is up: save the last one's moves, swap the new ones in. Playback of
    // the new pattern catches up on the moves it missed while this loaded.
    uint16_t pattern = mtProject.values.actualPattern;
    if (pattern != loadedPattern)
    {
        flush();
        loadInto(spare, pattern);
        lock();
        MovesFile* old = current;
        current = spare;
        spare = old;
        list.attach(current);
        list.endRecording();
        list.restart();
        unlock();
        loadedPattern = pattern;
        undoValid = false;
    }

    while (queueTail != queueHead)
    {
        applyQueued(mem->queue[queueTail & (kQueueSize - 1)]);
        queueTail = (uint16_t)(queueTail + 1);
    }

    if (!playing && wasPlaying)
    {
        stopReplay();
        list.endRecording();
        flush();
    }
    if (!playing)
        startPending = true;
    wasPlaying = playing;
}

bool isRecordableFx(uint8_t fx) { return fx != 0 && !performFxIsLiveOnly(fx); }

bool armed() { return isArmed; }

bool recording() { return isArmed && sequencer.isPlay(); }

void setArmed(bool on)
{
    if (on && !isArmed)
    {
        memcpy(undoCopy, current, sizeof(MovesFile));
        undoValid = true;
    }
    isArmed = on;
    list.endRecording();
}

uint16_t count() { return list.count(); }

bool canUndo() { return undoValid; }

void undo()
{
    if (!undoValid)
        return;
    lock();
    MovesFile* swap = current;
    current = undoCopy;
    undoCopy = swap;
    list.attach(current);
    list.endRecording();
    list.restart();
    unlock();
    dirty = true;
}

void clearPattern()
{
    memcpy(undoCopy, current, sizeof(MovesFile));
    undoValid = true;
    lock();
    list.reset(current->pattern);
    unlock();
    dirty = true;
    performHost::markDirty();
}

void clearKind(MoveKind kind)
{
    lock();
    list.removeKind(kind);
    unlock();
    dirty = true;
}

bool patternHasMoves(uint8_t pattern)
{
    if (pattern == loadedPattern)
        return list.count() > 0;
    return mem && indexBit(pattern);
}

static void record(const PerformMove& m)
{
    if (!recording() || current->pattern != mtProject.values.actualPattern)
        return;
    lock();
    bool ok = list.record(m, patternTicks());
    unlock();
    if (ok)
    {
        dirty = true;
        performHost::markDirty();
    }
}

void onLiveFx(uint8_t fx, uint8_t track, bool set, int16_t value)
{
    if (!ready || fx >= kMaxFx || track >= 16)
        return;
    uint16_t bit = (uint16_t)(1u << track);
    if (set)
        liveFx[fx] |= bit;
    else
        liveFx[fx] &= (uint16_t)~bit;
    appliedFx[fx] &= (uint16_t)~bit; // the pad owns it now
    if (!isRecordableFx(fx) || !sequencer.isPerformanceMode())
        return;
    PerformMove m = { lastTick, (uint8_t)(set ? kMoveFxSet : kMoveFxClear), fx, set ? value : (int16_t)0, bit };
    record(m);
}

void recordEngine(MoveKind kind, uint8_t target, int16_t value)
{
    if (!ready)
        return;
    if (kind == kMoveThrow && target < kSlots)
        liveThrow[target] = value >= 0;
    if ((kind == kMoveHold || kind == kMoveMute) && target < kSlots)
    {
        // A live press owns the flag from here: a stop mustn't put back the pre-replay value.
        uint8_t bit = (uint8_t)(1u << target);
        (kind == kMoveHold ? holdTouched : muteTouched) &= (uint8_t)~bit;
    }
    PerformMove m = { lastTick, (uint8_t)kind, target, value, 0 };
    record(m);
}

void flush()
{
    if (!ready || !dirty || loadedPattern > PATTERN_INDEX_MAX)
        return;
    char path[PATCH_SIZE];
    snprintf(path, sizeof(path), kMovesFormat, kWorkspaceDir, loadedPattern);
    newFileManager.createWorkspaceDirs();
    if (list.count() == 0)
    {
        if (fs()->exists(path))
            fs()->remove(path);
        setIndexBit((uint8_t)loadedPattern, false);
    }
    else
    {
        auto info = fs()->openFile(path, FileSystem::FileOpenMode::kWriteOpen);
        if (std::get<0>(info))
        {
            auto file = std::get<1>(info);
            fs()->writeFile(current, 16 + list.count() * sizeof(PerformMove), file);
            fs()->closeFile(file);
        }
        setIndexBit((uint8_t)loadedPattern, true);
    }
    writeIndex(kWorkspaceDir, mem->index);
    dirty = false;
}

void onProjectLoaded()
{
    if (!ready)
        return;
    readIndex(kWorkspaceDir, mem->index);
    lock();
    list.reset(kNoPattern);
    unlock();
    loadedPattern = kNoPattern; // update() loads the playing pattern's moves
    dirty = false;
    undoValid = false;
    isArmed = false;
}

void copyProjectFiles(const char* srcDir, const char* dstDir)
{
    uint8_t srcBits[32];
    uint8_t dstBits[32];
    readIndex(srcDir, srcBits);
    readIndex(dstDir, dstBits);
    char src[PATCH_SIZE];
    char dst[PATCH_SIZE];
    for (int p = PATTERN_INDEX_MIN; p <= PATTERN_INDEX_MAX; p++)
    {
        bool inSrc = (srcBits[p >> 3] >> (p & 7)) & 1;
        bool inDst = (dstBits[p >> 3] >> (p & 7)) & 1;
        if (!inSrc && !inDst)
            continue;
        snprintf(dst, sizeof(dst), kMovesFormat, dstDir, p);
        if (inSrc)
        {
            snprintf(src, sizeof(src), kMovesFormat, srcDir, p);
            cFileTransfer::copyFile(fs(), src, dst);
        }
        else if (fs()->exists(dst))
        {
            fs()->remove(dst);
        }
    }
    writeIndex(dstDir, srcBits);
}

} // namespace performMoves
#endif
