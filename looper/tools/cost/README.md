# What a block costs on the original Tracker, without a Tracker

The simulator runs the looper as x86 code on a computer that's a hundred times faster than the Tracker, so its Audio load row reads 0%. That's the one number I most need before anyone flashes this: the original's processor is a 180 MHz Cortex-M4, a block of audio has 2.9 ms to be ready, and nothing here had ever said whether four loops with their effects fit in that.

This tool answers it as well as it can be answered without hardware. It's an estimate, and I say below exactly which parts of it are solid and which are guesses.

```
pip install unicorn capstone pyelftools
make -C looper cost TOOLCHAIN=/path/to/bin/arm-none-eabi-
make -C looper cost COST_ARGS="--only grain --blocks 96"
```

## How it works

1. **The real code.** `harness.cpp` wraps the engine (`Engine.cpp`, `Fx.cpp` and the tracker firmware's `PerformModules.cpp`) with a handful of functions and nothing else. It's compiled with the ARM toolchain and the device build's flags, and linked by `cost.ld` at the original Tracker's addresses: code in flash, the engine's state in the processor's RAM, loop memory in the SDRAM at `0x70000000`. So the instructions are the ones the Tracker would run.
2. **An emulated Cortex-M4.** `cost.py` loads that into [Unicorn](https://www.unicorn-engine.org/) and calls the functions: record four loops, turn devices on, and then run `Engine::render` one block at a time, which is exactly what the audio interrupt does.
3. **Counting.** For each block it adds up cycles per instruction from the Cortex-M4's published timing table (a load is 2, a divide 14, a push is one plus a cycle per register, and so on), counts every taken branch, and counts every read or write that lands in the SDRAM.
4. **Three answers.** The things the table doesn't settle get a low, a likely and a high assumption, and every scenario is printed with all three.

| Assumption | Low | Likely | High | Why it's uncertain |
| :--- | :--- | :--- | :--- | :--- |
| Pipeline refill after a taken branch | 1 | 2 | 3 cycles | The manual gives the range; it depends on the instruction at the target |
| One SDRAM access | 9 | 15 | 24 cycles | The K66's SDRAM controller opens and closes the row for every access, a few 60 MHz bus clocks, each three processor cycles. I haven't measured it |
| Flash wait states | ×1.00 | ×1.10 | ×1.30 | At 180 MHz the flash needs wait states and the chip's flash cache hides most of them, not all |

`--profile` adds, under each scenario, the functions the cycles went to and how many SDRAM accesses each made. That's the part to read when something is too expensive.

## What I trust and what I don't

- **Instruction counts are exact** for the scenario that ran. It's the same machine code, executed.
- **The ranking is solid.** Whether Echo costs more than Filter, or what share of a block the reverb takes, doesn't depend on the guesses.
- **The percentages are a range, not a reading.** I'd be surprised if the truth were outside low to high, and not at all surprised if it were off the likely figure by a fifth.
- **It only covers the audio interrupt.** Drawing, the pads, the card and the pager run in the main loop and aren't in here. They don't add to a block's cost, but they do share the processor with it.
- **It doesn't know about interrupts landing on top of each other**, or the codec, or anything else the platform does around the callback.

## Making it a measurement

The load log (the System page's Log key) writes `load_us` and `peak_us` once a second, with what each loop was using. Set up the same scenarios on a Tracker, and the log gives the real figure for each one. Three or four of those are enough to replace the guesses in the table above with numbers fitted to the hardware, and from then on this tool predicts the cost of a change before it's flashed.

## From a session to an estimate: `--log`

```
python3 looper/tools/cost/cost.py looper/build-cost/cost.elf --log log001.csv
```

Give it a load log and it rebuilds every set-up the log passed through (which loops were playing, live or overdubbing, which devices were on, which sends were open), runs each in the emulator, and prints the estimate next to what the log measured.

- **With a log from the simulator**, that's the answer to "what would the session I just played cost on an original Tracker": the simulator can't know, so its log has 0 for the load, and this fills it in.
- **With a log from a Tracker**, it's the calibration: the last line is the measured load over the likely estimate. Near 1 means the model fits; anything else is the factor to correct it by.

The log says which devices are on, not how every knob is set, so the rebuild uses middling values, and "Tape is on" is taken as Wow, the dearest thing Tape does.

## What it found, and what I fixed

The first run said the full chain on four loops would break up on an original Tracker, and the profile said why. Four causes, each fixed in the engine and checked with this tool before and after:

- **Float to 64-bit conversions in the tape head.** `(int64_t)(speed * 4294967296.0f)` is a library call on this processor that does its work in software double precision, a few hundred cycles, and with Wow on or the tape off its recorded speed it ran for every frame. `fixed32()` does the same conversion with two 32-bit ones.
- **`memset` was 10 to 20% of a quiet block.** The small C library's version writes one byte at a time, and `float buffer[kBlock] = {}` is a call to it. Blocks are now cleared a word at a time by `clearBlock()`.
- **Two SDRAM accesses per stereo frame.** A frame is two 16-bit samples next to each other, so the tape, the grains and the echo lines now read and write it as one word.
- **Space ran for 23 seconds after the last send**, whatever was left in it, and its loop reloaded its state from memory after every store. It now rests once its tail has been inaudible for longer than its longest line, and works on local copies.

Likely share of a block, before and after (the range is for after). Over 100% is a dropout.

| Scenario | Before | After |
| :--- | :--- | :--- |
| Nothing playing | 24% | 15% (12 to 21) |
| 1 loop | 28% | 7% (6 to 9) |
| 4 loops | 39% | 18% (15 to 23) |
| 4 loops at double speed | 82% | 38% (32 to 49) |
| 4 loops, Filter on each | 47% | 25% (22 to 32) |
| 4 loops, Color on each | 47% | 25% (22 to 32) |
| 4 loops, Echo on each | 65% | 38% (32 to 51) |
| 4 loops, all sending to Space | 37% | 31% (25 to 42) |
| 4 loops, all sending to Mod | 49% | 27% (23 to 36) |
| 1 loop, Grain | 41% | 17% (14 to 22) |
| 4 loops, Grain on each | 91% | 57% (48 to 74) |
| 4 loops with Filter, Color, Echo, Motion and Space | 78% | 67% (56 to 90) |
| The same plus Wow and Mod | 142% | 99% (82 to 130) |
| The same, overdubbing one | 150% | 107% (88 to 143) |
| 3 loops and a live track, chain on | 78% | 68% (56 to 91) |
| Everything on, Grain too | 193% | 138% (115 to 182) |

**What the modulators cost.** Each loop has four modulators, and each can be linked to knobs with a depth of its own. I measured the dearest thing they can do: everything on with Ring, then the same with all four loops' modulators on 24 knobs each.

| Scenario | Likely (low to high) |
| :--- | :--- |
| Everything on with Ring, no modulators | 152% (127 to 198) |
| 4 modulators a loop on 24 knobs with no cheap middle, depth 1 | 157% (132 to 205) |
| 4 modulators a loop on 24 knobs including Speed, grain Pitch and Slope, depth 1 | 174% (146 to 227) |
| The same at depth 40 | 183% (153 to 238) |

The second row is the modulators themselves and the sums the effects redo when a knob moves: 5 points for 96 links. The third and fourth are what the movement costs, and it would cost the same from a hand on the knob: grains off their own pitch are resampled, a loop off speed 1 is too, and the filter's Slope off its middle runs the morph. So a link is close to free, and what it's linked to is what to watch.

**What the load guard buys.** `App::render` eases the engine when a block runs close to its time (the looper README has the order). `cost_ease` sets the same three things by hand so each stage can be priced:

| Scenario | Likely (low to high) |
| :--- | :--- |
| Everything on with Ring | 149% (126 to 192) |
| Eased: 16 grains, 4 resonators a bank | 140% (118 to 182) |
| Eased: Ring off on all loops | 119% (99 to 155) |
| Eased: Ring and Grain off | 99% (83 to 128) |

The first row was 152% before the reverb's short lines moved into the processor's RAM: 1,024 fewer SDRAM accesses a block.

**What sharing the echo saved.** Each loop had its own echo; now there's one, on a send, running into the reverb. Before and after, same scenarios (the after figures include the reverb the echo washes into):

| Scenario | Four echoes | One shared |
| :--- | :--- | :--- |
| 4 loops, all with echo | 41% | 35% |
| 4 loops with Filter, Color, Echo, Motion and Space | 67% | 55% |
| The same plus Wow and Mod | 98% | 86% |
| Everything on, Grain too | 118% | 106% |
| Everything on with Ring | 149% | 137% |
| The load guard's floor (Ring and Grain off) | 99% | 87% |

The tables above this one were measured before the change and are about 12 points high wherever the echo is on.

**Is the sound the same?** I rendered one long session (four loops, every device, Wow, three tape speeds, ping-pong, slices, grains, an overdub, punches) through the engine before and after and compared all 3.35 million samples. The first 12,800 blocks are identical. After the reverb has rested and started again, 533 samples differ by one step of 16 bits: the old reverb kept working on a tail far below hearing, the new one stops, so what's left in its lines differs by less than a step. That's the one behaviour change.

**Where that leaves it.** Four loops with the chain on fit. Everything on every loop at once still doesn't, by this estimate, and there's no single cause left: the cost is spread across Echo, Space, the tape read, Grain and Mod. The next gains are design choices (fewer grains, a cheaper reverb, Echo without interpolation when its time isn't moving), and they should wait for a real reading from the load log, because the model's SDRAM figure decides how much each is worth.
