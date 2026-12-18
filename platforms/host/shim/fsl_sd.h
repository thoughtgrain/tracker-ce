// Host stand-in for the NXP SD driver header. FileSystemImpl and SD.cpp (platforms/imx, compiled
// unchanged) only need the card descriptor and these calls; HostDisk.cpp answers them from the
// card image.
#ifndef HOST_SHIM_FSL_SD_H_
#define HOST_SHIM_FSL_SD_H_

#include <stdbool.h>
#include <stdint.h>

typedef int32_t status_t;
enum
{
    kStatus_Success = 0,
    kStatus_Fail = 1
};

typedef void (*sd_cd_t)(bool isInserted, void* userData);

typedef struct
{
    int unused;
} sd_card_t;

status_t SD_HostInit(sd_card_t* card);
void SD_HostDeinit(sd_card_t* card);
bool SD_IsCardPresent(sd_card_t* card);
status_t SD_ReadBlocksAsync(sd_card_t* card, uint8_t* buffer, uint32_t startBlock, uint32_t blockCount);
bool SD_PollAsyncRead(sd_card_t* card, bool* isSuccess);
status_t SD_WaitAsyncRead(sd_card_t* card);
bool SD_IsAsyncBusy(sd_card_t* card);

#endif
