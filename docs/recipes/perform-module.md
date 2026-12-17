# Recipe: add a Perform engine module (real-time .ptfx)

How I add an effect to the Perform engine's slots without touching the firmware: a `.ptfx` with the `REALTIME` flag, dropped into `/System/Effects/Engine/` on the card. Tracker+ and Mini only.

## Before you start

- Read the [`ptfx-effect` recipe](ptfx-effect.md) and [section 11 of the modular effects doc](../modular_effects_system.md#11-perform-engine-modules-real-time-ptfx). An engine module is the same file format with different rules.
- Start from `editor-fx-sdk/engine/tempo_gate.c`. It's small on purpose: tempo sync, a list parameter, smoothing carried across blocks.
- Read the interrupt rules in the root [`AGENTS.md`](../../AGENTS.md#2-real-time-and-interrupt-rules-these-cause-audible-bugs). Your `plugin_process_block` runs inside the audio interrupt, every 2.9 ms, with the sequencer and the rest of the audio engine.

## Steps

1. **Source.** Copy `editor-fx-sdk/engine/tempo_gate.c` to `editor-fx-sdk/engine/<name>.c`. Keep `REALTIME` and `IMX_ONLY` in `PTFX_FLAGS`, add `STEREO` if you process left and right separately, and `HISTORY` if you want to read the slot's input history instead of keeping your own buffer.
2. **Parameters.** Up to 12, but the Engine page shows the first 7 as bars, so put the ones you'll play first. Every parameter is a move, mover and throw target: the engine sets it every block it changes, so `plugin_set_param` has to be cheap. Work out coefficients there, not per sample.
3. **State.** Reset everything in `plugin_init`. The engine calls it whenever the slot is rebuilt (module or input change, engine switched on, a project load, before an export), and an export relies on that reset to render the same audio twice.
4. **Processing.** `plugin_process_block(in, out, 128, channels)`. Write every output sample and return `samples`; return `0` and the host outputs silence. Use `get_tempo()` and `get_block_counter()` for anything tempo-synced, never a free-running counter of your own, or bounces won't match what you heard.
5. **Memory.** Ask for working memory with `PTFX_SCRATCH`; it comes from the engine arena, after the slots before yours. If it doesn't fit, the slot shows *no memory*, so keep it as small as the effect allows. Big statics end up in BSS, which also comes out of the arena.
6. **Build.** `make ptfx` builds every file in `editor-fx-sdk/engine/` into the build folder, under System, Effects, Engine. Copy yours to `/System/Effects/Engine/` on the card.
7. **Load.** Perform, Shift+Perform to the Engine page, Up/Down to a slot, Shift+button 7 opens the picker. Your plugin is listed by its `PTFX_NAME`, between the built-ins and *Empty*.

## Pitfalls

- **File calls fail.** `read_file` and `write_file` return `-1` for a real-time plugin: from the interrupt they'd collide with the main loop's own SD access. If you need a table, compute it in `plugin_init` or put it in `const` data.
- **No `double`, no libc.** `-fno-builtin` and a single-precision FPU: write `0.5f`, use the host's `sinf`/`powf`, and remember `memcpy` is a real call.
- **The budget is 500 µs per slot.** Over it for 8 blocks in a row and the slot is bypassed until it's rebuilt; the Engine title shows `!` next to it. Measure on the device with several slots running, not just yours.
- **Saturate.** Clamp to 16 bits (`SATURATE_16BIT`); a wrap is a click at full scale.
- **The file name is the ID.** Projects store it. Rename the file and every project that used it shows the slot as missing.

## Verify

- Rung 2: the adapter itself is covered by `tests/perform-engine` (`make -C tests/perform-engine test`), with a native stand-in plugin. For your DSP, a small host driver that calls your three entry points on a known buffer, 128 samples at a time, catches most bugs before the card does (see the `host-test` recipe).
- Rung 4: load it in a slot on Tracker+ or Mini, play a pattern through it, sweep every parameter, and check it survives a project save and load.
- Rung 5: watch the Engine title for `!` with your plugin in one slot and the built-ins in the other three.
