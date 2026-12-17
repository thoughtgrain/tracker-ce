#include "PerformHost.h"
#include "PerformMoves.h"
#include "PerformPtfx.h"
#include "PerformResample.h"

#ifdef FEATURE_PERFORM
#include "fileManager.h"
#include "fileTransfer.h"
#include "mtAudioEngine.h"
#include "mtSequencer.h"
#include "mtStructs.h"

#include <new>
#include <stdio.h>
#include <string.h>

extern int16_t externalRamDelayBuff[];

namespace
{
// Carved from sample memory (SAMPLE_MEMORY_SIZE is PERFORM_MEMORY_SIZE smaller on IMX): DTCM has
// no room for a 17 KB engine, and the delay buffer can't hold it because it's the stock delay's
// whenever the engine is off.
constexpr uint32_t kEngineBytes = 24 * 1024;
static_assert(sizeof(perform::PerformEngine) <= kEngineBytes, "perform engine outgrew its carve");
static_assert(PERFORM_MEMORY_SIZE > kEngineBytes, "no room left for moves");

__attribute__((section(".sample_memory"), aligned(32), used)) uint8_t performMemory[PERFORM_MEMORY_SIZE];

perform::PerformEngine* gEngine = nullptr;
bool gOwnsFx = false;
bool gDirty = false;
// 0xFF = no override; otherwise a percent replayed from moves.
uint8_t gSendOverride[2][perform::kSources];
uint32_t gSeed = 1;

const char kWorkspaceSidecar[] = "Workspace/patterns/perform.pte";
const char kSidecarName[] = "patterns/perform.pte";
} // namespace

namespace performHost
{

void init()
{
    if (gEngine)
        return;
    gEngine = new (performMemory) perform::PerformEngine();
    gEngine->loadDefaults();
    gEngine->setResolver(performPtfx::resolve, nullptr); // anything that isn't a built-in
    memset(gSendOverride, 0xFF, sizeof(gSendOverride));
    performMoves::init();
    ::engine.setPerformEngine(gEngine);
}

perform::PerformEngine* engine() { return gEngine; }

bool enabled() { return gEngine && gEngine->enabled(); }

bool ownsFxMemory() { return gOwnsFx; }

bool setEnabled(bool on)
{
    if (!gEngine)
        return false;
    bool ok = true;
    if (on)
    {
        if (!gOwnsFx)
        {
            ::engine.parkStockFx();
            gEngine->attachArena(externalRamDelayBuff, DELAY_MEMORY_SIZE);
            gOwnsFx = true;
        }
        ok = gEngine->configure(gSeed);
        gEngine->settings().enabled = 1;
    }
    else
    {
        gEngine->settings().enabled = 0;
        if (gOwnsFx)
        {
            // The interrupt can't be inside process() while the main loop runs, and it reads
            // `enabled` first, so from here on nothing touches the arena.
            gEngine->attachArena(nullptr, 0);
            gOwnsFx = false;
            ::engine.resumeStockFx();
        }
    }
    ::engine.refreshAllSends();
    return ok;
}

bool applyConfiguration()
{
    if (!gEngine || !gOwnsFx)
        return true;
    return gEngine->configure(gSeed);
}

void clearTails() { applyConfiguration(); }

void setPaused(bool paused) { ::engine.setPerformPaused(paused); }

float sendTrim(Bus bus, int source)
{
    if (!gEngine || !gEngine->enabled() || source < 0 || source >= perform::kSources)
        return 1.0f;
    uint8_t over = gSendOverride[bus == kBusA ? 0 : 1][source];
    if (over != 0xFF)
        return (float)over * 0.01f;
    const perform::EngineSettings& s = gEngine->settings();
    return (float)(bus == kBusA ? s.sendA[source] : s.sendB[source]) * 0.01f;
}

void setSendTrim(Bus bus, int source, uint8_t percent)
{
    if (!gEngine || source < 0 || source >= perform::kSources)
        return;
    if (percent > 100)
        percent = 100;
    perform::EngineSettings& s = gEngine->settings();
    (bus == kBusA ? s.sendA : s.sendB)[source] = percent;
    ::engine.refreshAllSends();
    markDirty();
}

void setSendTrimFromMove(Bus bus, int source, uint8_t percent)
{
    if (source < 0 || source >= perform::kSources)
        return;
    gSendOverride[bus == kBusA ? 0 : 1][source] = percent > 100 ? 100 : percent;
    ::engine.refreshAllSends();
}

void restoreSendTrims()
{
    bool any = false;
    for (int b = 0; b < 2; b++)
    {
        for (int i = 0; i < perform::kSources; i++)
        {
            any |= gSendOverride[b][i] != 0xFF;
            gSendOverride[b][i] = 0xFF;
        }
    }
    if (any)
        ::engine.refreshAllSends();
}

void update()
{
    if (gEngine)
        gEngine->setTempo(sequencer.getCurrentTempo());
    performMoves::update();
    performResample::update();
}

void markDirty()
{
    gDirty = true;
    mtProject.values.projectNotSavedFlag |= 1;
}

bool loadWorkspace()
{
    if (!gEngine)
        return false;
    setEnabled(false);

    FileSystem* fs = newFileManager.getFileSystem();
    bool loaded = false;
    if (fs->exists(kWorkspaceSidecar))
    {
        auto info = fs->openFile(kWorkspaceSidecar);
        if (std::get<0>(info))
        {
            auto file = std::get<1>(info);
            int read = fs->readFile(&gEngine->settings(), sizeof(perform::EngineSettings), file);
            fs->closeFile(file);
            loaded = read == (int)sizeof(perform::EngineSettings) && gEngine->validateSettings();
        }
    }
    if (!loaded)
        gEngine->loadDefaults();
    gDirty = false;
    memset(gSendOverride, 0xFF, sizeof(gSendOverride));
    performMoves::onProjectLoaded();

    bool on = gEngine->settings().enabled != 0;
    gEngine->settings().enabled = 0;
    if (on)
        setEnabled(true);
    return loaded;
}

void saveWorkspace()
{
    if (!gEngine)
        return;
    performMoves::flush();
    FileSystem* fs = newFileManager.getFileSystem();
    newFileManager.createWorkspaceDirs();
    auto info = fs->openFile(kWorkspaceSidecar, FileSystem::FileOpenMode::kWriteOpen);
    if (std::get<0>(info))
    {
        auto file = std::get<1>(info);
        fs->writeFile(&gEngine->settings(), sizeof(perform::EngineSettings), file);
        fs->closeFile(file);
        gDirty = false;
    }
}

void copyProjectFiles(const char* srcDir, const char* dstDir)
{
    char src[PATCH_SIZE];
    char dst[PATCH_SIZE];
    snprintf(src, sizeof(src), "%s/%s", srcDir, kSidecarName);
    snprintf(dst, sizeof(dst), "%s/%s", dstDir, kSidecarName);
    FileSystem* fs = newFileManager.getFileSystem();
    if (fs->exists(src))
        cFileTransfer::copyFile(fs, src, dst);
    else if (fs->exists(dst))
        fs->remove(dst); // a project without an engine must not inherit the last one's
    performMoves::copyProjectFiles(srcDir, dstDir);
}

uint8_t* movesMemory() { return performMemory + kEngineBytes; }

uint32_t movesMemorySize() { return PERFORM_MEMORY_SIZE - kEngineBytes; }

} // namespace performHost
#endif
