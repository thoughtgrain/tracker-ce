// Host stand-in: the SD card's FatFs drive number and descriptor (see fsl_sd.h).
#ifndef HOST_SHIM_FSL_SD_DISK_H_
#define HOST_SHIM_FSL_SD_DISK_H_

#include "diskio.h"
#include "fsl_sd.h"

extern sd_card_t g_sd;

#endif
