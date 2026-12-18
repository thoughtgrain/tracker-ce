#include "PerformResample.h"

#ifdef FEATURE_PERFORM
#include "core/interfaceDefs.h"
#include "fileManager.h"
#include "mtAudioEngine.h"
#include "mtStructs.h"

#include <optional>
#include <stdio.h>
#include <string.h>

extern int16_t externalRamSampleMemory[SAMPLE_MEMORY_SIZE / 2];

namespace
{

using performResample::State;

State gState = State::kIdle;
int16_t* gLeft = nullptr;
int16_t* gRight = nullptr;
uint32_t gCapacity = 0; // frames per channel
uint32_t gHead = 0;
bool gFailed = false;
char gDir[] = "Recordings";
char gName[24] = "";

AudioRecordQueue* queue(ExportQueues::ExportChannels ch)
{
    return engine.getExportQueues()->getQueue(ch, mtAudioExport::stem_master);
}

// The first byte after every sample the project has in RAM. Same walk the file transfer's
// scratch finder does (findFreeSampleRamScratchStereo): instruments aren't always packed in
// slot order, so the highest end wins.
uint8_t* firstFreeSampleByte()
{
    uint8_t* end = reinterpret_cast<uint8_t*>(externalRamSampleMemory);
    for (int i = 0; i < kSampleInstrumentsCount; i++)
    {
        const strInstrument& in = mtProject.instrument[i];
        const strSampleMemory& sm = mtProject.sampleMemory[i];
        if (!in.isActive || in.sample.address == nullptr)
            continue;
        uint32_t frames = sm.isStreamed ? sm.ramFrames : (sm.ramFrames > 0 ? sm.ramFrames : in.sample.length);
        uint32_t ch = (sm.isStereo || sm.address[strSampleMemory::kRight] != sm.address[strSampleMemory::kLeft]) ? 2 : 1;
        uint8_t* e = reinterpret_cast<uint8_t*>(static_cast<int16_t*>(in.sample.address)) +
                     frames * ch * sizeof(int16_t);
        if (e > end)
            end = e;
    }
    return end;
}

uint32_t freeFramesPerChannel(uint8_t*& start)
{
    uintptr_t aligned = (reinterpret_cast<uintptr_t>(firstFreeSampleByte()) + 511u) & ~uintptr_t(511u);
    uint8_t* ramEnd = reinterpret_cast<uint8_t*>(externalRamSampleMemory) + SAMPLE_MEMORY_SIZE;
    start = reinterpret_cast<uint8_t*>(aligned);
    if (start >= ramEnd)
        return 0;
    uint32_t bytes = (uint32_t)(ramEnd - start);
    // Two channels, each a whole number of blocks.
    uint32_t frames = bytes / (2 * sizeof(int16_t));
    return frames - frames % AUDIO_BLOCK_SAMPLES;
}

void drain()
{
    AudioRecordQueue* l = queue(ExportQueues::kLeft);
    AudioRecordQueue* r = queue(ExportQueues::kRight);
    while (l->available() > 0 && r->available() > 0)
    {
        if (gHead + AUDIO_BLOCK_SAMPLES <= gCapacity)
        {
            memcpy(gLeft + gHead, l->readBuffer(), AUDIO_BLOCK_SAMPLES * sizeof(int16_t));
            memcpy(gRight + gHead, r->readBuffer(), AUDIO_BLOCK_SAMPLES * sizeof(int16_t));
            gHead += AUDIO_BLOCK_SAMPLES;
        }
        l->freeBuffer();
        r->freeBuffer();
    }
}

void endQueues()
{
    queue(ExportQueues::kLeft)->end();
    queue(ExportQueues::kRight)->end();
}

void pickName()
{
    // resample_001.wav onwards, the first one that isn't taken.
    FileSystem* fs = newFileManager.getFileSystem();
    char path[64];
    for (int n = 1; n < 1000; n++)
    {
        snprintf(gName, sizeof(gName), "resample_%03d", n);
        snprintf(path, sizeof(path), "%s/%s.wav", gDir, gName);
        if (!fs->exists(path))
            return;
    }
}

} // namespace

namespace performResample
{

bool start()
{
    if (gState != State::kIdle || newFileManager.getStatus() != fmIdle ||
        newFileManager.getCurrentOperation() != fmNoOperation)
        return false;
    uint8_t* base = nullptr;
    const uint32_t frames = freeFramesPerChannel(base);
    if (frames < AUDIO_BLOCK_SAMPLES * 64) // under ~0.2 s isn't worth a take
        return false;
    gLeft = reinterpret_cast<int16_t*>(base);
    gRight = gLeft + frames;
    gCapacity = frames;
    gHead = 0;
    gFailed = false;
    queue(ExportQueues::kLeft)->begin();
    queue(ExportQueues::kRight)->begin();
    gState = State::kRecording;
    return true;
}

void stop()
{
    if (gState != State::kRecording)
        return;
    endQueues();
    drain();
    queue(ExportQueues::kLeft)->clear();
    queue(ExportQueues::kRight)->clear();
    if (gHead == 0)
    {
        gState = State::kIdle;
        return;
    }
    pickName();
    if (newFileManager.saveRecordedSound(gDir, gName, std::nullopt, gLeft, gRight, gHead))
    {
        gState = State::kSaving;
    }
    else
    {
        gFailed = true;
        gState = State::kIdle;
    }
}

void update()
{
    if (gState == State::kRecording)
    {
        drain();
        if (gHead + AUDIO_BLOCK_SAMPLES > gCapacity)
            stop(); // sample memory is full: keep what fits
    }
    else if (gState == State::kSaving)
    {
        // The file manager writes the take over several passes; it's ours to clear when done,
        // since no screen that knows about it is listening.
        const uint8_t status = newFileManager.getStatus();
        if (status == fmSaveRecordedSoundEnd || status >= fmError)
        {
            gFailed = status != fmSaveRecordedSoundEnd;
            newFileManager.clearStatus();
            interfaceGlobals.refreshFileExplorer = true;
            gState = State::kIdle;
        }
    }
}

State state() { return gState; }
uint32_t seconds() { return gHead / 44100; }
uint32_t capacitySeconds()
{
    uint8_t* base = nullptr;
    return freeFramesPerChannel(base) / 44100;
}
const char* lastFileName() { return gName; }
bool lastSaveFailed() { return gFailed; }

} // namespace performResample
#endif
