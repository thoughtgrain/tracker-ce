#include "PerformPtfx.h"

#ifdef FEATURE_PERFORM
#include "PerformHost.h"
#include "PerformPtfxModule.h"

#include "AudioStream.h"
#include "Platform.h"
#include "SdPaths.h"
#include "Tracker.h"
#include "config.h"
#include "ptfx_loader.h"

#include <new>
#include <stdio.h>
#include <string.h>
#include <string>

using namespace perform;

namespace
{

static_assert(sizeof(PtfxModule) <= kBuiltinStorageBytes, "a plugin slot must fit a built-in's storage");

constexpr int kNameBytes = kModuleNameLength;
constexpr uint32_t kReadChunk = 256; // FatFs then buffers sectors itself (see PtfxLoader)

// Cold, main-loop only: on-chip RAM, not the DTCM the audio path needs.
OCRAM_BSS_SECTION char gFiles[performPtfx::kMaxPlugins][kNameBytes];
OCRAM_BSS_SECTION char gNames[performPtfx::kMaxPlugins][32];
int gCount = 0;

PtfxModule* gSlots[kSlots];
const ModuleInfo* gSlotInfo[kSlots]; // to tell whether gSlots[s] is still what the slot runs
Timer* gTimer = nullptr;

FileSystem* fileSystem()
{
    Tracker* t = Tracker::getInstance();
    return (t && t->getPlatform()) ? t->getPlatform()->getFileSystem() : nullptr;
}

uint32_t cyclesNow() { return gTimer ? gTimer->clockCycles() : 0; }

std::string folder(FileSystem* fs) { return SdPaths::effectsDir(fs) + "/Engine"; }

bool hasPtfxExtension(const char* name)
{
    size_t n = strlen(name);
    return n > 5 && strcasecmp(name + n - 5, ".ptfx") == 0;
}

bool readAll(FileSystem* fs, FileSystem::FileHandle file, void* dst, uint32_t bytes)
{
    uint8_t* p = (uint8_t*)dst;
    uint32_t done = 0;
    while (done < bytes)
    {
        uint32_t chunk = bytes - done > kReadChunk ? kReadChunk : bytes - done;
        if (fs->readFile(p + done, chunk, file) != (int32_t)chunk)
            return false;
        done += chunk;
    }
    return true;
}

bool readHeader(FileSystem* fs, const char* path, PtfxHeader& header, FileSystem::FileHandle* keepOpen)
{
    auto [open, file] = fs->openFile(path, FileSystem::FileOpenMode::kRead);
    if (!open)
        return false;
    bool ok = readAll(fs, file, &header, sizeof(header)) && header.magic == PTFX_MAGIC &&
              header.format_version == 1 && (header.flags & PTFX_FLAG_REALTIME) &&
              header.num_params <= kMaxParams;
    if (ok && keepOpen)
    {
        *keepOpen = file;
        return true;
    }
    fs->closeFile(file);
    return ok;
}

} // namespace

namespace performPtfx
{

int scan()
{
    gCount = 0;
    FileSystem* fs = fileSystem();
    if (!fs || !fs->isSdCardInserted())
        return 0;
    const std::string dir = folder(fs);
    if (!fs->exists(dir.c_str()))
        return 0;

    char buffer[kMaxPlugins * kNameBytes];
    char* list[kMaxPlugins];
    int found = kMaxPlugins;
    fs->listDirContents(dir.c_str(), FileSystem::DirContentType::kFiles, hasPtfxExtension, buffer,
                        sizeof(buffer), kNameBytes, found, list);

    for (int i = 0; i < found && gCount < kMaxPlugins; i++)
    {
        if (!list[i] || strlen(list[i]) >= (size_t)kNameBytes)
            continue;
        char path[160];
        snprintf(path, sizeof(path), "%s/%s", dir.c_str(), list[i]);
        PtfxHeader header;
        if (!readHeader(fs, path, header, nullptr))
            continue;
        strcpy(gFiles[gCount], list[i]);
        snprintf(gNames[gCount], sizeof(gNames[gCount]), "%.31s", header.display_name);
        if (!gNames[gCount][0])
            snprintf(gNames[gCount], sizeof(gNames[gCount]), "%.31s", list[i]);
        gCount++;
    }
    return gCount;
}

int count() { return gCount; }
const char* fileName(int index) { return index >= 0 && index < gCount ? gFiles[index] : ""; }
const char* displayName(int index) { return index >= 0 && index < gCount ? gNames[index] : ""; }

Module* resolve(const char* name, void* storage, size_t storageBytes, int slot, PerformEngine& engine, void*)
{
    if (slot >= 0 && slot < kSlots)
        gSlots[slot] = nullptr;
    FileSystem* fs = fileSystem();
    if (!name || !name[0] || !fs || storageBytes < sizeof(PtfxModule) || slot < 0 || slot >= kSlots)
        return nullptr;

    char path[160];
    snprintf(path, sizeof(path), "%s/%s", folder(fs).c_str(), name);

    alignas(4) PtfxHeader header;
#ifdef TRACKER_HOST
    // A .ptfx is ARM machine code; the host simulator can't run it, so the slot shows "missing".
    return nullptr;
#endif
    FileSystem::FileHandle file = nullptr;
    if (!readHeader(fs, path, header, &file))
        return nullptr;

    // Arena layout is decided here, in slot order, so the same settings always land the same way.
    const uint32_t total = header.code_size + header.bss_size;
    void* tables = header.num_params ? engine.arenaAlloc(PtfxModule::tablesBytes(header), 4) : nullptr;
    uint8_t* code = (uint8_t*)engine.arenaAlloc(total, 32);
    bool ok = code && (tables || !header.num_params) && fs->seekFile(header.code_offset, file) &&
              readAll(fs, file, code, header.code_size);
    fs->closeFile(file);
    if (!ok)
        return nullptr;

    memset(code + header.code_size, 0, header.bss_size);
    PtfxLoader::syncInstructionCache(code, total);

    const uintptr_t base = (uintptr_t)code;
    PtfxEntryPoints entry;
    entry.init = (PtfxInitFunc)((base + header.init_offset) | 1u); // Thumb
    entry.setParam = (PtfxSetParamFunc)((base + header.set_param_offset) | 1u);
    entry.process = (PtfxProcessBlockFunc)((base + header.process_block_offset) | 1u);

    Tracker* t = Tracker::getInstance();
    gTimer = (t && t->getPlatform()) ? t->getPlatform()->getTimer() : nullptr;
    PtfxClock clock;
    if (gTimer)
    {
        clock.cycles = cyclesNow;
        clock.budgetCycles = kBudgetUs * gTimer->clockCyclesPerUs();
        clock.offline = &AudioStream::renderMode;
    }

    PtfxModule* m = new (storage) PtfxModule();
    if (!m->setup(header, name, code, entry, tables, clock))
    {
        m->~PtfxModule();
        return nullptr;
    }
    gSlots[slot] = m;
    gSlotInfo[slot] = &m->info();
    return m;
}

bool bypassed(int slot)
{
    // gSlots[slot] goes stale when the slot gets a built-in instead; the engine's own info
    // pointer for the slot says whether the plugin is still the one running there.
    PerformEngine* e = performHost::engine();
    if (!e || slot < 0 || slot >= kSlots || !gSlots[slot] || e->slotInfo(slot) != gSlotInfo[slot])
        return false;
    return gSlots[slot]->bypassed();
}

} // namespace performPtfx
#endif
