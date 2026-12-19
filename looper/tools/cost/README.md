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

## The first run

These are the likely figures from the first run, with the range in brackets. Over 100% is a dropout.

| Scenario | Share of a block |
| :--- | :--- |
| Nothing playing | 24% (18 to 34) |
| 4 loops | 39% (31 to 55) |
| 4 loops, Echo on each | 65% (50 to 92) |
| 4 loops, Grain on each | 91% (71 to 126) |
| 4 loops with Filter, Color, Echo, Motion and Space | 78% (62 to 108) |
| The same plus Wow and Mod | 142% (115 to 192) |
| Everything on, Grain too | 193% (155 to 263) |

So as the engine stands, I expect the full chain on four loops to break up on an original Tracker. The profile says where it goes, and none of it looks hard to get back:

- **Space runs when nothing is sent to it**, and its delay lines are in the SDRAM: a quarter of a block with no loops at all.
- **Echo's delay lines are in the SDRAM too**: 3,072 accesses a block for four echoes.
- **`memset` is 10 to 20% of a quiet block.** The small C library's version clears a byte at a time.
- **Software `double` maths in the audio path** (`__muldf3`, `__aeabi_dadd`) whenever the tape isn't at its recorded speed or Wow is on. The processor's FPU is single precision, so each of those is a library call.

Those are fixes for their own change, each checked with this tool before and after.
