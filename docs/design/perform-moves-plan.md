# Perform moves: playing and recording sound manipulation on any track

Status: built on `feat/perform-engine` (see §9 for what shipped and what still needs a device). Mockup: [`perform-engine-screen.png`](perform-engine-screen.png) (the Engine and Sends sub pages of Perform, and the module picker). Branch `design/perform-moves`, off `main` at v1.1.0.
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

Everything above changes how a voice is *triggered* or *filtered*. What gives the S4 its character is grabbing the sound that's already playing (smearing it into grains, bending it, echoing it, washing it out) regardless of what made it. On the Tracker that has to be an audio effect, because a synth part, a sliced loop and a one-shot are all different inside, but they're all just audio after the fader.

So I'm adding a **perform engine: one shared effects path with four module slots**, a send of its own, and a home as a sub page of Perform (§4.2). Five modules are built in: **Grain, Filter, Mod, Delay and Reverb**. The engine is modular: a slot can also hold an effect someone else designed and built, as a real-time `.ptfx` file on the card (§4.7).

- **It replaces the Polyverb and the short delay while it's on, and runs in their memory.** Every device already reserves 1.5 MB of external RAM for the short delay (`DELAY_MEMORY_SIZE`: three 262,144-sample lines, mono and ping-pong left and right) and 64 KB for the Polyverb (`REVERB_MEMORY_SIZE` = 32 KB in `externalRamReverbBuff` plus the 32 KB `internalRamReverbBuff`). With the engine on, neither effect runs, and that 1.6 MB becomes the engine's arena. **Nothing is taken from sample memory.** That's also true on the Original, which has the same two buffers.
- **Modules share history instead of each keeping their own.** Grain, Mod and Delay all need "the last few seconds of the input". Instead of a buffer each, every input bus has **one ring buffer**, and the modules are *read heads* on it: grains anywhere in it, Mod one short swept head, Delay its taps. Four modules on bus A cost one buffer, not four. Reverb keeps its own small tank, because a feedback network can't share (§4.6).
- **Its own send.** Each source (the 8 sample tracks, the 3 synth parts and line in) sends to the engine's **bus A** and **bus B** at its own levels. Each slot chooses what it listens to: A, B, both, or the slot before it. That's how you route what goes into each module (§4.3).
- **The old sends keep a meaning.** While the engine is on, each instrument's delay send feeds bus A and its reverb send feeds the engine's Reverb directly, so a project that used delay and reverb still sounds close to before when you turn the engine on. It won't be identical, and the screen says so.
- **Off means untouched.** With the engine off, the Polyverb and the short delay run exactly as now, and the output is bit-exact with `main`.

**Why per source and not per instrument.** Delay and reverb sends live in each instrument (`reverbSend` in `strInstrument`). That struct is fixed at 372 bytes (`AGENTS.md` §3), so there's no room for another send in it. I don't want one there anyway: routing is about the mix, so it belongs to the track. Swapping a track's instrument shouldn't pull it out of the engine. The send levels and module inputs are saved in the project's engine sidecar (§4.4).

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

![Engine and sends screen mockups](perform-engine-screen.png)

Both screens follow patterns the firmware already uses, so nothing about them is new to learn:

- **The instrument editor's layout.** Eight `cBar` value bars (97 px wide, from y = 29), one per button under the screen, each with a two-line `cLabel` underneath: the name in grey, the value in white. The selected parameter gets the theme's red frame (`frameColors`) and the active bar colours (white fill); the others use the inactive colours (grey fill). Lists (like Input) are drawn the way the filter type is.
- **A sub page of Perform, not a new mode.** Today the Perform button pressed inside Perform only flips the track page (`functSwitchTracksPage`, tracks 1–8 or 9–16). Shift+Perform steps through **Perform → Engine → Sends** and back, so playing pads, the engine and its sends are one button apart and you never leave Perform mode. The title bar shows where you are (Perform › Engine).
- **A thin slot strip** under the title bar: four slots, each showing its module's name and one line of activity. The selected slot has the red frame. Shift + buttons 1–4 picks a slot; Shift + the selected slot's button again opens the module picker. This is the only drawing that isn't a stock control, and it's one line strip per slot.
- **Movers:** four synced LFOs and random-step sources, shared by the engine. Any parameter can follow one, and its bar shows the swept range as a dashed outline labelled M1–M4.
- **Armed means recorded.** The same Shift+Rec arm as Perform. The title bar shows the theme's red label while armed, and knob turns and pad throws go into the pattern's moves.
- **No module colours.** It's the theme's greys, white and red, like every other non-pattern screen.

**The modules** (working names and parameters; the DSP is chosen in phases 3–4; plugins arrive in phase 5):

| Module | What it does | Parameters (Input is always first) |
| :--- | :--- | :--- |
| Grain | Grains read from the input bus's ring; Freeze stops the ring's writes, which covers "repeat" and "loop" | Input, Size, Density, Pitch, Spray, Scan, Feedback, Mix |
| Filter | A state-variable filter with drive, whose cutoff can follow the input's level or sweep from its own LFO; it needs no ring | Input, Type (low, band, high, notch), Cutoff, Resonance, Drive, Follow, Rate, Mix |
| Mod | Short swept heads on the ring: chorus, flanger, phaser and vibrato, plus per-sample color (ring, noise, crush) | Input, Type, Rate (synced or free), Depth, Shape, Color, Stereo, Mix |
| Delay | A long modulated line: the Mod core with long heads and feedback, so the echoes wow, drift, smear and pitch | Input, Time, Feedback, Rate, Depth, Tone, Spread, Mix |
| Reverb | A small network of the same modulated lines with diffusers: the space itself moves, from a slow shimmer to a warped wash | Input, Size, Decay, Diffuse, Rate, Depth, Tone, Mix |

**Delay and Reverb are new, not copies.** The engine doesn't reuse the Polyverb or the short delay's code. Those stay exactly as they are for projects with the engine off. The engine's Delay and Reverb are built on Mod's core instead (§4.6). Every repeat and every reflection runs through a line that's being modulated, so they behave like the modulator effect stretched out in time, not like a clean echo and a static room. Rate and Depth are on the main page of all three, so modulation is something you play, not a hidden setting.

Noise from the earlier draft is now a Color setting in Mod. It needs no memory, so it doesn't need a module of its own.

**Five modules, four slots.** A new project starts with Grain → Filter → Delay → Reverb; Mod (or any plugin) goes in by swapping a slot. Four slots keeps the CPU bounded and matches the four pad rows. Two slots can hold the same module (two Delays on different buses, for example), because each slot has its own state.

**Pads on the engine screen are throws.** One row per slot. In each row, ten pads are throws: hold one, and the module moves towards a stored setting (for example Grain "Freeze", Delay "Dub") and springs back on release. Turning the encoder while holding edits that throw. The last two pads in each row are Hold and Mute. Throws are stored per project, like Perform slot values, and a throw is a move, so it records.

### 4.3 The sends screen: what goes into each module

- **Laid out like the mixer.** One value bar per source, eight per page: tracks 1–8, then S1–S3 and line in. A strip under the title picks **bus A** or **bus B**.
- **Each slot picks its input** with its Input parameter: A, B, A + B, or Chain (the slot before it). Grain on A, Delay on B and Reverb on Chain is three different routings from two sends.
- **Why two buses and not a send per module.** A send per module means a ring per module, and the rings are what cost memory. Two buses give real routing (the hats into Grain, the kick into Delay) for two rings. A module on Chain is the only one that needs a segment of its own, because its input isn't on a ring.
- **Pads:** rows 1–2 are the 12 sources into A and B (tap to toggle, hold and turn the encoder to set the level). Row 3 is each slot's input, three pads per slot (A, B, chain). Row 4 throws a source fully into its buses while held, for dub-style drops.
- **Every send and input is a move target.** Throwing the snare into bus B for one beat, then pulling it out, records like any other move.
- **Pre- or post-fader** follows the project's existing sends setting (`sendsMode`), the same as delay and reverb. Pre-fader with the track turned down gives "only the mangled version".
- **Also from Perform and step FX.** "Engine send A/B" is appended as a perform FX (per track, like the other sends) and, later, as a step FX (open item 7).

**Audio graph.** Each bus is one stereo input mixer with one input per source. The gains are set from the main loop. Two facts from `core/libs/Audio/mixer.cpp` keep this cheap and clean. An input at zero gain is skipped (line 48), so unrouted sources cost almost nothing. And gain changes ramp from the previous value, so routing changes and throws don't click. Track taps are the same per-voice outputs the existing sends use, and synth parts use their post-fader outputs, like the strips' capture meter.

**Display budget.** The engine and sends screens are eight stock bars and labels, and the module picker is a stock list, which existing screens already draw within budget, plus the module strip: four line strips of about 16 points each. I'll still count the bytes against the 8,172-byte frame budget (`core/libs/NewDisplay/AGENTS.md`) before calling either done.

### 4.4 Turning it on

Turning it on is a per-project switch on the Engine sub page itself (Effects: *Reverb and delay* or *Engine*), so everything about the engine lives in Perform. The engine's settings (which module is in each slot, their parameters, throws, movers, send levels and inputs) are saved in a project sidecar file, not in `mtProject`, so the project format doesn't change. Older firmware ignores the sidecar and plays the project with the Polyverb and short delay. Nothing breaks; it just sounds different.

### 4.5 Making each effect cheaper

Sharing the path is the big memory win. Each module also has to be cheaper than its stand-alone version, because the engine has to fit where two effects ran before:

- **One ring per bus, written once.** Each block writes the bus's input to its ring once; every module reads from it. In 16-bit stereo, bus A gets 768 KB (about 4.4 s) and bus B 512 KB (about 3 s), with 256 KB left for Chain segments. The split is a starting point; phase 0 sets it.
- **Integer read heads where nothing moves.** Delay taps at a fixed time read whole samples. Only swept heads (Mod, drifting Delay, pitched grains) interpolate, and only linearly.
- **Grains in fixed point.** A fixed pool of grains (the count per device comes from phase 0), Q16.16 phase accumulators, and one 256-entry window table shared by every grain. A grain whose envelope is below the noise floor is skipped.
- **One core, three effects.** Mod, Delay and Reverb are one primitive, a *modulated line* (§4.6), used three ways. That's one hot loop in ITCM, not three, and every optimization of it speeds up all three.
- **Reverb's network at half rate, if it needs it.** If phase 0 shows the Reverb's network is the expensive part, it runs at 22.05 kHz behind a cheap half-band decimator and interpolator. That halves its CPU, and the same 64 KB holds twice the delay time. It's an option, not the plan, because it costs some top end.
- **Silence skips work.** The short delay already tracks silent samples (`silentSamplesCount`, `zeroedAllSamples`) and the Polyverb skips silent blocks. Every engine module does the same: unrouted, Mix at 0, or input and tail silent means it returns early.
- **Placement.** Inner loops go in `AUDIO_CORE_RAM` (ITCM on IMX), within the ~66 KB free there; tables go in DTCM only if they fit the ~13–15 KB free; everything else stays in external RAM. All single-precision, no `double`.

### 4.6 The modulated line: one core for Mod, Delay and Reverb

The three effects share one building block: a read head on a delay line whose position is swept by its own LFO (sine, triangle, random-smooth), with a one-pole tone filter and a feedback path. What changes is the scale:

| Effect | Line | Heads | Modulation | Feedback |
| :--- | :--- | :--- | :--- | :--- |
| Mod | The bus ring | 1–2 heads, 1–20 ms behind | Fast and deep: chorus to flanger | Into its own short segment, for flange |
| Delay | The bus ring | 1 head per side, up to the ring length | Slow and shallow: wow, drift, smear | Written back into the ring, so Grain hears the echoes too |
| Reverb | Its 64 KB tank | 4 lines in a small feedback network, after 4 short allpass diffusers | Slow, decorrelated per line, so the tail doesn't ring | Inside the network, damped by Tone |

Why this way:

- **It's what makes them feel alive.** A static delay or reverb sits behind the music. A modulated one moves with your hands, which is the whole point of this engine. Movers and throws reach Rate and Depth directly.
- **Less code, less memory.** One hot loop, one set of interpolation and LFO code, one fixed-point path to optimize and test. Mod and Delay are read heads on the bus ring and take no memory of their own (apart from Mod's short feedback segment). Only Reverb needs its own lines.
- **Delay feeding the ring is a feature.** Writing Delay's feedback into the bus ring means grains are taken from the echoes as well as the dry input, which is where a lot of the S4-style texture comes from. A Delay setting (Feedback to ring: on/off) keeps it optional; off gives the delay a Chain segment of its own.
- **Tested once.** The host test (rung 2) drives the core with fixed input and fixed LFO seeds and checks golden hashes for each of the three configurations.

The arena is carved up in the main loop, never in the interrupt. Changing a module's Input to or from Chain, or turning the engine on, mutes the engine's return for a few blocks, re-carves the arena and fades back in.

### 4.7 Build your own module: real-time `.ptfx`

I want people to be able to design an effect, build it, drop it on the card and play it in the engine like the built-ins. The firmware already has most of this in the `.ptfx` format (`docs/modular_effects_system.md`, `editor-fx-sdk/tracker_plugin.h`), which today runs effects offline in the sample editor:

- A `.ptfx` already has the right shape for a real-time effect: `init(scratch, scratch_size, host)`, `set_param(index, value)` and `process_block(in, out, samples, channels)`.
- It already **declares its parameters** (up to 12, each a float, int or list with label, range, step and unit), so the host can draw them as value bars and labels without knowing anything about the effect.
- It already **declares its memory** (`scratch_size`), so the host can hand it a segment of the engine arena instead of letting it allocate.
- It already builds for all three devices, with `PTFX_FLAG_IMX_ONLY` for anything that needs Tracker+ or Mini.

So an engine module is a `.ptfx` with one new flag, **`PTFX_FLAG_REALTIME`** (0x0020, appended; the existing values don't move), in `/Effects/Engine`. What changes for the author:

| Topic | Sample-editor `.ptfx` today | Engine module |
| :--- | :--- | :--- |
| When `process_block` runs | Once over a whole sample, in the main loop | Every audio block (128 samples), **inside the audio interrupt** |
| Rules | Main-loop rules | Interrupt rules: no file calls, no allocation, no blocking, no `double`, a fixed time per block. The same rules as `.psyn` engines (`core/synth/AGENTS.md`) |
| Parameters | Up to 12, edited before rendering | Up to 12, shown as pages of eight bars after the host's own Input bar; every one is a move target, a mover target and a throw target |
| Memory | Scratch from the shared scratch buffer | Scratch from the engine arena; the picker shows the cost and refuses to load what doesn't fit |
| Extra host calls | File and WAV helpers | Appended to `PtfxHostApi`: tempo and position (for sync), and read access to the bus rings, so a plugin can be a read head like Grain instead of keeping its own history |

**Built-ins use the same interface.** Grain, Filter, Mod, Delay and Reverb are written against the same `init`/`set_param`/`process_block` contract, compiled into the firmware so they sit in fast memory and are always there. That keeps the interface honest: if the built-ins can be expressed through it, so can anyone's effect. They also go into the SDK as the reference examples, along with the modulated-line core (§4.6), the filter and the grain pool as header-only helpers, so an author can build a new effect out of the same parts.

**Protecting the audio from a bad plugin.** A plugin runs in the interrupt, so a slow one would glitch everything. The host times each slot every block with the same timer the synth budget uses (`kMaxSynthRealtimeBudgetUs` in `synth_PolySynth.cpp`). A slot that keeps going over its share is bypassed, and the screen says why. Loading and unloading happen only in the main loop, with the engine's return briefly muted, like re-carving the arena.

**Saved by name.** `.ptfx` headers have no ID, and `.psyn` showed that IDs handed out by file order shift when files change. A slot stores the plugin's file name and display name, plus its parameter values. A missing plugin shows as *Missing* in its slot and passes silence; the rest of the engine keeps playing.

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
- **What can be a target:** anything that's a perform FX, plus every engine parameter, throw, mover setting, engine send and module input. If it has a value you can turn, it can be recorded. Engine targets aren't per track, so their track mask is 0.
- **Capacity:** 512 events per pattern, 4 KB. When it's full, recording stops for that pass and the screen says so. It never overwrites silently.
- **Value and target, not slot.** I store the target ID and the value that was played, not "row 2 of slot 3". If you later change a slot's FX or its row values, recorded moves keep sounding the way you recorded them.

### 5.2 Where moves live

Not in the pattern struct. `strPattern` is serialized and has a CRC (`core/source/mtSequencer.h`). Changing it breaks every project (`AGENTS.md` §3). Moves go in a **sidecar file per pattern**, next to the pattern file, loaded and saved with it in the main loop:

- A pattern without a sidecar has no moves. **Every existing project loads and plays exactly as before.**
- Firmware that predates this ignores the sidecar, so a project opened on older firmware plays without moves and doesn't break.
- RAM: the playing pattern's moves plus the next one's (for song mode), 2 × 4 KB. That's small, but DTCM has about 13–15 KB free, so I'll put it in `EXTERNAL_RAM` and re-check the memory report. On IMX that comes out of `SAMPLE_MEMORY_SIZE` (8 KB less sample memory), and the PR will say so.

### 5.3 Moves into audio

Two routes, both on the device and both writing to RAM, not streaming to the card:

1. **Render Selection with moves.** Because the exporter drives the real sequencer offline, replaying moves from the sequencer tick means the bounce includes them. I need to check that the engine renders in `engine.update()` the same way (it will, as a graph node in the effects' place) and that Grain, Mod's noise and the random movers use a seed reset at the start of the selection, so a bounce is repeatable.
2. **Resample in the Sample Recorder.** A new source, *Resample*, that records the master out (or the engine's return alone) live into sample memory, like Line In. It's for the jam you didn't arm, or for printing a pass that includes hands-on playing you don't want stored as moves. The exporter's queues (`ExportQueues`) already tap the master; the recorder needs a real-time reader on that tap. The recorder's source list is shown to the user, so its order is append-only too.

Rendered or resampled audio lands as a new instrument, so it can go straight back onto a track and be performed on again. That loop (play, keep, re-perform) is the S4 feel I'm after, done the Tracker way.

---

## 6. The real-time rules this has to keep

Move playback runs inside `sequencer.tick()`, which runs in the audio interrupt (`AGENTS.md` §2). That means:

- **Before anything else (phase 0), audit every `setFunct`/`clearFunct` for interrupt safety**, following each call chain down. A first grep of `performanceFx.cpp` and `mtAudioPerformanceMode.cpp` finds no SD, popup, display or heap calls. But they also touch `PM->` UI state in places, and some (pattern length, play mode) touch the sequencer. Any function that isn't interrupt-safe gets an interrupt-safe variant, and the UI is told through a flag it reads in its `update()`.
- No allocation in record or replay: the event buffers are fixed arrays.
- Recording happens on pad events, which are main-loop code. Appending to the buffer the interrupt reads needs a single-writer index, written last, so the interrupt never sees a half-written event.
- The engine is an `AudioStream` node that runs every block. It has to release every block it receives. With the engine off, the Polyverb and short delay run as now and the output is **bit-exact**.
- Switching between the old effects and the engine happens only when stopped (or with a short fade), and never reconnects the audio graph from the interrupt. Both nodes stay connected, and one of them is muted and skipped.
- Engine parameters, send levels and bus gains are set from the main loop and read by the nodes, one value per variable, with no locks. When a move replays inside the interrupt, it writes the same variables, never the audio graph. Movers step once per audio block, using the integer clock for sync.
- No `double`. Tempo-synced lengths come from the integer clock (`InternalTickClock`).
- CPU: the synth parts already have a 2.1 ms budget out of a 2.9 ms block (`kMaxSynthRealtimeBudgetUs`). The engine gets the Polyverb's and short delay's share plus whatever headroom is left, with 8 tracks and 3 synth parts running. Phase 0 measures both on Tracker+ and Mini before I pick grain counts and delay lengths.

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
- **Do:** the engine node, its four slots and its arena (taking over the short delay's and Polyverb's memory), the Effects switch and its sidecar; the module interface (§4.7) as the only way the engine talks to a module; buses A and B with their rings; the Engine and Sends sub pages in Perform; the modulated-line core with its host test, then Mod, Delay and Filter on it (they prove the interface, the rings and the routing); movers; the engine screen; engine parameters, sends and inputs as perform FX IDs (appended) and as move targets.
- **Fence:** `core/AudioEngine/` (`MixerAndFxs`, connections), `core/libs/Audio/` (the engine node), `core/interface/performanceMode/` (the sub pages), `core/interface/` (the engine and sends screens, the module picker), `performanceFx.cpp` (appended IDs).
- **Blast radius:** every reader of `polyverb`, `polyverbRMS`, the short delay and `delayRMS` (the mixer meters, the USB streams at `kPolyverbLeftUsbStreamIdx`, export stems), every caller of the reverb and delay `set*` functions, `externalRamDelayBuff` and `externalRamReverbBuff` (including the `mtTest.cpp` memory test), `modReverbSend` and its siblings (the send taps the routing mixers copy), and `connectSynthToOutput` (the synth post-fader taps).
- **Invariant:** engine off means **bit-exact** output against `main` (the Polyverb and short delay untouched), and the project files are **byte-identical** apart from the new sidecar. Existing perform FX IDs keep their values.
- **Verify:** rung 2 goldens for Delay and Mod with fixed input; rung 5 CPU and block pool per device; frame-budget count for the screen; rung 6 listening test written up step by step.

### Phase 4: Grain and Reverb, throws, shapes on rows
- **Do:** Grain (with freeze, which covers repeat and loop) and Reverb on the modulated-line core, both through the module interface; pad throws on the engine screen; the sends screen's pad rows; synced shapes on Perform rows.
- **Verify:** rung 2 goldens with fixed seeds; rung 5 CPU, which sets the grain count per device; rung 4.

### Phase 5: Real-time `.ptfx` modules
- **Do:** `PTFX_FLAG_REALTIME` and the appended host calls in `tracker_plugin.h`; scanning `/Effects/Engine`; the module picker; loading a plugin into a slot from the main loop; per-slot time budget and bypass; the built-ins and the DSP helpers published in the SDK as examples; a recipe in `docs/recipes/` and a section in `docs/modular_effects_system.md`.
- **Fence:** `editor-fx-sdk/`, the `.ptfx` loader in `core/`, the engine's slot code, `docs/`.
- **Blast radius:** every reader of `PtfxHeader` and `PtfxHostApi` (the sample editor's effect path must keep loading every existing `.ptfx` unchanged).
- **Invariant:** existing `.ptfx` effects load and render **byte-identical** output in the sample editor. A real-time plugin that overruns its budget is bypassed without an audible glitch elsewhere.
- **Verify:** rung 2 host test that loads a test plugin through the real loader and checks its output hash; rung 4 with a deliberately slow plugin to prove the bypass; rung 5 per-slot timing.

### Phase 6: Share Grain with the tape plan
- **Do:** the tape plan's Grain (its phase 7) and this Grain are one node, not two. Whichever lands first, the other reuses it. The same goes for Ripple, which could join as a sixth built-in module or ship as a `.ptfx`.

### Phase 7: See and edit moves in the pattern editor
- **Do:** a per-step marker where moves fire; clear or nudge moves in a selection; *Print to FX* for simple moves that fit the two step FX columns (and refuse where they'd collide).
- **Discuss first:** this touches the pattern editor's workflow, so it starts as a Discussion topic with a mockup.

### Phase 8: The Original
- **Do:** phases 1–2 and Perform shapes on MK66; they need almost no RAM. The engine's *memory* fits on the Original too, because it has the same 1.5 MB delay buffer and 64 KB reverb buffer. The question there is CPU, so phase 0's numbers from the Original decide which modules it gets and how many grains.

---

## 8. Open items

1. **Sidecar loading in song mode.** Song mode preloads the next pattern. I need to find exactly where (grep the pattern load path) and load the sidecar there too, in the main loop, so a pattern change never waits on the card.
2. **Ring split and CPU per device.** Phase 0 sets the A/B/Chain split of the 1.5 MB (my starting guess is 768/512/256 KB) and the grain count per device.
3. **Perform FX that change the sequencer** (pattern length, play mode): **decided, live only.** They work as now while you hold the pad, but they're never recorded, so a pattern can't change its own length or order on replay.
4. **MIDI tracks.** Moves replay on MIDI tracks for the slots that make sense there (CC values). The engine doesn't apply, because there's no audio. The UI should grey those slots out rather than fail quietly.
5. **Naming.** "Moves", "engine", "buses", "throws" and "movers" are working names. None of them is the S4's, and that's deliberate.
6. **Wet only.** A send is wet *and* dry. For "only the mangled version", the project's existing pre-fader sends setting (`sendsMode`, used in `modReverbSend`) already does it: send pre-fader, pull the track's volume down, and only the engine's version plays. I'll make sure the sends screen says that, rather than adding a per-track option.
7. **Step FX for the engine.** Moves cover "record everything". A few engine step FX (for example Grain freeze or Delay throw on a step) would be appended to `enFxType`, but the FX list is already crowded (tape plan §2.2), so I'm leaving that for after phase 4.
8. **Tracks 9–16 on Tracker+.** They're MIDI-only, so they have no audio to route. The sends stay at 12 sources, which is also what fits the 12 pad columns.
9. **Old sends while the engine is on.** Delay send into bus A and reverb send into Reverb is my default. The engine's Delay and Reverb sound different from the old ones (they're modulated by design), so "close to before" means the same sends still reach a delay and a reverb, not the same sound. The alternative is to ignore them while the engine is on, which is simpler to explain but makes turning the engine on silence a project's existing effects.
10. **Where plugin code runs.** Built-ins sit in ITCM on IMX. A loaded `.ptfx` runs from wherever the loader puts it (external RAM today), which is slower. Phase 5 measures it; a small ITCM window for the active slots' plugins is possible, but ITCM has ~66 KB free, so it'd be first come, first served.
11. **ABI versioning.** Appending to `PtfxHostApi` needs a version or size field the plugin can check, so a new plugin on old firmware refuses to load instead of calling a function that isn't there. `format_version` in the header is the obvious place.

---

## 9. What shipped, and where it moved from the plan

The `feat/perform-engine` branch builds every phase above except 0 (it needs hardware) and 8 (the Original). Here's where the build ended up somewhere other than where the plan said, and why.

- **Moves files, not a pattern sidecar per pattern struct.** Each pattern's moves live in `patterns/moves_NN.mvs`, a 16-byte header plus 8 bytes per move, with `patterns/moves.idx` as a 256-bit index, so the pattern editor can show "moves" in the title without opening a file. Pattern files stay byte-identical. The swap happens in `performMoves::update()` in the main loop. Playback catches up on what it missed while the file loaded, which also covers song mode's pattern changes (open item 1).
- **The engine sidecar is per project**, at `patterns/perform.pte`. It's the whole `EngineSettings` struct, and it's checked for magic, version and every range before it's used, so a bad or foreign file is ignored rather than trusted.
- **Bus A is the old delay send and bus B the old reverb send** (open item 9, the default I proposed). Per-source trims on the Sends page multiply the stock send, so they shape a send but can't create one from 0.
- **Memory.** The engine parks the stock delay and Polyverb and uses the 1.5 MB delay buffer as its arena; each slot takes what its module asks for, so there's no fixed A/B/Chain split (open item 2). The engine object needs 64 KB of fast-enough RAM, and IMX external RAM was already full, so `PERFORM_MEMORY_SIZE` comes out of `SAMPLE_MEMORY_SIZE`: every IMX user loses 64 KB of sample memory, out of about 54 MB.
- **Resample lives in Perform, not the sample recorder.** It records the master stem into the free sample memory above the loaded samples and saves it to `Recordings/resample_NNN`. Wiring it into the recorder would have meant a new recorder source and a state machine I'd have to keep byte-identical for the existing sources. Living in Perform, it also sits where you're playing.
- **Live-only FX.** Pattern length and pattern play mode never record (open item 3, decided).
- **Plugins.** Real-time `.ptfx` modules load from `/Effects/Engine`, need `PTFX_FLAG_REALTIME` and `format_version == 1`, and get a 500 µs budget a block; after 8 blocks over, the slot bypasses. The appended host calls (tempo, block counter, history) are only handed to plugins with the realtime flag, and those live in their own folder that the sample editor never scans, so an old firmware never meets one (open item 11, for now).
- **The block counter follows the transport.** It resets at play start with the movers, so a plugin's tempo maths lines up with the pattern.
- **A fourth sub page, Movers.** Shift+Perform steps through Perform → Engine → Sends → Movers. The four LFOs needed somewhere to set shape and rate, and the Engine page's eight bars are already taken by the slot's seven parameters and its Input.
- **Phase 7 is the marker only.** The pattern editor shows that a pattern has moves; editing them in the grid still needs the Discussion first.

What I haven't run: anything on hardware (rungs 4–6). CPU per module, the block pool's high water and each sub page's display-list bytes are still estimates, so phase 0's measurements are the first thing to do on a device.
