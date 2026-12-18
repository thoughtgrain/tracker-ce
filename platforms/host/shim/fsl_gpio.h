// Host stand-in for the NXP GPIO driver. The only pins the borrowed FT812 driver touches are
// the display's chip select, power-down and reset; chip select frames SPI transactions for
// the FT812 model.
#ifndef HOST_SHIM_FSL_GPIO_H_
#define HOST_SHIM_FSL_GPIO_H_

#include <stdint.h>

struct GPIO_Type
{
    int id;
};

void GPIO_PinWrite(GPIO_Type* base, uint32_t pin, uint8_t output);
uint32_t GPIO_PinRead(GPIO_Type* base, uint32_t pin);

#endif
