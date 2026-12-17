# Perform engine and moves (Tracker+ and Mini)

Perform used to be something you played and lost. Now everything you do in it can be recorded into the pattern and played back, and there's an effects engine you can play the same way: four slots of grain, filter, modulation, delay and reverb that sit where the delay and reverb used to be. This page is how I use it, and why it works the way it does. The design and the reasoning behind it are in [the plan](design/perform-moves-plan.md).

It's on Tracker+ and Tracker Mini. The Original doesn't have it yet; it needs CPU measurements first.

## 1. Moves: recording what you play

Hold **Shift** and press **Rec** in Performance mode to arm, then press Play. Whatever you do while it plays is recorded into the current pattern as *moves*:

- Perform FX on the pads.
- Every Engine bar you turn, every throw, Hold and Mute.
- Send toggles on the Sends page.

On the next loop it all plays back. If you play over a move, the new one replaces it, so you can fix one gesture without redoing the bar.

On any engine sub page, **Delete** undoes the last pass, and **Shift + Delete** clears every move in the pattern. That clear can be undone with Delete too, in case your thumb slipped.

Two Perform FX never record: **pattern length** and **pattern play mode**. They still work live while you hold the pad, but a pattern that could change its own length on replay is a pattern you can't reason about.

Moves are saved per pattern, next to the project's patterns (`patterns/moves_NN.mvs`), and the pattern editor's title shows "moves" for any pattern that has them. Your pattern files don't change at all, so an older firmware opens the project fine and just ignores the moves.

## 2. The engine

Hold **Shift** and press **Performance** to step through the sub pages: **Perform → Engine → Sends → Movers**. Press **Performance** on its own to go back to Perform.

### Where the sound comes from

The engine replaces the delay and reverb while it's on, and it takes over their sends:

- **Bus A** is what used to be the delay send.
- **Bus B** is what used to be the reverb send.

So the first thing to do is turn up **Delay send** or **Reverb send** on the instruments you want to mangle. Instruments start with both at 0, and an engine with nothing sent to it is silent.

Each slot picks its input from Bus A, Bus B, A + B or Chain (the slot above it). The default scene is:

| Slot | Module | Input |
| :--- | :--- | :--- |
| 1 | Grain | Bus A |
| 2 | Filter | Chain |
| 3 | Delay | Chain |
| 4 | Reverb | Bus B |

### The Engine page

- **Up/Down** picks a slot. **Shift + buttons 1–4** jumps straight to one.
- **The buttons under the screen** pick a bar. **The encoder** changes it. The eighth bar is the slot's Input.
- **Shift + encoder** sets how far a mover pushes that bar, from -100 to 100 % of its range. **Shift + Up/Down** picks which mover drives it.
- **Shift + button 7** opens the module picker: the five built-ins, then any plugins on the card, then Empty.
- **Shift + button 8** turns the engine off and on. Off gives you the stock delay and reverb back, untouched.
- **The pads** are throws: one row per slot, ten throws, then **Hold** and **Mute**. A throw is a preset jump for that module (Stutter, Wash, Dub on the delay; Freeze, Up, Scatter on the grain), held while you hold the pad.

The bars look and behave like the instrument editor's, on purpose. There's nothing new to learn about turning a value.

### The Sends page

The bars here are per-source trims, for the 8 tracks, the 3 synth parts and the line in. **Left/Right** switches between tracks 1–8 and the rest; **Up/Down** picks Bus A or Bus B.

A trim scales the instrument's own send, so it can pull a track down or out, but it can't make a send out of 0. That's deliberate: the instrument's send stays the one place you decide what's in the mix at all.

On the pads, each column is a source. Row 1 toggles its Bus A send, row 2 toggles its Bus B send, and row 3 throws it into both buses while you hold it, which is the quickest way to dunk one hat into the reverb.

For "only the mangled version", use the project's pre-fader sends setting: send pre-fader, pull the track's volume down, and only the engine's version plays.

### The Movers page

Four LFOs, each with a shape (sine, triangle, ramps, square, two kinds of random) and a rate locked to the tempo, from 4 bars down to 1/16T. They restart on the downbeat whenever you press Play, so a recorded pass sounds the same every time. The shape bar moves with the LFO, so you can see where it is.

## 3. Resample

On any sub page, **Copy** starts recording the master output; press it again to stop. The take is saved to `Recordings/resample_NNN`, ready to load into an instrument. The title bar shows how long the take is, and the limit is whatever sample memory is free above your loaded samples.

## 4. Your own modules

A slot can hold a plugin as well as a built-in: a real-time `.ptfx` file in `/Effects/Engine` on the card. Each plugin gets a time budget for every audio block, and if it goes over 8 blocks in a row, the slot bypasses instead of glitching everything else. The title shows "!" when that's happened. How to write one is in [the module recipe](recipes/perform-module.md), and `editor-fx-sdk/engine/tempo_gate.c` is a complete example.

## 5. Memory

The engine runs in the memory the stock delay already had, plus 64 KB taken from sample memory. That leaves about 54 MB for samples on Tracker+ and Mini, 64 KB less than before. It's the one cost you pay even with the engine off, because the RAM has to be set aside at startup.

## 6. Try it quickly

`tools/perform-starter` builds a starter kit: a tuned engine and a four-bar performance on pattern 1. You drop its three files into any project's `patterns/` folder. Its README has the steps.
