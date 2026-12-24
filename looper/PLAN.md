# A 4-track looper for the original Polyend Tracker: plan

> **Status.** This was the plan before any code. A first working copy now exists: the engine, the per-track effect chain, the pages, projects, loops longer than memory, a simulator build and the image for the original Tracker. [`README.md`](README.md) says what's built, how it was checked and what still hasn't been (nothing has run on hardware). A lot came after this plan and isn't in sections 1 to 12: step locks, scenes, play directions, live tracks, the Perform page and the shared Mod effect. Section 13 lists where each phase and each scope item stands now. Where the two disagree, the README is the current one; the control map in section 5 in particular was a proposal, and what's implemented is in the README.

## 1. What I'm after

A second firmware for the original Tracker (the MK66 one) that turns it into a 4-track looper: four stereo loops on one bar clock, record, overdub, undo, a mixer and a couple of send effects. You flash it the same way as any Tracker firmware, and you flash the Tracker firmware back the same way.

The inspiration is [Retrack](https://github.com/math0ne/retrack-tracker) by math0ne, which already does this and a lot more. I'm not forking or porting it. The looper is written from scratch on the CE core in this repo, in small pieces I can test, taking from Retrack only the proof that it works and a sense of what a looper on this panel should do.

I read Retrack at commit `285becf` ("Retrack 1.1", 2026-11-09). Everything I say about it below is from that commit.

## 2. What Retrack is

About 20,600 lines of C++ in three layers:

| Layer | Where | Size | Where it came from |
| :--- | :--- | :--- | :--- |
| Hardware (board, SDRAM, FT81x, SGTL5000, keys, pad LEDs, SD, USB) | `src/hal/`, `src/platform/` | ~6,000 lines | Copied from OpenTracker (`sandlbn/polyend-tracker-re`), a reverse-engineered firmware |
| Looper | `src/looper/` | ~11,000 lines | New in Retrack |
| Simulator | `sim/` | SDL + headless | Mostly OpenTracker's, with 29 scripted tests |

The looper itself:

- `engine.cpp` (2,516 lines): the audio side. Four tracks, the bar clock, every playback mode, overdub and undo, the performance effects.
- `app.cpp` (4,280 lines): every page, every key, every drawing routine, in one class with about 29 boolean flags for which page or overlay is open.
- `files.cpp` (1,215 lines): settings, projects, WAV import and export, as jobs stepped from the main loop.
- `stream.cpp`, `fx.cpp`, `soundboard.cpp`, `midi.cpp`, and a port of Mutable Instruments Clouds.

Its README calls it "very beta": audio glitches and a slow screen under load.

### What it gets right (the ideas)

These are the parts that make it a good looper, and they're design decisions rather than code:

- **One frame counter, and a track's phase is a pure function of it.** `phase = ((t - anchor) * rate + offset) mod period`. The first take sets the bar. Every mode (reverse, ping-pong, half speed) is a different map from phase to read position. Nothing can drift, because nothing keeps its own position.
- **The UI never touches engine state.** It posts commands into a single-producer queue that the audio block drains, and reads back published views. This is the same shape as the rules in this repo's `AGENTS.md` section 2.
- **Slow work is chunked in the main loop.** Clearing megabytes of SDRAM, cut and erase, file saves: all stepped a slice at a time so audio and the screen don't wait.
- **Click-free loop points.** Record 5 ms past the end and blend it into the first 5 ms. Punches ramp over 2 ms.
- **Latency compensation**, measured with a cable from output to input.
- **Scripted tests with `expect_*` lines** that run the real app in virtual time.

### What I'd do differently

- **Pages as objects.** One 4,280-line class with a flag per page is where every control change turns into a hunt. Here each page is its own object with `enter`, `leave`, `onInput`, `draw`.
- **A split engine.** Clock, track, recorder, readers (direct, interpolated, grain) and performance effects are separate things with separate tests.
- **A versioned project format from day one**, with a size-checked header, so the first release doesn't paint the second into a corner.
- **Scope.** Retrack grew granular modes, a sound board and an on-device manual. I'd rather ship a small looper that doesn't glitch and add from there (section 8).

## 3. Why it's written from scratch

I checked Retrack's licensing before anything else, and it settles the approach.

- **Retrack has no licence file.** Its `src/looper/` code, the part worth having, is therefore all rights reserved by its author. Public on GitHub doesn't mean free to copy or rewrite from.
- **Its hardware layer comes from OpenTracker.** Retrack's own `PROVENANCE.md` says OpenTracker's README claimed MIT but shipped no licence file, and tells itself to get the notice before publishing. OpenTracker's `v2` branch has a `LICENSE` today and it's Apache 2.0, not MIT. So the terms of that layer are at best unclear for the copies Retrack holds.
- **This repo is MIT** (with the wholesale-clone restriction on the complete firmware), and `CONTRIBUTING.md` requires third-party code to be listed in `NOTICE.md` with its licence.

So Retrack's code doesn't come into this repo, and a rewrite done line by line from its source wouldn't change that.

**Decided: the looper is written from scratch on the CE core, with Retrack as inspiration only.** That means:

- **What I take from Retrack is what it shows is possible and how it behaves**, from its README, its reference and using it: the feature set, the bar-clock idea, the gestures worth keeping. Ideas and behaviour, not code, structure or text.
- **No Retrack or OpenTracker source is copied, ported or translated.** Not the engine, not the hardware layer, not the manual's wording, not the screenshots. When I need to know how the hardware works, the answer comes from this repo's `platforms/mk66` and `core/`.
- **Every design in this plan gets worked out again against the CE core** rather than lifted. Where this plan quotes a number from Retrack (5 ms loop blend, 2 ms punch ramps), it's a starting point to test by ear, not a spec.
- **Clouds, if granular ever goes in, comes from Mutable Instruments' own repository** (MIT, Emilie Gillet), with a `NOTICE.md` entry.
- **Retrack gets a thank-you in the looper's README** as the project that inspired it. That's courtesy, not a licence requirement.

No permission is needed for this, so nothing waits on anyone.

## 4. The key decision: build on this repo's MK66 platform

Retrack sits on a reverse-engineered hardware layer. This repo has Polyend's own drivers for the same board in `platforms/mk66`, under MIT, already building a `.ptf` for the original Tracker in CI, already running on people's devices.

So the looper is a **second application on the same platform**: it links `platforms/mk66` and the parts of `core/` it needs, and not the tracker app.

| | Retrack's base (OpenTracker HAL) | This repo's `platforms/mk66` |
| :--- | :--- | :--- |
| Licence | Not usable, see section 3 | MIT, in this repo |
| Origin | Reverse-engineered | Polyend's drivers |
| Proven on devices | Beta | Shipping firmware |
| Display | Its own FT81x layer | `core/libs/NewDisplay`, with the frame budget rules already written down |
| SD card | ADMA2 multi-block, up to 256 KB per command | To measure (section 9) |
| Simulator | Its own | `platforms/host`, which I just built, IMX-only for now |

What the looper reuses from `core/`:

- The `Platform` interfaces (`core/include/Platform.h`): display driver, codec, switches, pads, LEDs, encoder, file system, MIDI, timer.
- `core/libs/NewDisplay` for drawing.
- The Perform engine's DSP modules (`core/AudioEngine/performEngine/`): delay, reverb, filter and grain already exist, are host-tested, and have no `double` and no heap in the audio path. They become the two send effects.
- The MK66 audio callback wiring in `platforms/mk66/source/TrackerMain.cpp` as the model for the looper's own entry point.

What it doesn't use: the sequencer, the instrument and sample engine, the pattern and project formats, every tracker screen.

One thing to settle early: how much of `core/` can be linked without dragging the tracker in. `core/makefile` compiles every `.cpp` under its directories, so the looper needs its own source list. If a piece I want is tangled with the tracker app, I copy the idea into `looper/` instead of untangling `core/` (no changes to tracker code for the looper's sake, so the three tracker images stay byte-identical).

## 5. Built for the panel

The looper has to feel like the Tracker was made for it. Every control on the panel has a job, the job matches what's printed on the key wherever a looper has an equivalent, and nothing needs a manual to find. Retrack gets a lot of this right; a few keys there do things their labels don't say (Insert is undo, Song is the manual, Instr duplicates Perform), and its looper code never handles the Params or S.Rec keys at all. This is the part of the design I'd spend the most care on.

### Rules

1. **A printed label keeps its meaning.** Rec records. Play is the transport. Delete clears. Copy duplicates. Master is the mixer. If a looper has no real use for a label, the key gets the nearest one and the screen says so; it never gets an unrelated function because it happened to be free.
2. **No dead keys.** On every page, every control either acts or shows that it doesn't (a dimmed label, a one-line hint). A press that does nothing and says nothing is a bug.
3. **The pad grid is the four tracks.** The grid is 12 by 4 and there are four tracks, so a row is a track, on every page. That's the one mapping I'd never break: your hand learns that the third row is the third loop.
4. **Recording works without looking.** The actions you do mid-performance (record, overdub, stop, mute, undo) are on pads and large keys, in the same place on every page, and the pad LEDs alone tell you each track's state.
5. **The screen keys are always labelled.** The eight keys under the screen do what the label above them says, act on the selected track, and Shift visibly relabels them. No hidden second functions.
6. **Hold a key and turn the encoder.** The encoder edits whatever you're holding: hold FX1 and turn for the selected track's send to that effect, hold a screen key for the value it names. Released with no turn, the same key is a tap. One gesture, everywhere.
7. **Tracker muscle memory carries over.** Arrows move, Shift modifies, Insert and Delete do what they do in the tracker, the page keys open pages and Pattern is home. Someone who knows the Tracker should guess most of the looper right.
8. **Pads only have brightness, so brightness is a language.** Off, dim, lit, bright, slow blink, fast blink, each with one meaning across the whole grid, written down once and never reused for something else.

### A first map

A proposal to argue with, not a final layout. "Later" marks functions that arrive after 0.1; until then those keys show a hint.

| Control | Looper job | Why here |
| :--- | :--- | :--- |
| **Pads, one row per track** | Column 1 record / overdub, 2 play / stop, 3 mute, 4 undo for that track; columns 5–12 jump to that eighth of the loop (later: performance effects) | A row is a track. The four transport columns sit under the left hand |
| **Screen keys 1–8** | The selected track's actions and options, labelled on screen; Shift shows the second layer | They're the only keys with a display above them |
| **Encoder** | The value being held; on Home with nothing held, the selected track's level | It's the only continuous control, so it always edits what's under your finger |
| **Encoder push** | Tap tempo | A tap is a push; it's under the hand that sets tempo |
| **Rec** | Record / overdub the selected track; Shift + Rec replace (later) | Printed label |
| **Play** | Transport: all tracks stop, or start from bar 1; Shift + Play metronome | Printed label |
| **Copy** | Duplicate the selected track into the next empty one | Printed label |
| **Insert** | Insert silence or a pasted selection in the editor (later); on Home, a hint | Printed label. Undo moves to the pads and a screen key |
| **Delete** | Clear the selected track (press twice); Shift + Delete clear all | Printed label |
| **Arrows** | Up / Down select a track; Left / Right move between knobs, strips or markers | Same as the tracker |
| **Shift** | Second layer, shown on screen while held | Same as the tracker |
| **Pattern** | Home: the four lanes, from anywhere | It's the tracker's home page |
| **Song** | Scenes: which tracks play together (later) | A song is an arrangement of patterns; a scene is an arrangement of loops |
| **Note** | Playback mode for the selected track (later: reverse, half speed, pitch) | Note is pitch in the tracker |
| **Instr** | Track options: start, stop, length, channels | The track is the looper's instrument |
| **FX1 / FX2** | That send effect's page; hold + encoder: the selected track's send to it | Printed label |
| **Params** | The selected track's parameters: sends, filter, pan | It's Instrument Parameters in the tracker |
| **Perform** | Performance mode on the pads (later) | Printed label |
| **Master** | The mixer | Printed label |
| **File** | Projects and WAV export | Printed label |
| **Config** | Settings, latency measurement, MIDI, the way back to the tracker firmware | Printed label |
| **S.Load** | Load a WAV into the selected track (later) | Printed label |
| **S.Play** | One-shot samples over the loops (later) | Printed label |
| **S.Edit** | The loop editor: trim, cut, erase (later) | Printed label |
| **S.Rec** | The Input page: source, gain, monitoring, metronome, count-in | It's where the tracker sets up recording |
| **Power** | Hold to switch off, after saving | Same as the tracker |

Sockets count as controls too. Line in, the mic input and the FM radio are all selectable sources on the Input page (sampling the radio into a loop is a very Tracker thing to do). MIDI in and out carry clock and footswitch actions, so the looper can be run hands-free with a pedal through a MIDI controller.

### One table drives everything

The map above doesn't live in a document. It lives in code as a binding table: per page, per control, the action, the on-screen label and a one-line description. Four things read that one table:

- the input handler, so a key does what the table says;
- the screen-key labels and hints, so the screen can't disagree with the handler;
- the generated control reference and the on-device help, so the docs can't go stale;
- a simulator test that walks every page and presses every control, and fails if any control has neither an action nor a declared "inactive here" entry.

That last test is rule 2 enforced by CI. Retrack keeps its controls in step across four hand-edited places; this makes it one.

### How I'll know it feels right

A table can be complete and still feel wrong, so:

- **In the simulator first.** The window's key map follows the panel layout, so flows can be tried before any hardware exists: record four loops, overdub, undo, mix, save, without touching the mouse.
- **The blind test on a device.** Record, overdub, mute and undo on all four tracks while not looking at the screen. If the pads' LEDs aren't enough, the pad language is wrong.
- **The newcomer test.** Someone who knows the Tracker but hasn't read anything records a loop and overdubs it. Every wrong guess they make is a note against the map.
- **Changes to the map go through a discussion**, the same as the tracker firmware's rule for anything that moves muscle memory.

## 6. Architecture

```
platforms/mk66 drivers ──┐
                         ├── looper::Hardware (thin: what the looper needs, nothing more)
platforms/host stand-ins ┘            │
                                      ▼
   audio interrupt:   Engine ◄── command queue ◄── main loop:  Pages (UI)
                        │                                        │
                        └── published views (atomics) ───────────┘
                                                                 │
                                              main loop also:  Jobs (files, clears, edits)
```

- **Engine (audio interrupt).** `Clock` (frame counter, bar length, tempo), four `Track`s (state machine: empty, count-in, recording, playing, overdubbing, stopped), a `Recorder` (latency offset, loop-point blend, punch ramps), a `Reader` per mode, a `Mixer` with two sends. Fixed memory, no heap, no SD access, no `double`, per `AGENTS.md` section 2.
- **Command queue.** Single producer (main loop), single consumer (audio block). Commands are small fixed structs. A value read back right after a post is still the old one; the UI draws from the published view, never from what it just asked for.
- **Pages (main loop).** One class per page: Home (four lanes), Mixer, FX, Input, Files, Config. A page router owns which one is up. Holding Shift is a layer on the current page, not a page. Each page's controls come from the binding table in section 5.
- **Jobs (main loop).** Anything slow is a job with a `step()` that does a bounded slice: clearing a track's memory, saving a project, loading a WAV.
- **Hardware seam.** `looper::Hardware` is the only thing the looper sees. The device fills it from `platforms/mk66`; the simulator fills it from `platforms/host`.

### Layout

```
looper/
  PLAN.md                 this file
  README.md               what it is, how to build and flash, the way back
  makefile                links platforms/mk66 + the looper + the chosen core pieces
  source/
    engine/               Clock, Track, Recorder, Reader, Mixer, Commands, Views
    pages/                Home, Mixer, Fx, Input, Files, Config, PageRouter, Bindings (the control table)
    jobs/                 ClearJob, SaveJob, LoadJob, ExportJob
    files/                ProjectFormat (versioned), Wav
    Hardware.h            the seam
    DeviceMain.cpp        MK66 entry point
  host/                   simulator entry point on top of platforms/host
  tests/                  engine tests (plain g++), sim scripts, golden hashes
  docs/                   reference, device test checklist
```

It lives outside every directory `core/makefile` globs, so none of it lands in the tracker firmware.

## 7. What the hardware gives us

Numbers I've read from source, not measured:

- **CPU:** MK66FX1M0, Cortex-M4 at 180 MHz, single-precision FPU.
- **Loop memory:** 16 MB of external SDRAM. Stereo 16-bit at 44.1 kHz is 176 KB/s, so the whole chip is about 95 s. Retrack gives each track about 20 s stereo after its effect lines and staging buffers. The tracker firmware uses 11.25 MB of it as sample memory (`SAMPLE_MEMORY_SIZE`, `core/source/mtStructs.h`).
- **Longer loops** mean streaming from the SD card. Retrack gets to 5 minutes a track that way, with two preallocated contiguous files per track and a card formatted with 32 KB clusters. That's a phase of its own (phase 5).
- **Display:** FT812, 800×480, with the 8,172-byte frame budget for controls. Four waveform lanes with a moving playhead is the heaviest screen; waveforms go up as bitmaps to RAM_G, not as display-list lines.
- **Pads:** single colour, brightness only. State is brightness and blink rate.
- **Flash:** Retrack refuses any image that extends past the stock 1.9.2 image (877,664 bytes) or changes the flash-security bytes, so it can't lock the chip. The CE image for the original is 920,316 bytes, already past that line, and it works on devices. I need to understand which of those two is the real limit before the looper's first flash (section 9).

## 8. Scope

**First release (0.1): a looper that doesn't glitch.**

- Four stereo tracks in RAM, one bar clock; the first take sets the bar.
- Record, overdub, undo and redo of the last overdub, clear, mute.
- Start now or after a count-in; stop on the bar. Metronome. Tap tempo.
- Click-free loop points and punches. Latency compensation.
- Mixer: level per track, two sends, master. Two send effects from the Perform modules (delay and reverb to start).
- Home page with four waveform lanes; Mixer, FX, Input, Files and Config pages.
- Save and load projects, WAV export. Versioned format.
- Every control on the panel mapped by the rules in section 5, with the every-control test passing.
- A way back: flash the tracker firmware from the Config page, and a documented recovery if the looper won't boot.

**Later, each as its own change:**

- Playback modes (reverse, ping-pong, half and double speed).
- Long takes streamed from the SD card.
- Replace (punch in), start on sound, fixed lengths, stop fade.
- Performance pads (beat repeat, filters, tape stop).
- Loop editor (trim, cut, erase, copy, paste).
- MIDI clock in and out, footswitch actions.
- Time-stretch and pitch modes; granular (Clouds from Mutable Instruments).
- WAV import, sound board.

## 9. Things I have to find out first

These are measurements and reads, and each one can change a later phase:

1. **Can the looper link against `platforms/mk66` without the tracker app?** Which `core/` sources are needed, and what they pull in.
2. **SD throughput with this repo's MK66 driver.** Sequential read and write speed, and the worst-case stall on a write. Streaming needs 1.4 MB/s with four tracks overdubbing, and stalls under a block of buffering.
3. **SDRAM read and write speed from the audio interrupt.** Four stereo reads plus one write per 128-sample block is the floor of the CPU budget.
4. **The flash limit and the image name.** Retrack says the update bootloader only takes names of exactly 24 characters and that nothing may be written past the stock image. The CE image is `PolyendTracker_CE_1.1.0.ptf` (27 characters) and is larger than stock. Both can't be the whole story.
5. **Codec round-trip latency** on the original, with a cable, so the default compensation is right.
6. **The host simulator for the original.** `platforms/host` models the IMX devices. The looper only needs the FT812 model, the FAT card, input and audio, all of which exist; the plan's phase 7 (MK66 configuration) may not be needed for it at all.

## 10. Phases

Each phase ends with something that runs and a check that proves it.

| Phase | What | Proves it |
| :--- | :--- | :--- |
| 0. Groundwork | Answer the six questions in section 9. Write the engine's spec: what each control does and what the audio must do, in my own words. | Written answers and the spec in this folder |
| 1. Engine on the host | Clock, Track, Recorder, direct Reader, Mixer, command queue. No hardware, no UI. | Plain `g++` tests with ASan and UBSan: a take loops with no click at the seam (sample-exact check), overdub sums, undo restores bit-exact, four tracks stay phase-locked over an hour of simulated time |
| 2. Looper in the simulator | `looper::Hardware` on `platforms/host`, Home page with lanes, keys and pads. | Sim scripts with `expect_*` checks and golden screenshots; the every-control-on-every-page test from section 5; CI job |
| 3. First boot on a Tracker | MK66 entry point, `.ptf`, the way back to the tracker firmware. | Boots, shows Home, returns to the tracker firmware. On a device I can afford to recover with the pinhole |
| 4. Recording on the device | Audio in and out, latency measurement, metronome, the 0.1 feature list. | `Profiler` audio load per block with four tracks overdubbing; a listening test, written up step by step |
| 5. Files | Project format, save, load, WAV export, as jobs. | Round-trip tests on the host (byte-identical save, load, save); no audio dropout while saving, measured on the device |
| 6. Release 0.1 | README, reference, device test checklist. | The checklist, run on hardware |
| 7 onward | The "later" list in section 8, one change each. | Per change |

Phases 1 and 2 need no device, so most of the looper exists and is tested before anything is flashed.

## 11. Safety

A looper firmware replaces the tracker firmware on someone's instrument. So:

- **The way back ships in 0.1**, not later, and is tested on hardware before any release.
- **The image check runs in the build.** Flash-security bytes untouched, vector table sane, image inside the allowed range. An image that fails doesn't get a `.ptf`.
- **The looper never writes the tracker's files.** Its projects live in their own folder on the card; it doesn't touch `mtConfig`, projects or instruments.
- **Releases say what they were tested on.** The same rule as the tracker firmware's PR template: never claim a test that wasn't run.

## 12. Open decisions

My defaults are in bold; say if you want any of them different.

- **Where it lives:** **in this repo under `looper/`**, sharing `platforms/mk66`, the simulator and CI. The alternative is its own repository with this one as a submodule.
- **The name:** not "Retrack"; that's math0ne's. **Working name: Tracker Looper**, until you pick one.
- **Tracker+ and Mini:** **original only.** This is decided: the looper is for the original Tracker, and every trade-off (one shared Mod instead of one per loop, the load meter, the size of the loop memory) is made for its processor. The simulator runs it on the Tracker+ board model only because that's the board `platforms/host` has.

## 13. Where the plan stands now

I'm keeping sections 1 to 12 as they were written, because the reasoning in them still holds. This section is the ledger: what got built, what changed on the way, and what's left. The [README](README.md) has the detail on each item.

### The phases

| Phase | State |
| :--- | :--- |
| 0. Groundwork | Partly. Question 1 (linking against `platforms/mk66` without the tracker app) and question 6 (the simulator) are answered by the builds. Questions 2 to 5 need a device: SD throughput, SDRAM speed from the interrupt, the flash limit and codec latency are still unmeasured. The System page's Card test and Audio load rows exist so those can be read off a Tracker without a debugger |
| 1. Engine on the host | Done. 187 engine checks and 2,146 pager checks under ASan and UBSan |
| 2. Looper in the simulator | Done, with one gap: the scripts check audio and saved files, and take a screenshot of every page, but there are no golden-screenshot comparisons and no every-control-on-every-page test |
| 3. First boot on a Tracker | **Done.** It has been flashed to an original Tracker and runs |
| 4. Recording on the device | The firmware runs on the device. This phase's own checks (a recording kept, audio load, SD throughput while recording) don't have results written down yet |
| 5. Files | Done on the host: projects round-trip identically in the simulator. "No dropout while saving" needs a device |
| 6. Release 0.1 | Waits on the device measurements and the device test checklist |

Everything that can be proven without hardware has been, and it now runs on an original Tracker. The next real step is measuring there: the load log for audio load, and the questions from phase 0 that need a device.

### The 0.1 list

Built: four stereo tracks on one bar clock, record, overdub, undo and redo, clear, mute, count-in, metronome, click-free loop points, a latency setting (0 until measured), projects, the way back to the tracker firmware.

Changed from the plan:

- **Effects are per track, not two sends.** The plan had a mixer with two send effects. What's built is a chain on every track (Tape → Grain → Filter → Color → Echo → Mix, with Motion), plus two shared sends: the Space reverb and Mod.
- **Mod is the CE firmware's own code.** The plan said "from the Perform modules", and for Mod that's literal: the looper compiles `core/AudioEngine/performEngine/PerformModules.cpp` unchanged. The other modules weren't taken, because Echo, Space and Grain already cover them and the original's processor has no room to spare.
- **The pages are different.** Loops (64 bars per track, a waveform in the one-loop view), a page per chain device, Mix, Space, Input, Projects, System, Perform, and the Note, FX1, FX2 and Song pages.

Not built from the 0.1 list: tap tempo, WAV export of the mix, the every-control test.

### The "later" list

| Item | State |
| :--- | :--- |
| Playback modes | Built: forward, reverse, ping-pong and random, with speed from −2× to +2× on the Tape device |
| Long takes from the SD card | Built: the Pager and ReelStore. Tested on the host and in the simulator, not on a real card |
| Performance pads | Built as the Perform page: twelve columns, each an effect pointed at loops, four values per column |
| Granular | Built as the Grain device (my own six-grain player, not Clouds) |
| Pitch modes | Built as a tape retouch: note locks and the Pitch column on Perform |
| Replace, start on sound, fixed lengths, stop fade | Not built |
| Loop editor | Not built |
| MIDI clock, footswitch | Not built |
| Time-stretch | Not built |
| WAV import, sound board | Not built |

### Things the plan didn't have

- **Step locks:** a note and two effect lanes on each eighth of a loop.
- **Scenes:** eight, launched on the bar line.
- **Live tracks:** an empty track that plays the input through its chain, with a rolling one-bar store so tape and grain effects reach it too.
- **The audio load meter**, for the one number that decides how much of all this the original can run at once.

### What I'd do next, in order

1. Flash it on an original Tracker and work through "What I'd check first on a device" in the README.
2. Read the Audio load row. If it's too high, the order to cut is: Grain voices, then Mod, then Motion.
3. Measure the codec latency and set the default.
4. Save the Perform column setup with the project, and add tap tempo.
