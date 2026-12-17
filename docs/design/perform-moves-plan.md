# Perform moves: playing and recording sound manipulation on any track

Status: plan, nothing built yet. Branch `design/perform-moves`, off `main` at v1.1.0.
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

Everything above changes how a voice is *triggered* or *filtered*. What gives the S4 its character is grabbing the sound that's already playing (repeating it, freezing it, smearing it, slowing it to a stop) regardless of what made it. On the Tracker that has to be an audio effect, because a synth part, a sliced loop and a one-shot are all different inside, but they're all just audio after the fader.

So I'm adding one shared **perform bus**: a stereo insert that the tracks you've selected in Perform pass through. It works on any track, because it never looks inside the voice.

```
voices / synth parts ──┬──────────────(dry, gain 1−route)──────────► tracks mixer ─► sends, limiter, out
                       └─► perform bus mixer ─► [ capture ] ─► [ shaper ] ─┘ (gain route)
```

Routing uses the track selection Perform already has (`afectedTrack[]`, the track buttons), so you learn no new routing page. A track joins or leaves the bus with a short gain crossfade, so there's no click.

The bus has two stages:

- **Capture.** A tempo-synced loop of the last N beats of whatever's routed in. Moves on it: **repeat** (1 bar down to 1/32, the audio version of the step repeater, so it catches synth tails and effects too), **reverse**, **stop** (tape-style slow-down to silence), **pitch drift**, and **freeze** (holds the current slice while the pattern carries on underneath).
- **Shaper.** A filter-plus-drive stage after Capture, so a frozen or repeated slice can be played like an instrument. Later, the Grain and Ripple engines from the tape plan (phases 7–8 there) plug in here. They're **shared code, not a second copy**.

Each of those becomes a new perform FX ID, appended to the `mtPerfFx` enum (`performanceFx.cpp`). The IDs are stored in the project (`mtProject.perfFxPlaces`), so they're **append-only**.

### 3.3 Moving values, not only fixed ones

Each perform slot holds four values, one per pad row. I want a row to be able to hold a **shape** instead of a number: a synced ramp up or down, a triangle, or a random step, over 1/4 bar to 4 bars. Hold the pad and the value moves; let go and it returns. That's where "manipulation" turns into "performance": you're playing a movement, not a setting. It's built on the existing perform values, so a shape row is recorded and replayed the same way as a fixed one.

---

## 4. How you play it

Perform stays the place you play. I'm extending it rather than adding a mode, because the 4×12 pad grid, the track buttons and the slot model are already a good surface, and people's muscle memory is there.

| Action | Today | Planned |
| :--- | :--- | :--- |
| Hold a pad | Apply that row's value to the selected tracks | Same, and recorded when armed |
| Turn an encoder on a held slot | Changes the value | Same, and recorded when armed |
| Rec | Toggle slot edit state | **Unchanged.** I'm not moving it. |
| Shift+Rec | Same as Rec (Shift is ignored) | **Arm moves.** Matches Shift+Rec = arm in the tape plan, so it's one gesture across the firmware. |
| Arm, then press pads while playing | n/a | Records into the current pattern's moves; the loop keeps overdubbing |
| Shift + slot pad while armed | n/a | Clears that slot's recorded moves in this pattern |
| Undo the last pass | n/a | One level, like Undo Take in the tape plan. Which keys it uses follows the pattern editor's undo/redo gesture, so it isn't a new one to learn (to confirm with the mockup). |

The screen shows which slots have recorded moves in this pattern, and a playhead marker when they fire. I'll mock this up before any UI code (rung 6, and a Discussion topic per `AGENTS.md` §7, since it touches a workflow).

**Write modes:** *overdub* (default; a new move replaces old moves only for that slot, only where it overlaps) and *replace* (an armed pass wipes the pattern's moves as it plays over them). I'm leaving out "latch" (a press that stays on) for now. It's easy to add later, and it doubles the edge cases on release.

---

## 5. How it's recorded

### 5.1 Moves as events

A move is an event, not a dense automation lane. Most slots are idle most of the time, so events are far smaller:

```
struct PerformMove            // 6 bytes
{
    uint16_t tick;            // position in the pattern, 1/12-step resolution (uStep / 4)
    uint8_t  slot  : 4;       // 0..11
    uint8_t  kind  : 4;       // press, value change, release
    uint8_t  row;             // 0..3, or a raw value index for encoder moves
    uint16_t trackMask;       // which tracks it hit (up to 16 on Tracker+)
};
```

- **Resolution:** 1/12 of a step (every fourth `uStep`). That's 2 ms at 120 BPM in 16ths, tighter than a hand on a pad. Encoder turns are thinned to one event per tick per slot.
- **Capacity:** 512 events per pattern, 3 KB. When it's full, recording stops for that pass and the screen says so. It never overwrites silently.
- **Value, not slot reference.** I store the value that was played, not "row 2 of slot 3". If you later edit the slot's row values, recorded moves keep sounding the way you recorded them. The slot's FX ID goes in the event block's header, so changing the slot's FX doesn't turn a filter sweep into a pitch dive.

### 5.2 Where moves live

Not in the pattern struct. `strPattern` is serialized and has a CRC (`core/source/mtSequencer.h`). Changing it breaks every project (`AGENTS.md` §3). Moves go in a **sidecar file per pattern**, next to the pattern file, loaded and saved with it in the main loop:

- A pattern without a sidecar has no moves. **Every existing project loads and plays exactly as before.**
- Firmware that predates this ignores the sidecar, so a project opened on older firmware plays without moves and doesn't break.
- RAM: the playing pattern's moves plus the next one's (for song mode), 2 × 3 KB. That's small, but DTCM has about 13–15 KB free, so I'll put it in `EXTERNAL_RAM` and re-check the memory report. On IMX that comes out of `SAMPLE_MEMORY_SIZE` (6 KB less sample memory), and the PR will say so.

### 5.3 Moves into audio

Two routes, both on the device and both writing to RAM, not streaming to the card:

1. **Render Selection with moves.** Because the exporter drives the real sequencer offline, replaying moves from the sequencer tick means the bounce includes them. I need to check that the perform bus renders in `engine.update()` the same way (it will, as a graph node) and that random shapes use a seed taken from the pattern, so a bounce is repeatable.
2. **Resample in the Sample Recorder.** A new source, *Resample*, that records the master out (or the perform bus alone) live into sample memory, like Line In. It's for the jam you didn't arm, or for printing a pass that includes hands-on playing you don't want stored as moves. The exporter's queues (`ExportQueues`) already tap the master; the recorder needs a real-time reader on that tap. The recorder's source list is shown to the user, so its order is append-only too.

Rendered or resampled audio lands as a new instrument, so it can go straight back onto a track and be performed on again. That loop (play, keep, re-perform) is the S4 feel I'm after, done the Tracker way.

---

## 6. The real-time rules this has to keep

Move playback runs inside `sequencer.tick()`, which runs in the audio interrupt (`AGENTS.md` §2). That means:

- **Before anything else (phase 0), audit every `setFunct`/`clearFunct` for interrupt safety**, following each call chain down. A first grep of `performanceFx.cpp` and `mtAudioPerformanceMode.cpp` finds no SD, popup, display or heap calls. But they also touch `PM->` UI state in places, and some (pattern length, play mode) touch the sequencer. Any function that isn't interrupt-safe gets an interrupt-safe variant, and the UI is told through a flag it reads in its `update()`.
- No allocation in record or replay: the event buffers are fixed arrays.
- Recording happens on pad events, which are main-loop code. Appending to the buffer the interrupt reads needs a single-writer index, written last, so the interrupt never sees a half-written event.
- The perform bus is an `AudioStream` node that runs every block. It has to release every block it receives, and with nothing routed to it, it must return immediately and leave the output **bit-exact**.
- No `double`. Tempo-synced lengths come from the integer clock (`InternalTickClock`).
- CPU: the synth parts already have a 2.1 ms budget out of a 2.9 ms block (`kMaxSynthRealtimeBudgetUs`). The bus has to fit in what's left, with 8 tracks and 3 synth parts running. Phase 0 measures that headroom on Tracker+ and Mini before I design the Capture buffer's size.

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

### Phase 3: The perform bus, with Capture
- **Do:** the bus mixer, routing by Perform's track selection with crossfades, Capture's repeat, reverse, stop, pitch drift and freeze as new perform FX IDs. The capture buffer is taken from sample memory **only while a project uses the bus**, so nobody loses sample RAM they aren't using.
- **Fence:** `core/AudioEngine/` (connections, new node), `core/libs/Audio/` (the Capture node), `performanceFx.cpp` (appended IDs).
- **Invariant:** nothing routed means **bit-exact** output. Existing perform FX IDs keep their values.
- **Verify:** rung 2 goldens for Capture with fixed input; rung 5 CPU and block pool per device; rung 6 listening test written up step by step.

### Phase 4: Shapes on rows
- **Do:** a row can hold a synced shape (ramp, triangle, random step) and length; shape rows record and replay like fixed ones.
- **Verify:** rung 2 (shape values per tick against a reference); rung 4.

### Phase 5: Shaper stage, then Grain and Ripple
- **Do:** filter plus drive after Capture. Grain and Ripple arrive from the tape plan's phases 7–8 as shared nodes, whichever plan gets there first.
- **Verify:** as tape plan phases 7–8.

### Phase 6: See and edit moves in the pattern editor
- **Do:** a per-step marker where moves fire; clear or nudge moves in a selection; *Print to FX* for simple moves that fit the two step FX columns (and refuse where they'd collide).
- **Discuss first:** this touches the pattern editor's workflow, so it starts as a Discussion topic with a mockup.

### Phase 7: The Original
- **Do:** phases 1–2 and 4 (moves, bounce, shapes) on MK66; they need almost no RAM. The bus waits on phase 0's numbers from the Original. Its 180 KB of RAM may not hold a useful capture buffer, and I'd rather leave it out than ship a 1-beat one.

---

## 8. Open items

1. **Sidecar loading in song mode.** Song mode preloads the next pattern. I need to find exactly where (grep the pattern load path) and load the sidecar there too, in the main loop, so a pattern change never waits on the card.
2. **Capture buffer size per device.** The phase 0 numbers decide it. My starting guess is 2 bars at 120 BPM, about 700 KB of 16-bit stereo, which is roughly 6 % of Tracker+ sample memory, only while in use.
3. **Perform FX that change the sequencer** (pattern length, play mode) during replay: do they replay, or are they live-only? Replaying them can lead to a pattern changing its own length mid-move. I lean towards live-only, but I want to try it first.
4. **MIDI tracks.** Moves replay on MIDI tracks for the slots that make sense there (CC values). Capture doesn't apply, because there's no audio. The UI should grey those slots out rather than fail quietly.
5. **Naming.** "Moves", "perform bus", "Capture" and "Shaper" are working names. None of them is the S4's, and that's deliberate.
