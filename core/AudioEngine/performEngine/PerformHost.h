#ifndef AUDIOENGINE_PERFORMENGINE_HOST_H_
#define AUDIOENGINE_PERFORMENGINE_HOST_H_

// Firmware glue for the perform engine: where the engine object lives, the on/off handover with
// the stock delay and reverb (whose memory it borrows), the per-source send trims, and the
// project sidecar. Everything here is main loop only unless a comment says otherwise.

#include "performConfig.h"

#include <stdint.h>

#ifdef FEATURE_PERFORM
#include "PerformEngine.h"

namespace performHost
{

enum Bus : uint8_t
{
    kBusA = 0, // fed by the delay send
    kBusB = 1, // fed by the reverb send
};

// Sources a send trim applies to: 0..7 sample tracks, 8..10 synth parts, 11 line in.
constexpr int kSourceLineIn = 11;
constexpr int kSourceFirstSynth = 8;

void init();
perform::PerformEngine* engine();

bool enabled();
// Turns the engine on (parks the delay and reverb, takes their memory) or off (gives it back,
// cleared). Returns false when it couldn't build every slot; the engine still runs the ones
// that fit.
bool setEnabled(bool on);
// Rebuilds the slots after a module or input change. Tails are lost.
bool applyConfiguration();
// The engine owns the delay buffer right now: the stock delay must not be cleared or resumed.
bool ownsFxMemory();
// Clears tails (what clearDelay/clearReverb do for the stock effects).
void clearTails();
// Sample editor and recorder pause effects to save CPU; the engine pauses with them.
void setPaused(bool paused);

// Interrupt safe. 1.0 while the engine is off, so the stock sends are untouched.
float sendTrim(Bus bus, int source);
void setSendTrim(Bus bus, int source, uint8_t percent);

// Send trims from replayed moves override the saved ones until playback stops.
void setSendTrimFromMove(Bus bus, int source, uint8_t percent);
void restoreSendTrims();

void update(); // main loop, every pass: tempo and moves

void markDirty();
bool loadWorkspace();     // after a project loads into the workspace
void saveWorkspace();     // before a project save copies the workspace
// Copies the engine sidecar and moves between a project folder and the workspace.
void copyProjectFiles(const char* srcDir, const char* dstDir);

// Memory carved for Perform moves (performMoves), next to the engine.
uint8_t* movesMemory();
uint32_t movesMemorySize();

} // namespace performHost
#endif

#endif
