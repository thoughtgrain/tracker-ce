// The host's stand-in for "interrupts off".
//
// On the device the audio DMA interrupt pre-empts the main loop, and the main loop keeps it out
// with DISABLE_AUDIO_INTERRUPTS() / DISABLE_GLOBAL_INTERRUPTS(). On the host the audio
// "interrupt" is a thread (or, headless, a step of the one loop), so disabling interrupts takes
// a recursive lock that the audio thread also holds for the whole of each block. Nesting counts
// the same way the IMX counter in platforms/imx/source/interruptsControl.cpp does.
#ifndef HOST_INTERRUPTS_H_
#define HOST_INTERRUPTS_H_

void hostInterruptsDisable();
void hostInterruptsEnable();

#endif
