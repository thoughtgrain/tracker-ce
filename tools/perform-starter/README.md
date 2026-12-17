# Perform starter kit

This is a small kit to try the Perform engine on a Tracker+ or Tracker Mini without building a scene from scratch. It gives you a tuned engine and a four-bar performance recorded on pattern 1, and it drops into any project you already have. The engine is IMX only, so the Original ignores these files.

## What's in it

| File | What it does |
| :--- | :--- |
| `patterns/perform.pte` | The engine sidecar: the engine on, and a chain of Grain, then Filter, then Delay, fed by the delay send (bus A). Reverb sits on its own and is fed by the reverb send (bus B). |
| `patterns/moves_01.mvs` | 46 recorded moves for pattern 1: filter sweeps, throws, a reverb hold and a delay mute. |
| `patterns/moves.idx` | The index the pattern editor reads to show "moves" in pattern 1's title. |
| `starter_preview.wav` | The same moves played over a test beat on my computer, through the same engine code, so you know what it should roughly sound like before you load it. |

I didn't ship a whole project on purpose. The project, pattern and instrument formats are tied up with the sequencer and the file manager, and generating them off the device is how you get a project that won't open. The engine files are self-contained and the firmware checks them (magic, version and every range) before it uses them, so a bad file just gets ignored.

## Install it

1. Flash the Perform build (`TrackerPlus_CE_1.1.0.ptf` or the Mini one).
2. Pick a project with a beat on pattern 1. A copy is a good idea, since the kit replaces any engine settings and pattern 1 moves already in it.
3. Turn the Tracker off, put the SD card in your computer and copy the three files from `patterns/` into `Projects/<your project>/patterns/`. Make the `patterns` folder if it isn't there.
4. Put the card back and open the project.

## Make it audible

This is the one step people miss. The engine only hears what you send it, and instruments start with their Delay and Reverb sends at 0.

- In the instrument parameters, turn **Delay send** up on a few instruments (hats, a stab, a vocal chop). That's bus A, and it runs through Grain → Filter → Delay.
- Turn **Reverb send** up on a couple of them as well. That's bus B, the Reverb slot.
- The Sends sub page (below) can trim each track's send down from there, but it can't create a send from 0, so start here.

Then press Play on pattern 1. You should hear:

- **Bar 1:** the filter closes over the second half of the bar, with a delay stutter on beat 4. If your pattern is 16 steps long, you'll hear only this bar, on every loop.
- **Bar 2:** the filter opens on the downbeat, and the grain jumps an octave up on beat 3, then scatters on beat 4.
- **Bar 3:** the reverb freezes on beat 2 and lets go on beat 4, while the filter resonance climbs.
- **Bar 4:** the delay drops out for two beats, then a dub throw and a grain freeze end the bar.

A slow mover also breathes the filter cutoff under all of it, so the filter never sits still.

## Play with it

Open Performance mode and hold Shift while you press the Performance button to step through the sub pages: Perform, Engine, Sends, Movers. The Performance button on its own takes you back to the Perform page.

- **Engine:**
  - Up/Down picks a slot; the buttons under the screen pick a bar; the encoder changes it.
  - The pads are the throws: one row per slot, ten throws, then Hold and Mute.
  - Shift+encoder sets how far the bar's mover reaches; Shift+Up/Down picks which mover.
  - Shift + the seventh button opens the module picker; Shift + the eighth turns the engine off and on.
- **Sends:** the bars are the per-source trims. Left/Right switches between tracks 1–8 and the synth parts plus line in, and Up/Down picks bus A or B. On the pads, each column is a source: row 1 toggles its bus A send, row 2 its bus B send, and row 3 throws it into both while you hold it.
- **Movers:** the shape and rate of each of the four LFOs. The shape bar moves with the LFO, so you can see what it's doing.

To record your own pass, hold Shift and press Rec, then play. Whatever you play over replaces what was there, so you can fix one gesture without redoing the bar. On a sub page, Delete undoes the last pass and Shift + Delete clears the pattern's moves. Pattern length and pattern play mode stay live-only and never record.

Copy, on a sub page, records the master output into a new sample (`Recordings/resample_NNN`), so a take you like can go straight back into an instrument.

## Rebuild it

The kit comes from `make_starter.cpp`, which builds the files with the firmware's own engine and moves code. That way they're byte for byte what the Tracker saves.

```
make -C tools/perform-starter
```

This writes `tools/perform-starter/starter/` and `tools/perform-starter/build/perform-starter.zip`. To change the scene or the performance, edit `buildScene()` and `buildPerformance()`.

- **Ticks:** 12 per step, so 48 per beat. `tick(step, twelfth)` does the maths for you.
- **Parameter values** use the same ranges as the Engine page bars.

The run also prints the wet level for each beat of the first loop. That's a quick check that your moves reach the engine before you copy anything to a card.
