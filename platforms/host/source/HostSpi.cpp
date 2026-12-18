// The wire between the firmware's FT812 driver and the FT812 model.
#include "Ft812Model.h"
#include "SpiBus.h"
#include "pin_mux.h"

SpiBus spiBus4;
GPIO_Type hostDisplayPdGpio{ 0 };
GPIO_Type hostDisplayCsGpio{ 1 };
GPIO_Type hostDisplayResetGpio{ 2 };

void GPIO_PinWrite(GPIO_Type* base, uint32_t, uint8_t output)
{
    if (base == &hostDisplayCsGpio)
    {
        ft812().setChipSelect(output == 0);
    }
    else if (base == &hostDisplayPdGpio && output == 0)
    {
        // Power-down low resets the chip; MCU_Layer's FT812_Init cycles it at boot.
        ft812().reset();
    }
}

uint32_t GPIO_PinRead(GPIO_Type*, uint32_t)
{
    return 1;
}

uint8_t SpiBus::transferByte(uint8_t data, int, bool)
{
    return ft812().transfer(data);
}

uint32_t SpiBus::transfer4Bytes(uint32_t data)
{
    uint32_t in = 0;
    for (int i = 0; i < 4; i++)
    {
        in |= (uint32_t)ft812().transfer((uint8_t)(data >> (8 * i))) << (8 * i);
    }
    return in;
}

void SpiBus::writeWords(const uint32_t* data, uint32_t count)
{
    for (uint32_t w = 0; w < count; w++)
    {
        transfer4Bytes(data[w]);
    }
}
