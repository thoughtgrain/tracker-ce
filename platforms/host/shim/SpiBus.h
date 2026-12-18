// Host stand-in for platforms/imx/source/Drivers/SpiBus.h: the bytes go to the FT812 model.
#ifndef HOST_SHIM_SPIBUS_H_
#define HOST_SHIM_SPIBUS_H_

#include "fsl_gpio.h"
#include <stdint.h>

class SpiBus
{
  public:
    void setSpeed(uint32_t) {}
    uint8_t transferByte(uint8_t data, int pcs = 0, bool pcsContinous = true);
    uint32_t transfer4Bytes(uint32_t data);
    void writeWords(const uint32_t* data, uint32_t count);
    // The host sends a display list at once, so the background (DMA) path is never taken.
    bool startWriteWords(const uint32_t*, uint32_t) { return false; }
    bool isWriteDone() { return true; }
    uint32_t writeFailures = 0;
};

extern SpiBus spiBus4;

#endif
