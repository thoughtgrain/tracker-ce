# Building a song on Loopsie, start to finish

I wanted to know whether Loopsie holds up when someone sits down and makes a whole piece on it, rather than poking at one page at a time. So I scripted that session in the simulator: record something, load some samples, name things, put effects on, save a preset, modulate, sequence, make scenes, morph between them, arrange them into a song, record the result, save, wipe, and load it all back. Every screenshot here is the real firmware code drawing its real screen; only the hardware underneath is simulated.

Along the way I wrote down everything that felt missing or wrong, and fixed what I could. That list is at the end, and it's the part I'd read first if you're short on time.

**What the simulator can't tell me.** It has no codec, no radio chip, no USB and no MIDI ports. So: the radio appears here only as a choice on the Input page (I recorded from the line input instead), USB card-reader mode and MIDI aren't in this walk, and nothing about how it *sounds* or how the pads *feel* has been checked. None of this has run on a Tracker yet.

The song is called DUSK. It's 120 bpm, three loops and a bounce.

---

## The buttons, in one place

A row of pads is a loop, on every page. That one rule carries most of the instrument.

| Control | What it does |
| :--- | :--- |
| Pads, column 1 | Record into that row's loop. Again closes it; again overdubs; again ends the overdub |
| Pads, column 2 | Play / stop that loop |
| Pads, column 3 | Mute |
| Pads, column 4 | Undo / redo the last overdub |
| Pads, columns 5 to 12 | Depends on the page: jump around the loop, pick a step, pick a preset, launch a scene. Holding Shift draws the answer on screen |
| Shift (held) | The pad legend: the grid on screen, with what each pad does here, and in amber what it does with Shift held |
| Screen keys (8 under the display) | Whatever the label above them says |
| Encoder | The value in focus |
| Up / Down | Select a loop |
| Left / Right | The neighbouring page or effect slot |
| Rec | Record / overdub the selected loop. **Shift + Rec: record the output to the card** |
| Play | Stop everything / start from bar 1. Shift + Play: metronome |
| Pattern | Loops, the home page |
| S.Load | Sample browser |
| S.Edit | Loop editor: start, end, name |
| S.Rec | Input: line or radio, gain, monitor, metronome, tempo. Again: MIDI |
| S.Play | Tape: speed, slice, wow, direction. Shift + S.Play: solo the selected loop |
| FX1 / FX2 | The loop's two effects. Again: the effect's second page. Shift + either: swap them |
| Instr | Mix: the loop's level, pan and its three sends, with Mute and Solo |
| Master | What all four loops share: Echo, then Space (the reverb), then Mod (or Clouds). Key 8 is the master level on every one |
| Params | Motion: the loop's four modulators |
| Note | The pattern: steps down the screen, a note and two effects a loop. Shift + Note: the lane view. Shift + pad or Shift + encoder: one of the loop's eight patterns |
| Song | Scenes. Again: the Song page |
| Perform | Punch-in effects on the pads |
| Copy | Duplicate the selected loop into the next empty one. On Note: copy the pattern into the loop's next empty one |
| Insert | What Rec records: the input, the other loops (a bounce), or both |
| Delete | Clear the selected loop (twice to confirm) |
| File | Projects: save, load, new, name, templates, USB |
| Config | System: card test, memory, audio load |

---

## 1. An empty machine, and where the sound comes from

![Empty Loops page](01-loops-empty.png)

Four empty loops. The keys along the bottom are Rec, Live, Mute, Undo, Clear, tempo, Click and Level, all for the selected loop.

**S.Rec** opens Input. Key 1 picks the source, and turning the encoder switches between the line input and the radio; key 2 tunes the station.

![Input page with Radio chosen](03-input-radio.png)

That's as far as the radio goes in the simulator, so I went back to Line and turned the metronome on (key 5). With the metronome on, the first take gets a one-bar count-in and closes itself on a bar line.

![Metronome on](04-input-metronome.png)

## 2. Recording the first loop

Pad row 1, column 1. The count-in runs, then it records, then it closes at the end of the bar and starts playing.

![Count-in](05-count-in.png)
![Recording](05b-recording.png)
![Loop 1 recorded](06-loop1-recorded.png)

## 3. Naming a loop

**S.Edit** is the loop editor. Key 5 is Name, which turns the pads into a keyboard, drawn on screen the way it lies under your hands.

![Keyboard](08-keyboard.png)
![Typed](09-keyboard-typed.png)
![Named](10-edit-named.png)

**Gap I found here:** the editor's top bar didn't say which loop I was editing. It does now ("Loop 1 PLUCK").

## 4. Loading samples

**S.Load** opens the browser. Up/Down move, Right opens a folder, Left goes back out. The keys are Load, Preview, Auto play, Fit and Into (which loop it lands in).

![Browser](11-browser.png)
![Inside Drums](12-browser-drums.png)
![Previewing](13-browser-preview.png)

I loaded a drum break into loop 2 and some chords into loop 3.

![Three loops](17-loops-three.png)

**Gap:** a loaded sample came in nameless, and I had to open the keyboard to type what the file was already called. Now the loop takes the file's name ("Break 120", "Chords Am"). I also found that Copy didn't carry a name across and Clear left the old name sitting on an empty loop; both fixed.

## 5. Naming and saving the project

**File** opens Projects: 32 slots. Key 8 names the project, key 1 saves it into the selected slot.

![Naming the project](18-project-name.png)
![Saved](19-saved.png)

## 6. Effects, presets, and a preset of my own

**FX1** on the drum loop. The left column picks the effect, the keys pick a knob, the encoder turns it.

![Filter](21-filter-cutoff.png)

With the Effect column selected, holding **Shift** shows the pad legend: that effect's eight presets on the pads, and in amber the slots where Shift + pad saves your own.

![Preset legend](24-legend-presets.png)
![A preset picked](25-preset-picked.png)

I dialled something in, saved it as GRIT, and it shows up in the legend from then on. It lives in `/Loopsie/presets.txt`, so it's there in every project.

![Naming a preset](26-user-preset-name.png)
![Saved](27-user-preset-saved.png)
![In the legend](28-legend-user-preset.png)

**FX2** is Grain on the same loop. Pressing FX2 again opens its second page: Contour, Warp, Pattern, Detune, Smear and Soften (longer grains that fade in and out), with Play grains on the last key.

![Grain](30-grain-mix.png)
![Grain page 2](31-grain-page2.png)

On the chords I put Chorus ("Wide") in slot 1 and Fold ("Warm") in slot 2, then **Shift + FX** swapped their order, which matters: folding a chorused signal and chorusing a folded one are different sounds.

![Chorus](34-chorus-wide.png)
![Fold](36-fold-warm.png)
![Swapped](37-swapped.png)

Every effect has a picture across the top, so the knobs don't jump up and down when I change effect. Drive, Lo-fi and Fold show a sine going in and what comes out; the Resonator shows its eight strings where they're tuned; the Chorus shows how far behind each voice is. Grain draws the loop's real waveform with a mark for every grain.

![Drive](fx-drive.png)
![Resonator](fx-resonator.png)
![Lo-fi](fx-lofi.png)
![Chorus](fx-chorus.png)

## 7. Modulation

Hold a knob's screen key and turn the encoder: that links a modulator to the knob, and the amount you turn is the depth. The amber mark beside the bar shows the range it sweeps.

![Linking](38-mod-link-held.png)
![Linked](39-mod-linked.png)

**Instr** twice is Motion, where each of a loop's four modulators gets a shape, a rate and a sync. I made Mod 1 a triangle locked to half a bar.

![Motion](40-motion.png)
![Synced](41-motion-synced.png)

## 8. Tape

**S.Play**. I reversed the pluck and cut it into quarter-note slices.

![Tape](43-tape-reverse-slice.png)

## 9. Mix and the shared effects

**Instr** is Mix: level, pan and three sends for the selected loop, with all four meters on the right. Across the top is the loop's route: tape, FX 1, FX 2, level, and the sends going off to the shared effects, each as bright as it's open. An amber M marks anything a modulator is moving.

![Mix](45-mix-sends.png)

**Master** is where the sends arrive, and it walks three pages. Each has a picture of what it's doing, the effect's level on key 7 and the **master level on key 8** with the output meter beside it.

Echo draws the repeats across two bars; Space draws the reverb's tail, with its top end in grey. Shift on either shows eight presets on the pads.

![Echo](46-echo.png)
![Space](47-space.png)

Mod is one effect from a list of eight. For chorus, flanger and vibrato the picture is the sweep itself, left and right, so Rate, Depth, Shape and Stereo can all be seen.

![Mod](49-mod-master.png)

The eighth is **Clouds**, Mutable Instruments' granular processor: it records the last three seconds of what the loops send it and plays grains of that back. The bars are its recording and the bracket is where the grains come from. It has two pages (the two dots after its name); the second has Freeze, and To Space, which sends the cloud on into the reverb.

![Clouds](49b-clouds.png)
![Clouds, frozen](49c-clouds-2.png)

## 10. Sequencing: patterns

**Note** opens the pattern, laid out the way the Tracker's own is: steps down the screen, the four loops as columns, a note and two effects in each cell. Up and Down walk the steps; Left and Right cross the three fields and go on into the next loop. A pad jumps to a step, a screen key writes on it.

![Written](52-notes-written.png)

Each loop has eight patterns. **Copy** puts the one that's playing into the next empty one and switches to it, which is how a variation gets made; **Shift + a pad** (or Shift + the encoder) picks one, on the next bar line while the loops run.

![Copied](53-pattern-copy.png)
![Legend](54-legend-patterns.png)

**Shift + Note** turns it on its side, one row a loop.

![Lanes](56-lanes.png)

## 11. Scenes, and morphing between them

**Song** opens Scenes. A scene is everything except the audio: which loops play, mutes, every knob, every lock. A key on an empty slot, tapped twice, stores what's happening now (the first tap asks, the second stores).

I stored scene 1, then muted the pluck and closed a filter and stored that as scene 2.

![First tap asks](58b-scene-asks.png)
![Scene 1](59-scene1-stored.png)
![Scene 2](60-scene2-stored.png)

Each loop is a band with its name on it and each stored scene is a column of cells: a filled square plays, a hollow one is stopped, a grey one is muted, the letters are the effects doing something, P1 to P8 is the pattern that loop is on in the scene, and the bars underneath are where that pattern has locks. A scene names a pattern, it doesn't keep its own copy of the steps.

![Scenes with their patterns](60b-scenes-patterns.png)

 (This page got redrawn during this walk: it used to be marks floating on black with nothing saying which row or column they belonged to.)

**The biggest gap of the whole walk was here.** You asked for scenes to morph between, and scenes could only *cut*: launch one and at the bar line everything jumped. That's right for a drop and wrong for a build. So there's now **Morph**, on the encoder of this page: off, 1, 2, 4 or 8 bars.

![Morph set to 2 bars](62-morph-2-bars.png)

How it behaves, and why: the scene still starts on the bar line, and anything that's a *choice* (mutes, which effect, filter mode, direction, the step locks) switches right there, because there's no halfway between Filter and Drive. Anything that's an *amount* (cutoffs, mixes, sends, levels, tape speed) glides from where it is to where the scene has it. If I grab one of those knobs on the way, the glide lets go of it. Here's loop 1's filter partway through opening, then arrived:

![Midway](63a-morph-midway.png)
![Arrived](63b-morph-arrived.png)

## 12. The song

**Song** again is the Song page: a list of scenes with a number of bars each. The scene pads write rows, the encoder sets the bars, key 1 plays it.

![Song written](64-song-written.png)

## 13. Recording what comes out

This was the other thing you guessed might be missing, and it was. There was no way to keep a performance without a cable to another recorder.

**Shift + Rec** now records the output to `/Loopsie/Recordings`, named after the project. The top bar shows a red REC and the time while it runs.

![Recording starts](65-output-recording.png)
![Song playing, recording](66-song-playing.png)
![Saved](68-output-saved.png)

After the run I pulled the card image apart and checked the file: `DUSK 01.wav`, 44.1 kHz stereo, 13.2 seconds, no gaps. The metronome is kept out of the recording (I caught that one late: my first take had the click all over it).

It costs about a second and a half of loop memory, permanently, for the buffer between the audio interrupt and the card.

## 14. Perform

**Perform**: every column of pads is an effect and each pad down the column is a value. Hold a pad and it's on; let go and it's off. Key 7 latches, key 8 releases everything, and keys 5 and 6 change which effect a column is.

![Perform](69-perform.png)
![Held](70-perform-repeat-held.png)
![Latched](71-perform-latched.png)

## 15. Trimming a loop

Back in **S.Edit**, on the chords: key 2 selects End and the encoder pulls it in, snapping to sixteenths. Zoom on key 4; key 8 puts the whole loop back.

![Trimmed](74-edit-trimmed.png)
![Zoomed](75-edit-zoom.png)

## 16. Overdub, undo, copy, bounce

Column 1 on a playing loop overdubs; column 4 undoes it, and again redoes it.

![Overdubbing](77-overdubbing.png)
![Undone](79-undone.png)

**Copy** duplicated the chords into loop 4, name and effects included.

![Copied](81-copied.png)

Then I cleared loop 4, pressed **Insert** until it said the loop records the other loops, and recorded a two-bar bounce of everything.

![Rec from loops](83-rec-from-loops.png)
![Bounced](84-bounced.png)

**S.Play** solos the selected loop, here the bounce.

![Solo](86-solo.png)

Something I tripped over and decided is right as it is: I tried to overdub onto the reversed, sliced pluck and was told "Overdub needs the tape forwards at x1.00, Slice off". Correct, and it says why.

## 17. Save, New, Load

Save again, then **New** (twice to confirm).

![New asks](88-new-asks.png)

**Gap:** New only emptied the loops. The old project's effects, modulators, locks, scenes and song were all still there, so the next thing I recorded would have come out through DUSK's filter and grains. New now gives a clean project: the shared echo, reverb, Mod, tempo and Morph go back to their defaults too. Only the machine's own settings stay (input, monitor, latency, MIDI, loop count).

![Empty](89-new-empty.png)
![Effects clean](89b-new-effects-clean.png)
![Scenes clean](89c-new-scenes-clean.png)

Then Load, and everything is back: loops, names, effects, scenes, the song, and the Morph setting.

![Loaded](90-loaded.png)
![Scenes back](91-loaded-scenes.png)
![Song back](92-loaded-song.png)

On the card afterwards:

```
Looper/01/project.txt
Looper/01/track1.wav … track4.wav
Looper/Recordings/DUSK 01.wav
Looper/presets.txt
```

## 18. Templates and System

**File → Templates** sets up all four loops' effects in one go; **Config** is the system page.

![Templates](93-templates.png)
![System](94-system.png)

---

## What I found, and what I did about it

| # | Gap | What happened |
| :--- | :--- | :--- |
| 1 | No way to record the output | **Added.** Shift + Rec writes a WAV to `/Loopsie/Recordings`, named after the project |
| 2 | The metronome was in the recording | **Fixed.** You hear the click; the file doesn't |
| 3 | Scenes could only cut, not morph | **Added.** Morph: off / 1 / 2 / 4 / 8 bars, amounts glide, choices switch |
| 4 | New kept the last project's effects, scenes and song | **Fixed.** New is a clean project |
| 5 | Loaded samples had no name | **Fixed.** The loop is named after the file |
| 6 | Copy dropped the loop's name; Clear kept it | **Fixed** |
| 7 | The loop editor didn't say which loop it was on | **Fixed** |
| 8 | Scenes page: rows and columns hard to tell apart | **Redrawn** with named loop bands and a cell per loop per scene |
| 9 | Song page said "Pads 5-12" | **Fixed** to "Scene pads" |

Things I noticed and left alone, for you to judge:

- **A bounce inherits the loop's effects.** I copied the chords into loop 4, cleared it, and bounced into it; the bounce then played through the copied Fold and Chorus. Clear keeps the effect chain on purpose (so you can re-record through it), but for a bounce it's probably not what anyone wants.
- **The song has no names for scenes.** Rows read "Scene 1, Scene 2". With eight scenes that will get hard to follow.
- **Recordings can't be listened to on the device.** There's no "play the last recording" key, and I didn't check whether the sample browser can reach `/Loopsie/Recordings`.
- **Morph doesn't glide the shared echo and reverb**, because scenes don't store them at all. Scenes are per-loop settings only.
- **The radio, USB and MIDI** weren't exercised, for the reason at the top.

## What was checked

- Host tests: 344 engine checks pass, including patterns, Clouds and Soften.
- The simulator suite passes.
- The OG build links: flash 35.0 %, RAM 80.8 %.
- This walk was done in the simulator. Loopsie has since run on a real Tracker, but nothing on this page was measured there. Audio load with Clouds on the Mod send, and with a recording running, are the first things I'd look at there.

Sections 8 to 10 and the scene cells were redone after the first walk, when Note became the pattern view, loops got eight patterns, Master became three pages and Clouds arrived. The other screenshots are from the first walk and a few show the top row of keys as it was before.
