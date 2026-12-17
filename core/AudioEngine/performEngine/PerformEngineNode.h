#ifndef AUDIOENGINE_PERFORMENGINE_NODE_H_
#define AUDIOENGINE_PERFORMENGINE_NODE_H_

#include "performConfig.h"

#ifdef FEATURE_PERFORM
#include "AudioStream.h"
#include "PerformEngine.h"

// The engine's place in the audio graph: input 0 is the delay send mixer (bus A), input 1 the
// reverb send mixer (bus B), outputs 0/1 go to a return input on the tracks-and-sends mixer.
// While the engine is off or paused it transmits nothing, which the mixer reads as silence, so
// the graph is the stock one apart from an input that's never fed.
class PerformEngineNode : public AudioStream
{
  public:
    PerformEngineNode()
      : AudioStream(2, inputQueueArray)
    {
    }

    void setEngine(perform::PerformEngine* e) { engine = e; }
    void setPaused(bool p) { paused = p; }
    virtual void update(void);

  private:
    audio_block_t* inputQueueArray[2];
    perform::PerformEngine* volatile engine = nullptr;
    volatile bool paused = false;
};
#endif

#endif
