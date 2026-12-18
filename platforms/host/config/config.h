// Host build: core/config/config.h with the ARM-only parts swapped out.
// This directory comes first on the include path, so every #include "config.h" in core/
// lands here, and #include_next picks up the real one, so the constants are never copied.
#ifndef HOST_CONFIG_CONFIG_H_
#define HOST_CONFIG_CONFIG_H_

#include_next "config.h"

// The IMX platform's own constants (block size, config file paths, buffer sizes), for the parts
// of platforms/imx the host compiles unchanged: FileSystemImpl, ConfigManagerImpl, FatFs.
#undef AUDIO_CORE_FLASH
#undef AUDIO_CORE_RAM
#include "../../imx/config/config.h"

#include "HostInterrupts.h"

// CPSID/CPSIE: on the host, "interrupts off" means holding the interrupt lock (HostInterrupts.h).
#undef DISABLE_GLOBAL_INTERRUPTS
#undef ENABLE_GLOBAL_INTERRUPTS
#define DISABLE_GLOBAL_INTERRUPTS() hostInterruptsDisable()
#define ENABLE_GLOBAL_INTERRUPTS()  hostInterruptsEnable()

// Linker sections only mean something to the firmware's linker scripts; Mach-O rejects the
// ELF section names outright.
#undef DMAMEM
#undef AUDIO_CORE_FLASH
#undef AUDIO_CORE_RAM
#undef OCRAM_BSS_SECTION
#define DMAMEM
#define AUDIO_CORE_FLASH
#define AUDIO_CORE_RAM
#define OCRAM_BSS_SECTION

#endif
