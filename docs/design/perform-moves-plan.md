# Perform moves: playing and recording sound manipulation on any track

Status: plan, nothing built yet. Mockup: [`perform-engine-screen.png`](perform-engine-screen.png). Branch `design/perform-moves`, off `main` at v1.1.0.
Devices: Tracker+ and Mini first. The Original gets the parts that fit its RAM (§7).

---

## 1. What I'm after

I like how a Torso S4 feels: you lay material down, then you *play the sound itself*, reaching in and pulling it apart while it runs. Then you keep what you did. The Tracker can't host the S4, and I don't want to copy its engine, names or layout. What I want is the *feel*, built from what the Tracker already is:

- **Any track.** Drums, a looped phrase, a synth part, a resampled vocal. I don't want a "drum mode". If a track makes sound, you can perform on it.
- **On the device.** Nothing that needs a computer, a second app or an SD card streaming in real time.
- **Recorded.** A move you make while the pattern plays shouldn't vanish when you let go. It's kept, it plays back, it can be edited or undone, and it can be bounced to audio.

So the plan answers three questions: what can be manipulated, how you play it, and how it's recorded. The key decision comes first, because everything else follows from it.

---

## 2. The key decision: record the moves, not only the audio

There are two ways to "record a performance":

1. **Record the audio.** Simple to explain, but on this hardware it means RAM-only takes (my tape plan already ruled out streaming to the card, §2.6 there). A take is also frozen: you can't fix one bad filter sweep without redoing the whole take.
2. **Record the moves as data.** Every pad press, release and encoder turn in Perform is stored with its time in the pattern. On playback the sequencer replays them through the *same functions* the pads call. That's a few kilobytes, and it stays editable.

I'm going with **moves first, audio second**. The code makes this cheap:

- Perform already funnels every manipulation through one interface. Each perform FX is a `cPerformFx` with a `setFunct(track, value)` and a `clearFunct(track)` (`core/interface/performanceMode/performanceFx.h`). If I record "slot 3 → value 40 on tracks 1, 2, 5 at tick N" and "slot 3 released at tick M", replaying it is calling those two functions at those ticks. I don't need a new parameter system.
- **The exporter renders offline through the real sequencer.** `mtAudioExport::updateRender` (`core/Exporter/mtAudioExport.cpp`) loops `sequencer.tick()` → `engine.update()` in the main loop, faster than real time. If move playback hangs off the sequencer tick, **Render Selection bakes recorded moves into audio automatically**, deterministically, with no new recording path. You get audio when you want it and editable data until then.
- Audio capture still has a place, for the jam you didn't arm (§5.3). It's the second tool, not the foundation.

Today Perform records nothing: Rec in Perform only toggles slot edit state (`functRecAction` → `toggleEditState`, `fPerformance.cpp`). Every move is gone when you let go. That's the gap this fills first.

---

## 3. What can be manipulated

### 3.1 What exists today (no new DSP)

Perform's 12 slots already reach most of the voice chain (`AudioVoice`: player → bit depth → filter → amp → mirror → pan) plus the sends:

| Area | Perform FX today |
| :--- | :--- |
| Level and space | Volume/velocity, panning, delay send, reverb send |
| Tone | LP, HP and BP cutoff, overdrive, bit depth, tune |
| Playhead | Sample position, sample end, playback direction (`>>>`/`<<<`), granular and wavetable position |
| Motion | Volume, panning, finetune, filter and granular/wavetable LFO speed |
| Sequencer | Step repeater (16 bars to 1/16), pattern play mode (fwd, back, random, 20 orders), pattern length |
| Synths (IMX) | S1–S3 reverb and delay sends, six macros per part |

That's already a lot. Recording it (phase 1) gives most of the "pull the sound apart and keep it" feel before I write any DSP.

### 3.2 What's missing: manipulating the *audio*, not the instrument

Everything above changes how a voice is *triggered* or *filtered*. What gives the S4 its character is grabbing the sound that's already playing (smearing it into grains, dirtying it, bending it, echoing it) regardless of what made it. On the Tracker that has to be an audio effect, because a synth part, a sliced loop and a one-shot are all different inside, but they're all just audio after the fader.

So I'm adding a **perform engine** with four modules (§4.2) and **a send of its own**, next to delay and reverb:

- **Its own send, not the reverb's.** Each source (the 8 sample tracks, the 3 synth parts and line in) gets an *engine send*, and a routing matrix decides how much of it reaches each module (§4.3). Your reverb and delay send settings mean what they always did.
- **It runs in the reverb's place, using the reverb's resources.** The Polyverb has 64 KB of buffers (`internalRamReverbBuff` and `externalRamReverbBuff`, `REVERB_MEMORY_SIZE` = 32 KB each) and its share of the audio block. With the engine on, the Polyverb doesn't run, and all of that goes to the engine. The reverb sends are kept but have no effect while the engine is on, and the instrument screen says so. The master short delay is a separate send and stays. Longer grain and delay buffers are borrowed from sample memory, only while the engine is on.
- **Off means untouched.** With the engine off, the Polyverb runs exactly as now and the output is bit-exact with `main`.

If phase 0 shows enough CPU and RAM on Tracker+ for both, running the engine *alongside* the reverb is the obvious upgrade. The separate send makes that possible later without changing anyone's project.

**Why per source and not per instrument.** Delay and reverb sends live in each instrument (`reverbSend` in `strInstrument`). That struct is fixed at 372 bytes (`AGENTS.md` §3), so there's no room for another send in it. I don't want one there anyway: routing is about the mix, so it belongs to the track. Swapping a track's instrument shouldn't pull it out of the engine. The send levels and the matrix are saved in the project's engine sidecar (§4.4).

### 3.3 Moving values, not only fixed ones

Each perform slot holds four values, one per pad row. I want a row to be able to hold a **shape** instead of a number: a synced ramp up or down, a triangle, or a random step, over 1/4 bar to 4 bars. Hold the pad and the value moves; let go and it returns. That's where "manipulation" turns into "performance": you're playing a movement, not a setting. It's built on the existing perform values, so a shape row is recorded and replayed the same way as a fixed one.

---

## 4. How you play it

There are two surfaces: Perform, as today, and a new engine screen.

### 4.1 Perform (extended, not replaced)

The 4×12 pad grid, the track buttons and the slot model are already a good surface, and people's muscle memory is there.

| Action | Today | Planned |
| :--- | :--- | :--- |
| Hold a pad | Apply that row's value to the selected tracks | Same, and recorded when armed |
| Turn an encoder on a held slot | Changes the value | Same, and recorded when armed |
| Rec | Toggle slot edit state | **Unchanged.** I'm not moving it. |
| Shift+Rec | Same as Rec (Shift is ignored) | **Arm moves.** Matches Shift+Rec = arm in the tape plan, so it's one gesture across the firmware. |
| Arm, then press pads while playing | n/a | Records into the current pattern's moves; the loop keeps overdubbing |
| Shift + slot pad while armed | n/a | Clears that slot's recorded moves in this pattern |
| Undo the last pass | n/a | One level, like Undo Take in the tape plan. Which keys it uses follows the pattern editor's undo/redo gesture, so it isn't a new one to learn (to confirm with the mockup). |

Every engine parameter is also added as a perform FX, so you can put engine moves on Perform slots next to filter and volume.

**Write modes:** *overdub* (default; a new move replaces old moves only for that target, only where it overlaps) and *replace* (an armed pass wipes the pattern's moves as it plays over them).

### 4.2 The engine screen

![Engine and routing screen mockups](perform-engine-screen.png)

Both screens are 800×480, like every other screen, and deliberately quiet: grey, with **white for what's selected** and **red only for recording**. There are no module colours. The firmware's theme colours stay for the pattern editor, where they mean note, instrument and FX.

- **Four small module cells across the top**, in chain order: **Grain → Noise → Mod → Delay**. Each one draws a single thin line of what the module is doing: the grain stream, the noise envelope, the modulation phase, the delay taps. Under each is a short bar with the level reaching it after routing.
- **Eight parameter columns** for the selected module, one per button under the screen: a thin track with a marker. The buttons pick a parameter, the encoder turns it, and Shift + buttons 1–4 pick the module.
- **Movers:** four synced LFOs and random-step sources, shared by the engine. Any parameter can follow one, and its column shows the swept range as a dashed outline labelled M1–M4.
- **Armed means recorded.** The same Shift+Rec arm as Perform. Knob turns and pad throws on this screen go into the pattern's moves.

**The modules** (working names and parameters; the DSP is chosen in phases 3–4):

| Module | What it does | Parameters |
| :--- | :--- | :--- |
| Grain | Granular cloud over a rolling capture of its input; freeze holds the buffer, which covers "repeat" and "loop" | Size, Density, Pitch, Spray, Scan, Spread, Feedback, Mix |
| Noise | Texture that follows the input's level: hiss, dust, crackle, crush | Type, Amount, Follow, Tone, Crush, Gate, Width, Mix |
| Mod | Chorus, flanger, phaser, ring and vibrato on one modulated delay line | Type, Rate (synced or free), Depth, Feedback, Tone, Stereo, Shape, Mix |
| Delay | Synced delay with tape-style drift and a filter in the loop | Time, Feedback, Drift, Filter, Spread, Ping-pong, Duck, Mix |

**Pads on this screen are throws.** One row per module (four modules, four rows). In each row, ten pads are throws: hold one, and the module moves towards a stored setting (for example Grain "Freeze", Delay "Dub") and springs back on release. Turning the encoder while holding edits that throw. The last two pads in each row are Hold (latches freeze or hold) and Mute. Throws are stored per project, like Perform slot values, and a throw is a move, so it records.

### 4.3 The routing screen: what goes into each module

- **Sources down, modules across.** The rows are the 8 sample tracks, the 3 synth parts and line in. The first column is each source's **engine send**; the other four are how much of that send goes into **Grain, Noise, Mod and Delay**. A cell's level is the send times the cell, so one send still pulls a track out of everything.
- **Into any module, not only the first.** A kick can go straight into Delay while the hats go through Grain.
- **Chain row.** Each module after Grain can also take the module before it (on or off). With all of them on, it's one serial chain; with all off, four parallel effects; anything in between works. Every module's output goes to the engine return.
- **Pads are the matrix.** On this screen, the 48 pads are exactly 4 module rows × 12 sources. Tap a pad to route or unroute that source into that module; hold it and turn the encoder to set the level. The buttons under the screen pick the column, and the encoder moves through rows.
- **Every cell and every send is a move target.** Throwing the snare into Delay for one beat, then pulling it out, records like any other move. That's the dub-style playing I'm after.
- **Pre- or post-fader** follows the project's existing sends setting (`sendsMode`), the same as delay and reverb. Pre-fader with the track turned down gives "only the mangled version".
- **Also reachable from Perform and step FX.** "Engine send" is appended as a perform FX (per track, like the other sends) and, later, as a step FX (open item 7).

**Audio graph.** Each module gets a stereo input mixer with one input per source plus one for the previous module's output. The gain on each input is engine send × cell (× 0 or 1 for the chain), set from the main loop. Two facts from `core/libs/Audio/mixer.cpp` make this cheap and clean. An input at zero gain is skipped (line 48), so unrouted sources cost almost nothing. And gain changes ramp from the previous value, so routing changes and throws don't click. Track taps are the same per-voice outputs the existing sends use, and synth parts use their post-fader outputs, like the strips' capture meter.

**Display budget.** The engine screen's cells are one line strip each (about 48 points), and the columns are a few rectangles; the routing screen is 60 thin bars and 17 labels. Both should land well under the 8,172-byte frame budget (`core/libs/NewDisplay/AGENTS.md`). I'll count the bytes before calling either done.

### 4.4 Turning it on

Turning it on is a per-project choice in Master → Reverb: *Reverb* or *Engine*. The engine's settings (module parameters, throws, movers, send levels and the routing matrix) are saved in a project sidecar file, not in `mtProject`, so the project format doesn't change. Older firmware ignores the sidecar and plays the project with the Polyverb. Nothing breaks; it just sounds different.

## 5. How it's recorded

### 5.1 Moves as events

A move is an event, not a dense automation lane. Most slots are idle most of the time, so events are far smaller:

```
struct PerformMove            // 8 bytes
{
    uint16_t tick;            // position in the pattern, 1/12-step resolution (uStep / 4)
    uint8_t  target;          // a perform FX ID, or an engine parameter ID
    uint8_t  kind;            // press, value change, release, throw on, throw off
    int16_t  value;           // the value that was played
    uint16_t trackMask;       // which tracks it hit (up to 16 on Tracker+); 0 for engine targets
};
```

- **Resolution:** 1/12 of a step (every fourth `uStep`). At 120 BPM in 16ths that's 10 ms, close enough for a hand on a pad. Encoder turns are thinned to one event per tick per target.
- **What can be a target:** anything that's a perform FX, plus every engine parameter, throw, mover setting, engine send and routing cell. If it has a value you can turn, it can be recorded. Engine targets aren't per track, so their track mask is 0.
- **Capacity:** 512 events per pattern, 4 KB. When it's full, recording stops for that pass and the screen says so. It never overwrites silently.
- **Value and target, not slot.** I store the target ID and the value that was played, not "row 2 of slot 3". If you later change a slot's FX or its row values, recorded moves keep sounding the way you recorded them.

### 5.2 Where moves live

Not in the pattern struct. `strPattern` is serialized and has a CRC (`core/source/mtSequencer.h`). Changing it breaks every project (`AGENTS.md` §3). Moves go in a **sidecar file per pattern**, next to the pattern file, loaded and saved with it in the main loop:

- A pattern without a sidecar has no moves. **Every existing project loads and plays exactly as before.**
- Firmware that predates this ignores the sidecar, so a project opened on older firmware plays without moves and doesn't break.
- RAM: the playing pattern's moves plus the next one's (for song mode), 2 × 4 KB. That's small, but DTCM has about 13–15 KB free, so I'll put it in `EXTERNAL_RAM` and re-check the memory report. On IMX that comes out of `SAMPLE_MEMORY_SIZE` (8 KB less sample memory), and the PR will say so.

### 5.3 Moves into audio

Two routes, both on the device and both writing to RAM, not streaming to the card:

1. **Render Selection with moves.** Because the exporter drives the real sequencer offline, replaying moves from the sequencer tick means the bounce includes them. I need to check that the engine renders in `engine.update()` the same way (it will, as a graph node in the Polyverb's place) and that Grain, Noise and the random movers use a seed reset at the start of the selection, so a bounce is repeatable.
2. **Resample in the Sample Recorder.** A new source, *Resample*, that records the master out (or the engine's return alone) live into sample memory, like Line In. It's for the jam you didn't arm, or for printing a pass that includes hands-on playing you don't want stored as moves. The exporter's queues (`ExportQueues`) already tap the master; the recorder needs a real-time reader on that tap. The recorder's source list is shown to the user, so its order is append-only too.

Rendered or resampled audio lands as a new instrument, so it can go straight back onto a track and be performed on again. That loop (play, keep, re-perform) is the S4 feel I'm after, done the Tracker way.

---

## 6. The real-time rules this has to keep

Move playback runs inside `sequencer.tick()`, which runs in the audio interrupt (`AGENTS.md` §2). That means:

- **Before anything else (phase 0), audit every `setFunct`/`clearFunct` for interrupt safety**, following each call chain down. A first grep of `performanceFx.cpp` and `mtAudioPerformanceMode.cpp` finds no SD, popup, display or heap calls. But they also touch `PM->` UI state in places, and some (pattern length, play mode) touch the sequencer. Any function that isn't interrupt-safe gets an interrupt-safe variant, and the UI is told through a flag it reads in its `update()`.
- No allocation in record or replay: the event buffers are fixed arrays.
- Recording happens on pad events, which are main-loop code. Appending to the buffer the interrupt reads needs a single-writer index, written last, so the interrupt never sees a half-written event.
- The engine is an `AudioStream` node that runs every block. It has to release every block it receives. With the engine off, the Polyverb runs as now and the output is **bit-exact**.
- Switching between Polyverb and engine happens only when stopped (or with a short fade), and never reconnects the audio graph from the interrupt. Both nodes stay connected, and one of them is muted and skipped.
- Engine parameters, send levels and routing gains are set from the main loop and read by the nodes, one value per variable, with no locks. When a move replays inside the interrupt, it writes the same variables, never the audio graph. Movers step once per audio block, using the integer clock for sync.
- No `double`. Tempo-synced lengths come from the integer clock (`InternalTickClock`).
- CPU: the synth parts already have a 2.1 ms budget out of a 2.9 ms block (`kMaxSynthRealtimeBudgetUs`). The engine gets the Polyverb's share plus whatever headroom is left, with 8 tracks and 3 synth parts running. Phase 0 measures both on Tracker+ and Mini before I pick grain counts and delay lengths.

---

## 7. Phases

Each phase is one PR, and each states its fence, blast radius, invariant and verification, as `AGENTS.md` §1 asks. Phases 1–2 alone already deliver "record what I do and bounce it", with no new DSP.

### Phase 0: Measure and audit (nothing user-visible)
- **Do:** profile audio load on Tracker+ and Mini with 8 busy tracks and 3 synth parts; record the block-pool high water. Audit every perform FX function's call chain for interrupt safety and write the findings into this doc.
- **Verify:** rung 5 numbers, before anything else depends on them.

### Phase 1: Record and replay moves
- **Do:** `PerformMove` buffers; Shift+Rec arms; overdub, replace and one-level undo; replay from the sequencer tick through `setFunct`/`clearFunct`; the sidecar file load and save; slot markers on the Perform screen.
- **Fence:** `core/interface/performanceMode/`, a new `core/source/performMoves.{h,cpp}`, one hook in the sequencer tick, and the pattern load and save paths in `core/FileManager/` for the sidecar.
- **Blast radius:** every caller of the perform FX functions (now also called from the interrupt); the pattern load and save paths; song-mode preload.
- **Invariant:** with no sidecar and not armed, **byte-identical pattern files** and **bit-exact audio** against `main`. Perform behaves exactly as it does today when unarmed.
- **Verify:** rung 2 host test (record a scripted pad sequence, replay it, compare the calls and timing; quantization edge cases at pattern wrap); rung 3 on all devices; rung 4 on Tracker+ and Mini.

### Phase 2: Moves into audio
- **Do:** check that Render Selection includes moves (seeded); add the Resample recorder source.
- **Fence:** `core/Exporter/` (only if a fix is needed), `core/interface/sampleRecorder/`, `core/AudioEngine/` (the recorder tap).
- **Invariant:** existing recorder sources and exports are byte-identical.
- **Verify:** rung 2 (bounce the same selection twice, same hash); rung 4 (resample a pass, load it as an instrument).

### Phase 3: The engine in the reverb slot: Delay and Mod first
- **Do:** the engine node, the Reverb/Engine switch and its sidecar; the engine send and the routing matrix (four input mixers, the chain row, the routing screen); Delay and Mod (the cheapest modules, so they prove the slot and the routing); movers; the engine screen; engine parameters, sends and routing cells as perform FX IDs (appended) and as move targets.
- **Fence:** `core/AudioEngine/` (`MixerAndFxs`, connections), `core/libs/Audio/` (the engine node), `core/interface/` (a new engine screen module, the Master → Reverb choice), `performanceFx.cpp` (appended IDs).
- **Blast radius:** every reader of `polyverb` and `polyverbRMS` (the mixer meters, the USB streams at `kPolyverbLeftUsbStreamIdx`, export stems), every caller of the reverb `set*` functions, `modReverbSend` and its siblings (the send taps the routing mixers copy), and `connectSynthToOutput` (the synth post-fader taps).
- **Invariant:** engine off means **bit-exact** output against `main`, and the project files are **byte-identical** apart from the new sidecar. Existing perform FX IDs keep their values.
- **Verify:** rung 2 goldens for Delay and Mod with fixed input; rung 5 CPU and block pool per device; frame-budget count for the screen; rung 6 listening test written up step by step.

### Phase 4: Grain and Noise, throws, shapes on rows
- **Do:** Grain (with freeze, which covers repeat and loop) and Noise; pad throws on the engine screen; the routing screen's pad matrix; synced shapes on Perform rows.
- **Verify:** rung 2 goldens with fixed seeds; rung 5 CPU, which sets the grain count per device; rung 4.

### Phase 5: Share Grain with the tape plan
- **Do:** the tape plan's Grain (its phase 7) and this Grain are one node, not two. Whichever lands first, the other reuses it. The same goes for Ripple if it joins the engine as a fifth module later.

### Phase 6: See and edit moves in the pattern editor
- **Do:** a per-step marker where moves fire; clear or nudge moves in a selection; *Print to FX* for simple moves that fit the two step FX columns (and refuse where they'd collide).
- **Discuss first:** this touches the pattern editor's workflow, so it starts as a Discussion topic with a mockup.

### Phase 7: The Original
- **Do:** phases 1–2 and Perform shapes on MK66; they need almost no RAM. The engine waits on phase 0's numbers from the Original. Delay and Mod might fit in the Polyverb's 64 KB, but Grain needs more than that, and I'd rather leave a module out than ship a starved one.

---

## 8. Open items

1. **Sidecar loading in song mode.** Song mode preloads the next pattern. I need to find exactly where (grep the pattern load path) and load the sidecar there too, in the main loop, so a pattern change never waits on the card.
2. **Engine buffer sizes and CPU per device.** Phase 0 also says whether the engine could run *alongside* the Polyverb on Tracker+, rather than in its place. The phase 0 numbers decide them. My starting guess: Grain 2 s and Delay 1.5 s of 16-bit stereo, about 620 KB together, borrowed from sample memory only while the engine is on; Mod and Noise fit in the Polyverb's 64 KB.
3. **Perform FX that change the sequencer** (pattern length, play mode) during replay: do they replay, or are they live-only? Replaying them can lead to a pattern changing its own length mid-move. I lean towards live-only, but I want to try it first.
4. **MIDI tracks.** Moves replay on MIDI tracks for the slots that make sense there (CC values). The engine doesn't apply, because there's no audio. The UI should grey those slots out rather than fail quietly.
5. **Naming.** "Moves", "engine", "throws" and "movers" are working names. None of them is the S4's, and that's deliberate.
6. **Wet only.** A send is wet *and* dry. For "only the mangled version", the project's existing pre-fader sends setting (`sendsMode`, used in `modReverbSend`) already does it: send pre-fader, pull the track's volume down, and only the engine's version plays. I'll make sure the routing screen says that, rather than adding a per-track option.
7. **Step FX for the engine.** Moves cover "record everything". A few engine step FX (for example Grain freeze or Delay throw on a step) would be appended to `enFxType`, but the FX list is already crowded (tape plan §2.2), so I'm leaving that for after phase 4.
8. **Tracks 9–16 on Tracker+.** They're MIDI-only, so they have no audio to route. The matrix stays at 12 sources, which is also what fits the 12 pad columns.
