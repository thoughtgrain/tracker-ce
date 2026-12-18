// Host stand-in: board SD set-up does nothing on a computer.
#ifndef HOST_SHIM_SDMMC_CONFIG_H_
#define HOST_SHIM_SDMMC_CONFIG_H_

#include "fsl_sd.h"

inline void BOARD_SD_Config(void*, sd_cd_t, uint32_t, void*) {}

#endif
