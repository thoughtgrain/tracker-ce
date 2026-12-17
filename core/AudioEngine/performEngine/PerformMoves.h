#ifndef AUDIOENGINE_PERFORMENGINE_MOVES_H_
#define AUDIOENGINE_PERFORMENGINE_MOVES_H_

// Perform moves on the Tracker: recording from the Perform pads and the engine page, replay from
// the sequencer, one file per pattern. Main loop only unless marked.
//
// Replay splits by what a move touches. Engine moves (parameters, throws, Hold, Mute) are plain
// writes, so they apply right in the sequencer tick, in the audio interrupt. Perform FX and send
// trims go through a small queue to the main loop, where the pads apply them today: their
// setters were written for that context.
//
// Pattern length and pattern play mode are never recorded (they'd let a pattern rewrite its own
// length or order on replay); they stay live-only Perform FX.

#include "performConfig.h"

#include <stdint.h>

#ifdef FEATURE_PERFORM
#include "PerformMovesList.h"

namespace performMoves
{

void init();
void update();

// Audio interrupt: the sequencer's global step moved.
void onSequencerTick(uint16_t globalPos, uint8_t uStep);

// -- recording sources ---------------------------------------------------------------------
void onLiveFx(uint8_t fx, uint8_t track, bool set, int16_t value);
void recordEngine(perform::MoveKind kind, uint8_t target, int16_t value);
bool isRecordableFx(uint8_t fx);

// -- controls --------------------------------------------------------------------------------
bool armed();
void setArmed(bool on); // arming keeps an undo copy of the pattern's moves
bool recording();       // armed and playing
uint16_t count();       // moves in the current pattern
bool canUndo();
void undo();            // back to how the pattern was before the last arm or clear
void clearPattern();    // erase this pattern's moves (undoable)
void clearKind(perform::MoveKind kind);
bool patternHasMoves(uint8_t pattern);

// -- persistence -----------------------------------------------------------------------------
void flush();           // write the current pattern's moves if they changed
void onProjectLoaded(); // read the index; patterns load as they play
void copyProjectFiles(const char* srcDir, const char* dstDir);

} // namespace performMoves
#endif

#endif
