#ifndef AUDIOENGINE_PERFORMENGINE_RESAMPLE_H_
#define AUDIOENGINE_PERFORMENGINE_RESAMPLE_H_

// Resample: records the master out while you play, for the jam you didn't arm as moves, or a pass
// that includes hands-on playing you don't want stored. Started and stopped from the Perform
// engine pages (Copy); the take is written to Recordings/ as a stereo WAV.
//
// Why it isn't a Sample Recorder source: the recorder writes from the start of sample memory,
// over the project's own samples, and blocks note-ons while it's open. Resampling needs the
// project playing, so this records into the free sample memory after the last loaded sample
// instead, and the samples you're playing are never touched. Main loop only.

#include "performConfig.h"

#include <stdint.h>

#ifdef FEATURE_PERFORM
namespace performResample
{

enum class State : uint8_t
{
    kIdle,
    kRecording,
    kSaving,
};

// False when there's no free sample memory, or the file manager is busy.
bool start();
// Ends the take and starts writing it; a take under a block long is dropped.
void stop();
void update(); // main loop, every pass

State state();
uint32_t seconds();       // length of the current or last take
uint32_t capacitySeconds(); // how long a take can be with the samples loaded now
const char* lastFileName(); // the file of the last saved take, "" if none
bool lastSaveFailed();

} // namespace performResample
#endif

#endif
