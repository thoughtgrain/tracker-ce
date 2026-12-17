#include "PerformEngineNode.h"

#ifdef FEATURE_PERFORM
#include "config.h"

static const int16_t kSilence[AUDIO_BLOCK_SAMPLES] = {};

AUDIO_CORE_RAM void PerformEngineNode::update(void)
{
    audio_block_t* busA = receiveReadOnly(0);
    audio_block_t* busB = receiveReadOnly(1);
    perform::PerformEngine* e = engine;

    if (e != nullptr && e->enabled() && !paused)
    {
        audio_block_t* left = allocate();
        audio_block_t* right = allocate();
        if (left != nullptr && right != nullptr)
        {
            e->process(busA ? busA->data : kSilence, busB ? busB->data : kSilence, left->data, right->data);
            transmit(left, 0);
            transmit(right, 1);
        }
        if (left)
            release(left);
        if (right)
            release(right);
    }

    if (busA)
        release(busA);
    if (busB)
        release(busB);
}
#endif
