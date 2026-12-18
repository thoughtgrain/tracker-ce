// Host stand-in for platforms/imx/board/pin_mux.h: just the display pins DisplayDriverImpl names.
#ifndef HOST_SHIM_PIN_MUX_H_
#define HOST_SHIM_PIN_MUX_H_

#include "fsl_gpio.h"

extern GPIO_Type hostDisplayPdGpio;
extern GPIO_Type hostDisplayCsGpio;
extern GPIO_Type hostDisplayResetGpio;

#define BOARD_INITPINS_DISPLAY_PD_GPIO (&hostDisplayPdGpio)
#define BOARD_INITPINS_DISPLAY_PD_GPIO_PIN 0
#define BOARD_INITPINS_DISPLAY_CS_GPIO (&hostDisplayCsGpio)
#define BOARD_INITPINS_DISPLAY_CS_GPIO_PIN 0
#define BOARD_INITPINS_DISPLAY_RESET_GPIO (&hostDisplayResetGpio)
#define BOARD_INITPINS_DISPLAY_RESET_GPIO_PIN 0

#endif
