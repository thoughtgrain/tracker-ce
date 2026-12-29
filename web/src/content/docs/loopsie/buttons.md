---
title: Every button
description: What each key on the Tracker does in Loopsie, in the order a loop is built.
---

A row of pads is a loop, on every page. The keys below are in the order the [first song](./first-song/index.mdx) uses them.

## The pads

| Pads | What they do |
| :--- | :--- |
| Column 1 | Record into that row's loop. Again closes the take; again overdubs; again ends the overdub. **Shift + column 1** on an empty loop: bounce the other loops into it |
| Column 2 | Play / stop the loop |
| Column 3 | Mute |
| Column 4 | Undo / redo the last overdub |
| Columns 1 to 4 on Note, S.Edit and the effect pages | The page's own (below). Mute is Shift + column 1 there |
| Columns 5 to 12 | Depends on the page: jump around the loop, pick a step, pick a preset, launch a scene, set a value. Hold Shift to see |

**One pad is a place. Two pads held in the same row are everything between two places.**

| Page | One pad | Two pads held | Columns 1 to 4 |
| :--- | :--- | :--- | :--- |
| Pattern (the loops) | Jump to that eighth, in time | The loop plays only that span; let go and it's whole again. With Shift the span stays, and a scene stores it. Either end pad lets it go | Rec, Play, Mute, Undo |
| S.Edit | Put the chosen point on that eighth | Start and End at once | Start, End, Spot, Whole |
| Note | Pick the step | Those steps together: keys, encoder and Delete act on all; Copy takes them, Insert puts them down | Note, Fx 1, Fx 2, All 8 |
| FX1, FX2, S.Play, Instr | Put the selected knob at that place | The modulator swings the knob between the two | Four more places of the knob |
| Song (scenes) | Launch the scene | The pair the encoder morphs between | Rec, Play, Mute, Undo |
| Song again (the song) | Put that scene on the row | Every stored scene from the first to the second | Rec, Play, Mute, Undo |

## The middle row: get a sound and shape it

| Key | What it opens |
| :--- | :--- |
| S.Load | The sample browser |
| S.Play | Tape: speed, slice, wow, direction, source, what Rec records. **Shift + S.Play** solos the loop |
| S.Edit | The loop editor: start, end, snap, zoom, name. **Spot** (key 7): the encoder scrolls all the loops, and **Rec** overdubs from the flag after a bar's lead-in |
| S.Rec | Input: line or radio, gain, monitor, metronome, tempo, latency. Again: **Settings**: MIDI, **Rec waits** (recording starts on sound), the radio's **Region** and **Pedal CC** (a MIDI footswitch as Rec) |

## The row above: sequence, mix, effects

| Key | What it opens |
| :--- | :--- |
| Note | The pattern: steps down the screen, a note and two effects a loop. **Shift + Note**: the lane view. **Shift + pad**: pick one of the loop's eight patterns. **Shift + encoder**: how often the lock under the cursor fires. **Copy**: a copy of the pattern in the next empty one |
| Instr | The loop's strip: level, pan, sends to Echo, Space and Mod, Mute, Solo |
| FX1 / FX2 | The loop's two effect slots. Again: the effect's second page. **Shift + FX**: swap the slots |

## The song

| Key | What it opens |
| :--- | :--- |
| Params | Motion: the loop's four modulators and what each one moves |
| Master | Echo. Again: Space (the reverb), then Mod (or Clouds, two pages). Key 7 is the effect's level and key 8 the master level on all of them |
| Song | Scenes: tap to launch, hold two and turn the encoder to morph between them by hand. Again: the Song page |
| Perform | Punch-in effects on the pads |
| Pattern | Loops, the home page. Again: the selected loop on its own. **Held, with a pad**: that row's loop goes to pattern 1 to 8 on the next bar; the pad of the pattern it's on goes back to the one before. **Held, with two pads**: the loop steps through the patterns between them, one each time it comes round |
| File | Projects: save, load, new, name, templates, USB. Again: **Import** a tracker project's patterns as loops |
| Config | System: versions, memory, audio load, card test, flashing, and a key to Settings |

## Around the encoder

| Control | What it does |
| :--- | :--- |
| Screen keys | Whatever the label above them says |
| Encoder | Turns the value in focus (the one in the red frame) |
| Shift (held) | Draws the pad grid on screen: each pad's job here, and in amber its job with Shift |
| Up / Down | Select a loop |
| Left / Right | The other effect slot on an FX page; the neighbouring page on Tape, Motion and Mix |
| Rec | Record or overdub the selected loop, at whatever speed and direction it's running. **On the Note page**: write a Rec lock on the chosen steps, so they overdub when they come round (the encoder picks once or every pass). **Shift + Rec**: record the output to the card |
| Play | Stop everything, or start it all from bar 1. **Shift + Play**: metronome |
| Copy | Duplicate the selected loop into the next empty one |
| Insert | What Rec records into the selected loop: the input, the other loops, or both |
| Delete | Clear the selected loop (press twice). On an empty loop, twice more resets its effects, knobs, modulators and patterns. **Shift + Delete**: clear all. On the step pages it clears a lock; on Scenes it empties the scene last touched |

## Holding a screen key

On any effect, Tape or Mix page, **holding a knob's screen key and turning the encoder** sets how far the current modulator moves that knob. Left / Right while holding picks another modulator; Shift does it on all four loops. The [modulators page](./first-song/modulators.mdx) has the long version.
