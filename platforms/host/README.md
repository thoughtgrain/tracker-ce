# Host simulator

This runs the real Tracker+ and Tracker Mini firmware on a Linux computer: the same `core/`, the same sequencer, audio engine, UI and file code, compiled with plain `g++` instead of the ARM toolchain. I built it so I can try a change, take a screenshot or record a pad without flashing a device, and so CI can catch a broken boot before anyone's Tracker does.

It isn't an instruction-level emulator. It swaps the hardware at the `Platform` interfaces in `core/include/Platform.h` and models the two chips the firmware talks to byte by byte: the SD card (a FAT image file) and the FT812 display controller (a software rasterizer). The design and its limits are in [`docs/design/host-simulator-plan.md`](../../docs/design/host-simulator-plan.md).

## Build

```
make -C platforms/host                        # Tracker+, with a window (needs libsdl2-dev)
make -C platforms/host PRODUCT=MINI           # Tracker Mini
make -C platforms/host WINDOW=0               # headless: no SDL2, for scripts and CI
```

The binary lands in `platforms/host/build-<PRODUCT>[-headless]/tracker-sim`. The Original Tracker (MK66) isn't simulated yet.

## Make a card

The card is a FAT32 image rather than a folder. That's what lets the IMX file system code run untouched: FatFs sees sectors, and the raw sector reads that stream samples off the card behave like they do on a real one.

```
tracker-sim --make-card card.img --from sd-card/ --size 1024     # size in MB
tracker-sim --extract-card card.img --to card-out/               # copy everything back out
```

Put your samples and projects in the `--from` folder before making the image, the same layout as a real card.

## Run it

```
tracker-sim --card card.img                                  # window, runs until you close it
tracker-sim --card card.img --scratch                        # nothing gets written back to card.img
tracker-sim --card card.img --headless --script run.txt --out shots/ --seconds 10
```

| Option | What it does |
| :--- | :--- |
| `--card <image>` | The SD card. Without one the firmware boots as if the slot were empty. |
| `--scratch` | Loads the image into memory, so the firmware's writes (config saves, autosave, imports) stay there. Every run starts from the same card. |
| `--headless` | No window and no audio device. Time is simulated, so ten seconds of firmware runs in well under a second and every run is identical. |
| `--card-speed <read>[,<write>[,<us>[,<stall>]]]` | Headless only: how fast the card is, in KB/s, with an optional fixed cost per command in microseconds and a pause in milliseconds after every 2 MB written. Without it a read or write takes no simulated time, which flatters anything that streams or saves. Audio blocks fall due during the wait, as they do on a device. `--card-speed 4000,2000,300,120` is a modest card. |
| `--script <file>` | Drive the buttons, take screenshots, record audio (format below). |
| `--out <dir>` | Where screenshots, display lists and recordings go. |
| `--seconds <n>` | Stop after this long. Headless defaults to 5 s; the window runs until closed. |

### Determinism

In headless mode the clock only moves when the firmware reads it (1 µs per read) or the main loop goes round (100 µs), and audio blocks fall due exactly every 128 samples at 44.1 kHz. Interrupts fire at those clock reads, never in the middle of an instruction. Same card, same script, same binary, same pixels and samples. That's what makes golden hashes work.

The window mode runs on the real clock with the SDL audio thread playing the role of the DMA interrupt, so it isn't deterministic, and it isn't meant to be.

## The window

The window is the 800×480 screen, a strip for the LEDs and, on Tracker+, the 12×4 pad grid. Pads light with their LED level; click one to hold it. The mouse wheel turns the encoder. F12 saves a screenshot as `tracker-sim-YYYYmmdd-HHMMSS.png`.

| Keys | Buttons |
| :--- | :--- |
| `1`–`8` | The eight screen buttons |
| `Q` `W` `E` `R` `T` | Params, Perform, File, Config, Master |
| `A` `S` `D` `F` `G` | Sample Load, Sample Play, Sample Edit, Sample Rec, Song |
| `Z` `X` `C` `V` `B` | Note, Instr, FX2/Vol, FX1, Pattern |
| `Space` | Play |
| `Return` | Rec |
| `Tab` | Copy |
| `Insert` or `\` | Insert |
| `Backspace` or `Delete` | Delete |
| Arrows | Arrows |
| Either `Shift` | Shift |
| `[` `]` | Encoder left and right |
| `` ` `` | Game |
| Mini only: `H`, `Y`, `U` `I` `O` `P` | Middle, Menu, Fn1–Fn4 |
| Mini only: `J` `K` `L` `;` | −10, −1, +1, +10 |

## Scripts

One command per line, or several on a line with `;`. `#` starts a comment. Times are in milliseconds: simulated in headless mode, real in the window.

```
wait 1200
screenshot boot.png
press pattern
wait 500
hold shift; press rec; release shift
hold pad12; record 1000 pad.wav
release pad12
```

| Command | What it does |
| :--- | :--- |
| `wait <ms>` | Let the firmware run |
| `press <button>` | Down, 50 ms, up |
| `hold <button>` / `release <button>` | Down or up, and leave it there |
| `turn <steps>` | Turn the encoder; negative is left |
| `screenshot <file.png>` | The screen as it is right now |
| `dumplist <file>` | The words of the frame on screen, one hex word per line, for checking byte budgets |
| `record <ms> <file.wav>` | Record the stereo output for that long (the firmware keeps running) |
| `card in` / `card out` | Insert or pull the card |
| `echo <text>` | Print to stderr |

Button names: `s1`–`s8`, `params`, `perform`, `file`, `config`, `master`, `sampleload`, `sampleplay`, `sampleedit`, `samplerec`, `song`, `note`, `instr`, `fx2` (or `vol`), `fx1` (or `fx`), `pattern`, `play`, `copy`, `insert`, `delete`, `rec`, `shift`, `up`, `down`, `left`, `right`, `game`, `pad0`–`pad47`, and on the Mini `mini-middle`, `mini-menu`, `mini-fn1`–`mini-fn4`, `mini+10`, `mini+1`, `mini-1` and `mini-10`. The full table is in `source/HostInput.cpp`.

## Smoke test

```
platforms/host/tests/smoke.sh             # check
platforms/host/tests/smoke.sh --update    # after a change that should move pixels
```

It builds both products headless, makes a card from `sd-card/` plus a generated 440 Hz sine, boots Tracker+ through the pattern editor, the Performance screen and a sample import, holds pad 12 and records it, boots the Mini, and compares every screenshot and the recording with `tests/golden.md5`. It also checks the recording isn't silent and that `--scratch` left the image alone. The `Host simulator` CI workflow runs it on every push that touches `core/`, `synth/` or `platforms/`, and uploads the images so you can look at what moved.

When a golden changes, I look at the new image before running `--update`. A hash only tells me something moved, not whether it moved the right way.

## Debugging the display

`FT812_DEBUG=1` prints the bitmap handle state (handles 1–5) at each frame swap to stderr. That's how I found the font that drew from a wrapped-around address. `dumplist` gives the display list itself, so I can count words against the 8,172-byte frame budget without a device.

## What it can't tell you

- Whether it fits. The host has no DTCM, ITCM or 6 MB pool limits; the ARM build's memory report is still the answer.
- Timing on the device. Audio load and frame time need the `Profiler` on hardware.
- Pre-emption bugs that need an interrupt in the middle of an instruction. Here interrupts only land at clock reads, waits and interrupt re-enables.
- `.ptfx` and `.psyn` plugins. They're ARM machine code, so they refuse to load on the host.
- Exact ROM fonts. Handles 16–31 draw with the firmware's own Roboto Mono, scaled, as a stand-in.
- MIDI and line in, for now.
