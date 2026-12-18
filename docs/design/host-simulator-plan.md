# Host simulator: the real firmware, running on a computer

Status: in progress on `feat/host-simulator`. Section 8 tracks what's built.

## 1. What I'm after

Right now there are two ways to know a change works: host tests for the small pieces that have them, and flashing a Tracker. Everything in between (does this screen draw, does the project load, does the starter kit sound right, did a control fall off the frame budget) waits for hardware, and most contributors only own one of the three devices.

I want a third platform next to `platforms/imx` and `platforms/mk66` that runs the **real `core/`** on a Mac, Linux or Windows machine. It should open a window showing the Tracker's screen, play sound through the computer, take the keyboard and mouse as buttons, pads and encoder, and use a folder as the SD card. It should also run **headless**, with no window: feed it a script of button presses, and it writes screenshots and audio. That makes it a test harness as well as a simulator, and CI can run it on every PR.

What it isn't: a CPU or timing model. A desktop CPU is many times faster than the Tracker's, so the simulator can't tell you whether something fits the audio budget. Rung 5 (hardware measurement) stays on hardware.

## 2. The key decision: emulate at the platform interfaces, not the chips

`core/` already talks to hardware through a small set of seams. The simulator implements exactly those, and nothing inside `core/` knows it isn't on a Tracker:

| Seam | Where | What the host does |
| :--- | :--- | :--- |
| `Platform` and its parts (`Timer`, `SwitchGroup`, `Encoder`, `Leds`, MIDI, USB, codec, radio, battery) | `core/include/Platform.h` | Small host classes: keyboard, mouse or a script as switches, a steady or simulated clock |
| `FileSystem`, `ConfigManager` | `platforms/imx/source` | Not replaced at all. The IMX `FileSystemImpl`, `SdFile` and FatFs compile unchanged; underneath them the "SD card" is a FAT image file on the computer |
| `DisplayDriver` | `platforms/imx/source/DisplayDriverImpl.cpp` | Also not replaced. The IMX driver and its FT812 library compile unchanged; the SPI bus and chip-select pin under them feed a model of the FT812, and a software renderer draws its display list |
| The audio interrupt | `Tracker::updateAudioBuffers` | Called from the computer's audio callback, 128 samples at a time, under the same lock the firmware uses to keep the main loop out |
| The main loop | `platforms/imx/source/PlatformTrackerIMX.cpp` | The same loop: `platform.update()`, `tracker->update()`, plus drawing the window |

The FT812 is the one place I model a chip, and I model it from its SPI port up, so the firmware's own driver code runs: the FIFO pointers, `REG_DLSWAP`, the ROM font table, all of it. Since v1.1.0 the firmware builds display lists itself (`core/libs/NewDisplay/AGENTS.md`), so the frames that matter are plain display-list words. The renderer only has to draw those, plus the few coprocessor commands still sent directly: fonts and bitmaps written to graphics memory, `LOADIMAGE` for JPEGs, `INFLATE`, `MEMCPY`/`APPEND`, and text, numbers and gradients outside a capture (the start screen).

I'm not emulating the ARM CPU. That rules out loading `.psyn` and `.ptfx` plugins, which are ARM machine code; the simulator reports them as unsupported, the same way a missing file is reported. The built-in synth engines and effects are compiled C++, so they work. An ARM emulator (Unicorn, for example) could run plugins later, but that's a project of its own.

## 3. Interrupts on a computer

The firmware's rules (AGENTS.md §2) assume one core, where the audio interrupt pre-empts the main loop and the main loop blocks it with `DISABLE_AUDIO_INTERRUPTS()`. On the host:

- **The audio thread is the interrupt.** It runs `updateAudioBuffers` (and so MIDI input, the sequencer and the engine) while holding a recursive "interrupt lock".
- **Disabling interrupts takes that lock.** `disableAudioInterrupt()`, `DISABLE_GLOBAL_INTERRUPTS()` and friends lock it; enabling unlocks it. Nesting works as the IMX counter does.
- **The MIDI clock timer** (`scheduleMidiClockUs`) runs on a timer thread under the same lock.

That keeps the firmware's ordering guarantees: anything the main loop does between disable and enable can't interleave with the audio block. Unlocked access that's "fine" on one core because an interrupt can't be interrupted is also fine here, because only one thread holds the lock at a time.

Headless runs drop the threads altogether. One loop alternates "run the main loop until N ms of simulated time have passed" with "render one audio block". That gives the same screenshots and the same audio every run, which is the whole point of a test harness.

## 4. The 64-bit problem

The firmware writes some structs straight to files, and `strInstrument` has a pointer in it (`sample.address`). On ARM a pointer is 4 bytes; on a 64-bit computer it's 8, so the struct grows from 372 bytes and every `.pti` and project file would be laid out differently. The `static_assert` catches exactly this.

32-bit host builds aren't an option: macOS can't run 32-bit programs at all. So the fix goes in `core/`, guarded so the firmware doesn't change:

- A tiny `SamplePtr` type: on ARM it's a typedef for `int16_t*` (the firmware compiles exactly as before). On the host it's 4 bytes holding an offset into the sample memory block, and it converts to and from `int16_t*`.
- A handful of `(uint32_t)pointer` casts become `uintptr_t` (on ARM both are 32 bits, so the generated code is the same).

**Invariant for every `core/` change in this project: the three firmware images are byte-identical before and after.** I check that by comparing the `objcopy -O binary` output of each device's build.

Everything else that's ARM-specific is already behind `#if` or in inline assembly: the DSP intrinsics in `libs/Audio/utility/dspinst.h`, one `ssat` in Polyverb, cache barriers in the `.ptfx` loader, and `bkpt` in two debug paths. The host gets plain C versions that match the ARM instructions bit for bit (saturation and rounding included). The audio host tests check that.

## 5. Layout

```
platforms/host/
  makefile                 builds core/, synth/, util/ and the borrowed IMX files for the host
  README.md                how to build and run it, the key map, the script format
  config/                  host versions of config.h and cr_section_macros.h (no ARM sections or asm)
  shim/                    stand-ins for the NXP headers under the borrowed IMX code (SD host, GPIO, SPI)
  source/
    main.cpp               arguments, boot in the IMX order, the headless loop
    HostPlatform.{h,cpp}   Platform and its small parts; switches with hold timing
    HostRuntime.{h,cpp}    the clock and the "interrupts": real-time lock, or simulated time
    HostAudio.{h,cpp}      the audio block (the DMA callbacks' body) and WAV capture
    HostDisk.{h,cpp}       the FAT image under FatFs; --make-card and --extract-card
    HostSpi.cpp            SpiBus and GPIO for the FT812 driver, wired to the model
    Ft812Model.{h,cpp}     the chip's memory map, SPI framing, DL swap, coprocessor subset
    Ft812Fonts.cpp         ROM font stand-ins (metrics; the real ROM fonts are Bridgetek's)
    Ft812Renderer.{h,cpp}  draws a display list into an 800x480 picture
    HostInput.{h,cpp}      names for the panel's controls
    Script.{h,cpp}         the headless script runner
    HostMath.cpp           sin_q15 (the IMX one is a prebuilt CMSIS routine)
    dspinst_host.h, HostSamplePtr.h, HostInterrupts.h
    Window.cpp             SDL2 window, front panel and audio (only in the windowed build)
  3rdparty/
    stb_image.h            JPEG and PNG decode for LOADIMAGE (public domain / MIT)
    stb_image_write.h      PNG screenshots
```

The simulator needs SDL2 for the window, audio and input; the headless harness needs nothing but a C++20 compiler.

## 6. Running it

```
make -C platforms/host PRODUCT=PLUS WINDOW=0          # headless; PRODUCT=MINI for the Mini
tracker-sim --make-card card.img --from sd-card/ --size 1024
tracker-sim --card card.img --headless --script boot.txt --out results/
tracker-sim --card card.img --scratch                  # window; card writes stay in memory
tracker-sim --extract-card card.img --to card-out/
```

The card is a FAT32 image rather than a folder, because that's what lets the IMX file code run untouched: FatFs sees sectors, fast seek works, and the raw sector reads that stream samples off the card behave as they do on a real one.

The script is one command per line (or several with `;`), timed in simulated milliseconds:

```
wait 3000
press play
wait 500
screenshot playing.png
hold shift; press rec; release shift
record 4000 take.wav
```

## 7. Phases

1. **Headless boot.** It compiles and links for the host, boots, runs the main loop and writes screenshots. Verify: boots to the project screen with a blank card, the same PNG on every run.
2. **The renderer.** All the primitives and bitmap formats the firmware uses. Verify: screenshots of the main screens against photos of a Tracker+.
3. **The window.** SDL2 window, the keyboard and mouse map, audio out, a clickable pad grid with the LEDs.
4. **The card.** Sector reads for sample streaming, the file browser, saving, and the `remount` path.
5. **MIDI and line in.** RtMidi or the OS APIs; audio input from the computer.
6. **CI.** A job that boots each product headless and checks a set of screenshots and an audio hash.
7. **The Original.** The MK66 configuration (`!PLATFORM_IMX`), once the IMX side is solid.

## 8. Progress

- **Phase 1, headless boot: done.** Tracker+ and Mini both boot to the pattern editor from a card made with `--make-card`. Ten simulated seconds run in a few hundred milliseconds of wall time; 3,445 audio blocks for 10 s, which is exactly 44.1 kHz.
- **Phase 2, the renderer: working, not yet compared with photos.** The pattern editor, the Performance FX screen (rotated text included), the Sample Loader, the import waveform and the boot logo draw correctly by eye. ROM fonts (handles 16–31) draw with the firmware's own Roboto Mono, scaled, as a stand-in. Bitmap addresses wrap at 22 bits the way the chip's do; without that, the Sample Loader's list font read from past the end of RAM_G and drew nothing.
- **Phase 3, the window: done.** SDL2 window with the screen, LEDs and, on Tracker+, a clickable 12×4 pad grid lit by the pad LEDs. Keyboard map, mouse-wheel encoder, F12 screenshots, audio out through SDL with the codec volume and mute applied. A pad holding an imported 440 Hz sine records at 439.8 Hz. Scripts run in the window too, on the real clock.
- **Phase 4, the card: partly done.** Sample import through the UI, raw sector streaming for pad playback, config saves, and `--scratch`, which keeps the firmware's writes in memory so a run never changes the image. Not yet exercised: the remount path after `card out` / `card in`, and saving a project then reloading it.
- **Phase 5, MIDI and line in: not started.**
- **Phase 6, CI: done.** `platforms/host/tests/smoke.sh` boots both products headless, drives the pattern editor, the Performance screen and a sample import on Tracker+, records a pad, and compares seven outputs with `tests/golden.md5`. The `Host simulator` workflow runs it on GCC 13 (Ubuntu 24.04), checks the windowed build compiles, and uploads the images.
- **The Mini's menu button** showed no visible change in a quick try. I haven't looked into whether that's the firmware or the simulator.
- **The byte-identical invariant holds.** After every `core/` change so far, the `objcopy -O binary` images of Tracker+, Mini and the Original match the images built from `main` at c9af2b4.

`core/` changes this needed, all guarded or type-only:

| File | Change | Why |
| :--- | :--- | :--- |
| `core/source/mtStructs.h` | `SamplePtr` for `strSampleBankSlot::address` | Keeps `strInstrument` at 372 bytes on a 64-bit host |
| `core/source/mtConfig.cpp`, `mtAudioEngine.cpp`, `mtFileManagerOldVersionRecovery.cpp`, `textBox.cpp` | `uint32_t` pointer casts to `uintptr_t`; `const char*` for `strchr` | 64-bit and C++ correctness; same code on ARM |
| `PerformResample.cpp`, `fileTransfer.cpp`, `fileManagerInstrument.cpp` | `static_cast<int16_t*>` before `reinterpret_cast` | `SamplePtr` converts implicitly only to `int16_t*` |
| `core/libs/Audio/utility/dspinst.h`, `Polyverb/util.h` | C versions of the DSP instructions under `TRACKER_HOST` | No ARM assembly on the host |
| `ptfx_loader.cpp`, `PerformPtfx.cpp`, `PsynLoader.cpp` | Plugins refuse to load under `TRACKER_HOST` | They're ARM machine code |
| `fSampleImport.cpp`, `PsynLoader.cpp` | Layout `static_assert`s skipped on the host | They check 32-bit pointer sizes |
| `core/source/Profiler.cpp` | No heap-claiming loop and no stack scan on the host | The loop allocates until malloc fails, which on a computer is all of its memory |
| `synth/source/patch/PatchImpl.h` | `std::optional` for one type on the host | `tiny::optional`'s float sentinel doesn't compile there |

Things the simulator doesn't model yet, so it can't catch them: the device's heap size (out-of-memory paths), DTCM/ITCM placement, real interrupt pre-emption at any instruction (it pre-empts at clock reads, waits and interrupt re-enables), CMSIS's exact `arm_sin_q15` (only the offline flanger uses it).
