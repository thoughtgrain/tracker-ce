# Loopsie

A four-track looper firmware for the original Polyend Tracker. It replaces the tracker firmware while it's flashed (the bootloader is untouched, so you can always go back), and it's written from scratch on this repo's `platforms/mk66` hardware layer. [Retrack](https://github.com/math0ne/retrack-tracker) was the inspiration for what a looper on this panel could be; none of its code is here. [`PLAN.md`](PLAN.md) has the reasoning.

## Where it stands

It runs. In the host simulator I can record four loops, overdub, undo, run each one through its own effect chain, write notes and effects onto spots in a loop, switch scenes on the bar line, save a project, load it back, and record a loop longer than the Tracker's memory. The firmware image for the original Tracker builds and fits with lots of room.

**It has run on a real original Tracker.** The list below is the other half: what's proved without hardware, by tests and the simulator, on every change:

| Check | Result |
| :--- | :--- |
| Engine tests on the host (ASan, UBSan, `-Werror`) | 205 checks pass: loop point, overdub, bit-exact undo and redo, tracks staying in step for ten simulated minutes, metronome and count-in, running out of memory, every effect, every kind of step lock against the samples it should play, scenes landing on the bar line, the four play directions, live tracks, the Perform punches, all seven Mod types, resampling in step with its source, the loop count |
| Pager tests on the host | A 55 s take in 17.8 s of memory plays, overdubs, reverses and runs at double speed **sample-identical** to an engine with room for all of it |
| Simulator: every page (`tests/sim/tour.txt`) | Passes; screenshots of each page, and the load log it switches on comes off the card well formed |
| Simulator: locks and scenes through a project (`tests/sim/locks.txt`) | Set, saved, cleared, loaded and saved again: the two settings files are identical |
| Host: tracker import (`tests/import_test.cpp`) | A tracker project built in memory, rendered: notes on their steps at their pitch and level, loops, releases, slices, filter, tempo changes, old pattern and instrument formats |
| Simulator: long loop (`tests/sim/long.txt`) | 40 s recorded into 15 s of memory, saved, cleared, loaded, played, on a simulated card of 4 MB/s read and 2 MB/s write with pauses: no holes in the audio or the saved WAV. It also holds at 1 MB/s and 0.5 MB/s, and breaks up at 0.3 MB/s |
| ARM build, original Tracker | Flash 233 KB of 1 MB, RAM 137 KB of 256 KB, loop memory 16.3 MB of the 16 MB SDRAM |
| Estimated audio load on the original (`make cost`) | 4 loops: about 19% of a block. Filter, Color, Echo, Motion and Space on all 4: about 68%. Ring on all 4 adds about 32%. A grain costs about 1.4% at the loop's own pitch and about 3% pitched, so 16 grains on one loop is about 31%, 48 is about 77%, and all 64 at once is about 113%: more than a block, which is what the grain ceiling is for. Every device on every loop with Grain: about 119%, so that would break up. An estimate from emulated ARM code, not a measurement |
| On a Tracker | **It boots and runs on an original Tracker.** Not measured there yet: audio load, codec levels and SD speed. The load log (System page, Log key) is how to get the first of those |

The simulated hardware is the Tracker+ board (that's what `platforms/host` models). Loopsie only talks to the `Platform` interface, which is the same on both, but "it works in the simulator" is not "it works on an OG".

### What I'd check first on a device

1. **Does it boot and draw.** If the screen stays black, use the Tracker's own firmware recovery (the pinhole) and flash the tracker firmware again; nothing here touches the bootloader.
2. **System page → Card test.** It measures your card's read and write speed. One stereo track is 172 KB/s; the number tells you how many long tracks the card can feed.
3. **CPU.** Four tracks with every device on is a lot of float maths for a 180 MHz Cortex-M4 reading from SDRAM. The System page has an **Audio load** row for this: how much of each audio block's time Loopsie used, averaged, and the worst block since you opened the page. Anything near 100% is a dropout. I'd read it with four loops playing, then with Grain on all four, then with a Mod send open. It reads 0% in the simulator, which doesn't model the processor's speed. Better than reading it: switch the **Log** on (next section) and send me the file.
4. **Latency.** Input page → Latency moves overdubs earlier by the codec's round trip. It's 0 until someone measures it.
0. **Sound at all.** The first flash booted and was silent on every output: the platform holds the output stage off at start-up and Loopsie never switched it on. It does now (`LooperMain.cpp`). The simulator couldn't catch this, because its WAV capture doesn't go through that switch.
0. **Sound, second try.** With the output stage on there was hiss and nothing else. Loopsie had pointed the codec's converter at its built-in processor without enabling the processor. It now sets the routing with the same call the tracker firmware uses.
0. **Power.** Hold the power button for a second and a half to switch off. An earlier build locked up when the button was pressed and then couldn't be switched off at all: the platform calls the firmware's power-button handler without checking there is one, and Loopsie hadn't set one. Check the pads go dark too: the platform's own lights-out only re-sends the brightness each pad already has, so Loopsie now puts every pad out itself a quarter of a second before it cuts the power.
5. **Input level.** The Input knob (Input page) is unity at 50. Below that it turns the input down; above it, it raises the codec's own input gain in sixteen steps, up to +22.5 dB at 100. The first time on a real Tracker the radio was very quiet at 50, which is why the top half does that now.

### An estimate before anyone flashes it

`make cost` runs the engine's real ARM code in a Cortex-M4 emulator and estimates what a block costs on the original Tracker, scenario by scenario, with a profile of where it goes. It's a range, not a reading, and [`tools/cost/README.md`](tools/cost/README.md) says which parts are solid. Its first run said the full chain on four loops wouldn't fit and named four causes, which are fixed. It now puts four plain loops at about 18% of a block, the chain on all four at about 67%, the chain plus Wow and Mod at about 99%, and everything on every loop with Grain at about 138%: that last one would still break up. Those figures are from when every effect ran on every loop. With two effect slots a loop, the same tool now puts four loops with a filter each at about 30%, four with a resonator each at about 62%, and the heaviest case a loop can be set to (two effects, every send, Wow, modulators moving 24 knobs a loop) at about 94%, in a range of 79% to 120% depending on how fast the Tracker's memory turns out to be. Read that before trusting Loopsie on stage. Given a load log (`--log`), it estimates the session the log recorded: play something in the simulator with the Log on, and that says what it would cost on a Tracker.

### The load log

The numbers on the System page are a glance. To tune this firmware I need the record: what the load was, and what was running when it was that. So the System page has a **Log** key (the third screen key).

- **Log** starts it; the key stays lit and reads **Stop log**. Then play Loopsie the way you would: record, turn devices on, hold Perform pads, go to other pages. It keeps logging wherever you are.
- **Mark** (the fourth key, there while the log is on) puts a mark in the log. Press it when you hear a click or a dropout, so I can find the second it happened.
- **Stop log** ends it. The file is `/Loopsie/Logs/log001.csv` on the card, the next free number each time; an old log is never written over.

Once a second it writes one row:

| Columns | What they say |
| :--- | :--- |
| `load_us`, `peak_us` | The average time an audio block took and the longest in that second, in microseconds. A block lasts 2,901 µs, written at the top of the file as `block_us` |
| `over`, `blocks` | Blocks that took longer than a block lasts (each one is a dropout), and how many blocks ran. About 344 a second when none were missed |
| `free_frames` | Loop memory left, in frames |
| `heap`, `ram_gap`, `ram_untouched` | The processor's own RAM, in bytes: the heap's size, the room between the heap and the stack right now, and how much of that room nothing has ever written to since start-up. The last one is the real margin. It's also on the System page as **RAM** on a device |
| `screen_words`, `drop_cmd`, `drop_frame` | The size of the last display list, and commands or frames that were dropped |
| `card_ms`, `card_gaps`, `card_errors` | What the log's own last write to the card took, and the long-loop gaps and card errors so far |
| `mod_type`, `marks`, `page` | Which Mod is selected, how many marks so far, and the page on screen |
| `grain_ceiling`, `ring_bands`, `lean` | What the load guard is holding back: the most grains allowed (64 is no limit), resonators a bank (8 is all), and devices switched off (0 is none; 1 to 4 is Ring off on that many loops, 5 to 8 Grain as well) |
| `t1_state` … `t4_away` | For each loop: what it's doing (empty, live, recording, playing, muted, overdubbing, stopped), which chain devices are on (`T-F-E-` is Tape, Filter and Echo), its length, its grain mix and its Mod and Space sends, the Perform effects held on it, and how much of it is on the card |

**How it stays out of its own measurements.** Rows wait in memory and go to the card ten at a time, from the main loop, never from the audio interrupt, so the log can't add to `load_us`. The file is opened and closed for each write, so if Loopsie freezes or you pull the power, everything up to the last ten seconds is on the card: the log matters most exactly when things go wrong. The one place it can show up is a long loop streaming from the same card, and `card_ms` is there so that can be told apart.

The RAM columns are 0 in the simulator, which has no heap and stack to measure. On the device the free RAM is filled with a pattern at start-up, and the measurement is how much of the pattern is still there.

## Build it

```sh
make -C looper test      # engine and pager tests
make -C looper sim       # looper/host/build/looper-sim (headless)
looper/tests/sim/run.sh  # the scripted sessions, with screenshots in looper/build-test/sim
make -C looper device TOOLCHAIN=/path/to/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-
```

The device build writes `looper/build-device/PolyendTracker_Loopsie.ptf`. Don't rename it to something longer. Two rules decide the name, and I broke both before getting here: the tracker firmware's Config page only lists `.ptf` files that start with `PolyendTracker`, and the update bootloader reads the chosen name into a 32-byte buffer, so a name of 32 characters or more can't be found. The first try at fixing the menu rule was 33 characters, and the Tracker flashed the stock 1.6.0 from the card instead. This name is 24 characters, the same length as the stock `PolyendTracker_1.6.0.ptf`. CI builds it on every push to Loopsie (the `Looper` workflow, artifact `tracker-looper-original`).

To try it in a window with your keyboard as the panel: `make -C looper/host WINDOW=1` (needs SDL2), then `looper/host/build-window/looper-sim --card card.img`. `platforms/host/README.md` has the key map and how to make a card image.

To flash: put the `.ptf` in `/Firmware` on the SD card and flash it from the tracker firmware's Config page, like any firmware. To go back: Config key → System page → pick a `.ptf` → Flash, twice.

## How it's played

The pad grid is the four tracks: **a row is a track, on every page.**

| Control | What it does |
| :--- | :--- |
| Pads, column 1 | Record. Press again to close the loop; again to overdub; again to stop overdubbing |
| Pads, column 2 | Play / stop that track |
| Pads, column 3 | Mute |
| Pads, column 4 | Undo / redo the last overdub |
| Pads, columns 1–4, on the Note / FX, Edit and effect pages | That page's own (see "The pads: a point and a span" below). Mute is Shift + the row's first pad there |
| Pads, columns 5–12 | The track's strip. On most pages: jump to that eighth of the loop, in time. On the step pages: pick the step to write on. On an effect or settings page: places of the selected knob for that track. With an FX page's Effect column chosen: that effect's eight presets. On the Edit page: put the selected loop point on that eighth |
| Two pads of a row, held | A span between two places, where one pad is a place: the part of the loop to play, both loop points, a run of steps, the two ends of a modulator's swing, a pair of scenes, a run of scenes |
| Screen keys | What the label above them says, for the selected track |
| Encoder | The value in focus (on Loops: the track's level, or tempo after tapping) |
| Shift + a row's first pad, on the Loops page | On an empty loop: bounce the other loops into it, as long as the longest of them |
| Pattern (held) + two pads of a row | That loop steps through the patterns between them, one each time it comes round |
| Pattern (held) + a pad | That row's loop goes to pattern 1 to 8 on the next bar line; the pad of the pattern it's on goes back to the one before. A tap is still the Loops page |
| Shift (held) | The pad legend: the whole grid drawn on screen, a word on each pad for what it does on this page, and in amber what it does with Shift |
| Up / Down | Select a track (pressing any pad of a row selects it too) |
| Left / Right | On an FX page: the other effect slot. On the Tape, Motion and Mix pages: the next of those three |
| Rec | Record / overdub the selected track. Shift + Rec: record everything that comes out to a WAV on the card (see Recording the output) |
| Play | Transport: stop everything, or start it all from bar 1. Shift + Play: metronome |
| Delete | Clear the selected track (press twice). On a track that's already empty, twice more resets its effects, knobs, modulators and patterns, so the next take or bounce into it is clean. Shift + Delete: clear all. On Note, FX1 and FX2 it takes the lock off the step under the cursor, and on Scenes it empties the scene last touched |
| Copy | Duplicate the selected track into the next empty one, effects and all |
| Pattern | Loops (home). Pressed again: the selected loop on its own (see One loop), and back |
| S.Edit | The loop editor: where the loop starts and ends (see Loop points) |
| Note | Step locks. Pressed again it walks the three lanes: Note, Fx1, Fx2 (see Step locks) |
| FX1 / FX2 | The loop's two effect slots (see Two effects a loop). Pressed again: the effect's second page, if it has one. Shift + either: the two effects change places. The keys do what's printed on them: the tracker firmware numbers these two the other way round |
| Song | Scenes. Pressed again: the Song page, which plays scenes in a list |
| Perform | Play the loops: a column of pads is an effect, its pads are values, and each column is pointed at the loops it acts on (see Perform) |
| Instr | The loop's strip: level, pan, and its sends to the shared echo, reverb and Mod, with Mute and Solo. Where the tracker firmware keeps an instrument's volume, panning and sends |
| Master | What all four loops share: Echo, then Space (the reverb), then Mod (or Clouds). The master level is key 8 on every one of them |
| Params | Motion: the loop's four modulators, and what each one moves |
| S.Rec | Input: source, gain, monitoring, metronome, tempo, latency. Pressed again: MIDI, and Rec waits (recording that starts on sound) |
| S.Play | Tape: how the loop plays. Speed, slice, wow, direction, and what an empty loop plays. Shift + S.Play: solo the selected loop |
| Insert | What Rec records into the selected loop: the input, the other loops (a bounce), or both |
| File | Projects: 32 slots. New starts a clean project: loops, names, effects, modulators, step locks, scenes, song, tempo, echo, reverb, Mod and Morph all go back to how they start. Only the machine's own settings stay (input, monitor, latency, MIDI, loop count), and what's saved on the card is untouched; Samples opens the browser; USB turns the Tracker into a card reader; Templates sets up all four loops in one go |
| Config | System: card test, memory, shortcuts to MIDI and Input, the way back to the tracker firmware |

S.Load is the sample browser (below). Every key on the panel has a job, and no key answers with "later".

**The keys follow the order a loop gets built in.** The middle row first, left to right: S.Load gets a sound in, S.Play sets how it plays, S.Edit trims and names it, S.Rec is the input for recording your own. Then the row above: Note sequences it, Instr sets its level and sends, FX1 and FX2 shape it. After that it's the song: Params for movement, Master for the shared echo and reverb, Song for scenes, Perform for playing it. I moved three pages to make that true: Tape used to be on Instr, the loop's level and sends on Master, and the modulators behind a second press of Instr, which meant setting a send took a trip to Master and back.

Pad lights mean one thing each: off is nothing there, dim is there and idle, lit is on, bright is happening now, blinking is waiting for the bar line.

**The first loop sets the bar.** With the metronome off, whatever you record becomes 1, 2, 4… bars at a playable tempo. A sample loaded as the first loop is measured the same way: a four-second break is two bars at 120, not one at 60. With it on, you get a one-bar count-in and whole-bar takes at the tempo you set. Every later take is rounded to the nearest whole bar and keeps recording up to the bar line if you press early, so loops can't drift: there is one clock, and a loop's position is derived from it.

### The pads: a point and a span

I wanted one rule for the pads that holds on every page, so there's less to remember: **one pad is a place, and two pads held in the same row are everything between two places.** What a "place" is depends on the page, and the Shift legend says so in a line above the grid.

| Page | One pad | Two pads held in a row |
| :--- | :--- | :--- |
| Loops (and any page that leaves the pads as the loop's eighths) | Jump to that eighth, in time | The loop plays only the span between them. Let go and it's the whole loop again |
| Edit | Put the chosen point on that eighth | Start and End at once, round those eighths |
| Note, FX 1, FX 2 | Pick the step to write on | Those steps together: a key, the encoder or Delete acts on all of them |
| An effect, Tape or Mix page | Put the knob at that place | The knob's modulator swings it between the two places |
| Scenes | Launch | The pair for the encoder to morph between |
| Song | Put that scene on the row | Every stored scene from the first to the second, a row each |

**The span on the Loops page.** It reads the same bar clock as the whole loop does, so the span is in time while it's held, and letting go puts the loop back where it would have been if I'd never touched it. How: the span is the loop's Start and End (the Edit page's two points), set while the pads are down and put back after. That's also why holding **Shift** as the second pad goes down makes it stay: it's then an ordinary pair of loop points, which a scene stores and the project keeps. A bracket over the lane shows the part that plays, and the pads inside it are lit. Pressing either end pad of a span that stayed lets it go, back to whatever the loop played before. What I gave up for that: on a loop with a span, its two end pads don't jump any more.

**Steps together.** On the step pages the run stays chosen after the pads are let go, until a pad or an arrow picks one step again. With a run chosen, **Copy** takes those steps (all three fields of each) and **Insert** puts them down from the cursor on, in whichever loop the cursor is. With one step chosen Copy is what it was: the pattern into the loop's next empty one. With nothing copied Insert is what it was too: what Rec puts into the loop.

**A modulator's swing.** Hold the pad where the knob should bottom out and the pad where it should top out. The knob goes to the middle and the modulator on show (Mod 1 unless I've picked another on the Motion page) is linked to it by as much as carries it from one to the other. It's the same link as holding the knob's key and turning; the pads are a quicker way to say "between here and here". Only knobs a modulator can move, and only ones with a full travel: a choice like a filter's mode has no between.

**The left four pads.** Rec, Play, Mute and Undo are on the pages I play from: Loops, Scenes, Song and the rest. On the pages I edit on they were a third of the grid saying the same four things, when the Rec and Play buttons already work the selected loop. So there the page has them:

| Page | The left four pads |
| :--- | :--- |
| Note, FX 1, FX 2 | Note, Fx 1, Fx 2 (which field of that loop's steps), and All 8 (every step chosen) |
| Edit | Start, End, Spot (what the encoder and a pad move), and Whole (both points back to the ends) |
| An effect, Tape or Mix page | Four more places of the knob: the whole row is twelve, low to high. On Motion's list they're Mod 1 to 4 |

Mute is the one I still want in the middle of an edit, so it's **Shift + the row's first pad** on those pages. The cost is that the left four no longer mean the same thing everywhere; the legend shows what they are on the page I'm on. MIDI notes in still work record, play, mute and undo on every page.

## USB: samples and firmware without taking the card out

**File → USB** hands the SD card to a computer as a drive, over the Tracker's USB port. Copy samples anywhere on the card, put a firmware `.ptf` in `/Firmware`, eject the card on the computer, then press **End**. This is the platform's own mass-storage mode, the one the tracker firmware uses for its file transfer; Loopsie only decides when it's safe to start and stop it.

A card can have one owner at a time, so while the computer has it:

- Loops that are in memory keep playing, and Rec, Play and the pads still work.
- Saving, loading, the sample browser and the load log wait. The other page keys say so.
- It won't start while a loop is so long that part of it lives on the card, while a take is being recorded, or while a save or load is running. It says which.

When you press End the card is mounted afresh, since the computer may have changed anything on it.

**Updating the firmware from Loopsie.** Config → the list on the right shows the `.ptf` files in `/Firmware`; pick one and press Flash twice. That's how you move to a newer looper build or back to the tracker firmware. Loopsie refuses a file whose name is over 31 characters, because the bootloader can't find those and flashes something else instead. So the whole update can be done over the cable: File → USB, copy the new `.ptf`, eject, End, Config, Flash.

USB card-reader mode works on a real Tracker. The simulator has no USB port, so it's the one thing here the automated tests don't cover.

## MIDI

On the jack and on USB, both ways. The settings are on the Settings page (S.Rec twice, or Config → Settings).

- **Clock out.** 24 clocks a beat, with Start when the transport starts and Stop when it stops, so other gear follows Loopsie. The clock is counted from the bar the loops are cut to, not from the tempo number, so it can't drift from the audio. Each clock goes out at its own moment inside the audio block (the tracker firmware's clock timer does that), not at the block's edge. Before the first loop sets the bar, the clock runs at the tempo on the Input page.
- **Transport in.** Start, Continue and Stop run the transport.
- **Notes in.** Sixteen notes from C2 (36) work the loops, four a loop, in the order of the left four pads of its row: record, play or stop, mute, undo. So loop 1 is 36 to 39, loop 2 is 40 to 43, and so on. That's the layout of a 4 by 4 pad controller, and it's what makes a foot controller useful. The four notes after those, 52 to 55 (E3 to G3), are the same four jobs on **whichever loop is selected**, so one footswitch can follow my hands.
- **Pedal CC.** A lot of footswitches send a controller, not a note. Settings has **Pedal CC**: pick the controller number (Off to start with) and pressing the switch is Rec on the selected loop, exactly as the Rec button is: start a take, close it, overdub, stop overdubbing. Only the press counts (the value reaching 64 or more), so a momentary switch works; a latching one would act on every other stomp. It doesn't need Notes in, because choosing a number is already saying yes, but the channel still has to match. The Tracker has no pedal jack, so MIDI is the way in. The setting is kept with this Tracker, not the project.
- **Program changes** 1 to 8 launch scenes 1 to 8, on the bar line like the Scenes page.
- **Channel** is for the notes and program changes: Any, or 1 to 16.

What it doesn't do: follow a clock coming in. A loop is recorded audio of a fixed length, and following another machine's tempo would mean stretching it. Make Loopsie the clock.

What's tested: the clock's timing has a host test (96 a bar exactly, evenly spaced, never two in a block). Nothing has been checked against real MIDI gear, and the simulator has no MIDI ports.

## Two effects a loop

Each loop's sound runs **Tape → FX 1 → FX 2 → Level and Pan**, and from there into three shared effects by its sends: **Echo and Space** (an echo running into a reverb with shimmer) and **Mod**. **Motion**'s four modulators move whichever knobs you link them to.

Earlier builds ran every effect on every loop, always. I cut that to two slots a loop for three reasons. It's what the original Tracker can afford: by `make cost` the old everything-on case was past 150% of a block, and two slots keeps the worst realistic case near 100%. It's also easier to play, because FX1 and FX2 on the panel are now exactly the two things this loop has. And it stops the gain stacking that made a resonant filter into a dense grain cloud painfully loud.

A slot holds one of eight effects:

| Effect | What it is | Knobs |
| :--- | :--- | :--- |
| **Filter** | State-variable filter | Cutoff, Reso, Mode, Slope |
| **Grain** | Grains played out of the loop itself, two pages | Mix, Size, Density, Spread, Pitch, Grains, then Contour, Warp, Pattern, Detune |
| **Drive** | Saturation with a tone tilt and a one-knob compressor | Drive, Tilt, Compress |
| **Resonator** | Eight tuned resonators the loop excites, two pages | Ring, Decay, Pitch, Scale, Tilt, Waves, then Noise, Rate |
| **Lo-fi** | Sample-rate crush and noise that follows the loop | Crush, Noise, N decay, N tone |
| **Tremolo** | Level moved in time with the bar | Depth, Rate (1 bar to 1/32), Shape (sine, gate, pluck, swell), Width |
| **Chorus** | A swept delay line a side, with feedback | Mix, Rate, Depth, Model (Chorus, Ensemble, Flanger, Cross), Feedback (±), Time |
| **Fold** | A wavefolder: what passes full scale turns back on itself | Fold, Bias, Tone, Mix |

A new loop starts with Filter in FX 1 and Grain in FX 2. The rules:

- **One of each.** A loop can't have the same effect twice (two stacked grain engines would eat the whole grain pool and sound like one). The Effect list steps over whatever the other slot holds.
- **Order matters, and Shift + FX1 or FX2 turns it round.** Filter into Drive is a darker sound driven hard; Drive into Filter is a driven sound made darker.
- **Grain is the odd one.** Grains are cut from the tape, not from what the previous effect made. With Grain in FX 1 they join before FX 2. With Grain in FX 2 they're added after FX 1, so FX 1 shapes the loop and the cloud sits on top of it untouched.
- **A knob keeps its value** when its effect is swapped out, and it's there when the effect comes back.

**The page.** FX1 or FX2 opens that slot. The first column is the Effect list, then the effect's knobs, each over its screen key; key 8 resets the effect. The two slots are named along the top with the one on show framed. The Filter page draws the filter's response curve, Tremolo draws a bar of its shape with a line where the bar is now, and Grain shows where the grains are reading from. Holding a knob's key and turning the encoder still links a modulator to it.

**Loudness.** Two things were fixed at the source. A resonant filter now turns its input down as resonance goes up, so the peak stays near where the dry signal was. The grain cloud's level is scaled by how many grains overlap. And the output stage no longer distorts everything a little: it's untouched up to 0.8 of full scale and only bends above that.

**The Mix page is a small desk.** Beside the selected loop's knobs it draws all four loops as strips: how loud each is right now, a mark where its Level is set, and an M when it's muted. I added it because setting one fader without seeing the other three is guessing. It costs four rectangles a frame.

### A picture for every effect

Every effect page has a picture across the top, the empty slot included, so the knobs sit at the same height whichever effect is showing and nothing jumps when I swap one for another. What each shows:

- **Off**: the loop's waveform, untouched.
- **Filter**: the response curve, 30 Hz to 18 kHz.
- **Grain**: the loop's real waveform (the same picture the Loops page draws, measured from the samples) with the play head and a mark for every grain sounding, placed on the bit of the loop it was cut from.
- **Drive, Lo-fi, Fold**: two cycles of a sine going in, dim, and what comes out, in white, worked out with the same sums the effect uses.
- **Resonator**: its eight strings as lines where they're tuned, taller for louder.
- **Tremolo**: one bar of loudness for each side.
- **Chorus**: how far behind the loop each voice is as its sweep goes round.

### Chorus

Chorus is built the way the Polyend Synth's MOD effect is described in its manual: short delay lines whose length is swept, feedback around them, and a few models of how they're tapped. I didn't port anything; it's the idea, sized for this processor.

- **Chorus** is one tap a side with the two sides a quarter turn apart, which is where the width comes from. **Ensemble** adds a second tap a side at an unrelated speed, so there's no single wobble to hear. **Flanger** runs at a fifth of the delay and is made for Feedback. **Cross** sends each side's feedback to the other.
- **Mix** at 50 is the classic half and half; at 100 it's the swept line alone, which is vibrato.
- **Feedback** goes both ways from the middle. Below it the repeats come back upside down, which hollows a flanger out instead of sharpening it.
- With Rate and Depth at 0 and Feedback high, the Flanger is a fixed comb: a metallic pitch set by Time.

The delay lines are 16-bit and 512 samples long (11.6 ms), 2 KB a loop, in the Tracker's internal memory because it's read twice a sample. By `make cost` a Chorus on each of four loops takes the block from 22 % to 35 %, and Ensemble to 40 %. The first version cost 43 % and 51 %: it found each tap's place in floats and converted to a whole number and back every sample, which this processor does slowly, so the taps are now tracked in 16.16 fixed point. Mix is a crossfade, not an addition, so turning it up doesn't make the loop louder. On a test tone with Feedback up the peak rose 3.6 dB at most.

### Fold

Drive flattens what's too loud. Fold turns it back: the loop is turned up, and whatever passes full scale is reflected down again, then up again, as many times as it takes. Loud parts grow new overtones where a clipper would square them off, so it reacts to how hard the loop is playing. A soft passage barely changes; a hit splinters.

- **Fold** is how far the loop is turned up before folding, 1× to 9×.
- **Bias** pushes the wave off centre, so its two halves fold differently. That's where even harmonics come from: on a plain tone it reads as an octave appearing.
- **Tone** is a low-pass after the fold, because a hard fold is bright.
- **Mix** blends it with the untouched loop.

Fold and Bias can be modulated, and a slow modulator on Fold is the reason to use this effect: the timbre moves the way a filter sweep does, but by adding overtones instead of removing them.

It holds no audio, so it costs no memory: by `make cost` four loops with Fold go from 22 % of a block to 27 %. The first version took it to 33 %. It ran everything on every sample: four knob glides, a DC filter, the low-pass and the blend. Now a block whose knobs are standing still, which is nearly all of them, runs a version compiled without the parts it doesn't need: the DC filter is only there once Bias has been used, the low-pass only with Tone below the top, the blend only with Mix below full. The triangle itself went from a compare and two branches to one absolute value. With a modulator on Fold every block is a moving one, and four loops of that come to 30 %.

Of those 27 points, 22 are the four loops playing with no effect at all. Fold itself is about 1.2 % of a block a loop, which makes it the cheapest effect here: by the same measure Filter is about 2 % a loop, Drive 2.3 %, Chorus 3.2 %, Grain 5 % and the Resonator 7 %. A folded wave always reaches full scale, however quiet the loop was, so the output is scaled back towards half as Fold goes up. On a half-scale test tone the presets peak between 2 dB under and 1.5 dB over the dry tone.

### Presets

Every effect has eight starting points, and eight more slots for your own. On an FX page, press the Effect column's key and:

- **pads 5–12** on a loop's row put a built-in preset on that loop;
- **Shift + pads 5–12** are your own. A used slot loads. An empty slot takes that loop's settings for the effect as they are now and opens the keyboard for a name;
- **Shift + Delete** empties the user slot last touched.

A preset first puts the effect's knobs back where they start, then moves the ones it cares about, so going from one to another never leaves a stray knob behind. The first built-in of each is the effect doing nothing (Open, Dry, Clean, Off).

The shared echo and reverb have eight built-ins too, on the Space page: **Shift + pads 5–12** for Room, Hall, Slap, Dub, Tape, Shimmer, Wash and Church.

I took the names off the page. They were a strip along the foot of every FX page, in the way of the knobs. **Hold Shift for a third of a second on any page and the screen becomes the pad grid**, four rows of twelve, with each pad's word where the pad is, its Shift function under it in amber, and the pad that's lit drawn white. A quick Shift + something never triggers it.

Built-in presets are small tables in flash (`source/ui/FxPresets.h`). Yours are in `/Loopsie/presets.txt` on the card, a line a preset (`u effect slot name`) and a line a knob (`v effect slot knob value`), so they can be copied between cards or edited over USB. The file is read once at start and rewritten whole when a preset changes, always from the main loop.

### Templates: all four loops at once

File → **Templates** is a list of whole set-ups. The page shows each loop's path before you commit: what it plays, FX 1, FX 2, and its sends. **Use** applies it.

| Template | What it sets up |
| :--- | :--- |
| Four loops | The clean start: Filter and Grain on each, nothing turned up |
| Dub station | Warm filter into tape drive, with rising amounts of echo and room from loop 1 to 4 |
| Radio cloud | Loop 4 plays the input through a grain cloud; loops 1–3 are for catching phrases |
| Grain bus | Loops 1–3 feed loop 4, which is grains into resonators |
| Worn tape | Lo-fi into drive on every loop, each with a different wobble |
| Drones | A resonator chord on each loop, swelling with the bar |
| Chopper | Gates and plucks at four speeds |

A template changes knobs only. It leaves the audio, the loop points, Level and Pan alone, because those belong to what you recorded, so you can audition templates over loops that are already playing.

### A track that plays other loops

The Tape page's **Source** knob says what a track plays while it has no loop of its own: **Loop** (nothing), **Input** (the line-in or radio), **Loops** (the other loops), or **Both**.

Loops and Both are what make a track a bus. Set loop 4 to Loops, put Grain on it, and loops 1–3 are granulated together through one engine; turn their Level down and you hear them only through loop 4. The feed is taken after each loop's effects and before its Level, so the fader on the source doesn't change how hard it hits the bus, and a muted loop feeds nothing. A fed track never feeds another fed track, which is what keeps this from howling.

### Freeze and Smear: two ideas from Clouds

**Shift + Play grains** (the last key on the Grain effect's second page) is **Freeze**. The grains stop following the loop and stay on what was under the head when you pressed it. On a live track it also stops new sound coming in, so the last bar stays put for the grains to work on while you play something else. The key reads "Frozen" while it's on.

**Smear** (the last knob on that page) sends the grains, and only the grains, through a diffuser: two all-pass filters a side, one after the other. An all-pass keeps every frequency as loud as it was and changes when each one arrives, so a grain's hard edge turns into a breath and a dense cloud turns into something close to a reverb tail. It sits before the grains join the loop, so the loop underneath stays sharp.

Both come from Mutable Instruments' Clouds as ideas, and they stay: they're a loop's own, and cheap.

### Clouds itself, on the Mod send

Clouds is a granular processor, not a reverb: it records the last three seconds of what it's sent and plays grains of that back. Here it's the eighth effect in the Mod send's list. Pick it and the Mod send on every loop's Mix page reads **Clouds**; the echo and the reverb carry on as they were.

It's Emilie Gillet's own code (MIT), the module's granular mode, in `third_party/mutable` with a thin wrapper in `source/engine/Clouds.cpp`. The knobs are the module's: Position, Size, Pitch, Density (left of the middle the grains come evenly, right of it at random, the middle is none), Texture, Feedback, Spread and Freeze. What I left out and why:

- **Its reverb.** Loopsie already has one. In its place is **To Space**: how much of the cloud goes on into the shared reverb.
- **The other three modes** (pitch shifter, looping delay, spectral). The spectral one needs an FFT that won't fit beside four loops; the other two overlap what the tape and the echo already do.
- **Stereo recording and 32 kHz.** It records mono at Loopsie's own rate, 16-bit, so there's no resampling: 256 KB, about three seconds, out of loop memory.
- **Most of its grains.** The module allows 32; this plays 10. By `make cost`, four loops sending to Clouds is about 47 % of a block against 32 % for the chorus; at full density with 20 grains it was 92 % with blocks over 100 %, which is a click. With 10 the same case is 68 %. With echo, reverb, a filter and a drive on all four loops as well it's 77 % likely, 103 % on the pessimistic model: that's the number I'd check first on a device. Clouds and a Grain effect on every loop at once won't fit.

The other Mutable modules: Rings is what the Resonator effect already is in spirit (Loopsie's own, cheaper), and Warps, Elements and Beads each want more processor than is left. I'd rather have one of these that fits than three that click.

### The Master pages

Master walks three pages, Echo, Space and Mod, named along the top. Clouds has two pages and shows it the way the effect pages do: one name, two dots, this page's lit. On every page **key 7 is that effect's level and key 8 is the master level**, with the output meter at the edge beside it, so both are always under the same finger.

Each has a picture of what it's doing: Echo draws the repeats across two bars, as tall as Feedback leaves them and as bright as Tone does; Space draws the tail, with the top end's shorter tail in grey and Shimmer in amber; Mod draws the sweep for chorus, flanger and vibrato (white left, grey right, so Stereo is visible, with a mark for where it is now), the notch for the phaser, and a sine in and out for ring, crush and noise; Clouds draws its recording, newest at the right, with a bracket for where the grains are being cut from. The Mod module's Shape, Colour and Stereo used to be fixed at their defaults; they're knobs now, and Colour is named for what it does on each effect (Feedback, Pitch, Bits, Tone). Rate reads in Hz.

Tape and Mix have a picture too: the loop's route, tape to FX 1 to FX 2 to level, with its three sends going off to the shared effects. A stage doing nothing is grey, a send's line is as bright as the send is open, and an amber M marks whatever a modulator is moving.

### Soften

Grain's second page has **Soften**. At 0 a grain is what it was. Turned up, each grain gets longer (up to 1.6 times) and its window is squared, so it comes up and goes away slowly instead of starting at its edge: the same density with the seams faded out.

What I looked at before porting Clouds, for the record: Retrack carries a port.

### Playing the grains from the pads

On the Grain effect's second page, key 7 is **Play grains**. With it on, pads 5–12 stop setting a knob and place the cloud instead: hold a pad and that loop's grains are taken from that eighth of the loop, not from where the tape head is. Let go and they follow the head again. **Shift + pad** leaves them there; the same pad again lets go. Each row is its own loop, so four clouds can be held in four places.

It's one small number per loop handed to the engine, which uses it in place of the head position when a grain is born. Grains already sounding finish where they were, so moving between pads is a crossfade over one grain length for free.

## The effects in detail

- **Tape** is the loop's own playback head: speed from −2× to +2× through zero (the strip's eight pads are −2, −1, −½, stop, ½, 1, 1½, 2), Slice (repeat a half, quarter… thirty-second of the loop from where the head is), and Wow.
- **Grain** plays grains out of the loop itself, in the line of the S-4's Mosaic. There are **64 grains in the whole instrument**, shared: each loop's **Grains** knob is its share, so one loop can have 48 and the others the 16 left between them. The knob stops where the others' shares begin.
  - **Mix**, **Size** (20 to 400 ms) and **Pitch** (±2 octaves) as before. **Density** is how much of the loop's share is sounding at once, from a grain with gaps between to all of them overlapping (the S-4's Rate, tied to the size). **Spread** throws grains away from the tape head and across the stereo (its Spray).
  - **The picture.** The top of both Grain pages shows where the grains are. The loop runs left to right as a faint outline of its loudness, with the tape head as a line; each grain this loop has sounding is a white mark where it's reading from. Up the strip is the right of the stereo and down is the left, and a mark is tall in the middle of the grain's life and short at its ends. So Spread is visibly the width of the cloud around the head, Warp is the cloud wandering, and Grains and Density are how many marks there are (the count is in the corner). The engine publishes one word a grain each block; drawing is about 180 rectangles, some 400 of the frame's 2,040 display-list words.
  - **Grains** is the share, 1 to 64, starting at 8. A bigger share makes Density reach further: it's the difference between a stutter and a cloud.
  - **Contour** is the shape of each grain. In the middle it's round; turned down the peak moves to the front until the grain is a strike and a decay; turned up it grows a flat top with short fades.
  - **Grain 2**, the second page: **Warp** lets the place grains are taken from drift smoothly at random; **Pattern** steps the grains through a fixed run of octaves and fifths, different for each loop, and the further up the knob the more of the run joins in; **Detune** puts each grain up to half a semitone off, flat towards the left and sharp towards the right.
  - **What 64 costs.** The original Tracker can't sound 64 grains and everything else at once: by `make cost` a grain is about 1.4% of an audio block at the loop's own pitch and about 3% pitched. So the engine has a **ceiling**: the audio interrupt times itself, and when a block takes more than 85% of its time the ceiling drops below the number of grains sounding; when there's room it climbs back. A cloud thins instead of the audio breaking up. The shares say who gets the grains; the ceiling says how many there are to get just now.
  - Different from Mosaic: Rate isn't its own knob (Density is rate times size), Spray and the stereo spread are one knob, and there's no random-rate control.
- **Filter** and **Resonator** used to share a page and are now two effects. Filter is a state-variable filter: cutoff, resonance, low/band/high-pass and Slope. Resonator is **Ring**, a bank of eight tuned resonators that the loop excites and that ring on after it, in the line of the S-4's Ring device but sized for this processor (the S-4 runs 48 bands; eight a loop is what four loops can carry here, at an estimated 8% of a block each).
  - **Ring** crossfades from the filter alone to the resonators alone.
  - **Decay** is how long they ring, from 30 ms (a comb-like colour) to about 4 s (the loop turns into a chord).
  - **Pitch** moves the bank's root ±24 semitones from C2.
  - **Scale** is how the eight are tuned above the root: the harmonic series, stacked fifths, a major or minor chord, a pentatonic, or whole tones.
  - **With Filter in the other slot, its Cutoff and Mode shape the bank too** (without it the bank is fed whole): they decide which resonators the loop reaches, so with Ring up, sweeping the cutoff walks up the chord instead of up the spectrum. Motion on Cutoff does the same on its own.
  - The rest, spread over the two effects (Slope is on Filter; the others are Resonator's):
    - **Slope** bends the filter's shape continuously. At 0 it's the Mode as set; turning it up morphs on towards high-pass, down towards low-pass, through band-pass on the way, so Mode is the coarse choice and Slope the hand on it. The resonators follow the same shape.
    - **Tilt** leans the bank: up, the high resonators ring louder and up to four times as long while the low ones die away sooner; down, the other way round.
    - **Waves** sends a wave of loudness travelling up through the eight resonators.
    - **Noise** lets each resonator's loudness wander at random, on its own.
    - **Rate** is how fast Waves and Noise move, 0.25 to 16 Hz. It's the one knob here the S-4 comparison didn't ask for: without it both would be stuck at one speed.
  - Still different from the S-4's Ring: eight bands rather than 48, and Noise has one Rate shared with Waves instead of its own rate and decay.
- **Drive** and **Lo-fi** are the dirt, in the line of the S-4's Deform. They were one device called Color and are now two effects: Drive has Drive, Tilt and Compress; Lo-fi has Crush and the noise.
  - **Drive** is saturation, **Crush** is sample-rate reduction, **Tilt** darkens below the middle and brightens above it.
  - **Compress** is one knob: as it goes up the threshold comes down and the ratio rises to 8, and the makeup gain keeps a full-scale sound where it was. It pulls the quiet parts of a loop up towards the loud ones.
  - **Noise** adds noise that follows how loud the loop is, before the drive, so the drive and crush chew on it too. **N decay** is how long it hangs on after the sound (20 ms to 4 s): short, it's grit on the hits; long, it's a bed of hiss that swells with the loop. **N tone** moves the noise's band from dark to bright.
  - Different from Deform: there's no dry/wet knob (the page is full at seven), Crush has one mode, and the noise has one type where the S-4 offers white, pink and dust.
- **Echo and Space** are one shared effect with two ways in: a tape-style echo that runs on into a reverb with shimmer. It's this looper's answer to the S-4's Vast, as one for all four loops instead of one each. Each loop has an **Echo** send and a **Space** send on its Mix page. The echo's knobs are on Master's first page and the reverb's on its second.
  - **How it's wired.** A loop's Echo send goes to the echo. The echo's repeats are heard, and by as much as **Wash** they go on into the reverb, where the loops' Space sends arrive too. One **Return** sets how loud all of it comes back. So Echo send alone is repeats with a little room on them, Space send alone is the room, and Wash is how much the echo dissolves.
  - **Time**, **Feedback**, **Tone**: divisions of the bar, how long it repeats, and how much each repeat darkens. The line is 16-bit and every repeat passes the tone filter and a soft clip on its way back in, so repeats round off and sink the way tape does. That's the lo-fi half, on purpose.
  - **Size**, **Damp**: the reverb's length and how fast its top goes. It runs in floating point, which is the clean half.
  - **Shimmer** feeds the reverb back into itself an octave up, so a held chord grows a halo above it. It's two read heads moving at double speed over the last 46 ms of the reverb's output, crossfading where they wrap: at exactly double speed they land on whole samples, so it needs no interpolation and costs two reads a frame. The amount that goes back shrinks as Size grows, so it blooms without running away at any setting.
  - **Why it's shared.** Each loop used to have its own echo, with its own megabyte-quarter of delay line. Four of them were 12% of a block more than one is, and three quarters of a megabyte of loop memory (about four seconds of stereo) that loops now get instead. The price: one Time, Feedback and Tone for everyone, and the echo is after a loop's level and pan, not before. Spread and Low cut are gone.
  - **The Echo pad and step locks** still work per loop: they set that loop's send. The pad's Regen and Hold values raise the shared feedback while they're down.
  - **Old projects.** A loop's echo Mix loads as its Echo send. The shared Time, Feedback and Tone come from the first loop that was using its echo.

- **Motion** is the loop's modulators: four for each loop, the way the S-4 has four a track. A modulator doesn't have a target list. It's pointed at knobs one at a time, from the knobs themselves, and each of those links has its own depth.
  - **Linking a knob.** On any effect page, hold the screen key under a knob and turn the encoder. That sets how far the modulator swings that knob, from -100 to +100: at 100 the knob moves half its travel either way from where it's set, and below zero it moves the other way round. Back to 0 unlinks it. While the key is held its label says which modulator is being linked, and **Left** and **Right** pick another of the four. Shift links the same knob on all four loops. A loop's modulators can reach 24 knobs between them.
  - **Which knobs.** The ones that are an amount and that the engine reads once a block: speed and Wow, every Grain amount, cutoff, resonance, Ring, Decay, Slope, Tilt, Waves, Noise and Rate, all of Color, the Echo's mix, feedback, tone, spread and low cut, and level, pan and both sends. The choices (Mode, Scale, Direction, Time) and the grain count can't be linked, and the footer says so.
  - **What a linked knob looks like.** An amber line beside its bar shows how far it's being swung, and an amber mark rides where the knob is right now. At the top of the bar, **M** and the numbers of the modulators on it say which ones. While the knob's key is held that turns white and names the one being set and its depth, the same as the footer does. That's the S-4's indicator on a modulated slider.
  - **Or do it all on the Motion page (Params).** Key 6, **Moves**, puts the encoder on a list of the loop's knobs: the tape's, the strip's, and those of the two effects the loop has. Key 7, **Depth**, sets how far the modulator on show moves the knob under the cursor; 0 takes the link off. Linked knobs are white with their depth in amber. So a modulator's shape, speed and everything it moves are edited in one place, and hold-and-turn on an effect page is the shortcut for when you're already looking at the knob.
  - **The Motion page** is one modulator at a time. Its first column is the list of the loop's four, picked the way any list on a page is: press its key and turn the encoder, or press one of the first four pads. One with nothing linked to it is greyed. After it come that modulator's knobs, then the list of what it moves with each depth, and the top is its picture. **Reset** puts the modulator back to how it starts and unlinks everything from it. Reset on an effect page also unlinks that page's knobs.
  - **The picture.** A type that repeats is drawn as it is, two turns of it when it runs free or a bar's worth when it's synced, with a line where it is now. Steps, Drift and Follow don't repeat, so they're drawn as the last five seconds of what they did. It's a line strip rebuilt every frame, about 180 of the frame's 2,040 display-list words.
  - **Type**: sine, triangle, square and ramp (the S-4's Wave), steps and drift (its Random), and **Follow**, its envelope follower. The knobs change with the type, as the S-4's do: a wave has **Rate** and **Sync**; Follow has **Follows**, **Rise** and **Fall**.
  - **Follow** rises with a loudness. **Follows** picks which: the loop itself after its effects, any of the four loops (a kick loop ducking a pad), the input, the loop's own tape before its effects (the S-4's Material), or the whole mix. **Rise** and **Fall** slew it: nothing to a second on the way up, 20 ms to 4 s on the way down. It reads the meters the engine already keeps, so it costs nothing extra; the price is that it's a block (3 ms) late. Follow only goes one way, so a linked knob rises from where it's set by the whole depth (or falls, with a depth below zero).
  - **Sync** takes a wave off Rate and puts it on the bar clock: once a bar, or 2, 4, 8 or 16 times. Free until there's a bar.
  - **What it costs.** A modulator is one value a block, and a link is one add. With all four loops' modulators on 24 knobs each (96 links, every costly knob among them) the estimate goes from 152% to 157% of a block, so about a twentieth of a percent a link. What does cost is where a link takes a knob: grain Pitch, tape Speed and the filter's Slope each have a cheap middle (no resampling, no morph) that any movement leaves, exactly as a hand on the knob would. `tools/cost` has both cases.
  - **Old projects.** A project from before this had one Motion with a Depth and two targets. It loads as modulator 1 linked to those knobs at that depth. Links are saved as `m` lines in `project.txt`. Scenes keep the modulators' knobs but not the links: the links are the patch, and a scene is a setting of it.
  - Different from the S-4: no ADSR, none of the Wave shaping (phase, skew, fold, curve), and Follow has no Delay, input Filter, Hold or Spread. A link's depth is always about the knob's setting; the S-4 can also make it one-sided.

- **Mod** is the CE firmware's own modulation effect, the one on its Perform page's Engine side: chorus, flanger, vibrato, phaser, ring mod, crush and noise. Each loop has a Mod send on the Mix page; everything about it is on Master's third page. The eighth choice in its list is **Clouds**, below.

**How Mod got here, and why it's a send.** I didn't rewrite it. Loopsie compiles `core/AudioEngine/performEngine/PerformModules.cpp` exactly as it is in the CE tree, so the two firmwares run the same code and a fix in one is a fix in the other. On the CE side that engine only runs on the Tracker+ and Mini, because the original Tracker's processor doesn't have room for it next to eight tracks of sampler. Loopsie is a lighter load, but it's the same 180 MHz chip, so there's one Mod for all four loops instead of one each: the cost is fixed no matter how many loops send to it, and it stops running a moment after the last send closes. Of the CE engine's modules, Mod is the only one I took. Its delays, reverb and grains overlap what Echo, Space and Grain already do here, and each would have been more load on the processor for no new sound.

An effect page is one effect (or Tape, Motion or Mix) on one loop, and the whole page is that loop's: it's laid out the way the Tracker lays out its own parameter pages, so there's nothing new to learn to read it. Each knob is a column over its screen key, with the Tracker's footer under it: the knob's name in grey over its value in white. An amount is the Tracker's full-height bar, a white block rising in a dark track (a knob that rests part of the way up, like speed, pitch, tilt and pan, fills away from where it rests); a choice is a list with the white frame on what's chosen. **The red frame is always and only the column the encoder will turn.** The last column is the four loops as a list, each with what it's doing and a line for how loud it is right now; the white frame is on the loop this page is showing, and Up and Down move between them. Along the top, the device on show has the same white frame, and a device that's doing nothing to this loop is greyed; Left and Right move along the chain. Shift + encoder turns the knob on every loop, and while Shift is held every loop in the list is framed to say so; key 8 resets the device (Shift: on all loops). The pads still reach all four loops at once: each row's strip sets this knob on that row's loop, so the grid is where loops are played against each other and the screen is where one is shaped. The Input and Space pages are the same parameter page without the loop list.

Overdubbing works at any speed and in either direction; it needs only Slice off and a direction other than Rnd. Loopsie says so if you try.

### Sound on sound: overdubbing at other speeds

This is the tape trick, and the one a TimeFactor's looper is loved for: turn Speed, overdub, turn it again, overdub again. With the tape off x1.00, or running backwards or ping-pong, the overdub is written **where the head is, at the head's speed and in its direction**. Play over a loop at half speed and a second of playing covers half a second of tape, so back at x1.00 that layer is an octave up and twice as fast. Play over it at x2.00 and the layer comes back an octave down. Overdub with the tape backwards and the layer is backwards once the loop is turned round. Speed can be turned while the overdub runs, through stopped and out the other side, and the write follows it. Layer, repitch, layer: every pass keeps what's under it, at whatever pitch it was put there.

How it works, and why it's built like this:

- At x1.00 forwards nothing changed: the write follows the bar clock, frame for frame, as before.
- Otherwise each block the engine knows where the head is and how far it moves a sample. Every tape frame the write passes gets one value, drawn between the two input samples either side of it. That's what stops holes at double speed (two frames a sample) and stops the same frame being added to twice at half speed.
- Slower than recorded, fewer frames are written than samples came in, so the input's top end is rolled off in proportion first. Without that it folds over when the loop is sped back up.
- Latency is taken off along the head's path, so a layer still lands where it was played against. When the speed changes that point moves, and the write is steered to it over a block instead of jumping, which would leave a gap.
- Undo keeps one run of tape, grown from either end, so a head that turns round mid-overdub is still undone bit for bit. A slice or Rnd would punch holes in that run, which is why those two have to be off.

What it costs: by `make cost`, with everything else on, an overdub is about 94 % of a block at x1.00, 96 % at half speed and 112 % at double. That scenario is the worst case I measure (four loops with filter, drive, echo, reverb, Mod, wow and a modulator each), so on a normal song there's room, but a double-speed overdub over a full chain on every loop is the one I'd expect to hear clicks from on a device. The first take of a loop is still recorded at x1.00; it's the overdubs that follow the tape.

### Perform

Everything above is about setting a loop up. **Perform** is for playing them, and it's laid out like the Tracker's own Perform mode: **a column of pads is an effect, its four pads are four values of it, and each column is pointed at the loops it acts on.** Twelve columns, so twelve effects are under your hands at once. This is the one page where a row of pads isn't a track.

- **Reading the screen:** it's the Tracker's Perform screen with its words changed to effects and loops. Along the top is what each column is doing right now (`---` when nothing). Under that the effect's name runs up the column, then the loops it's pointed at, then its four pads.
- **Pads:** hold one and the column's loops get that value for as long as it's down. Shift + pad leaves it on; the Latch key (lit when on) makes every pad stay on until it's pressed again, the way the Tracker does it.
- **Pointing a column at loops:** touch any pad in the column (or step to it with Left / Right) and the first four screen keys are Loop 1 to Loop 4 for that column. Every column starts on all four. The loops a column is on are written under its name. So Repeat can be on loop 1 alone while Filter works loops 2 and 3 and the echo throws catch everything.
- **Changing a column's effect:** select it, then turn the encoder or use the Effect keys. Each of the twelve effects below comes as two columns' worth, its first four values and its last four, so there are 24 to choose from. Changing a column lets go of whatever it had on.
- **Release all** (the last screen key, or Delete) turns off everything left on.

| Effect | Its eight values |
| :--- | :--- |
| Repeat | The step the loop is on when you press is kept, and its first 1/2, 1/4, 1/8 or 1/16 repeats. Then Rev (every step backwards, the steps in order) and Rev with a 1/2, 1/4 or 1/8 repeat |
| Pitch | −12, −7, −5, −3, +3, +5, +7, +12 semitones, as a tape retouch: every step restarts at that speed |
| Filter | Cutoff from 80 down to 8 |
| Echo | Throws at six depths, then Regen and Hold: the echo feeding itself, keeping what's in it |
| Space | Reverb send, 30 to 100 |
| Mod | Mod send, 30 to 100: throw a loop into the chorus, ring mod or whatever Mod is set to |
| Grain | Grains instead of the tape, at −12 to +24 semitones (0 is the tape scattered at pitch) |
| Crush, Drive | 30 to 100 |
| Wow | Tape wobble, 20 to 100 |
| Level | Cut (silence, with the echo and reverb left ringing), then up to 100. 80 is as recorded |
| Pan | Hard left to hard right |

The columns start as Repeat, Reverse, Pitch −, Pitch +, Filter, Filter lo, Echo, Echo hold, Space +, Grain +, Mod + and Level −. Which effect a column has and which loops it's on are saved in the project, and New puts them back to this.

I tried this page as rows first (an effect per row, eight values each, the left four pads choosing loops). Columns won: twelve effects at once beats four, and four values of each is enough when the other four are a column away.

- **Let go and the loop is where it would have been.** The bar clock never stops, so a stutter held for three beats drops you back in on the fourth. That's the same rule the step locks follow.
- A loop can have one value of each effect at a time. If two columns carry the same effect (Pitch − and Pitch +, say) and both reach a loop, the one you touched last wins.
- Different effects stack: Rev in one column and −12 in another is a slowed-down backwards loop, Cut on two loops with Regen on a third is a breakdown.
- Punches sit on top of the knobs and the step locks. **A scene keeps the ones that are on when you store it**, loop by loop, and launching the scene puts them back on the bar line with everything else: store one scene with loop 1 reversed and the echo held on loop 2, another with nothing on, and move between them. A pad under a finger at that moment counts, since it's what you were hearing. They switch, they don't glide, so Morph doesn't apply to them. A scene from a project saved before this has no punches of its own and leaves whatever is on alone.
- When a scene brings punches, the Perform page shows them as pads left on. If you've since pointed a column away from a loop or changed its effect, a punch that no column can show is let go the next time the page is used, so nothing stays on without a pad to turn it off.
- **They all work on a live track too.** A live track keeps the last bar of its input in a rolling store, written over as the sound goes on, so Repeat stutters what you just played, a low Pitch drags it, Grain scatters it. Rev and a raised Pitch read ahead of the input, which on a ring means the bar before: you get the last bar backwards, or sped up.
- Record, Play, Mute and Undo aren't on the pads on this page (all twelve columns are effects here). The Rec and Play buttons still work, and Pattern is one press away.

How it works: a punch is one more layer in the same place the step locks are read, once per audio block. A pad press is a command through the same queue as every other control, so it lands on the next 128-frame block, about 3 ms, plus however long the main loop takes to see the pad. I haven't measured that on a device.

**A track doesn't need a loop to be useful.** Select an empty track and its Stop key reads **Live** instead (it's also the Source knob on the Tape device). A live track plays the input through its own chain: filter, color, echo, its level and pan, its send to Space. Nothing is kept. That gives you an effected channel to play through next to the loops, or a way to dial in a sound before committing to it:

- Press Rec on a live track and the take is recorded **dry**, while you keep hearing it through the chain. When the take closes, the loop plays through that same chain, so what you heard is what you get, and you can still open the filter back up afterwards.
- While any track is live, the plain input monitor steps aside so the input isn't heard twice. A live track is the monitor: mute it and the input is silent. Once it holds a loop, the plain monitor comes back.
- Clear the loop and the track is live again; the setting belongs to the track, is saved with the project and is part of a scene.
- Nothing is kept for good, but the last bar is kept for the moment (see below).
- The row shows the last four seconds of what the track put out, in amber, scrolling.

The rolling store costs a bar of memory per live track (about 350 KB at 120 bpm, out of the same pool the loops record into; a bar longer than 5.9 s is halved until it fits). It's taken when the track goes live and handed back when Live goes off or a take starts. It only feeds the Perform pads: the Tape and Grain knobs, the direction and the step locks still wait for a real loop.

**The load guard: what happens when it's all too much.** The original Tracker can't run every device on every loop at once (the table at the top and `tools/cost` have the numbers), and a block that isn't ready in time is a click. So the audio interrupt times every block and, when one runs close to its 2.9 ms, gives the engine less to do. It's ordered by what's missed least:

1. **Fewer grains.** Over 85% of a block, the most grains the engine may sound drops by four. A cloud with fewer grains is still the same cloud.
2. **Fewer resonators.** If that isn't enough, each Ring bank loses its top resonator, one every eighth tight block, down to four of the eight. One that's taken fades out over a block; it doesn't cut.
3. **Whole devices, as the last resort.** Only when blocks are actually running over with the first two at their floor: Ring is switched off a loop at a time from loop 4 down, then Grain the same way. Each fades the way it does when its knob is turned to nothing.

Everything comes back when blocks are under 65%, in the opposite order and slowly (one step every 64 easy blocks), so nothing comes and goes. While the guard is holding something back, the System page says what under **Eased to**, and the load log has it in three columns.

By the estimate, the dearest case (everything on four loops, Ring and Grain too) is about 149% of a block untouched, 140% with grains and resonators eased, 119% with Ring off and 99% with Grain off as well. That floor is the chain, Wow and the Mod send on four loops, which the guard never touches. (Those four figures are from before the echo became a shared send; with it they're 137%, 128%, 107% and 87%.) I haven't measured any of this on a Tracker; the log is how to.

Part of the reverb's memory also moved for this: its two diffusers and two shorter delay lines are in the processor's own RAM now (28 KB), where a read costs a fraction of what it does in the loop memory. Same sound, about 3% of a block back whenever Space is on.

**The rows are the audio, simplified.** On the Loops page a loop is drawn as 64 rounded bars, eight to a step, each as tall as that slice is loud: the pattern editor's sample strip turned on its side. It reads at a glance, lines up with the pads, and costs no bitmap upload. Red is a row that's recording (or overdubbing, or counting in), grey one that's stopped or muted. The head follows the tape, not the clock, so a loop going backwards runs right to left, a ping-pong one goes there and back, and a random one hops a step at a time. (I tried rows of eight blocks that fill up instead; the bars say more about what's in the loop, so they stayed.) The waveform proper lives on the one-loop page, where there's room for it. The System page's **Loop** key picks the style: bars, wave, or **line**, which draws the same heights as an outline above and below the middle, the way the Motion page draws a shape. Line applies to the Loops page and the one-loop page; wave only changes the one-loop page. A lane costs about the same to draw either way (130 display-list words).

### The radio as the input

The original Tracker has an FM radio, and on the board it shares the codec's line input with the jack through a switch: the input is one or the other. So the radio doesn't need a mode of its own. Pick it as the **Source** on the Input page and it *is* the input, for everything the input does: any of the four tracks can record it, a live track plays it through its chain, overdubs take it, and Rec from Both mixes it with the loops.

- **Source** (first knob on the Input page): Line in or Radio. Radio powers the tuner up and flips the switch; Line in flips it back and powers the tuner down.
- **Station** (second knob): turn to tune, a channel at a time. Shift + turn seeks to the next station the radio can hear, and the knob then shows where it stopped. Tuning waits for the knob to rest for a moment, so sweeping the band doesn't send the tuner a command per channel.
- Source and Station are saved with the project.

- **Region** (Config → Settings, or S.Rec twice; last knob): Europe, Americas, Australia or Japan. It sets the tuner's band, how far apart its channels are (100 or 200 kHz) and its de-emphasis, so pick where you are. The Station knob steps by the region's spacing and shows the channel the tuner really landed on.

The radio did not tune at all before this: the tuner's driver needs a region before it knows its band, and Loopsie never gave it one, so every tune was refused and the radio sat on 87.5 MHz. That's fixed in the code and the setting is checked in the simulator, but the simulator has no radio, so tuning itself is not confirmed on a Tracker yet. If a tune fails three times the screen now says "The radio isn't answering" instead of showing a station it isn't on.

What I haven't done: station names (RDS), and a level for the radio separate from the line input's.

### The folder on the card

Everything Loopsie keeps is in `/Loopsie` on the card: projects, recordings, presets, logs and the settings file. It was `/Looper` before the firmware had its name. The first time this build starts it renames an existing `/Looper` to `/Loopsie`, so nothing is left behind. If both folders are already there it leaves them as they are and uses `/Loopsie`.

### This Tracker's settings

Some settings belong to the Tracker and the room, not to a song: the input source, the radio's region and station, input level, monitoring, click level, latency, the MIDI settings, when Rec waits for sound, and how loops are drawn. They're kept in `/Loopsie/settings.txt`, written two seconds after one of them stops changing, and read at power-on. A project doesn't change them when it loads, and New leaves them alone. (Before, they were saved in each project, so they came back at their defaults at every power-on until a project was loaded.)

While adding it I found Loopsie never set that switch at all, and relied on where the platform's start-up left it. It now selects the jack explicitly at start-up.

### How many loops: 1 to 4

The System page's fifth key, **Loops**, sets how many of the four tracks are in use. The rows past that number switch off: they show as Off on the Loops page, their pads say so, and the engine gives them no recordings. A loop that holds something has to be cleared before its track can be switched off; the setting never throws audio away. It's saved with the project.

Today that's a way to make Loopsie a one, two or three-track machine. What it's for is the processor budget: the load estimate says the full chain on four loops is at the limit of the original Tracker, and with two loops in use there's twice the room for each. The engine has the number (`Engine::activeTracks()`), and the plan is for the expensive parts to size themselves from it, more grains per loop when there are fewer loops, for one. That part isn't built; the grain count is still fixed at six a loop.

### Resampling: a track can record the other loops

Each track has a **Rec from** knob, the last one on the Tape device: **Input**, **Loops** or **Both**.

- **Input** is the line input, as before.
- **Loops** records the other loops as you hear them: through their filters, color and echo, at their levels and pans, with the Space and Mod returns. The recording track leaves itself out, so overdubbing onto it doesn't feed back.
- **Both** is the input and the loops together, for playing along while you bounce.

Everything else about recording stays the same: Rec starts the take, Rec again closes it on the bar line, Rec on a loop that exists overdubs, Undo takes the overdub back. What's not recorded is the dry input monitor (unless it's Both), the click, and the master level.

Why I wanted it on this hardware: **a resampled loop is a loop whose effects cost nothing.** Bounce three loops with grains and echo onto the fourth, clear the three, and the same sound now plays as one plain loop, which by the load estimate is a few percent of a block instead of most of one. It's also how you get past four tracks.

The copy lands on exactly the frames it's a copy of. The engine writes a resampling track at the end of each block, from that block's own mix, and a test plays the source and its copy together and checks they add up to twice the level. A block out, at the test's 220 Hz, they'd nearly cancel. With Both, the loops are the part that's placed exactly; the input is placed as if it had no codec delay, so the Latency setting doesn't apply to it.

**The whole of it in one press: Shift + a row's Rec pad, on the Loops page.** On an empty loop that sets Rec from to the other loops, starts the take in step with them, and closes it by itself after as many bars as the longest loop playing, so everything in it has come round once. Then it puts Rec from back to what it was. It's the steps above, which I kept getting wrong live: choosing the source, starting on time, counting bars, closing. The Shift legend shows **Bounce** under the Rec pad of every empty loop.

It doesn't mute what it recorded from: after a bounce both are playing, so it's louder until I mute or clear the sources. That's on purpose. Which of them to drop is a musical choice, and a bounce I don't like is one Clear away while the originals are untouched.

## Names

**Name** on the Projects page names the project that's open, and **Name** on the loop editor (S.Edit, key 5) names the selected loop. Either opens a keyboard on the pads: four rows of twelve, drawn on screen as it lies under your hands, the way the tracker firmware does it. The bottom row ends with Space, Delete, abc and OK; the encoder rubs out or repeats the last letter.

A project's name is the second line of its `project.txt`, so the Projects page can show every slot's name by reading the first few bytes of each file. A loop's name is a label on the corner of its waveform on the Loops page, and the loop editor's top bar says which loop it's editing. Old projects have no names and load as before.

A loop loaded from the browser names itself after the file (`Break 120.wav` becomes "Break 120"), because that's what I'd have typed anyway. Copy takes the name along, and Clear takes it away with the audio.

## Song: Song pressed twice

The Tracker has a Song page that plays patterns in a list. This is the same page with scenes where it has patterns: up to sixteen rows, each a scene and how many bars it lasts, played from the top and round again.

- **Pads 5–12 write it.** Tap a scene's pad and it goes on the row under the cursor, which moves on. Tapping scenes in order is the arrangement.
- **Encoder**: the row's length, 1 to 32 bars. **Shift + encoder**: the row's scene. **Up / Down** walk the list. **Insert** and **Delete** (keys 2 and 3) open and close a row.
- **Play song** (key 1) starts from the top at the next bar line. The row that's playing is white with a line for how far through it is; the next one blinks amber in its last bar.

Launching a scene by hand (a pad on the Scenes page, or a MIDI program change) stops the song where it is, so the two never fight over what plays next.

It runs in the main loop, not the audio interrupt. The engine already knew how to bring a scene in on the bar line; the song watches the bar go by and asks for the next row's scene one bar ahead. It's saved with the project as `o row scene bars` lines.

## Loop points: S.Edit

S.Edit opens the selected loop's waveform with two flags on it, Start and End. What's between them is what plays; the rest is dimmed and kept. Nothing is cut: the points are two knobs saved with the project, and **Whole loop** (key 8) puts them back.

- **Start** and **End** (keys 1 and 2) pick which flag the encoder moves. Pads 5–12 drop it on an eighth of the loop.
- **Snap** (key 3) moves in sixteenths of the loop, or 1/128 with Shift. Off, the encoder moves one pixel of the view, or one unit (1/38400 of the loop) with Shift, which is how you find a zero crossing.
- **Zoom** (key 4) is ×1, ×4, ×16 around the flag you're moving.
- **Play** (key 6) starts and stops the loop from here.
- **Name** (key 5) names the loop.

The engine treats the trimmed region as a window: it already fades the edges of a window and wraps inside it (that's how Slice works), so a trimmed loop gets click-free ends without new code in the interrupt. The shortest region is 512 samples.

### Importing a tracker project

**File** twice is **Import**. It lists the tracker projects in `/Projects` on the card. Open one and there's a row for each loop: a **pattern** and one of that pattern's **sample tracks**. The encoder changes whichever of the two is framed (keys 1 and 2, or left/right), up/down or **Next loop** moves between loops, **Off** leaves a loop out and **Auto** gives every loop a track of the pattern under the cursor. The strip underneath shows that pattern's eight tracks with how many notes each has; tracks with only MIDI notes, or none, can't be picked.

**Import**, pressed twice, starts a new looper project at the tracker project's tempo, renders each chosen track to a WAV in `/Loopsie/Import`, loads it into its loop and goes back to Loops. A 32-step pattern comes in as two bars, a 16-step one as one; a length that isn't whole bars comes in at its own length. After that they're ordinary loops, and nothing of the tracker project stays in memory.

How it works, and why it's built this way: Loopsie doesn't run the tracker's engine. That's a real-time audio graph tied to the whole tracker firmware, and it wouldn't fit beside Loopsie on the original Tracker. What a loop needs is one pass over a track's steps with no deadline, so `source/import/TrackerRender` reads the tracker's own files (`project.mt`, the `.mtp` patterns, `.pti` instruments, and the older `.mti` with a WAV beside it) and plays them the way the tracker's code does: a track is one voice, a note cuts the one before, and the pattern is run through once before the pass that's kept, so a note still ringing at the end of the pattern is ringing at the start of the loop.

What it plays:

- One-shot, forward, backward and ping-pong loops, slice and beat slice, with the instrument's tune, fine tune, volume, pan, volume envelope, filter, overdrive and bit depth.
- Step volume and micro-move, note off, fade and cut.
- Step effects: volume, pan, tune, fine tune, glide, slide, roll, chance, gate, position, slice, reverse, the three filters, overdrive, bit depth, micro-move, and tempo, swing and break from any track of the pattern.

What it doesn't, and says so when the import ends: wavetable and granular instruments, chords and arpeggios, the random effects, LFOs (an LFO on volume plays flat), and the delay and reverb sends. The mixer's track volumes aren't applied either: levels are the instruments' own. Roll's volume ramps and the overdrive curve are close rather than exact.

I check it with a host test (`tests/import_test.cpp`) that builds a project in memory from the tracker's file layouts and measures the render: where notes land, their pitch, level and pan, loops and releases, slices, the filter, a tempo change, and both older file formats. It hasn't been compared against a real Tracker playing the same pattern yet.

### How the tape keeps its sound

A few things in the engine are there for sound quality, and I measure each in the host tests:

- **Off its recorded speed, the tape is read through four frames** (a Catmull-Rom curve) instead of two. At half speed a 6 kHz tone used to come out with -26 dB of junk beside it; now it's -45 dB (-78 dB at 1 kHz). It costs about 2.5 % of a block per off-speed loop, so it's the first thing the load guard gives up and the last it brings back: under pressure the read goes back to two frames, which is duller but never clicks.
- **A slow overdub is low-passed before it's written**, fourth order, just under what the slowed tape can hold. Without it, treble played over a half-speed loop folds over when the loop is sped back up: 15 kHz went from -9 dB of aliasing left on tape to -27 dB.
- **Layers press into a ceiling instead of clipping.** An overdub sums onto the tape as before up to three quarters of full scale; past that the sum is squeezed into the room that's left. Overdubbing silence still leaves the tape bit for bit.

### The spot: scroll through the loops, and overdub from a place

**Spot** (key 7) puts a third, red flag on the waveform and hands it the encoder. Two things come of it.

**Scrolling.** While Spot is chosen, turning the encoder moves the loops to where the flag is. All of them move together, so what you hear as you turn is the song at that place, every loop that isn't muted (solo one with Shift + S.Play to hear it alone). With the loops playing it's a scrub: turn, listen, turn. Stopped, it sets where Play will start from, once. Snap decides how far a click goes: sixteenths of the loop with it on, a pixel of the view with it off, so zoom in for fine work. The pads drop the flag on an eighth.

**Rec from the spot.** With Spot chosen, Rec doesn't start an overdub where the loop happens to be. The loops go back a bar, the click counts that bar in whether the metronome is on or not, and the overdub starts at the flag. Rec again ends it; Rec during the lead-in calls it off. It's an ordinary overdub from there on: it can be undone, it follows the tape's speed and direction, and it takes whatever **Rec from** says, so a loop can pick a place and record the other loops from it.

**Rec waits** (S.Rec twice, key 5) is recording that starts on sound: Off, or a level from -48 dB to -18 dB. With it on:

- A first take doesn't start when Rec is pressed (and there's no count-in): the loop reads Count and "waits" until the input passes the level, and the take starts in that block, so the note that set it off is in it.
- Rec from the spot doesn't use a lead-in: the loops stand at the flag, stopped, until you play, then start from there with the overdub running. Play starts them by hand instead.
- It only applies when the input is what's being recorded. A loop set to record the other loops starts when it's told to.

Why the loops all move: one loop jumping alone would land it out of step with the others for good (the pad strip's jump stays in time only because it keeps its place within the eighth). Moving the bar clock keeps every loop where it belongs against the rest, which is also why scrolling plays them all. The lead-in is counted down in frames, not read off the tape, so a loop that's exactly a bar long still goes once round before the spot.

## One loop: Pattern again

The Loops page is the overview. Press Pattern a second time and the selected loop gets the screen to itself: its waveform, drawn from the samples in view, its chain spelled out with the devices in use lit, and its eight steps written out underneath with whatever notes and effects they hold. System → **Loop** swaps the waveform for 64 rounded bars, the pattern editor's sample strip turned on its side, if you like that better. Pressing a pad on another row, or Up / Down, moves the focus to that track; the pads keep working for all four.

- The screen keys are the things you do to one loop: Overdub, Play / Stop, Mute, Undo, **Direction**, Speed, **Zoom**, Level. The encoder turns Level, or Speed after pressing its key.
- **Direction** steps through Forwards, Reverse, Ping-pong and Random; it's also the last knob on the Tape device. Reverse plays the loop from its end. Ping-pong goes there and back, turning round at each end, so the loop takes two passes to repeat. Random plays one whole step of the loop at a time, picked afresh on every step, which keeps it on the beat while shuffling the order. Every track has its own direction and speed, so one loop can run backwards at half speed under three that don't, and all of them stay tied to the one bar clock. Anything but forwards is marked `rev`, `pong` or `rnd` on the Loops page, step locks follow the spot of tape being heard, and scenes remember the direction. (Overdubbing needs the tape forwards at x1. On a loop long enough to be paged from the card, Random can jump to audio that isn't in memory yet and leave a gap until it arrives; I haven't measured how often.)
- **Zoom** steps through x1, x2, x4, x8. Zoomed in, the view follows the head a half, quarter or eighth of the loop at a time, the strip under the lane shows which part it is, and the waveform is drawn again from the audio in view, so it shows more the closer you get.

## Step locks: Note, FX1, FX2

This is the part that's borrowed from what the Tracker is. A tracker row has a note and two effects; here a loop is eight steps (the same eighths the pad strip shows) and each step can hold a note and two effects. They're written on a spot in the loop and act every time the loop passes through it. Nothing is rendered into the audio: take a lock off and the step is what you recorded.

- **Note** opens the pattern: steps run down the screen, the four loops are the columns, and a cell reads note, effect, effect, as a Tracker row does. Up / Down walk the steps; Left / Right cross a loop's three fields and then go on into the next loop, the way the Tracker's own pattern does. An amber mark by a cell is where that loop is playing. This used to be behind Shift + Note; it's the first thing Note shows now, because it's the view a Tracker player already knows.
- **Shift + Note** turns it on its side: the four loops, faint, cut into their steps, with the locks written on them and the amber line as the tape head. Same data, same keys.
- In the Note field: press a strip pad to pick the step, turn the encoder for semitones (±24), or use the screen keys for the usual intervals. The same key again takes it off.
- **FX1** and **FX2** are two effect lanes. Pick the step, press a screen key for the effect, turn the encoder for its amount: Reverse, Repeat (the first 1/2 to 1/16 of the step, stuttered), Cutoff, Crush, Drive, Echo and Space (throws), Level (0 is a cut). If both lanes set the same knob on a step, FX2 wins.
- Delete clears the step, Shift + Delete clears every lock on the track.

### Patterns: eight sets of steps a loop

A loop doesn't have one set of eight steps, it has eight of them: patterns 1 to 8, each with its own notes and effects. One plays at a time, and each loop picks its own, so loop 1 can be on its third pattern while loop 2 stays on its first. It's the Tracker's idea of patterns at the size of this instrument.

- **Shift + a pad in the loop's row** picks pattern 1 to 8 for that loop. **Shift + the encoder** steps through them for the loop the cursor is in. Hold Shift and the overlay names them.
- **Copy** copies the pattern that's playing into the loop's next empty one and switches to it: the usual way to make a variation is Copy, then change two steps.
- A pattern picked while the loops run starts **at the next bar line** (the column header shows `1 > 3` in amber until it does); with the transport stopped it changes at once.
- The header over each column says which pattern that loop is on.

Why eight, and why per loop: a pattern is 24 small words, so eight for four loops is under 2 KB, and nothing about it runs in the audio path until it's picked. Per loop rather than one pattern number for all four because the loops are different lengths and do different jobs; a scene is the thing that names a pattern for every loop at once.

**A note is a tape retouch, not a pitch shifter.** For the length of the step the tape runs faster or slower from the step's start, so +12 gets through twice as much audio and runs on into what follows, and −12 only gets halfway. Reverse plays the step from its end backwards. When the step is over the head is put back on the bar clock, so the loop never drifts. That's deliberate: it's what varispeed on that one spot of tape would do. (The Grain device is still there for pitch that keeps its length.)

Overdubbing isn't affected: recording follows the bar clock, not the retouched head. Patterns are saved with the project and cleared with the track.

### Patterns from anywhere: hold Pattern

Shift + pad only works on the step pages, and the place I want to change patterns is while I'm playing. So: **hold Pattern and press a pad** in a loop's row, on any page, and that loop goes to pattern 1 to 8 on the next bar line. While Pattern is held the pads show each loop's pattern (bright where it is, blinking where it's going), and after a moment the screen draws them. On the Loops page a lane says `P3` once its loop is off pattern 1, and `P1>3` while a change waits for the bar.

**The pad of the pattern the loop is already on takes it back to the one before.** That makes a variation a thing I drop into and out of on one pad: hold Pattern, pad 3, and later pad 3 again.

A tap of Pattern is still the Loops page (and again, the loop on its own). The page change happens when the button comes up, and only if no pad was pressed in between; that's the one thing that moved, and it's a few milliseconds.

### A run of patterns: Pattern + two pads

Eight steps is a short phrase. With **Pattern held, two pads of a loop's row held together** make the loop step through the patterns from one to the other, the next each time the loop comes round, and back to the first after the last. It's the pad rule again: one pad is a pattern, two are every pattern between them. The lane's label reads `P3 of 2-4` while it runs, and with Pattern held the pads of the run are lit.

- The run starts from its first pattern on the next bar line. It moves on at the loop's own start, so a two-bar loop spends two bars on each.
- Picking one pattern by hand ends it. So does launching a scene, since a scene names one pattern a loop.
- A run is something I play, not something that's saved: the project keeps the patterns and which one each loop is on, not the run. (A song row can't ask for one either. If that turns out to matter it wants a place in the scene.)
- What I write while a run is going lands on whichever pattern is playing at that moment, which is easy to get wrong. I stop the run to edit.
- A once-only Rec lock is armed again every time its pattern comes round in a run.

### Chance: a lock that fires some of the time

**Shift + the encoder** on a step page sets how often the lock under the cursor fires: every time, or 88, 75, 63, 50, 38, 25 or 13% of the time. The dice are thrown each time the step is entered, separately for the note and for each of the two effects, so a step can have a certain note and an uncertain reverse. A lock left to chance is drawn greyer with a `?` after it, and the line at the top right gives the percentage. With a run of steps chosen they all get the same chance.

It's the cheapest variation there is: one pattern that doesn't play the same twice, without spending a second pattern on it. It works on a Rec lock too, which makes an overdub that happens on some passes.

How it's stored: in the top three bits of the step's word, which no note or effect reaches. Zero means always, so every project written before this plays as it did.

What moved to make room: Shift + the encoder on these pages used to step through the loop's patterns. Patterns are still Shift + a pad there, and Pattern + a pad anywhere.

### Rec locks: steps that overdub

A step can carry a **Rec** lock: when the loop reaches it, the loop overdubs, as if I'd pressed Rec, and it stops at the first step that has none. So a run of locked steps is one punch-in with a start and an end, and it's one undo.

- **Writing one.** On a step page, choose the steps (one pad, or two held for a run) and press **Rec**. It goes in the effect field the cursor is in, or FX 2 if the cursor is on the note. Rec again on a step that has it takes it off. That's why Rec doesn't record on these pages: it writes, the way it arms writing in the Tracker's own pattern. To record by hand, Rec on any other page, or a pad on the Loops page.
- **Once or always.** A new lock reads `Rec 1`: it fires one time and is then spent. Turn the encoder and it reads `Rec`: every pass. Always is for building a texture up pass after pass, or for a loop that keeps re-recording part of itself from the other loops (set **Rec from** on the Tape page).
- **Arming it again.** A spent lock is good again when the loop's pattern is picked (the same one counts, coming back from another), or when the step is rewritten. That's what makes it playable with the gesture above: I keep the Rec locks on pattern 2, hold Pattern and hit pad 2 to punch in on the next bar, and hit it again to go back.
- **What it won't do.** It only overdubs: an empty loop has no length yet and so no steps, and the first take is still mine to start and close. It needs the transport running. Like any overdub it can't start while the loop is on Random or sliced. And undo keeps one overdub, so with Always only the last pass can be taken back.
- **Stopping it by hand.** Rec (a pad, a note, the pedal) during a locked overdub ends it, and the lock doesn't overrule me until the next locked step is entered.

A scene stores which pattern each loop is on, so a scene, or a row of the song, can bring a recording pattern in. That cuts both ways: a scene I've forgotten about can start an overdub. Once limits what that costs.

## Scenes: Song

A scene is everything about the four tracks except their audio: which loops play, mutes, every knob of every chain, and which pattern each loop is on. There are eight, on the eight screen keys.

- A key on an empty slot, tapped twice, stores what's happening now. The first tap asks ("Again?" on the key), the second stores; the ask lapses after a couple of seconds or when you touch another slot, so a brushed key can't write a scene. A key on a stored scene launches it **at the next bar line** (straight away if the transport is stopped). Shift + key, twice, stores over it. Delete empties the last one touched.
- The page shows each scene as a column: a square per track (filled plays, hollow is stopped, grey is muted), the chain devices that are doing something, and marks where the steps have locks.

- **Morph**: the encoder on this page sets how long a launched scene takes to arrive: off, 1, 2, 4 or 8 bars. With it on, the scene still starts on the bar line, and the mutes, play states, step locks and every *choice* (which effect, filter mode, direction, sync) change right there. The knobs that are amounts (cutoffs, mixes, sends, levels, the tape speed) glide from where they are to where the scene has them, over those bars. Turn one of them by hand on the way and it's yours: the glide lets go of it. Morph is saved with the project, and the Song page's scenes morph the same way.
- **Morph by hand**: hold one stored scene's key, then a second, and the encoder moves between them instead. The first one held is A, the second is B; fifty clicks cross from one to the other (ten with Shift). Every knob that's an amount goes to its place between the two scenes at once, as you turn. What's a choice (an effect, a mode, mute, playing, the Perform punches) is A's below the middle and B's from the middle on, and the pattern changes on the next bar line. Let go and it stays where you left it: the line under the scenes shows the pair and the place, bright while you hold them and grey once parked. Hold the same two again to carry on from there. A blend isn't a scene until you store it to a slot, which keeps whatever is sounding. Launching or storing a scene ends it.

Why it works like that: a scene used to be a hard cut, which is right for a drop and wrong for a build. Gliding everything isn't possible (there's no halfway between Filter and Drive), so the rule is "amounts glide, choices switch". The glide is computed once per audio block for the knobs that differ and costs nothing when no morph is running.

**A scene names patterns, it doesn't keep its own copy of the steps.** That changed with patterns: a scene used to hold a snapshot of every lock, so fixing a step meant storing the scene again. Now the scene says "loop 1 on pattern 3", its cell on the page reads P3, and an edit to pattern 3 is heard in every scene that uses it. Projects from before are brought over when they load: each old scene's locks go into a pattern (one that already matches, or the loop's next empty one) and the scene points at it.

That's how four loops become a song: the verse is one scene, the breakdown is the same loops with two stopped, a filter closed and a reversed step.

## Long loops

The Tracker has 16 MB of loop memory: about 83 seconds of stereo shared by four tracks and their undo. That's fine for bar loops and nowhere near enough for long takes, so loops can be longer than memory:

- The engine keeps a loop as a table of 0.37 s chunks. A pager in the main loop keeps the chunks near each tape head in memory and moves the rest to a working file per track on the card (`/Loopsie/live/`). It reads ahead of the head in whichever direction it's moving.
- Nothing touches the card until memory runs low. Short loops behave exactly as they would without it.
- A chunk only leaves memory when the card holds an identical copy, and the audio side refuses to let go of anything under a head. An overdub pass longer than memory carries on without undo rather than stopping.
- The longest loop is 6 min 20 s per track (the size of the chunk table).

What it costs: a jump (pad strip, slice) to audio that's on the card plays a short gap until it's fetched, and grains only see the part of a long loop that's in memory. A note lock on a long loop can do the same thing: at +24 the head covers four steps' worth of tape in one, and can outrun the read-ahead. The System page counts gaps. How well this holds up with four long tracks depends on the card's real speed, which is exactly what the card test is for.

## Recording the output: Shift + Rec

Shift + Rec records everything that comes out of the Tracker (the loops, their effects, the echo and reverb, the input if Monitor is on, but not the metronome, which stays in your ears and out of the file) to a stereo 16-bit WAV in `/Loopsie/Recordings`. The file is named after the project and numbered: `DUSK 01.wav`, `DUSK 02.wav`; a project with no name gives `Take 01.wav`. While it runs, the top bar shows a red **REC** and the time. Shift + Rec again stops it and says where it went. It also stops by itself before the card is handed to USB and before power-off, so the file is always closed properly.

How it works, and why: the audio interrupt may not touch the card, so the engine copies each finished block into a ring (65,536 frames, about a second and a half) and the main loop empties the ring into the file between its other jobs. If the card stalls for longer than the ring holds, blocks are dropped and counted rather than overwritten, and the message at the end says so. The WAV header is written with a length of zero and patched when the take is closed.

What it costs: the ring is 256 KB taken from loop memory, about a second and a half off the total, whether or not you ever record. I think that's the right trade: without it the only way to keep a performance was a cable into another recorder.

## Projects

A project is a folder on the card, `/Loopsie/01` … `/Loopsie/32`: one stereo 16-bit WAV per track and a `project.txt` with every knob, pattern and scene. (In the file, `s` lines are the playing pattern's steps, `q` lines the other patterns', `r` which pattern a loop is on and `f` which patterns a scene names. A file without them loads as it always did.) The WAVs are ordinary files: they open in a DAW and load as samples in the tracker firmware. Saving and loading run in slices while the loops keep playing.

## Samples: S.Load

S.Load opens the card. It's the Tracker's Sample Loader in Loopsie's terms: a WAV from any folder becomes a loop, and the other loops keep playing while it loads.

| Control | What it does |
| :--- | :--- |
| Encoder, Up / Down | Move through the list: folders first, then WAVs, each in alphabetical order |
| Right | Into the folder, or on a file, hear it |
| Left, key 8 (Back) | Up one folder, with the cursor back on the folder you left |
| Key 1 | Open the folder, or Load the file into the loop named under key 5. If that loop already holds something it asks twice |
| Key 2 (Preview) | Play the file, or stop it |
| Key 3 (Auto play) | Play each file as the cursor rests on it |
| Key 4 (Fit) | Bars or Free (below) |
| Key 5 (Into) | Which loop it loads into |

It starts in `/Samples` if the card has one, which is where the tracker firmware keeps them, and remembers where you were. The right-hand side says what's under the cursor: length, rate, bit depth, mono or stereo, and what it would become as a loop.

**What loads.** 8, 16, 24 and 32 bit PCM and 32 bit float, mono or stereo, at any sample rate, including the "extensible" header DAWs write for 24 bit files. The decoding is the tracker firmware's own: Loopsie compiles `core/FileManager/AudioDataUtilities.cpp` as it is, so a file that loads there loads here. The rest of the tracker's file manager is built around instruments and projects Loopsie doesn't have, so the browser, the WAV chunk walk and the change of sample rate are Loopsie's (`source/ui/BrowserPage.cpp`, `SampleFile.cpp`). I do the rate change myself for two reasons: the tracker converts a whole sample in memory and a loop can be minutes long, so it has to work a slice at a time without a click at each slice edge; and I used a tighter interpolation curve (Catmull-Rom). In the host test, a 48 kHz file of an 882 Hz tone comes out within 0.01 % of full scale of the tone itself; with the tracker's cubic it was 0.55 %.

**Fit.** A sample is rarely a whole number of bars. With Fit on Bars and other loops running, it's cut or padded with silence to the nearest whole number of bars, so it stays in step. On Free it keeps its own length and drifts against the others, which is sometimes what you want. If nothing else is playing, the sample sets the bar, the same as a first take does. The longest loop is still 6 min 20 s; a longer file loads its start.

**How it gets in.** The same way a project does: a chunk at a time, with the pager moving what doesn't fit in memory to the card, so a long file doesn't need to fit in RAM. A loaded sample is an ordinary loop afterwards: overdub it, reverse it, grain it, save it with the project.

**Preview** plays straight to the output at a fixed level, after the loops and their effects, and nothing records it. It's fed from the card by the main loop through a 186 ms buffer, so if the card is busy paging long loops a preview can stutter; the loops themselves can't.

## What isn't here yet

- Following an incoming MIDI clock, MIDI control changes, the mic as a source.
- The page behind S.Play.
- In the sample browser: deleting or renaming files, and stretching a sample to the bar instead of cutting or padding it.
- Editing in the one-loop view beyond what's there: trimming, moving the loop start, a cursor to place locks without leaving the page.
- Steps finer than eighths. Eight a loop is coarse once a loop is more than a couple of bars; 16 and 32 with the strip as a window is the next step.
- Morphing between scenes, and chaining them into an arrangement.
- The plan's "hold a key and turn" gesture, and its single binding table that generates the control reference; the controls currently live in `source/ui/App.cpp` and the pages.
- A card pulled while long loops are playing from it: the audio that was on the card is gone, and Loopsie doesn't yet say so.

## Layout

```
looper/
  source/engine/   Engine (tracks, clock, record/overdub/undo), Fx, Pager, Params. No hardware, no heap.
  source/ui/       Gfx (display lists), pages (StepPages: Note, FX and Scenes; BrowserPage: samples), App (the panel),
                   Project, CardReels, SampleFile (a WAV as loop audio)
  source/app/      LooperMain: the Tracker interface platforms/mk66 links against
  host/            the simulator build (platforms/host with Loopsie in place of core/)
  tests/           engine_test, pager_test, sample_test, sim/ scripts
```
