#ifndef AUDIOENGINE_PERFORMENGINE_PTFX_H_
#define AUDIOENGINE_PERFORMENGINE_PTFX_H_

// Real-time .ptfx modules on the device: the /System/Effects/Engine folder, the picker's list of
// what's in it, and the resolver the engine calls to load one into a slot. Main loop only.

#include "performConfig.h"

#include <stddef.h>
#include <stdint.h>

#ifdef FEATURE_PERFORM
#include "PerformEngine.h"

namespace performPtfx
{

constexpr int kMaxPlugins = 16;
// Per plugin slot, out of the 2.9 ms block. Over it for PtfxModule::kOverrunBlocks blocks in a
// row and the slot is bypassed until it's rebuilt.
constexpr uint32_t kBudgetUs = 500;

// Reads the headers in the folder; only real-time plugins are listed. Returns how many.
int scan();
int count();
const char* fileName(int index);
const char* displayName(int index);

// perform::ModuleResolver: loads `name` from the folder into the engine's arena.
perform::Module* resolve(const char* name,
                         void* storage,
                         size_t storageBytes,
                         int slot,
                         perform::PerformEngine& engine,
                         void* user);

// A plugin slot that went over its time budget and is passing silence.
bool bypassed(int slot);

} // namespace performPtfx
#endif

#endif
