// Host build: the MCUXpresso section macros, emptied. EXTERNAL_RAM, DTCM and the rest are all
// ordinary memory on a computer, and Mach-O can't take the ELF section names anyway.
#ifndef HOST_CR_SECTION_MACROS_H_
#define HOST_CR_SECTION_MACROS_H_

#include_next "cr_section_macros.h"

#undef __SECTION_EXT
#undef __SECTION
#undef __SECTION_SIMPLE
#define __SECTION_EXT(type, bank, name)
#define __SECTION(type, bank)
#define __SECTION_SIMPLE(type)

#endif
