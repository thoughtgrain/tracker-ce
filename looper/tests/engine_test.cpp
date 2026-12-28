// Engine tests: the real engine code, built with plain g++ (AddressSanitizer and UBSan on),
// driven a block at a time the way the audio interrupt drives it.
//
//   make -C looper test
#include "engine/Engine.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace looper;

namespace
{
int gFailures = 0;
int gChecks = 0;

#define CHECK(cond)                                                              \
    do                                                                           \
    {                                                                            \
        gChecks++;                                                               \
        if (!(cond))                                                             \
        {                                                                        \
            gFailures++;                                                         \
            printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                        \
    } while (0)

struct Rig
{
    std::vector<uint8_t> memory;
    Engine* engine;
    double phase = 0.0;
    double hz = 0.0;        // 0 = silence in
    double amplitude = 8000.0;
    std::vector<int16_t> out; // interleaved, everything rendered while `keep` is set
    bool keep = false;

    explicit Rig(uint32_t megabytes = 8) : memory(megabytes * 1024 * 1024), engine(new Engine)
    {
        engine->init(memory.data(), (uint32_t)memory.size());
        while (engine->service())
        {
        }
        // Tests listen to the loops, not to the input passed through.
        engine->post(Engine::kSetGlobal, 0, kMonitor, 0);
        run(1);
    }
    ~Rig() { delete engine; }

    void run(int blocks)
    {
        int16_t in[kBlock * 2], l[kBlock], r[kBlock];
        for (int b = 0; b < blocks; b++)
        {
            for (int i = 0; i < kBlock; i++)
            {
                const int16_t s = hz > 0.0 ? (int16_t)(amplitude * sin(phase)) : 0;
                phase += 2.0 * M_PI * hz / 44100.0;
                in[2 * i] = s;
                in[2 * i + 1] = s;
            }
            engine->render(in, l, r);
            engine->service();
            if (keep)
            {
                for (int i = 0; i < kBlock; i++)
                {
                    out.push_back(l[i]);
                    out.push_back(r[i]);
                }
            }
        }
    }
    void press(Engine::Command c, int track = 0, int a = 0, int b = 0)
    {
        engine->post(c, (uint8_t)track, a, b);
    }
    TrackState state(int t) { return engine->track(t).state.load(); }
    uint32_t length(int t) { return engine->track(t).length.load(); }
    std::vector<int16_t> tape(int t)
    {
        std::vector<int16_t> v(length(t) * 2);
        engine->readFrames(t, 0, v.data(), length(t));
        return v;
    }
    // Largest step between neighbouring output samples (left channel).
    int maxStep()
    {
        int worst = 0;
        for (size_t i = 2; i < out.size(); i += 2)
            worst = std::max(worst, std::abs(out[i] - out[i - 2]));
        return worst;
    }
};

void testFreeTakeLoopsWithoutAClick()
{
    printf("free first take, loop point\n");
    Rig rig;
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run(345); // just over a second: not a whole number of cycles, so an unblended seam would step
    CHECK(rig.state(0) == TrackState::kRecording);
    rig.press(Engine::kRecord, 0);
    rig.run(1);
    CHECK(rig.state(0) == TrackState::kPlaying);
    const uint32_t length = rig.length(0);
    CHECK(length > 44000 && length <= 345 * 128);
    CHECK(rig.engine->view().barFrames.load() > 0);

    rig.keep = true;
    rig.run(3 * 345 + 10); // three times round
    // A 220 Hz sine at this level moves at most ~250 per sample (unity through the mixer).
    // A raw seam could step by thousands.
    const int step = rig.maxStep();
    printf("  largest sample step over three loops: %d\n", step);
    CHECK(step < 600);
    int peak = 0;
    for (int16_t s : rig.out)
        peak = std::max(peak, std::abs((int)s));
    CHECK(peak > 6000 && peak < 9000); // unity: what went in comes out
}

void testOverdubSumsAndUndoIsExact()
{
    printf("overdub, undo, redo\n");
    Rig rig;
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run(700); // about two seconds: crosses several chunks
    rig.press(Engine::kRecord, 0);
    rig.run(4);
    rig.hz = 0.0;
    rig.run(8); // let the live blend of the loop start finish against silence... it already has
    const std::vector<int16_t> before = rig.tape(0);

    // A partial overdub that starts and ends mid-chunk.
    rig.run(150);
    rig.hz = 330.0;
    rig.amplitude = 5000.0;
    rig.press(Engine::kRecord, 0);
    rig.run(1);
    CHECK(rig.state(0) == TrackState::kOverdubbing);
    rig.run(260);
    rig.press(Engine::kRecord, 0);
    rig.run(4);
    CHECK(rig.state(0) == TrackState::kPlaying);
    rig.hz = 0.0;
    rig.run(40); // the edge chunks get their copies finished
    CHECK(rig.engine->track(0).undo.load() == 1);
    const std::vector<int16_t> after = rig.tape(0);
    CHECK(after != before);
    size_t changed = 0;
    for (size_t i = 0; i < after.size(); i++)
        changed += after[i] != before[i];
    printf("  overdub changed %zu of %zu samples\n", changed, after.size());
    CHECK(changed > 60000 && changed < after.size());

    rig.press(Engine::kUndo, 0);
    rig.run(2);
    CHECK(rig.engine->track(0).undo.load() == 2);
    CHECK(rig.tape(0) == before); // bit for bit
    rig.press(Engine::kUndo, 0);
    rig.run(2);
    CHECK(rig.tape(0) == after);

    // An overdub that goes round more than once: everything is saved, once.
    rig.press(Engine::kUndo, 0);
    rig.run(2);
    rig.hz = 440.0;
    rig.press(Engine::kRecord, 0);
    rig.run(1600);
    rig.press(Engine::kRecord, 0);
    rig.run(4);
    rig.hz = 0.0;
    rig.run(4);
    CHECK(rig.engine->track(0).undo.load() == 1);
    rig.press(Engine::kUndo, 0);
    rig.run(2);
    CHECK(rig.tape(0) == before);
}

void testSecondTrackLocksToTheBar()
{
    printf("second track, bar lock\n");
    Rig rig;
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run(400);
    rig.press(Engine::kRecord, 0);
    rig.run(1);
    const uint32_t bar = rig.engine->view().barFrames.load();
    const uint32_t first = rig.length(0);
    CHECK(first % bar == 0);

    rig.run(77); // start the second take somewhere inside the bar
    rig.press(Engine::kRecord, 1);
    rig.run((int)(first * 2 / kBlock) - 30); // stop a little before two loops' worth
    rig.press(Engine::kRecord, 1);
    rig.run(1);
    CHECK(rig.engine->track(1).closing.load());
    rig.run(60);
    CHECK(rig.state(1) == TrackState::kPlaying);
    CHECK(rig.length(1) == 2 * first);

    // Ten simulated minutes: the two heads must keep exactly the same offset.
    auto offset = [&] {
        const uint32_t a = rig.engine->track(0).position.load();
        const uint32_t b = rig.engine->track(1).position.load();
        return (b + first - a % first) % first;
    };
    const uint32_t start = offset();
    bool steady = true;
    for (int i = 0; i < 2000; i++)
    {
        rig.run(103);
        steady = steady && offset() == start;
    }
    CHECK(steady);

    // Stop and restart the transport: both come back in the same relation.
    rig.press(Engine::kTransport);
    rig.run(50);
    CHECK(!rig.engine->view().running.load());
    rig.press(Engine::kTransport);
    rig.run(9);
    CHECK(offset() == start);
}

void testMetronomeCountInAndWholeBars()
{
    printf("metronome: count-in and whole bars\n");
    Rig rig;
    rig.press(Engine::kSetGlobal, 0, kTempo, 120);
    rig.press(Engine::kSetGlobal, 0, kMetronome, 1);
    rig.run(1);
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run(2);
    CHECK(rig.state(0) == TrackState::kCountIn);
    const uint32_t bar = rig.engine->view().barFrames.load();
    CHECK(bar == 88200); // 4 beats at 120 bpm
    rig.run((int)(bar / kBlock) + 2);
    CHECK(rig.state(0) == TrackState::kRecording);
    rig.run((int)(bar * 2 / kBlock) - 100); // nearly two bars
    rig.press(Engine::kRecord, 0);
    rig.run(120);
    CHECK(rig.state(0) == TrackState::kPlaying);
    CHECK(rig.length(0) == 2 * bar);
}

void testClearGivesTheMemoryBack()
{
    printf("memory: clear returns everything\n");
    Rig rig;
    const uint32_t free = rig.engine->view().freeFrames.load();
    CHECK(free > 30u * 44100);
    rig.hz = 220.0;
    for (int t = 0; t < kTracks; t++)
    {
        rig.press(Engine::kRecord, t);
        rig.run(400);
        rig.press(Engine::kRecord, t);
        rig.run(450);
    }
    rig.press(Engine::kRecord, 2);
    rig.run(500);
    rig.press(Engine::kRecord, 2);
    rig.run(20);
    CHECK(rig.engine->view().freeFrames.load() < free);
    rig.press(Engine::kClearAll);
    rig.run(600);
    for (int t = 0; t < kTracks; t++)
        CHECK(rig.state(t) == TrackState::kEmpty);
    CHECK(rig.engine->view().freeFrames.load() == free);
    CHECK(rig.engine->view().barFrames.load() == 0);
}

void testRecordingStopsWhenMemoryRunsOut()
{
    printf("memory: a take ends when there is no more\n");
    Rig rig(3); // little more than the engine's own buffers
    const uint32_t free = rig.engine->view().freeFrames.load();
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run((int)(free / kBlock) + 300);
    CHECK(rig.state(0) == TrackState::kPlaying);
    CHECK(rig.length(0) > 0 && rig.length(0) <= free);
    // No room for undo now: an overdub must refuse rather than write without it.
    const std::vector<int16_t> before = rig.tape(0);
    rig.press(Engine::kRecord, 0);
    rig.run(50);
    rig.press(Engine::kRecord, 0);
    rig.run(10);
    CHECK(rig.tape(0) == before);
}

void testEffectsStayFinite()
{
    printf("effects: every parameter at random, output stays sane\n");
    Rig rig;
    rig.hz = 180.0;
    rig.amplitude = 20000.0;
    for (int t = 0; t < kTracks; t++)
    {
        rig.press(Engine::kRecord, t);
        rig.run(300);
        rig.press(Engine::kRecord, t);
        rig.run(330);
    }
    rig.hz = 0.0;
    uint32_t seed = 12345;
    auto rnd = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    };
    rig.keep = true;
    bool moved = false;
    for (int round = 0; round < 400; round++)
    {
        for (int n = 0; n < 6; n++)
        {
            const int p = (int)(rnd() % kParamCount);
            rig.press(Engine::kSetParam, (int)(rnd() % kTracks), p, (int)(rnd() % (kParams[p].max + 1)));
        }
        if (round % 37 == 0)
            rig.press(Engine::kJump, (int)(rnd() % kTracks), (int)(rnd() % 8));
        if (round % 53 == 0)
            rig.press(Engine::kSetGlobal, 0, kSpaceSize, (int)(rnd() % 101));
        rig.run(24);
    }
    for (int16_t s : rig.out)
        moved = moved || s != 0;
    CHECK(moved);
    CHECK(rig.engine->view().dropped.load() == 0);

    // Back to defaults: the output must settle to the plain loops again (no stuck state).
    for (int t = 0; t < kTracks; t++)
    {
        for (int p = 0; p < kParamCount; p++)
            rig.press(Engine::kSetParam, t, p, kParams[p].def);
        rig.run(2);
    }
    rig.out.clear();
    rig.run(3000);
    rig.out.clear();
    rig.run(400);
    int peak = 0;
    for (int16_t s : rig.out)
        peak = std::max(peak, std::abs((int)s));
    printf("  peak with four loops at defaults: %d\n", peak);
    CHECK(peak > 5000 && peak <= 32767);
}

// A loop runs through two effects of its choosing. A test that turns one effect's knob
// puts that effect in the first slot (grains are in the second from the start).
template<typename R>
void fxFor(R& rig, int track, int param)
{
    const Device d = kParams[param].device;
    const int kind = d == kDevFilter    ? kFxFilter
                     : d == kDevFilter2 ? kFxRing
                     : d == kDevColor   ? kFxColor
                     : d == kDevLofi    ? kFxLofi
                     : d == kDevTrem    ? kFxTrem
                     : d == kDevChorus  ? kFxChorus
                     : d == kDevFold    ? kFxFold
                                        : -1;
    if (kind >= 0)
        rig.press(Engine::kSetParam, track, kFx1Type, kind);
}

void testEachEffectDoesSomething()
{
    printf("effects: each device changes the sound\n");
    struct Case
    {
        const char* name;
        Param param;
        int value;
    };
    const Case cases[] = { { "speed half", kTapeSpeed, 62 }, { "speed reverse", kTapeSpeed, 25 },
                           { "slice", kTapeSlice, 3 },       { "wow", kTapeWow, 80 },
                           { "grain", kGrainMix, 100 },      { "filter", kFilterCutoff, 30 },
                           { "drive", kColorDrive, 80 },     { "crush", kColorCrush, 60 },
                           { "tilt", kColorTilt, 10 },       { "echo", kEchoMix, 70 },
                           { "space", kSpaceSend, 80 },      { "compress", kColorCompress, 80 },
                           { "noise", kColorNoise, 80 },     { "pan", kPan, 0 },
                           { "tremolo", kTremDepth, 100 },   { "chorus", kChorusMix, 50 },
                           { "fold", kFoldAmount, 60 },      { "fold bias", kFoldBias, 60 } };
    std::vector<int16_t> reference;
    for (int c = -1; c < (int)(sizeof(cases) / sizeof(cases[0])); c++)
    {
        Rig rig;
        rig.hz = 300.0;
        rig.press(Engine::kRecord, 0);
        rig.run(400);
        rig.press(Engine::kRecord, 0);
        rig.run(10);
        rig.hz = 0.0;
        if (c >= 0)
        {
            fxFor(rig, 0, cases[c].param);
            rig.press(Engine::kSetParam, 0, cases[c].param, cases[c].value);
        }
        rig.run(200);
        rig.keep = true;
        rig.run(300);
        if (c < 0)
        {
            reference = rig.out;
            continue;
        }
        long difference = 0;
        for (size_t i = 0; i < rig.out.size(); i++)
            difference += std::abs(rig.out[i] - reference[i]);
        const long average = difference / (long)rig.out.size();
        printf("  %-14s average difference %ld\n", cases[c].name, average);
        CHECK(average > 20);
    }
}

void testLoadingALoop()
{
    printf("load: audio written from the main loop plays back\n");
    Rig rig;
    const uint32_t frames = 50000;
    std::vector<int16_t> source(frames * 2);
    for (uint32_t i = 0; i < frames; i++)
        source[2 * i] = source[2 * i + 1] = (int16_t)(9000.0 * sin(2.0 * M_PI * 250.0 * i / 44100.0));
    rig.press(Engine::kReserve, 1, (int)frames);
    rig.run(1);
    CHECK(rig.state(1) == TrackState::kLoading);
    CHECK(rig.engine->loadWrite(1, 0, source.data(), frames));
    rig.press(Engine::kLoaded, 1, (int)frames, 0);
    rig.run(1);
    CHECK(rig.state(1) == TrackState::kStopped);
    CHECK(rig.length(1) == frames);
    CHECK(rig.tape(1) == source);
    rig.press(Engine::kPlayStop, 1);
    rig.keep = true;
    rig.run(100);
    int peak = 0;
    for (int16_t s : rig.out)
        peak = std::max(peak, std::abs((int)s));
    CHECK(peak > 7000);
}

// -- step locks and scenes ---------------------------------------------------------------------
// A loaded loop of eight steps of exactly 100 blocks each, started from bar 1, so every step
// boundary is a block boundary and a retouched step can be compared sample for sample.
constexpr uint32_t kStepFrames = 100 * kBlock;
constexpr uint32_t kLockLoop = 8 * kStepFrames;

std::vector<int16_t> lockSource()
{
    std::vector<int16_t> source(kLockLoop * 2);
    for (uint32_t i = 0; i < kLockLoop; i++)
    {
        // Two tones that don't repeat within a step, so a sample says where it came from.
        const double v = 3500.0 * sin(2.0 * M_PI * 251.0 * i / 44100.0) +
                         2000.0 * sin(2.0 * M_PI * 3.7 * i / 44100.0);
        source[2 * i] = source[2 * i + 1] = (int16_t)v;
    }
    return source;
}

void loadLockLoop(Rig& rig, const std::vector<int16_t>& source)
{
    rig.press(Engine::kReserve, 0, (int)kLockLoop);
    rig.run(1);
    rig.engine->loadWrite(0, 0, source.data(), kLockLoop);
    rig.press(Engine::kLoaded, 0, (int)kLockLoop, 0);
    rig.run(1);
    rig.press(Engine::kTransport); // stop: every loop parks at bar 1
    rig.run(1);
    rig.press(Engine::kPlayStop, 0);
}

// The left channel of the loop's second pass with one lock set (the first has the fade-in).
std::vector<int> passWithLock(const std::vector<int16_t>& source,
                              int step,
                              int lane,
                              int word,
                              int secondWord = 0)
{
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kSetStep, 0, step * kLanes + lane, word);
    if (secondWord != 0)
        rig.press(Engine::kSetStep, 0, step * kLanes + kLaneFx2, secondWord);
    rig.press(Engine::kTransport);
    rig.keep = true;
    rig.run(1600);
    std::vector<int> pass(kLockLoop);
    for (uint32_t i = 0; i < kLockLoop; i++)
        pass[i] = rig.out[2 * (kLockLoop + i)];
    return pass;
}

// The chain at rest isn't bit-exact unity (it comes out about 0.2 % low), so "the same sample"
// means within one percent and a few counts. A wrong position is off by hundreds.
bool differs(int got, int expected)
{
    return std::abs(got - expected) > 4 + std::abs(expected) / 100;
}

// Frames in [from, to) of the pass that aren't what `expect(i)` says.
template<typename F>
int wrong(const std::vector<int>& pass, uint32_t from, uint32_t to, F expect)
{
    int count = 0;
    for (uint32_t i = from; i < to; i++)
        count += differs(pass[i], expect(i)) ? 1 : 0;
    return count;
}

void testStepLocks()
{
    printf("step locks: a note, reverse, repeat and a knob lock act on their step only\n");
    const std::vector<int16_t> source = lockSource();
    auto tape = [&](uint32_t i) { return (int)source[2 * (i % kLockLoop)]; };
    const uint32_t settle = 512; // past the short crossfade where the head moves

    {
        // +12: the step plays its own start at double speed and runs on into the next one.
        const std::vector<int> pass = passWithLock(source, 2, kLaneNote, noteWord(12));
        const uint32_t start = 2 * kStepFrames;
        CHECK(wrong(pass, 0, start, tape) == 0);
        CHECK(wrong(pass,
                    start + settle,
                    start + kStepFrames,
                    [&](uint32_t i) { return tape(start + 2 * (i - start)); }) == 0);
        CHECK(wrong(pass, start + kStepFrames + settle, kLockLoop, tape) == 0); // back on the clock
    }
    {
        // -12: half speed, so only the first half of the step is heard.
        const std::vector<int> pass = passWithLock(source, 5, kLaneNote, noteWord(-12));
        const uint32_t start = 5 * kStepFrames;
        int bad = 0;
        for (uint32_t i = start + settle; i < start + kStepFrames; i += 2)
            bad += differs(pass[i], tape(start + (i - start) / 2)) ? 1 : 0;
        CHECK(bad == 0);
        CHECK(wrong(pass, start + kStepFrames + settle, kLockLoop, tape) == 0);
    }
    {
        // +7 isn't a ratio of whole frames: check the pitch by counting zero crossings.
        const std::vector<int> pass = passWithLock(source, 1, kLaneNote, noteWord(7));
        auto crossings = [&](uint32_t from)
        {
            int n = 0;
            for (uint32_t i = from + settle; i < from + kStepFrames - 1; i++)
                n += (pass[i] < 0) != (pass[i + 1] < 0) ? 1 : 0;
            return n;
        };
        const double ratio = (double)crossings(kStepFrames) / (double)crossings(3 * kStepFrames);
        printf("  +7 semitones: pitch ratio %.3f (1.498 expected)\n", ratio);
        CHECK(ratio > 1.44 && ratio < 1.56);
    }
    {
        const std::vector<int> pass = passWithLock(source, 6, kLaneFx1, fxWord(kFxReverse, 0));
        const uint32_t start = 6 * kStepFrames;
        CHECK(wrong(pass, 0, start, tape) == 0);
        CHECK(wrong(pass,
                    start + settle,
                    start + kStepFrames,
                    [&](uint32_t i) { return tape(start + kStepFrames - 1 - (i - start)); }) == 0);
        CHECK(wrong(pass, start + kStepFrames + settle, kLockLoop, tape) == 0);
    }
    {
        // Repeat 1/4: the first quarter of the step, four times.
        const std::vector<int> pass = passWithLock(source, 3, kLaneFx1, fxWord(kFxRepeat, 2));
        const uint32_t start = 3 * kStepFrames, window = kStepFrames / 4;
        int bad = 0;
        for (uint32_t i = start + settle; i < start + kStepFrames; i++)
        {
            const uint32_t in = (i - start) % window;
            if (in >= 64 && in < window - 64) // the ends of each repeat are faded
                bad += differs(pass[i], tape(start + in)) ? 1 : 0;
        }
        CHECK(bad == 0);
        CHECK(wrong(pass, start + kStepFrames + settle, kLockLoop, tape) == 0);
    }
    {
        // Level 0 on the second lane silences the step and nothing else.
        const std::vector<int> pass = passWithLock(source, 4, kLaneFx2, fxWord(kFxLevel, 0));
        const uint32_t start = 4 * kStepFrames;
        CHECK(wrong(pass, 0, start, tape) == 0);
        CHECK(wrong(pass, start + 256, start + kStepFrames, [](uint32_t) { return 0; }) == 0);
        CHECK(wrong(pass, start + kStepFrames + 256, kLockLoop, tape) == 0);
    }
    {
        // A knob lock changes its own step. With both lanes on the same knob the second wins.
        const std::vector<int> cut = passWithLock(source, 1, kLaneFx1, fxWord(kFxCutoff, 15));
        CHECK(wrong(cut, 0, kStepFrames, tape) == 0);
        CHECK(wrong(cut, kStepFrames + settle, 2 * kStepFrames, tape) > (int)kStepFrames / 2);
        const std::vector<int> both =
          passWithLock(source, 4, kLaneFx1, fxWord(kFxLevel, 80), fxWord(kFxLevel, 0));
        CHECK(wrong(both, 4 * kStepFrames + 256, 5 * kStepFrames, [](uint32_t) { return 0; }) == 0);
    }
    {
        // Reverse and a note together: backwards at double speed from the step's end.
        const std::vector<int16_t> src = source;
        Rig rig;
        loadLockLoop(rig, src);
        rig.press(Engine::kSetStep, 0, 2 * kLanes + kLaneNote, noteWord(12));
        rig.press(Engine::kSetStep, 0, 2 * kLanes + kLaneFx1, fxWord(kFxReverse, 0));
        rig.press(Engine::kTransport);
        rig.keep = true;
        rig.run(1600);
        const uint32_t start = 2 * kStepFrames;
        int bad = 0;
        for (uint32_t i = start + settle; i < start + kStepFrames / 2; i++)
            bad +=
              differs(rig.out[2 * (kLockLoop + i)], tape(start + kStepFrames - 1 - 2 * (i - start)))
                ? 1
                : 0;
        CHECK(bad == 0);
        // No clicks where the head leaves the clock and rejoins it. (The test loop's own
        // seam isn't continuous, so the second pass is checked from its second frame.)
        int worst = 0;
        for (uint32_t i = kLockLoop + 1; i < 2 * kLockLoop; i++)
            worst = std::max(worst, std::abs(rig.out[2 * i] - rig.out[2 * i - 2]));
        printf("  largest step between samples through a reversed +12 step: %d\n", worst);
        CHECK(worst < 1200);

        // Overdubbing isn't refused because a retouched step happens to be playing.
        rig.keep = false;
        rig.run(250); // into step 2 of the third pass
        rig.press(Engine::kRecord, 0);
        rig.run(2);
        CHECK(rig.state(0) == TrackState::kOverdubbing);
        rig.press(Engine::kRecord, 0);
        rig.run(4);

        // Locks go with the audio they were set on.
        const uint32_t serial = rig.engine->view().settingsSerial.load();
        rig.press(Engine::kClear, 0);
        rig.run(1);
        CHECK(rig.engine->step(0, 2, kLaneNote) == 0 && rig.engine->step(0, 2, kLaneFx1) == 0);
        CHECK(rig.engine->view().settingsSerial.load() != serial);
    }
}

void testScenes()
{
    printf("scenes: stored whole, launched on the bar line\n");
    const std::vector<int16_t> source = lockSource();
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.run(10);
    const Engine& e = *rig.engine;

    rig.press(Engine::kSceneStore, 0, 0); // scene 1: playing, open filter, no locks
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 20);
    rig.press(Engine::kSetStep, 0, 3 * kLanes + kLaneNote, noteWord(-5));
    rig.press(Engine::kMute, 0);
    rig.press(Engine::kSceneStore, 0, 1); // scene 2: muted, filter closed, a note on step 4
    rig.run(1);
    CHECK(e.view().scene.load() == 1);
    CHECK(e.scene(0).used.load() == 1 && e.scene(1).used.load() == 1 &&
          e.scene(2).used.load() == 0);

    const uint32_t serial = e.view().settingsSerial.load();
    rig.press(Engine::kSceneLaunch, 0, 0);
    rig.run(20); // mid-bar: nothing has changed yet
    CHECK(e.view().scenePending.load() == 0);
    CHECK(e.param(0, kFilterCutoff) == 20 && e.track(0).muted.load());
    rig.run(800); // a bar line has passed
    CHECK(e.view().scenePending.load() == kNoScene && e.view().scene.load() == 0);
    CHECK(e.param(0, kFilterCutoff) == 100 && !e.track(0).muted.load());
    // Both scenes play the loop's first pattern, so the note written on it is still there:
    // a scene names a pattern and doesn't carry locks of its own (testPatterns).
    CHECK(e.step(0, 3, kLaneNote) == noteWord(-5));
    CHECK(e.view().settingsSerial.load() != serial);

    rig.press(Engine::kSceneLaunch, 0, 1);
    rig.run(801);
    CHECK(e.param(0, kFilterCutoff) == 20 && e.track(0).muted.load());
    CHECK(e.step(0, 3, kLaneNote) == noteWord(-5));

    // A scene keeps the Perform punches that were on when it was stored, and launching it
    // puts them back on the bar line. One stored with none on takes them off.
    rig.press(Engine::kSetPunch, 0, kPunchFilter, 3);
    rig.press(Engine::kSetPunch, 1, kPunchRepeat, 5);
    rig.press(Engine::kSceneStore, 0, 6);
    rig.press(Engine::kSetPunch, 0, kPunchFilter, 0);
    rig.press(Engine::kSetPunch, 1, kPunchRepeat, 0);
    rig.press(Engine::kSceneStore, 0, 7);
    rig.run(1);
    CHECK(e.scene(6).punched.load() == 1 && e.scene(6).punch[0][kPunchFilter].load() == 3 &&
          e.scene(6).punch[1][kPunchRepeat].load() == 5);
    CHECK(e.track(0).punch.load() == 0 && e.track(0).punchAt[kPunchFilter].load() == 0);
    const uint32_t punchSerial = e.view().punchSerial.load();
    rig.press(Engine::kSceneLaunch, 0, 6);
    rig.run(20); // mid-bar: not yet
    CHECK(e.track(0).punch.load() == 0);
    rig.run(800);
    CHECK(e.track(0).punch.load() == (1 << kPunchFilter) &&
          e.track(0).punchAt[kPunchFilter].load() == 3);
    CHECK(e.track(1).punch.load() == (1 << kPunchRepeat) &&
          e.track(1).punchAt[kPunchRepeat].load() == 5);
    CHECK(e.view().punchSerial.load() != punchSerial);
    rig.press(Engine::kSceneLaunch, 0, 7);
    rig.run(801);
    CHECK(e.track(0).punch.load() == 0 && e.track(1).punch.load() == 0 &&
          e.track(1).punchAt[kPunchRepeat].load() == 0);
    // Between two scenes by hand. Scene 7 has the filter at 20 and a punch on loop 1's
    // filter; scene 8 has it at 100, loop 1 muted, and no punches. An amount sits where the
    // dial puts it at once; a choice is A's below the middle and B's from there on.
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 20);
    rig.press(Engine::kSetPunch, 0, kPunchFilter, 3);
    rig.press(Engine::kSceneStore, 0, 6);
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 100);
    rig.press(Engine::kSetPunch, 0, kPunchFilter, 0);
    rig.press(Engine::kMute, 0);
    rig.press(Engine::kSceneStore, 0, 7);
    rig.run(1);
    const bool mutedInB = e.track(0).muted.load();
    rig.press(Engine::kSceneBlend, 0, 6 | 7 << 4, 0);
    rig.run(1);
    CHECK(e.param(0, kFilterCutoff) == 20 && e.track(0).muted.load() != mutedInB);
    CHECK(e.track(0).punchAt[kPunchFilter].load() == 3 && e.view().scene.load() == 6);
    rig.press(Engine::kSceneBlend, 0, 6 | 7 << 4, 25);
    rig.run(1);
    CHECK(e.param(0, kFilterCutoff) == 40 && e.track(0).punchAt[kPunchFilter].load() == 3);
    rig.press(Engine::kSceneBlend, 0, 6 | 7 << 4, 50);
    rig.run(1);
    CHECK(e.param(0, kFilterCutoff) == 60 && e.track(0).muted.load() == mutedInB);
    CHECK(e.track(0).punchAt[kPunchFilter].load() == 0 && e.view().scene.load() == 7);
    rig.press(Engine::kSceneBlend, 0, 6 | 7 << 4, 100);
    rig.run(1);
    CHECK(e.param(0, kFilterCutoff) == 100);
    // A pair with an empty slot does nothing, and a launch after a blend is a launch.
    rig.press(Engine::kSceneBlend, 0, 6 | 5 << 4, 0);
    rig.run(1);
    CHECK(e.param(0, kFilterCutoff) == 100 && e.view().scene.load() == 7);
    rig.press(Engine::kSceneLaunch, 0, 6);
    rig.run(801);
    CHECK(e.param(0, kFilterCutoff) == 20 && e.view().scene.load() == 6);
    rig.press(Engine::kSetPunch, 0, kPunchFilter, 0);
    rig.press(Engine::kSceneStore, 0, 7); // scene 8 as the checks below expect: nothing on
    rig.run(1);

    // A scene from before punches were kept (an old project's) leaves them as they are.
    rig.press(Engine::kSetPunch, 0, kPunchFilter, 2);
    rig.run(1);
    rig.engine->scene(1).punched.store(0);
    rig.press(Engine::kSceneLaunch, 0, 1);
    rig.run(801);
    CHECK(e.view().scene.load() == 1 && e.track(0).punchAt[kPunchFilter].load() == 2);
    rig.press(Engine::kSetPunch, 0, kPunchFilter, 0);
    rig.press(Engine::kMute, 0); // scene 2 muted the loop; the checks below start unmuted
    rig.run(1);

    // A scene remembers which loops were playing; an empty slot launches nothing.
    rig.press(Engine::kPlayStop, 0);
    rig.press(Engine::kSceneStore, 0, 2);
    rig.press(Engine::kSceneLaunch, 0, 5);
    rig.run(2);
    CHECK(rig.state(0) == TrackState::kStopped && e.view().scenePending.load() == kNoScene);
    rig.press(Engine::kSceneLaunch, 0, 0);
    rig.run(801);
    CHECK(rig.state(0) == TrackState::kPlaying);
    rig.press(Engine::kSceneLaunch, 0, 2);
    rig.run(801);
    CHECK(rig.state(0) == TrackState::kStopped);

    // With the transport stopped there is no bar line to wait for.
    rig.press(Engine::kTransport);
    rig.press(Engine::kSceneLaunch, 0, 0);
    rig.run(2);
    CHECK(e.view().scene.load() == 0 && e.param(0, kFilterCutoff) == 100);
    rig.press(Engine::kSceneClear, 0, 0);
    rig.run(1);
    CHECK(e.scene(0).used.load() == 0 && e.view().scene.load() == kNoScene);
}

void testDirections()
{
    printf("direction: reverse, ping-pong and random all read the same bar clock\n");
    const std::vector<int16_t> source = lockSource();
    auto tape = [&](uint32_t i) { return (int)source[2 * (i % kLockLoop)]; };
    // Everything from bar 1, left channel, with the direction set before the transport starts.
    auto play = [&](Rig& rig, int direction, int blocks)
    {
        loadLockLoop(rig, source);
        rig.press(Engine::kSetParam, 0, kTapeDirection, direction);
        rig.press(Engine::kTransport);
        rig.keep = true;
        rig.run(blocks);
    };
    auto count = [&](Rig& rig, uint32_t from, uint32_t to, auto expect)
    {
        int bad = 0;
        for (uint32_t i = from; i < to; i++)
            bad += differs(rig.out[2 * i], expect(i)) ? 1 : 0;
        return bad;
    };
    const uint32_t L = kLockLoop;
    {
        Rig rig;
        play(rig, kDirReverse, 1600);
        CHECK(count(rig, L, 2 * L, [&](uint32_t i) { return tape(L - 1 - (i - L)); }) == 0);
        CHECK(rig.engine->track(0).backward.load());
        rig.run(2);
        // Back to forwards, the loop is exactly where it would have been: nothing drifted.
        rig.press(Engine::kSetParam, 0, kTapeDirection, kDirForward);
        rig.run(1598);
        CHECK(count(rig, 3 * L + 512, 4 * L, [&](uint32_t i) { return tape(i); }) == 0);
    }
    {
        Rig rig;
        play(rig, kDirPingPong, 2400);
        CHECK(count(rig, L, 2 * L, [&](uint32_t i) { return tape(L - 1 - (i - L)); }) == 0); // back
        CHECK(count(rig, 2 * L, 3 * L, [&](uint32_t i) { return tape(i); }) == 0); // and forth
        // The turn at each end is the same audio played back out: no step in the signal.
        int worst = 0;
        for (uint32_t i = L - 300; i < L + 300; i++)
            worst = std::max(worst, std::abs(rig.out[2 * i] - rig.out[2 * i - 2]));
        for (uint32_t i = 2 * L - 300; i < 2 * L + 300; i++)
            worst = std::max(worst, std::abs(rig.out[2 * i] - rig.out[2 * i - 2]));
        printf("  ping-pong: largest step between samples at the turns: %d\n", worst);
        CHECK(worst < 400);
    }
    {
        // Random: each step of the bar is, whole, some step of the loop.
        Rig rig;
        play(rig, kDirRandom, 2400);
        int matched = 0, moved = 0;
        for (uint32_t s = 8; s < 24; s++)
        {
            for (uint32_t r = 0; r < 8; r++)
            {
                const uint32_t at = s * kStepFrames;
                if (count(rig,
                          at + 512,
                          at + kStepFrames,
                          [&](uint32_t i) { return tape(r * kStepFrames + (i - at)); }) == 0)
                {
                    matched++;
                    moved += r != s % 8 ? 1 : 0;
                    break;
                }
            }
        }
        printf("  random: %d of 16 steps are whole steps of the loop, %d of them moved\n",
               matched,
               moved);
        CHECK(matched == 16 && moved >= 8);
    }
    {
        // A lock is on a place in the audio: in reverse, the +12 on step 3 is heard when the
        // loop gets to step 3 from the other side, and runs backwards from there.
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kSetParam, 0, kTapeDirection, kDirReverse);
        rig.press(Engine::kSetStep, 0, 2 * kLanes + kLaneNote, noteWord(12));
        rig.press(Engine::kTransport);
        rig.keep = true;
        rig.run(1600);
        const uint32_t at = L + 5 * kStepFrames, end = 3 * kStepFrames - 1; // tape step 3 ends here
        CHECK(count(rig,
                    at + 512,
                    at + kStepFrames,
                    [&](uint32_t i) { return tape(end - 2 * (i - at)); }) == 0);
        CHECK(count(rig,
                    at + kStepFrames + 512,
                    2 * L,
                    [&](uint32_t i) { return tape(L - 1 - (i - L)); }) == 0);
    }
    {
        // Running free (half speed), ping-pong turns the head at the ends instead of wrapping.
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kSetParam, 0, kTapeDirection, kDirPingPong);
        rig.press(Engine::kSetParam, 0, kTapeSpeed, 100);
        rig.press(Engine::kTransport);
        bool sawBack = false, sawForward = false;
        uint32_t lowest = L, highest = 0;
        for (int b = 0; b < 4000; b++)
        {
            rig.run(1);
            const uint32_t p = rig.engine->track(0).position.load();
            lowest = std::min(lowest, p);
            highest = std::max(highest, p);
            (rig.engine->track(0).backward.load() ? sawBack : sawForward) = true;
        }
        CHECK(sawBack && sawForward && lowest < 200 && highest > L - 200);
    }
}
} // namespace

void testLive()
{
    printf("live: a track with no loop plays the input through its chain\n");
    // The rig's input from its first frame, as the engine hears it at unity input gain.
    auto input = [](uint32_t i)
    { return (int)(int16_t)(8000.0 * sin(2.0 * M_PI * 220.0 * i / 44100.0)); };
    auto count = [&](Rig& rig, uint32_t from, uint32_t to, int scale)
    {
        int bad = 0;
        for (uint32_t i = from; i < to; i++)
            bad += differs(rig.out[2 * i], scale * input(i)) ? 1 : 0;
        return bad;
    };
    {
        Rig rig;
        rig.hz = 220.0;
        rig.keep = true;
        rig.run(20); // not live, monitor off: nothing
        CHECK(count(rig, 0, 20 * 128, 0) == 0);
        CHECK(!rig.engine->track(0).live.load());
        rig.press(Engine::kSetParam, 0, kTapeLive, 1);
        rig.run(20);
        CHECK(rig.engine->track(0).live.load());
        CHECK(rig.state(0) == TrackState::kEmpty);
        CHECK(count(rig, 21 * 128, 40 * 128, 1) == 0); // the input, once it has faded in
        CHECK(rig.maxStep() < 400);                    // and it faded in without a click
        // The live track is the monitor: with Monitor on the input isn't heard twice.
        rig.press(Engine::kSetGlobal, 0, kMonitor, 1);
        rig.run(20);
        CHECK(count(rig, 42 * 128, 60 * 128, 1) == 0);
        // Muted, the dry input stays out too: a live track can be silenced.
        rig.press(Engine::kMute, 0);
        rig.run(20);
        CHECK(count(rig, 62 * 128, 80 * 128, 0) == 0);
        rig.press(Engine::kMute, 0);
        // Live off again: the dry monitor comes back.
        rig.press(Engine::kSetParam, 0, kTapeLive, 0);
        rig.run(40);
        CHECK(count(rig, 102 * 128, 120 * 128, 1) == 0);
        CHECK(!rig.engine->track(0).live.load());
    }
    {
        // The chain is on the input, the take is recorded dry, and the loop plays through
        // the same chain afterwards.
        Rig rig;
        rig.hz = 220.0;
        rig.press(Engine::kSetParam, 0, kTapeLive, 1);
        fxFor(rig, 0, kColorCrush);
        rig.press(Engine::kSetParam, 0, kColorCrush, 90);
        rig.keep = true;
        rig.run(40);
        CHECK(count(rig, 2 * 128, 40 * 128, 1) > 1000); // crushed: not the input any more
        rig.press(Engine::kRecord, 0);
        rig.run(345);
        CHECK(rig.state(0) == TrackState::kRecording);
        CHECK(rig.engine->track(0).live.load());
        CHECK(count(rig, 100 * 128, 300 * 128, 0) > 10000); // still heard while recording
        rig.press(Engine::kRecord, 0);
        rig.run(2);
        CHECK(rig.state(0) == TrackState::kPlaying);
        CHECK(!rig.engine->track(0).live.load());
        const std::vector<int16_t> tape = rig.tape(0);
        int bad = 0;
        for (uint32_t i = 0; i < 20000; i++)
            bad +=
              std::abs(tape[2 * i] - tape[2 * i + 2]) > 300 ? 1 : 0; // a clean sine, no crush steps
        CHECK(bad == 0);
        // Cleared, the track is live again.
        rig.press(Engine::kClear, 0);
        rig.run(4);
        CHECK(rig.engine->track(0).live.load());
    }
}

// A punch for the tests: the effect and its value in one number.
constexpr int punchCode(PunchKind kind, int value)
{
    return kind * 16 + value;
}
constexpr int pReverse = punchCode(kPunchRepeat, 5), pRepeat2 = punchCode(kPunchRepeat, 1);
constexpr int pHalf = punchCode(kPunchPitch, 1), pDouble = punchCode(kPunchPitch, 8);
constexpr int pFilter = punchCode(kPunchFilter, 6), pWow = punchCode(kPunchWow, 7);
constexpr int pGrain = punchCode(kPunchGrain, 4), pShimmer = punchCode(kPunchGrain, 7);
constexpr int pCrush = punchCode(kPunchCrush, 6), pDrive = punchCode(kPunchDrive, 6);
constexpr int pCut = punchCode(kPunchLevel, 1);
void setPunch(Rig& rig, int track, int code)
{
    rig.press(Engine::kSetPunch, track, code / 16, code % 16);
}
void clearPunches(Rig& rig, int track)
{
    for (int k = 0; k < kPunchKindCount; k++)
        rig.press(Engine::kSetPunch, track, k, 0);
}

void testPunches()
{
    printf("punches: what a held pad does to one loop, and that letting go puts it back\n");
    const std::vector<int16_t> source = lockSource();
    auto tape = [&](uint32_t i) { return (int)source[2 * (i % kLockLoop)]; };
    const uint32_t L = kLockLoop, S = kStepFrames;
    auto count = [&](Rig& rig, uint32_t from, uint32_t to, auto expect)
    {
        int bad = 0;
        for (uint32_t i = from; i < to; i++)
            bad += differs(rig.out[2 * i], expect(i)) ? 1 : 0;
        return bad;
    };
    auto start = [&](Rig& rig, int mask)
    {
        loadLockLoop(rig, source);
        if (mask != 0)
            setPunch(rig, 0, mask);
        rig.press(Engine::kTransport);
        rig.keep = true;
    };
    {
        // Reverse held: every step backwards, the steps in order. Let go: the loop as it was.
        Rig rig;
        start(rig, pReverse);
        rig.run((int)(2 * L / 128));
        // (Each step starts with the short crossfade where the head moves.)
        int wrongInside = 0;
        for (uint32_t i = L; i < 2 * L; i++)
        {
            const uint32_t step = (i - L) / S, into = i - L - step * S;
            if (into >= 512)
                wrongInside += differs(rig.out[2 * i], tape(step * S + S - 1 - into)) ? 1 : 0;
        }
        CHECK(wrongInside == 0);
        clearPunches(rig, 0);
        rig.run((int)(L / 128));
        CHECK(count(rig, 2 * L + 512, 3 * L, [&](uint32_t i) { return tape(i); }) == 0);
    }
    {
        // Half: every step from its start at half speed.
        Rig rig;
        start(rig, pHalf);
        rig.run((int)(2 * L / 128));
        int bad = 0;
        for (uint32_t i = L; i < 2 * L; i += 2)
        {
            const uint32_t step = (i - L) / S, into = i - L - step * S;
            if (into >= 512)
                bad += differs(rig.out[2 * i], tape(step * S + into / 2)) ? 1 : 0;
        }
        CHECK(bad == 0);
        CHECK(rig.maxStep() < 1200); // step to step without a click
    }
    {
        // Repeat pressed in the middle of step 2 and held through steps 3 and 4: the first
        // half of step 2, over and over, in time with where the loop would have been.
        Rig rig;
        start(rig, 0);
        const uint32_t press = L + 2 * S + 1280, release = L + 5 * S;
        rig.run((int)(press / 128));
        setPunch(rig, 0, pRepeat2);
        rig.run((int)((release - press) / 128));
        clearPunches(rig, 0);
        rig.run((int)(L / 128));
        CHECK(count(rig, L, press, [&](uint32_t i) { return tape(i); }) == 0);
        CHECK(count(rig,
                    press + 512,
                    release,
                    [&](uint32_t i) { return tape(2 * S + (i - L - 2 * S) % (S / 2)); }) <
              600); // all of it but the declick at each turn
        CHECK(rig.engine->track(0).punch.load() == 0);
        CHECK(count(rig, release + 512, release + L, [&](uint32_t i) { return tape(i); }) == 0);
    }
    {
        // The knob punches: on a loop, and on a live track too.
        Rig rig;
        start(rig, 0);
        rig.run((int)(2 * L / 128));
        setPunch(rig, 0, pFilter);
        rig.run((int)(L / 128));
        CHECK(count(rig, 2 * L + 512, 3 * L, [&](uint32_t i) { return tape(i); }) > 1000);
        clearPunches(rig, 0);
        rig.run((int)(2 * L / 128));
        CHECK(count(rig, 4 * L, 5 * L, [&](uint32_t i) { return tape(i); }) == 0);

        // Every chain punch changes what's heard, Cut is silence, and each lets go cleanly.
        for (int punch : { pWow, pGrain, pShimmer, pCrush, pDrive, pDouble })
        {
            const uint32_t at = (uint32_t)(rig.out.size() / 2);
            setPunch(rig, 0, punch);
            rig.run((int)(L / 128));
            CHECK(count(rig, at + 512, at + L, [&](uint32_t i) { return tape(i); }) > 1000);
            clearPunches(rig, 0);
            rig.run((int)(L / 128));
        }
        {
            const uint32_t at = (uint32_t)(rig.out.size() / 2);
            setPunch(rig, 0, pCut);
            rig.run((int)(L / 128));
            CHECK(count(rig, at + 512, at + L, [&](uint32_t) { return 0; }) == 0);
            clearPunches(rig, 0);
            rig.run((int)(2 * L / 128));
            CHECK(count(rig, at + 2 * L, at + 3 * L, [&](uint32_t i) { return tape(i); }) == 0);
        }

        rig.hz = 3000.0;
        rig.press(Engine::kSetParam, 1, kTapeLive, 1);
        rig.press(Engine::kPlayStop, 0);
        rig.run(200);
        const size_t before = rig.out.size() / 2;
        rig.run(100);
        setPunch(rig, 1, pFilter);
        rig.run(200);
        int open = 0, closed = 0;
        for (size_t i = before; i < before + 100 * 128; i++)
            open = std::max(open, std::abs((int)rig.out[2 * i]));
        for (size_t i = before + 200 * 128; i < before + 300 * 128; i++)
            closed = std::max(closed, std::abs((int)rig.out[2 * i]));
        CHECK(open > 6000 && closed < open / 2);
    }
}

void testLiveRing()
{
    printf("live ring: the tape pads play with the last bar of a live track's input\n");
    auto input = [](uint32_t i)
    { return (int)(int16_t)(8000.0 * sin(2.0 * M_PI * 220.0 * i / 44100.0)); };
    Rig rig;
    const uint32_t before = rig.engine->view().freeFrames.load();
    rig.hz = 220.0;
    rig.keep = true;
    rig.press(Engine::kSetParam, 0, kTapeLive, 1);
    rig.run(1400); // two bars at 120: the ring (88,200 frames, an 11,025-frame step) is full
    CHECK(rig.engine->view().freeFrames.load() < before); // it's holding the bar
    auto same = [&](uint32_t from, uint32_t to)
    {
        int bad = 0;
        for (uint32_t i = from; i < to; i++)
            bad += differs(rig.out[2 * i], input(i)) ? 1 : 0;
        return bad;
    };
    CHECK(same(1000 * 128, 1400 * 128) == 0);

    // A stutter: periodic at half a step for as long as it's held, then the input again.
    uint32_t at = (uint32_t)(rig.out.size() / 2);
    setPunch(rig, 0, pRepeat2);
    rig.run(300);
    clearPunches(rig, 0);
    rig.run(100);
    const uint32_t window = 11025 / 2;
    int odd = 0, tested = 0;
    for (uint32_t i = at + 2 * window; i + window < at + 300 * 128; i++)
    {
        // (Leaving out the short crossfade at each turn of the window.)
        if ((i - at) % window > 600 && (i - at) % window < window - 600)
        {
            tested++;
            odd += differs(rig.out[2 * i], rig.out[2 * (i + window)]) ? 1 : 0;
        }
    }
    printf("  stutter: %d of %d frames not repeating\n", odd, tested);
    CHECK(tested > 10000 && odd < tested / 50);
    CHECK(same(at + 2 * window, at + 300 * 128) > 5000); // and it isn't the input
    CHECK(same(at + 300 * 128 + 512, at + 400 * 128) == 0);
    CHECK(rig.maxStep() < 1500);

    // The rest make a sound that isn't the input, and let go cleanly.
    for (int punch : { pReverse, pHalf, pDouble, pWow, pGrain, pShimmer })
    {
        at = (uint32_t)(rig.out.size() / 2);
        setPunch(rig, 0, punch);
        rig.run(300);
        clearPunches(rig, 0);
        rig.run(900); // long enough for the last grains to finish
        int loud = 0;
        for (uint32_t i = at + 512; i < at + 300 * 128; i++)
            loud = std::max(loud, std::abs((int)rig.out[2 * i]));
        CHECK(loud > 2000);
        CHECK(same(at + 512, at + 300 * 128) > 5000);
        CHECK(same(at + 1100 * 128, at + 1200 * 128) == 0);
    }

    // Live off: the bar is given back.
    rig.press(Engine::kSetParam, 0, kTapeLive, 0);
    rig.run(400);
    CHECK(rig.engine->view().freeFrames.load() == before);
}

// RMS of the left channel of everything kept.
double rmsOf(const std::vector<int16_t>& out)
{
    double sum = 0.0;
    for (size_t i = 0; i < out.size(); i += 2)
        sum += (double)out[i] * out[i];
    return sqrt(sum / (double)(out.size() / 2 + 1));
}

// Resampling: a track records the other loops instead of the input. The copy has to land on
// the same frames as its source, which shows when both play: in step they add up to twice the
// level, and a block out (128 frames, most of a cycle at 220 Hz) they nearly cancel.
void testResample()
{
    printf("resample: a track records the other loops\n");
    for (int overdub = 0; overdub < 2; overdub++)
    {
        Rig rig;
        rig.amplitude = 3000.0; // two of these stay under the output's soft clip
        rig.hz = 220.0;
        rig.press(Engine::kRecord, 0);
        rig.run(345);
        rig.press(Engine::kRecord, 0);
        rig.run(40);
        CHECK(rig.state(0) == TrackState::kPlaying);
        rig.hz = 0.0; // nothing at the input from here on: whatever track 2 holds came from track 1

        if (overdub)
        {
            // A silent loop first, then the resample as an overdub on it.
            rig.press(Engine::kRecord, 1);
            rig.run(200);
            rig.press(Engine::kRecord, 1);
            rig.run(400);
            CHECK(rig.state(1) == TrackState::kPlaying);
            rig.press(Engine::kSetParam, 1, kRecordFrom, kFromLoops);
            rig.run(2);
            rig.press(Engine::kRecord, 1);
            rig.run(2);
            CHECK(rig.state(1) == TrackState::kOverdubbing);
            rig.run((int)(rig.length(1) / kBlock) + 2);
            rig.press(Engine::kRecord, 1);
            rig.run(40);
        }
        else
        {
            rig.press(Engine::kSetParam, 1, kRecordFrom, kFromLoops);
            rig.run(2);
            rig.press(Engine::kRecord, 1);
            rig.run(200);
            rig.press(Engine::kRecord, 1);
            rig.run(400);
        }
        CHECK(rig.state(1) == TrackState::kPlaying);
        CHECK(rig.length(1) == rig.length(0));

        const int pass = (int)(rig.length(0) / kBlock);
        rig.keep = true;
        rig.run(pass);
        const double together = rmsOf(rig.out);
        rig.out.clear();
        rig.keep = false;
        rig.press(Engine::kMute, 0);
        rig.run(40);
        rig.keep = true;
        rig.run(pass);
        const double copy = rmsOf(rig.out);
        rig.out.clear();
        rig.keep = false;
        rig.press(Engine::kMute, 0);
        rig.press(Engine::kMute, 1);
        rig.run(40);
        rig.keep = true;
        rig.run(pass);
        const double source = rmsOf(rig.out);
        printf("  %s: source %.0f, copy %.0f, together %.0f\n",
               overdub ? "overdub" : "first take",
               source,
               copy,
               together);
        CHECK(source > 1500.0);
        CHECK(copy > source * 0.93 && copy < source * 1.07);       // the same sound
        CHECK(together > source * 1.9 && together < source * 2.1); // on the same frames
    }

    {
        // Loops set to 2: the third and fourth tracks take no recording, the first two do.
        printf("loop count\n");
        Rig two;
        two.hz = 220.0;
        two.press(Engine::kSetGlobal, 0, kTrackCount, 2);
        two.run(2);
        CHECK(two.engine->activeTracks() == 2);
        two.press(Engine::kRecord, 2);
        two.run(20);
        CHECK(two.state(2) == TrackState::kEmpty);
        two.press(Engine::kRecord, 1);
        two.run(20);
        CHECK(two.state(1) == TrackState::kRecording);
    }

    // With the input as the source, a silent input records silence however loud the loops are.
    Rig rig;
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run(345);
    rig.press(Engine::kRecord, 0);
    rig.run(40);
    rig.hz = 0.0;
    rig.press(Engine::kRecord, 1);
    rig.run(200);
    rig.press(Engine::kRecord, 1);
    rig.run(400);
    int loudest = 0;
    for (int16_t sample : rig.tape(1))
        loudest = std::max(loudest, std::abs((int)sample));
    CHECK(loudest == 0);
}

void testRing()
{
    printf("ring: the filter's bank of tuned resonators\n");
    const std::vector<int16_t> source = lockSource();
    auto tape = [&](uint32_t i) { return (int)source[2 * (i % kLockLoop)]; };
    const uint32_t L = kLockLoop;
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.keep = true;
    auto pass = [&](int from)
    {
        int bad = 0, loud = 0;
        for (uint32_t i = (uint32_t)from * L + 512; i < (uint32_t)(from + 1) * L; i++)
        {
            bad += differs(rig.out[2 * i], tape(i)) ? 1 : 0;
            loud = std::max(loud, std::abs((int)rig.out[2 * i]));
        }
        return std::make_pair(bad, loud);
    };
    rig.run((int)(2 * L / 128));
    CHECK(pass(1).first == 0); // Ring at nothing: the loop alone
    for (int scale = 0; scale < Ring::kScales; scale++)
    {
        // Every tuning, at the longest ring and both ends of the pitch, is heard and stays
        // inside full scale.
        rig.press(Engine::kSetParam, 0, kFilterScale, scale);
        rig.press(Engine::kSetParam, 0, kFilterDecay, 100);
        rig.press(Engine::kSetParam, 0, kFilterPitch, scale % 2 == 0 ? 0 : 48);
        fxFor(rig, 0, kFilterRing);
        rig.press(Engine::kSetParam, 0, kFilterRing, 100);
        const int from = (int)(rig.out.size() / 2 / L);
        rig.run((int)(2 * L / 128));
        const auto heard = pass(from + 1);
        CHECK(heard.first > 1000);
        CHECK(heard.second > 200 && heard.second < 32000);
    }
    // Back to nothing, and after the glide it's the loop alone again.
    rig.press(Engine::kSetParam, 0, kFilterRing, 0);
    const int from = (int)(rig.out.size() / 2 / L);
    rig.run((int)(2 * L / 128));
    CHECK(pass(from + 1).first == 0);

    // The bank on its own: the filter's cutoff decides which resonators the sound reaches,
    // and a long decay rings on after the sound stops.
    struct Bank
    {
        float cutoff = 1.0f, slope = 0.0f, decay = 0.5f, tilt = 0.0f, waves = 0.0f, noise = 0.0f;
        bool tail = false;
    };
    int wild = 0;
    // Returns the energy, and how far the loudness swings between tenths of a second.
    auto run = [&wild](const Bank& s, double* movement = nullptr)
    {
        Ring ring;
        Rng noise;
        double sum = 0.0, window = 0.0, low = 1e30, high = 0.0;
        for (int b = 0; b < 1200; b++)
        {
            float l[kBlock], r[kBlock];
            for (int i = 0; i < kBlock; i++)
                l[i] = r[i] = s.tail && b >= 300 ? 0.0f : 0.25f * noise.bipolar();
            ring.set(1.0f, s.decay, 0, 1, s.cutoff, s.slope, s.tilt, s.waves, s.noise, 0.5f);
            ring.feed(l, r);
            ring.process(l, r);
            for (int i = 0; i < kBlock; i++)
            {
                wild += !(l[i] > -1.6f && l[i] < 1.6f && r[i] > -1.6f && r[i] < 1.6f) ? 1 : 0;
                if (!s.tail || b >= 320)
                    sum += (double)l[i] * l[i] + (double)r[i] * r[i];
                window += (double)l[i] * l[i];
            }
            if (b % 32 == 31)
            {
                if (b > 300)
                {
                    low = std::min(low, window);
                    high = std::max(high, window);
                }
                window = 0.0;
            }
        }
        if (movement != nullptr)
            *movement = high / (low + 1e-12);
        return sum;
    };
    Bank open;
    const double full = run(open);
    Bank closed = open;
    closed.cutoff = 0.1f;
    CHECK(run(closed) < full * 0.2); // low-pass closed: the high ones starve
    Bank above = open;
    above.cutoff = 0.9f;
    above.slope = 1.0f;
    CHECK(run(above) < full * 0.05); // high-pass far above them all
    // Slope is continuous: half way from low-pass to band-pass sits between the two.
    Bank bp = closed, between = closed;
    bp.slope = 0.5f;
    between.slope = 0.25f;
    const double eLp = run(closed), eBp = run(bp), eBetween = run(between);
    CHECK(eBetween > std::min(eLp, eBp) && eBetween < std::max(eLp, eBp));
    Bank shortTail = open, longTail = open;
    shortTail.tail = longTail.tail = true;
    shortTail.decay = 0.0f;
    longTail.decay = 1.0f;
    CHECK(run(longTail) > 100.0 * (run(shortTail) + 1e-9));
    // Tilt leans the bank: with only the low resonators fed, leaning down is far louder
    // than leaning up.
    Bank up = closed, down = closed;
    up.tilt = 1.0f;
    down.tilt = -1.0f;
    CHECK(run(down) > 2.0 * run(up));
    // Waves and Noise make a steady sound move.
    double still = 0.0, waving = 0.0, wandering = 0.0;
    run(open, &still);
    Bank waves = open, wander = open;
    waves.waves = 1.0f;
    wander.noise = 1.0f;
    run(waves, &waving);
    run(wander, &wandering);
    printf("  loudness swing: still %.2f, waves %.2f, noise %.2f\n", still, waving, wandering);
    CHECK(waving > still * 1.3 && wandering > still * 1.3);
    CHECK(wild == 0); // nothing above passed one and a half times full scale

    // In the engine: Slope bends the filter away from its Mode, and comes back exactly.
    fxFor(rig, 0, kFilterCutoff);
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 40);
    rig.press(Engine::kSetParam, 0, kFilterSlope, 80);
    int at = (int)(rig.out.size() / 2 / L);
    rig.run((int)(2 * L / 128));
    CHECK(pass(at + 1).first > 1000);
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 100);
    rig.press(Engine::kSetParam, 0, kFilterSlope, 50);
    at = (int)(rig.out.size() / 2 / L);
    rig.run((int)(2 * L / 128));
    CHECK(pass(at + 1).first == 0);
}

// The Grain page's Play grains: a pad holds a loop's cloud to an eighth of the loop.
// The output recorder's ring: what is taken from it is what was sent to the output, in order.
void testPatterns()
{
    printf("patterns: eight sets of steps a loop, changed on the bar line, named by scenes\n");
    const std::vector<int16_t> source = lockSource();
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.run(10);
    const Engine& e = *rig.engine;
    auto waitFor = [&](auto done)
    {
        int waited = 0;
        while (!done() && waited < 900)
        {
            rig.run(1);
            waited++;
        }
        return waited < 900;
    };

    const int word = noteWord(7);
    rig.press(Engine::kSetStep, 0, 2 * kLanes + kLaneNote, word);
    rig.run(1);
    CHECK(e.step(0, 2, kLaneNote) == word && e.bankStep(0, 0, 2, kLaneNote) == word);
    // Pattern 2 is empty; asking for it waits for the bar line, then its steps are the loop's.
    rig.press(Engine::kSetPattern, 0, 1);
    rig.run(1);
    CHECK(e.track(0).pattern.load() == 0 && e.track(0).patternNext.load() == 1);
    CHECK(e.step(0, 2, kLaneNote) == word);
    CHECK(waitFor([&] { return e.track(0).pattern.load() == 1; }));
    CHECK(e.step(0, 2, kLaneNote) == 0 && e.track(0).patternNext.load() == 0xFF);
    // What is written now goes on pattern 2 and leaves pattern 1 alone.
    const int other = noteWord(-5);
    rig.press(Engine::kSetStep, 0, 5 * kLanes + kLaneNote, other);
    rig.run(1);
    CHECK(e.bankStep(0, 1, 5, kLaneNote) == other && e.bankStep(0, 0, 5, kLaneNote) == 0);
    // A copy carries a pattern into another, and a step written from outside lands in the
    // pattern it names, heard only if that is the one playing.
    rig.press(Engine::kCopyPattern, 0, 1, 3);
    rig.run(1);
    CHECK(e.bankStep(0, 3, 5, kLaneNote) == other);
    rig.press(Engine::kSetBankStep, 0, 3 * kSteps * kLanes + 0, word);
    rig.run(1);
    CHECK(e.bankStep(0, 3, 0, kLaneNote) == word && e.step(0, 0, kLaneNote) == 0);

    // A scene keeps which pattern the loop was on, and plays it as it is when launched.
    rig.press(Engine::kSceneStore, 0, 0); // scene 1: pattern 2
    rig.press(Engine::kSetPattern, 0, 0);
    rig.run(1);
    CHECK(waitFor([&] { return e.track(0).pattern.load() == 0; }));
    rig.press(Engine::kSceneStore, 0, 1); // scene 2: pattern 1
    rig.press(Engine::kSetBankStep, 0, 1 * kSteps * kLanes + 7 * kLanes, word); // on pattern 2
    rig.press(Engine::kSceneLaunch, 0, 0);
    rig.run(1);
    CHECK(waitFor([&] { return e.view().scene.load() == 0 && e.track(0).pattern.load() == 1; }));
    CHECK(e.step(0, 5, kLaneNote) == other && e.step(0, 7, kLaneNote) == word);
    CHECK(e.step(0, 2, kLaneNote) == 0);

    // Clearing the loop takes every pattern with it.
    rig.press(Engine::kClear, 0);
    rig.run(4);
    CHECK(e.track(0).pattern.load() == 0);
    CHECK(e.bankStep(0, 0, 2, kLaneNote) == 0 && e.bankStep(0, 1, 5, kLaneNote) == 0 &&
          e.bankStep(0, 3, 0, kLaneNote) == 0);
}

void testRecLocks()
{
    printf("rec locks: steps that overdub, once or on every pass\n");
    const std::vector<int16_t> source = lockSource();
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.run(10);
    const Engine& e = *rig.engine;
    const std::vector<int16_t> before = rig.tape(0);
    const uint32_t length = e.track(0).length.load();
    const int pass = (int)(length / kBlock);
    // How many blocks of one pass of the loop were spent overdubbing, and on which steps.
    auto dubbed = [&](uint8_t& steps)
    {
        int blocks = 0;
        steps = 0;
        for (int b = 0; b < pass; b++)
        {
            rig.run(1);
            if (rig.state(0) == TrackState::kOverdubbing && e.track(0).step.load() < kSteps)
            {
                blocks++;
                steps = (uint8_t)(steps | 1 << e.track(0).step.load());
            }
        }
        return blocks;
    };
    auto toStep = [&](int step)
    {
        int waited = 0;
        while (e.track(0).step.load() != step && waited++ < 2 * pass)
            rig.run(1);
    };
    uint8_t steps = 0;
    CHECK(dubbed(steps) == 0);

    // Once, on steps 3 and 4: one overdub across the two, on the next pass and not the one
    // after.
    rig.hz = 330.0;
    rig.amplitude = 5000.0;
    toStep(0);
    rig.press(Engine::kSetStep, 0, 2 * kLanes + kLaneFx1, fxWord(kFxRec, 1));
    rig.press(Engine::kSetStep, 0, 3 * kLanes + kLaneFx2, fxWord(kFxRec, 1));
    int blocks = dubbed(steps);
    CHECK(blocks > pass / 8 && blocks < pass / 2);
    CHECK((steps & 0x0C) == 0x0C && (steps & 0xC3) == 0);
    CHECK(dubbed(steps) == 0);
    CHECK(rig.state(0) == TrackState::kPlaying);
    // What it wrote is on those steps of the tape and nowhere before them, and Undo takes
    // it off again.
    {
        const std::vector<int16_t> after = rig.tape(0);
        bool early = false, there = false;
        for (uint32_t i = 0; i < length; i++)
        {
            const bool differs = after[2 * i] != before[2 * i];
            if (differs && i < length / 8 * 2 - 2 * kBlock)
                early = true;
            if (differs && i > length / 8 * 2 + 2 * kBlock && i < length / 8 * 4 - 2 * kBlock)
                there = true;
        }
        CHECK(!early && there);
        rig.press(Engine::kUndo, 0);
        rig.run(2);
        CHECK(rig.tape(0) == before);
    }
    // Picking the loop's pattern again arms it again.
    toStep(4);
    rig.press(Engine::kSetPattern, 0, 1);
    toStep(0);
    toStep(4);
    rig.press(Engine::kSetPattern, 0, 0);
    toStep(0);
    toStep(1);
    CHECK(e.track(0).pattern.load() == 0);
    CHECK(dubbed(steps) > 0);
    CHECK(dubbed(steps) == 0);
    // Always: every pass. And a hand on Rec during it ends it until the next locked step.
    toStep(0);
    rig.press(Engine::kSetStep, 0, 2 * kLanes + kLaneFx1, 0);
    rig.press(Engine::kSetStep, 0, 3 * kLanes + kLaneFx2, 0);
    rig.press(Engine::kSetStep, 0, 6 * kLanes + kLaneFx1, fxWord(kFxRec, 2));
    for (int n = 0; n < 3; n++)
    {
        blocks = dubbed(steps);
        CHECK(blocks > 0 && (steps & ~0xC0) == 0);
    }
    toStep(6);
    rig.run(2);
    CHECK(rig.state(0) == TrackState::kOverdubbing);
    rig.press(Engine::kRecord, 0);
    rig.run(40);
    CHECK(rig.state(0) == TrackState::kPlaying);
    // Stopped, nothing overdubs.
    rig.press(Engine::kTransport);
    rig.run(pass + 20);
    CHECK(rig.state(0) != TrackState::kOverdubbing);
}

void testChanceChainsAndBounce()
{
    printf("chance on a lock, a run of patterns, and a bounce in one command\n");
    const std::vector<int16_t> source = lockSource();
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.run(10);
    const Engine& e = *rig.engine;
    const uint32_t length = e.track(0).length.load();
    const int pass = (int)(length / kBlock);
    auto toStep = [&](int step)
    {
        int waited = 0;
        while (e.track(0).step.load() != step && waited++ < 2 * pass)
            rig.run(1);
    };
    // A Rec lock left to chance at a half: over many passes it overdubs on some and not on
    // others. (Always, so the lock isn't spent; the chance bits ride in the same word.)
    CHECK(lockOf(withChance(fxWord(kFxRec, 2), 4)) == fxWord(kFxRec, 2));
    CHECK(chanceOf(withChance(noteWord(-24), 7)) == 7 && withChance(0, 5) == 0);
    rig.press(Engine::kSetStep, 0, 4 * kLanes + kLaneFx1, withChance(fxWord(kFxRec, 2), 4));
    toStep(6);
    int fired = 0;
    const int passes = 48;
    for (int n = 0; n < passes; n++)
    {
        toStep(4);
        rig.run(3);
        if (rig.state(0) == TrackState::kOverdubbing)
            fired++;
        toStep(6);
    }
    CHECK(fired > passes / 5 && fired < passes * 4 / 5);
    // With no chance on it, every pass.
    rig.press(Engine::kSetStep, 0, 4 * kLanes + kLaneFx1, fxWord(kFxRec, 2));
    fired = 0;
    for (int n = 0; n < 6; n++)
    {
        toStep(4);
        rig.run(3);
        if (rig.state(0) == TrackState::kOverdubbing)
            fired++;
        toStep(6);
    }
    CHECK(fired == 6);
    rig.press(Engine::kSetStep, 0, 4 * kLanes + kLaneFx1, 0);
    rig.run(40);

    // A run of patterns 2 to 4: the loop goes to 2 on the bar line and then on by one each
    // time it comes round, and back to 2 after 4.
    rig.press(Engine::kSetChain, 0, 1, 3);
    rig.run(1);
    CHECK(e.track(0).chainFrom.load() == 1 && e.track(0).chainTo.load() == 3);
    {
        int seen[6] = {}, count = 0, last = -1;
        for (int b = 0; b < pass * 6 && count < 6; b++)
        {
            rig.run(1);
            const int now = e.track(0).pattern.load();
            if (now != last && now != 0)
                seen[count++] = now;
            last = now;
        }
        CHECK(count == 6);
        CHECK(seen[0] == 1 && seen[1] == 2 && seen[2] == 3 && seen[3] == 1 && seen[4] == 2);
    }
    // A pattern picked by hand ends the run.
    rig.press(Engine::kSetPattern, 0, 0);
    rig.run(pass + 4);
    CHECK(e.track(0).chainTo.load() == 0xFF && e.track(0).pattern.load() == 0);
    rig.run(2 * pass);
    CHECK(e.track(0).pattern.load() == 0);

    // A bounce: loop 2, empty, records what loop 1 plays for the bars asked and closes
    // itself, as long as loop 1 and in step with it.
    const uint32_t bar = e.view().barFrames.load();
    CHECK(bar != 0);
    const int bars = (int)((length + bar - 1) / bar);
    rig.hz = 0.0;
    rig.press(Engine::kSetParam, 1, kRecordFrom, kFromLoops);
    rig.press(Engine::kBounce, 1, bars);
    rig.run(2);
    CHECK(rig.state(1) == TrackState::kRecording);
    rig.run(pass + 40);
    CHECK(rig.state(1) == TrackState::kPlaying);
    CHECK(e.track(1).length.load() == (uint32_t)bars * bar);
    {
        const std::vector<int16_t> copy = rig.tape(1);
        int64_t energy = 0;
        for (size_t i = 0; i < copy.size(); i += 2)
            energy += (int64_t)copy[i] * copy[i];
        CHECK(energy > 0);
    }
    // On a loop that already has audio it does nothing.
    rig.press(Engine::kBounce, 1, 1);
    rig.run(4);
    CHECK(rig.state(1) == TrackState::kPlaying);
}

void testClouds()
{
    printf("clouds: Mutable Instruments' granular processor as the Mod send's effect\n");
    const std::vector<int16_t> source = lockSource();
    auto loudest = [](const std::vector<int16_t>& out)
    {
        int peak = 0;
        for (int16_t v : out)
            peak = std::max(peak, std::abs((int)v));
        return peak;
    };
    // The same loop with and without its send: the difference is what the shared effect adds.
    auto render = [&](bool clouds, int send, int blocks)
    {
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kSetGlobal, 0, kModType, clouds ? kModClouds : 0);
        rig.press(Engine::kSetParam, 0, kModSend, send);
        rig.press(Engine::kSetGlobal, 0, kCloudPosition, 10);
        rig.press(Engine::kSetGlobal, 0, kCloudDensity, 90);
        rig.press(Engine::kTransport);
        rig.run(400); // the recording has something in it
        rig.out.clear();
        rig.keep = true;
        rig.run(blocks);
        return rig.out;
    };
    const std::vector<int16_t> dry = render(true, 0, 300), cloud = render(true, 100, 300);
    std::vector<int16_t> added(cloud.size());
    for (size_t i = 0; i < cloud.size(); i++)
        added[i] = (int16_t)(cloud[i] - dry[i]);
    CHECK(loudest(added) > 300);   // grains of the loop come back
    CHECK(loudest(cloud) < 32767); // and nothing ran away
    // With nothing sent there is no cloud: it is the loop alone, as with a chorus and no send.
    CHECK(dry == render(false, 0, 300));
    // A chorus on the same send is not the cloud.
    CHECK(cloud != render(false, 100, 300));

    // Freeze: the recording stops taking in sound, so with the loop stopped the cloud goes on.
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kSetGlobal, 0, kModType, kModClouds);
    rig.press(Engine::kSetGlobal, 0, kCloudDensity, 90);
    rig.press(Engine::kSetGlobal, 0, kCloudReverb, 0);
    rig.press(Engine::kSetParam, 0, kModSend, 100);
    rig.press(Engine::kTransport);
    rig.run(400);
    CHECK(rig.engine->clouds().cell((rig.engine->clouds().headCell() + Clouds::kCells - 1) %
                                    Clouds::kCells) > 0);
    rig.press(Engine::kSetGlobal, 0, kCloudFreeze, 1);
    rig.run(4);
    rig.press(Engine::kPlayStop, 0);
    rig.run(2000); // long after anything still in flight has ended
    rig.out.clear();
    rig.keep = true;
    rig.run(300);
    CHECK(loudest(rig.out) > 300);
    // Another effect on the send and the cloud is gone with its recording.
    rig.press(Engine::kSetGlobal, 0, kModType, 0);
    rig.run(600);
    rig.out.clear();
    rig.run(100);
    CHECK(loudest(rig.out) == 0);
}

// An overdub with the tape off its recorded speed is written where the head is and at the
// head's speed: what's played over a half-speed loop is an octave up once the loop is back at
// x1.00, and an octave down after double speed. Backwards works the same way, every frame the
// write passes gets a value, and undo puts back exactly what was there.
void testOverdubFollowsTheHead()
{
    printf("overdub at other speeds\n");
    const auto crossings = [](const std::vector<int16_t>& tape)
    {
        int count = 0;
        for (size_t i = 2; i < tape.size(); i += 2)
            count += tape[i - 2] < 0 && tape[i] >= 0;
        return count;
    };
    struct Case
    {
        int speed, direction;
        double ratio; // the pitch on tape against what was played
        const char* name;
    };
    const Case cases[] = { { 100, kDirForward, 2.0, "half speed" },
                           { 160, kDirForward, 0.5, "double speed" },
                           { 100, kDirReverse, 2.0, "half speed, backwards" },
                           { 120, kDirReverse, 1.0, "backwards" },
                           { 140, kDirPingPong, 1.0 / 1.5, "x1.50, ping-pong" } };
    for (const Case& c : cases)
    {
        Rig rig;
        rig.hz = 0.0;
        rig.press(Engine::kRecord, 0);
        rig.run(700);
        rig.press(Engine::kRecord, 0);
        rig.run(12);
        const std::vector<int16_t> before = rig.tape(0);
        const double seconds = (double)before.size() / 2.0 / 44100.0;

        rig.press(Engine::kSetParam, 0, kTapeSpeed, c.speed);
        rig.press(Engine::kSetParam, 0, kTapeDirection, c.direction);
        rig.run(8);
        rig.hz = 440.0;
        rig.press(Engine::kRecord, 0);
        rig.run(1);
        CHECK(rig.state(0) == TrackState::kOverdubbing);
        rig.run(1500); // more than once round at any of these speeds
        rig.press(Engine::kRecord, 0);
        rig.run(4);
        CHECK(rig.state(0) == TrackState::kPlaying);
        rig.hz = 0.0;
        rig.run(60);
        const std::vector<int16_t> after = rig.tape(0);
        const double hz = (double)crossings(after) / seconds;
        // No holes: a sine has few samples near nothing, a tape with gaps has many.
        size_t quiet = 0;
        for (size_t i = 0; i < after.size(); i += 2)
            quiet += abs(after[i]) < 40;
        printf("  %s: %.0f Hz on tape (played 440), %.1f%% of frames near silent\n",
               c.name,
               hz,
               100.0 * (double)quiet / (double)(after.size() / 2));
        CHECK(fabs(hz - 440.0 * c.ratio) < 440.0 * c.ratio * 0.03);
        CHECK(quiet < after.size() / 2 / 20);
        CHECK(rig.engine->track(0).undo.load() == 1);
        rig.press(Engine::kUndo, 0);
        rig.run(2);
        CHECK(rig.tape(0) == before);
    }

    {
        // Random throws the head from step to step: no overdub while it's on.
        Rig rig;
        rig.hz = 220.0;
        rig.press(Engine::kRecord, 0);
        rig.run(700);
        rig.press(Engine::kRecord, 0);
        rig.run(12);
        rig.press(Engine::kSetParam, 0, kTapeDirection, kDirRandom);
        rig.run(4);
        rig.press(Engine::kRecord, 0);
        rig.run(2);
        CHECK(rig.state(0) == TrackState::kPlaying);
    }

    // The collage: a layer at half speed, the speed turned while the overdub runs, and a
    // partial pass undone bit for bit.
    Rig rig;
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run(700);
    rig.press(Engine::kRecord, 0);
    rig.run(12);
    rig.hz = 0.0;
    rig.press(Engine::kSetParam, 0, kTapeSpeed, 100);
    rig.run(40);
    const std::vector<int16_t> before = rig.tape(0);
    rig.hz = 330.0;
    rig.press(Engine::kRecord, 0);
    rig.run(60);
    for (int speed = 100; speed >= 60; speed -= 2)
    {
        // Down through stopped and out the other side: the head turns round mid-overdub.
        rig.press(Engine::kSetParam, 0, kTapeSpeed, speed);
        rig.run(6);
    }
    rig.run(60);
    rig.press(Engine::kRecord, 0);
    rig.run(4);
    rig.hz = 0.0;
    rig.run(60);
    CHECK(rig.state(0) == TrackState::kPlaying);
    CHECK(rig.tape(0) != before);
    CHECK(rig.engine->track(0).undo.load() == 1);
    rig.press(Engine::kUndo, 0);
    rig.run(2);
    CHECK(rig.tape(0) == before);
}

// Seek moves every loop together; an overdub from a spot starts writing at the spot after a
// bar's lead-in and leaves the tape before it alone; Rec waits holds a take, and an overdub
// from a spot, until the input is heard.
void testSpotAndThreshold()
{
    printf("seek, overdub from a spot, rec waits\n");
    Rig rig;
    rig.press(Engine::kSetGlobal, 0, kMetronome, 1); // a bar from the tempo: 2 s at 120
    rig.run(2);
    rig.hz = 0.0;
    rig.press(Engine::kRecord, 0);
    rig.run(690 + 700); // the count-in, then a bar and a bit
    rig.press(Engine::kRecord, 0);
    rig.run(400);
    CHECK(rig.state(0) == TrackState::kPlaying);
    const uint32_t length = rig.engine->track(0).length.load();
    CHECK(length > 80000);
    const std::vector<int16_t> before = rig.tape(0);

    // Seek: the loop is where it was sent, running or stopped, and Play carries on from there.
    rig.press(Engine::kSeek, 0, (int)(length / 2));
    rig.run(1);
    const uint32_t at = rig.engine->track(0).position.load();
    CHECK(at >= length / 2 && at < length / 2 + 3 * kBlock);
    rig.press(Engine::kTransport);
    rig.run(4);
    rig.press(Engine::kSeek, 0, (int)(length / 4));
    rig.run(2);
    CHECK(rig.engine->track(0).position.load() == length / 4);
    rig.press(Engine::kTransport);
    rig.run(1);
    const uint32_t resumed = rig.engine->track(0).position.load();
    CHECK(resumed >= length / 4 && resumed < length / 4 + 3 * kBlock);

    // From a spot: a lead-in with nothing written, then the overdub from the spot on.
    const uint32_t spot = length / 2;
    rig.hz = 330.0;
    rig.press(Engine::kRecordAt, 0, (int)spot);
    rig.run(2);
    CHECK(rig.engine->track(0).armed.load() == 1);
    CHECK(rig.state(0) == TrackState::kPlaying);
    int blocks = 0;
    while (rig.state(0) != TrackState::kOverdubbing && blocks < 2000)
    {
        rig.run(1);
        blocks++;
    }
    printf("  the lead-in was %d blocks (a bar is %u)\n", blocks, (unsigned)(88200 / kBlock));
    CHECK(blocks > 600 && blocks < 700);
    rig.run(120);
    rig.press(Engine::kRecord, 0);
    rig.run(6);
    rig.hz = 0.0;
    rig.run(60);
    CHECK(rig.state(0) == TrackState::kPlaying);
    const std::vector<int16_t> after = rig.tape(0);
    size_t early = 0, late = 0;
    for (size_t f = 0; f < after.size() / 2; f++)
    {
        if (after[2 * f] == before[2 * f])
            continue;
        if (f + 1024 < spot)
            early++;
        else
            late++;
    }
    printf("  changed before the spot: %zu, from it on: %zu\n", early, late);
    CHECK(early == 0);
    CHECK(late > 10000);

    // Rec waits, on a loop from a spot: the loops stand there until something is played.
    rig.press(Engine::kUndo, 0);
    rig.run(2);
    rig.press(Engine::kSetGlobal, 0, kRecThreshold, 3);
    rig.run(2);
    rig.press(Engine::kRecordAt, 0, (int)spot);
    rig.run(50);
    CHECK(rig.engine->track(0).armed.load() == 2);
    {
        // (The view follows the head, which runs on a block while the loop fades out.)
        const uint32_t held = rig.engine->track(0).position.load();
        CHECK(held >= spot && held <= spot + kBlock);
        rig.run(20);
        CHECK(rig.engine->track(0).position.load() == held);
    }
    rig.hz = 330.0;
    rig.run(2);
    CHECK(rig.state(0) == TrackState::kOverdubbing);
    rig.press(Engine::kRecord, 0);
    rig.run(6);
    rig.hz = 0.0;
    rig.run(60);

    // And on a first take: Count until sound, then recording.
    rig.press(Engine::kRecord, 1);
    rig.run(40);
    CHECK(rig.state(1) == TrackState::kCountIn);
    CHECK(rig.engine->track(1).armed.load() == 2);
    rig.hz = 220.0;
    rig.run(2);
    CHECK(rig.state(1) == TrackState::kRecording);
    // Too quiet doesn't start it.
    rig.press(Engine::kClear, 1);
    rig.hz = 0.0;
    rig.run(4);
    rig.press(Engine::kRecord, 1);
    rig.hz = 220.0;
    rig.amplitude = 100.0; // about -50 dB, under the -42 it's set to
    rig.run(40);
    CHECK(rig.state(1) == TrackState::kCountIn);
}

// How clean the tape is off its recorded speed: a tone recorded, played at half speed, and
// everything in the output that isn't that tone an octave down, against the tone.
double offSpeedResidualDb(double hz)
{
    Rig rig;
    rig.hz = hz;
    rig.amplitude = 12000.0;
    rig.press(Engine::kRecord, 0);
    rig.run(700);
    rig.press(Engine::kRecord, 0);
    rig.run(12);
    rig.hz = 0.0;
    rig.press(Engine::kSetParam, 0, kTapeSpeed, 100);
    rig.run(60);
    rig.out.clear();
    rig.keep = true;
    rig.run(64);
    rig.keep = false;
    // The tone, fitted (sine and cosine at half the pitch), and what's left once it's taken out.
    const size_t n = rig.out.size() / 2;
    double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0, xx = 0;
    const double w = 2.0 * M_PI * (hz * 0.5) / 44100.0;
    for (size_t i = 0; i < n; i++)
    {
        const double x = rig.out[2 * i], sn = sin(w * (double)i), cs = cos(w * (double)i);
        ss += sn * sn;
        cc += cs * cs;
        sc += sn * cs;
        xs += x * sn;
        xc += x * cs;
        xx += x * x;
    }
    const double det = ss * cc - sc * sc;
    const double a = (xs * cc - xc * sc) / det, b = (xc * ss - xs * sc) / det;
    const double tone = a * xs + b * xc;
    return 10.0 * log10((xx - tone) / tone);
}

// What a slowed tape can't hold: 15 kHz played over a half-speed loop would be 30 kHz on tape,
// which doesn't exist, so whatever lands there is aliasing. How loud it is against the input.
double slowDubAliasDb()
{
    Rig rig;
    rig.hz = 0.0;
    rig.press(Engine::kRecord, 0);
    rig.run(700);
    rig.press(Engine::kRecord, 0);
    rig.run(12);
    rig.press(Engine::kSetParam, 0, kTapeSpeed, 100);
    rig.run(8);
    rig.hz = 15000.0;
    rig.amplitude = 12000.0;
    rig.press(Engine::kRecord, 0);
    rig.run(1500);
    rig.press(Engine::kRecord, 0);
    rig.run(6);
    const std::vector<int16_t> tape = rig.tape(0);
    double sum = 0;
    for (size_t i = 0; i < tape.size(); i += 2)
        sum += (double)tape[i] * tape[i];
    const double rms = sqrt(sum / (double)(tape.size() / 2));
    return 20.0 * log10((rms + 1e-9) / (12000.0 / sqrt(2.0)));
}

// Layers pile up: two loud overdubs on a loud loop go past full scale. They press into a
// ceiling instead of being cut flat, and an overdub of nothing leaves the tape alone.
void testOverdubCeiling()
{
    printf("overdub ceiling\n");
    Rig rig;
    rig.hz = 220.0;
    rig.amplitude = 20000.0;
    rig.press(Engine::kRecord, 0);
    rig.run(700);
    rig.press(Engine::kRecord, 0);
    rig.run(12);
    rig.hz = 0.0;
    rig.run(8);
    const std::vector<int16_t> first = rig.tape(0);
    // Silence over it: nothing moves, however loud the loop is.
    rig.press(Engine::kRecord, 0);
    rig.run(800);
    rig.press(Engine::kRecord, 0);
    rig.run(60);
    CHECK(rig.tape(0) == first);
    rig.hz = 220.0;
    rig.press(Engine::kRecord, 0);
    rig.run(1500);
    rig.press(Engine::kRecord, 0);
    rig.run(60);
    const std::vector<int16_t> loud = rig.tape(0);
    size_t flat = 0;
    int peak = 0;
    for (size_t i = 2; i < loud.size(); i += 2)
    {
        flat += abs(loud[i]) >= 32767 && loud[i] == loud[i - 2];
        peak = abs(loud[i]) > peak ? abs(loud[i]) : peak;
    }
    printf("  two layers past full scale: peak %d, %zu frames cut flat\n", peak, flat);
    CHECK(flat == 0);
    CHECK(peak > 28000);
}

void testOffSpeedQuality()
{
    printf("the tape off its speed\n");
    printf("  15 kHz overdubbed at half speed leaves %.1f dB of aliasing on tape\n",
           slowDubAliasDb());
    const double low = offSpeedResidualDb(1000.0), high = offSpeedResidualDb(6000.0);
    printf("  at half speed, what isn't the tone: 1 kHz %.1f dB, 6 kHz %.1f dB\n", low, high);
    CHECK(low < -50.0);
    CHECK(high < -35.0);
}

void testSoften()
{
    printf("grain soften: a squared window, so a grain starts from nothing with no slope\n");
    const std::vector<int16_t> source = lockSource();
    auto roughness = [&](int soften)
    {
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kSetParam, 0, kFx1Type, kFxGrain);
        rig.press(Engine::kSetParam, 0, kFx2Type, kFxOff);
        rig.press(Engine::kSetParam, 0, kGrainMix, 100);
        rig.press(Engine::kSetParam, 0, kGrainDensity, 10);
        rig.press(Engine::kSetParam, 0, kGrainSize, 0);
        rig.press(Engine::kSetParam, 0, kGrainSoften, soften);
        rig.press(Engine::kTransport);
        rig.run(20);
        rig.out.clear();
        rig.keep = true;
        rig.run(600);
        // How sharply the loudness turns: the second difference of the output's envelope is
        // where a window that starts at an angle shows.
        double sum = 0.0, energy = 0.0;
        for (size_t i = 4; i + 4 < rig.out.size(); i += 2)
        {
            const double d = (double)rig.out[i + 2] - 2.0 * rig.out[i] + rig.out[i - 2];
            sum += d * d;
            energy += (double)rig.out[i] * rig.out[i];
        }
        return energy > 0.0 ? sum / energy : 0.0;
    };
    const double plain = roughness(0), soft = roughness(100);
    CHECK(plain > 0.0 && soft > 0.0);
    CHECK(soft < plain);
}

void testMorph()
{
    printf("morph: a scene's knobs glide in, its choices land on the one\n");
    const std::vector<int16_t> source = lockSource();
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.run(10);
    const Engine& e = *rig.engine;

    rig.press(Engine::kSceneStore, 0, 0); // scene 1: open filter, low-pass, playing
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 20);
    rig.press(Engine::kSetParam, 0, kFilterMode, 2);
    rig.press(Engine::kMute, 0);
    rig.press(Engine::kSceneStore, 0, 1); // scene 2: closed, high-pass, muted
    rig.press(Engine::kSetGlobal, 0, kSceneMorph, 1);
    rig.press(Engine::kSceneLaunch, 0, 0);
    int waited = 0;
    while (e.view().scene.load() != 0 && waited < 900)
    {
        rig.run(1);
        waited++;
    }
    CHECK(waited < 900);
    // On the bar line: the mode and the mute are scene 1's, the cutoff has only set off.
    CHECK(e.param(0, kFilterMode) == 0 && !e.track(0).muted.load());
    CHECK(e.param(0, kFilterCutoff) < 30);
    int last = e.param(0, kFilterCutoff);
    bool rising = true;
    for (int n = 0; n < 30; n++)
    {
        rig.run(10);
        const int now = e.param(0, kFilterCutoff);
        rising = rising && now >= last;
        last = now;
    }
    CHECK(rising && last > 30 && last < 100);
    rig.run(900);
    CHECK(e.param(0, kFilterCutoff) == 100);

    // A knob turned by hand on the way is left where the hand put it.
    rig.press(Engine::kSceneLaunch, 0, 1);
    waited = 0;
    while (e.view().scene.load() != 1 && waited < 900)
    {
        rig.run(1);
        waited++;
    }
    rig.run(20);
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 77);
    rig.run(900);
    CHECK(e.param(0, kFilterCutoff) == 77 && e.param(0, kFilterMode) == 2);

    // Stopped, there's no bar to glide over: the scene is in at once.
    rig.press(Engine::kTransport);
    rig.press(Engine::kSceneLaunch, 0, 0);
    rig.run(2);
    CHECK(e.param(0, kFilterCutoff) == 100);

    // New: the loops, knobs, locks, modulators and scenes all go.
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 33);
    rig.press(Engine::kSetStep, 0, 3 * kLanes + kLaneNote, noteWord(-5));
    rig.press(Engine::kSetMod, 0, kFilterCutoff, 40);
    rig.press(Engine::kNewProject);
    rig.run(2);
    CHECK(rig.state(0) == TrackState::kEmpty);
    CHECK(e.param(0, kFilterCutoff) == kParams[kFilterCutoff].def);
    CHECK(e.step(0, 3, kLaneNote) == 0 && e.mod(0, 0, kFilterCutoff) == 0);
    CHECK(e.scene(0).used.load() == 0 && e.scene(1).used.load() == 0);
    CHECK(e.view().scene.load() == kNoScene);

    // Reset loop: the same for one loop, and the others keep what they have.
    rig.press(Engine::kSetParam, 0, kFilterCutoff, 33);
    rig.press(Engine::kSetParam, 1, kFilterCutoff, 44);
    rig.press(Engine::kSetStep, 0, 3 * kLanes + kLaneNote, noteWord(-5));
    rig.press(Engine::kSetMod, 0, kFilterCutoff, 40);
    rig.press(Engine::kResetLoop, 0);
    rig.run(2);
    CHECK(e.param(0, kFilterCutoff) == kParams[kFilterCutoff].def);
    CHECK(e.step(0, 3, kLaneNote) == 0 && e.mod(0, 0, kFilterCutoff) == 0);
    CHECK(e.param(1, kFilterCutoff) == 44);
}

void testCapture()
{
    Rig rig;
    rig.hz = 300.0;
    rig.press(Engine::kRecord, 0);
    rig.run(200);
    rig.press(Engine::kRecord, 0);
    rig.run(4);
    rig.engine->captureStart();
    rig.keep = true;
    std::vector<int16_t> taken;
    std::vector<int16_t> slice(2 * 1000);
    for (int pass = 0; pass < 40; pass++)
    {
        rig.run(7);
        // Odd sizes, so a take ends in the middle of a block and across the ring's end.
        for (;;)
        {
            const uint32_t got = rig.engine->captureTake(slice.data(), 1000);
            taken.insert(taken.end(), slice.begin(), slice.begin() + 2 * got);
            if (got < 1000)
                break;
        }
    }
    CHECK(taken.size() == rig.out.size());
    CHECK(taken == rig.out);
    CHECK(rig.engine->captureLost() == 0);
    // Left alone for longer than the ring, blocks are dropped and counted, not overwritten.
    rig.run((int)(Engine::kCaptureFrames / 128) + 20);
    CHECK(rig.engine->captureLost() == 20);
    rig.engine->captureStop();
    rig.run(4);
    uint32_t left = 0;
    for (;;)
    {
        const uint32_t got = rig.engine->captureTake(slice.data(), 1000);
        left += got;
        if (got == 0)
            break;
    }
    CHECK(left == Engine::kCaptureFrames);

    // The metronome is heard and not recorded: with the click on and nothing else sounding,
    // the output has it and the take is silence.
    Rig quiet;
    quiet.hz = 0.0;
    quiet.press(Engine::kSetGlobal, 0, kMetronome, 1);
    quiet.press(Engine::kSetGlobal, 0, kMonitor, 0);
    quiet.press(Engine::kRecord, 0);
    quiet.engine->captureStart();
    quiet.keep = true;
    quiet.run(400);
    int heard = 0, kept = 0;
    for (int16_t v : quiet.out)
        heard = std::max(heard, std::abs((int)v));
    std::vector<int16_t> all(2 * 400 * 128);
    const uint32_t frames = quiet.engine->captureTake(all.data(), 400 * 128);
    for (uint32_t n = 0; n < 2 * frames; n++)
        kept = std::max(kept, std::abs((int)all[n]));
    CHECK(frames == 400u * 128u);
    CHECK(heard > 1000 && kept == 0);
}

void testGrainPin()
{
    printf("grains: held to a place in the loop\n");
    const std::vector<int16_t> source = lockSource();
    const uint32_t L = kLockLoop;
    auto render = [&](int pin, bool letGo)
    {
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kTransport);
        rig.press(Engine::kSetParam, 0, kGrainMix, 100);
        rig.press(Engine::kSetParam, 0, kGrainSize, 20);
        rig.press(Engine::kSetParam, 0, kGrainDensity, 100);
        rig.press(Engine::kSetParam, 0, kGrainSpread, 0);
        if (pin != -1)
            rig.press(Engine::kGrainPin, 0, pin);
        if (letGo)
            rig.press(Engine::kGrainPin, 0, -1);
        rig.keep = true;
        rig.run((int)(2 * L / 128));
        return rig.out;
    };
    auto differ = [](const std::vector<int16_t>& a, const std::vector<int16_t>& b)
    {
        int count = 0;
        for (size_t i = 0; i < a.size() && i < b.size(); i++)
            count += differs(a[i], b[i]) ? 1 : 0;
        return count;
    };
    const std::vector<int16_t> free = render(-1, false);
    const std::vector<int16_t> second = render(1, false), seventh = render(6, false);
    CHECK(rmsOf(second) > 50.0);                // a held cloud still sounds
    CHECK(differ(free, second) > 1000);         // held to the 2nd eighth isn't following the head
    CHECK(differ(second, seventh) > 1000);      // the 2nd and 7th eighths are different sound
    CHECK(differ(free, render(6, true)) == 0);  // let go, the grains follow the head as before
    CHECK(differ(free, render(8, false)) == 0); // a place that isn't one of the eight is no hold
    // Freeze: the grains stay where the head was.
    auto frozen = [&](bool thaw)
    {
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kTransport);
        rig.press(Engine::kSetParam, 0, kGrainMix, 100);
        rig.press(Engine::kSetParam, 0, kGrainSize, 20);
        rig.press(Engine::kSetParam, 0, kGrainDensity, 100);
        rig.press(Engine::kSetParam, 0, kGrainSpread, 0);
        rig.press(Engine::kGrainFreeze, 0, 1);
        if (thaw)
            rig.press(Engine::kGrainFreeze, 0, 0);
        rig.keep = true;
        rig.run((int)(2 * L / 128));
        return rig.out;
    };
    CHECK(rmsOf(frozen(false)) > 50.0);        // frozen grains still sound
    CHECK(differ(free, frozen(false)) > 1000); // and aren't following the head
    CHECK(differ(free, frozen(true)) == 0);    // thawed, it's as if it never froze
    // Smear: the grains through the diffuser. All-pass, so about as loud, but not the same.
    auto smeared = [&](int amount)
    {
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kTransport);
        rig.press(Engine::kSetParam, 0, kGrainMix, 100);
        rig.press(Engine::kSetParam, 0, kGrainSize, 20);
        rig.press(Engine::kSetParam, 0, kGrainDensity, 100);
        rig.press(Engine::kSetParam, 0, kGrainSpread, 0);
        rig.press(Engine::kSetParam, 0, kGrainSmear, amount);
        rig.keep = true;
        rig.run((int)(2 * L / 128));
        return rig.out;
    };
    CHECK(differ(free, smeared(0)) == 0);
    CHECK(differ(free, smeared(100)) > 1000);
    const double plain = rmsOf(free), wet = rmsOf(smeared(100));
    CHECK(wet > plain * 0.5 && wet < plain * 1.6);
}

void testGrains()
{
    printf("grains: one pool shared by the loops, and the grain controls\n");
    const std::vector<int16_t> source = lockSource();
    const uint32_t L = kLockLoop;
    // What a second of the loop sounds like with Grain up and one more knob moved.
    auto render = [&](Param extra, int value, int* most = nullptr, int ceiling = kGrainPool)
    {
        Rig rig;
        loadLockLoop(rig, source);
        rig.press(Engine::kTransport);
        rig.engine->setGrainCeiling(ceiling);
        rig.press(Engine::kSetParam, 0, kGrainMix, 100);
        rig.press(Engine::kSetParam, 0, kGrainSize, 60);
        rig.press(Engine::kSetParam, 0, kGrainDensity, 100);
        if (extra != kParamCount)
            rig.press(Engine::kSetParam, 0, extra, value);
        rig.keep = true;
        int peak = 0;
        for (int b = 0; b < (int)(3 * L / 128); b++)
        {
            rig.run(1);
            peak = std::max(peak, (int)rig.engine->view().grains.load());
        }
        if (most != nullptr)
            *most = peak;
        return rig.out;
    };
    auto differ = [](const std::vector<int16_t>& a, const std::vector<int16_t>& b)
    {
        int count = 0;
        for (size_t i = 0; i < a.size() && i < b.size(); i++)
            count += differs(a[i], b[i]) ? 1 : 0;
        return count;
    };
    auto loudest = [](const std::vector<int16_t>& a)
    {
        int peak = 0;
        for (int16_t v : a)
            peak = std::max(peak, std::abs((int)v));
        return peak;
    };
    int most = 0;
    const std::vector<int16_t> plain = render(kParamCount, 0, &most);
    CHECK(most > 4 && most <= 8); // the share a loop starts with
    CHECK(loudest(plain) > 500 && loudest(plain) < 32000);
    // A bigger share is a thicker cloud, up to the share and no further.
    const std::vector<int16_t> thick = render(kGrainCount, 48, &most);
    printf("  48 grains asked for: %d at once, peak %d\n", most, loudest(thick));
    CHECK(most > 30 && most <= 48);
    CHECK(loudest(thick) > 500 && loudest(thick) < 32000);
    render(kGrainCount, 64, &most);
    CHECK(most > 48 && most <= 64);
    // The ceiling is the whole engine's, whatever the shares say.
    render(kGrainCount, 48, &most, 10);
    CHECK(most == 10);
    // Each new control changes the cloud and keeps it inside full scale.
    const struct
    {
        const char* name;
        Param param;
        int value;
    } knobs[] = { { "contour low", kGrainContour, 5 },
                  { "contour high", kGrainContour, 95 },
                  { "warp", kGrainWarp, 80 },
                  { "pattern", kGrainPattern, 100 },
                  { "detune", kGrainDetune, 100 } };
    for (const auto& k : knobs)
    {
        const std::vector<int16_t> out = render(k.param, k.value);
        const int changed = differ(out, plain);
        printf("  %-13s %d samples differ, peak %d\n", k.name, changed, loudest(out));
        CHECK(changed > 1000);
        CHECK(loudest(out) > 500 && loudest(out) < 32000);
    }
    // And the same settings give the same sound twice: the pool hands grains out in order.
    CHECK(differ(render(kGrainPattern, 100), render(kGrainPattern, 100)) == 0);
}

void testColor()
{
    printf("color: noise that follows the sound, and the one-knob compressor\n");
    // A second of a loud tone, then a second of a quiet one, through the device alone.
    auto run =
      [](float compress, float noise, float decay, double* loud, double* quiet, double* after)
    {
        Color color;
        double sums[3] = {};
        for (int b = 0; b < 1050; b++)
        {
            float l[kBlock], r[kBlock];
            const float level = b < 350 ? 0.8f : (b < 700 ? 0.08f : 0.0f);
            for (int i = 0; i < kBlock; i++)
                l[i] = r[i] =
                  level * sinf(6.2831853f * 220.0f * (float)(b * kBlock + i) / kSampleRate);
            color.set(0.0f, 0.0f, 0.5f);
            color.setMore(compress, noise, decay, 0.5f);
            color.process(l, r);
            // Skip the first tenth of a second of each part: the gain is still moving.
            if (b % 350 >= 35)
                for (int i = 0; i < kBlock; i++)
                    sums[b / 350] += (double)l[i] * l[i];
        }
        *loud = sqrt(sums[0]);
        *quiet = sqrt(sums[1]);
        *after = sqrt(sums[2]);
    };
    double loud, quiet, after, cLoud, cQuiet, cAfter;
    run(0.0f, 0.0f, 0.4f, &loud, &quiet, &after);
    CHECK(loud > 9.0 * quiet && loud < 11.0 * quiet && after == 0.0); // untouched: ten to one
    run(0.8f, 0.0f, 0.4f, &cLoud, &cQuiet, &cAfter);
    printf(
      "  loud to quiet: %.1f to 1 without, %.1f to 1 compressed\n", loud / quiet, cLoud / cQuiet);
    CHECK(cLoud / cQuiet < 0.6 * loud / quiet);        // the two are closer together
    CHECK(cLoud < loud * 1.3 && cQuiet > quiet * 1.5); // mostly by bringing the quiet one up
    double nLoud, nQuiet, shortTail, longTail;
    run(0.0f, 1.0f, 0.0f, &nLoud, &nQuiet, &shortTail);
    CHECK(nLoud > loud * 1.01 && nQuiet > quiet * 1.01); // noise on both, in proportion
    CHECK((nLoud - loud) > 3.0 * (nQuiet - quiet));
    run(0.0f, 1.0f, 1.0f, &nLoud, &nQuiet, &longTail);
    printf("  noise after the sound stops: %.3f short decay, %.3f long\n", shortTail, longTail);
    CHECK(longTail > 20.0 * (shortTail + 1e-6)); // and it hangs on as long as Decay says
}

// The MIDI clock's place in each block: 96 a bar exactly, never two in a block, the first on
// the bar line, and evenly spaced to within a frame, for bars that do and don't divide by 96.
void testMidiClock()
{
    printf("MIDI clock out\n");
    for (uint32_t bar : { 88235u, 96000u, 61234u, 352941u })
    {
        uint32_t pos = 0, last = 0;
        int ticks = 0, doubles = 0, uneven = 0;
        bool first = false;
        uint64_t now = 0;
        for (int bars = 0; bars < 8;)
        {
            const int at = clockOffset(pos, bar, kBlock);
            if (at >= 0)
            {
                const uint64_t when = now + (uint64_t)at;
                if (ticks == 0)
                    first = when == 0;
                else if (std::fabs((double)(when - last) - (double)bar / 96.0) > 1.0)
                    uneven++;
                last = (uint32_t)when;
                ticks++;
                doubles += clockOffset(pos + (uint32_t)at + 1, bar, kBlock - at - 1) >= 0 ? 1 : 0;
            }
            now += kBlock;
            pos += kBlock;
            if (pos >= bar)
            {
                pos -= bar;
                bars++;
            }
        }
        printf("  bar of %u frames: %d clocks in 8 bars\n", bar, ticks);
        CHECK(first && doubles == 0 && uneven == 0);
        CHECK(ticks == 8 * 96 || ticks == 8 * 96 + 1); // +1: the next bar's first, if it fell in
    }
}

void testEchoAndMotion()
{
    printf("the shared echo and shimmer; motion shapes, sync and links\n");
    // The shared echo alone: a short tone goes in, then nothing. It gives back repeats only
    // (not the tone itself), the same on both sides; more feedback keeps them going longer;
    // and once they've died away it rests.
    auto echo = [](float feedback, double* early, double* late, int* restedAt)
    {
        static int16_t line[Echo::kFrames * 2];
        memset(line, 0, sizeof(line));
        Echo e;
        e.init(line);
        *early = *late = 0.0;
        *restedAt = -1;
        double sides = 0.0, first = 0.0;
        for (int b = 0; b < 6000; b++)
        {
            float l[kBlock], r[kBlock], wl[kBlock], wr[kBlock];
            for (int i = 0; i < kBlock; i++)
                l[i] = r[i] = b < 4 ? 0.5f * sinf(0.02f * (float)(b * kBlock + i)) : 0.0f;
            e.set(8000.0f, feedback, 1.0f);
            const bool on = e.process(l, r, wl, wr);
            if (!on && *restedAt < 0 && b > 8)
                *restedAt = b;
            for (int i = 0; i < kBlock; i++)
            {
                const double power = (double)wl[i] * wl[i];
                first += b < 4 ? power : 0.0;
                *early += b < 700 ? power : 0.0;
                *late += b >= 700 ? power : 0.0;
                sides += std::fabs((double)wl[i] - wr[i]);
            }
        }
        return first == 0.0 && sides == 0.0;
    };
    double early0, late0, early1, late1;
    int rest0, rest1;
    const bool clean0 = echo(0.4f, &early0, &late0, &rest0);
    const bool clean1 = echo(0.9f, &early1, &late1, &rest1);
    printf("  echo: late repeats %.5f at feedback 40, %.5f at 90; rests after block %d and %d\n",
           late0,
           late1,
           rest0,
           rest1);
    CHECK(clean0 && clean1 && early0 > 0.0 && late1 > 20.0 * late0);
    CHECK(rest0 > 0 && rest1 > rest0);

    // Shimmer: the reverb fed a 440 Hz burst. With Shimmer up its tail has the octave in it
    // (880 Hz) many times over what it has without, and it stays bounded on a held tone.
    auto shimmerTail = [](float shimmer, double* octave, double* peak)
    {
        static float fast[Space::kFastFloats], slow[Space::kMemoryFloats];
        memset(fast, 0, sizeof(fast));
        memset(slow, 0, sizeof(slow));
        Space space;
        space.init(fast, slow);
        double re = 0.0, im = 0.0;
        *peak = 0.0;
        const double w440 = 2.0 * 3.14159265358979 * 440.0 / kSampleRate;
        for (int b = 0; b < 3000; b++)
        {
            float in[kBlock], l[kBlock] = {}, r[kBlock] = {};
            for (int i = 0; i < kBlock; i++)
                in[i] = b < 2000 ? 0.5f * (float)std::sin(w440 * (b * kBlock + i)) : 0.0f;
            space.set(0.8f, 0.2f, shimmer);
            space.process(in, in, l, r, 1.0f);
            for (int i = 0; i < kBlock; i++)
            {
                const double n = (double)(b * kBlock + i);
                if (b >= 1000 && b < 2000)
                {
                    re += l[i] * std::cos(2.0 * w440 * n);
                    im += l[i] * std::sin(2.0 * w440 * n);
                }
                *peak = std::fabs((double)l[i]) > *peak ? std::fabs((double)l[i]) : *peak;
            }
        }
        *octave = std::sqrt(re * re + im * im);
    };
    double plain, plainPeak, bright, brightPeak;
    shimmerTail(0.0f, &plain, &plainPeak);
    shimmerTail(1.0f, &bright, &brightPeak);
    printf("  shimmer: octave in the tail %.1f without, %.1f with; peaks %.2f and %.2f\n",
           plain,
           bright,
           plainPeak,
           brightPeak);
    CHECK(bright > 10.0 * (plain + 1.0) && brightPeak < 3.0 * plainPeak + 1.0);

    // Motion's new shapes stay inside -1..1 and do what they say.
    Motion m;
    int high = 0, low = 0, wild = 0;
    float last = -2.0f;
    int rises = 0;
    for (int b = 0; b < 4000; b++)
    {
        const float sq = m.next(0.8f, 4);
        high += sq == 1.0f ? 1 : 0;
        low += sq == -1.0f ? 1 : 0;
    }
    CHECK(high > 1500 && low > 1500 && high + low == 4000);
    for (int b = 0; b < 4000; b++)
    {
        const float ramp = m.at((float)(b % 400) / 400.0f, 5);
        wild += ramp < -1.0f || ramp > 1.0f ? 1 : 0;
        rises += ramp > last ? 1 : 0;
        last = ramp;
    }
    CHECK(wild == 0 && rises > 3900); // a ramp climbs, and drops once a turn

    // In the engine: one motion moving two knobs, on the bar clock, changes the loop; with
    // the depth back at nothing it's the loop alone again.
    const std::vector<int16_t> source = lockSource();
    auto tape = [&](uint32_t i) { return (int)source[2 * (i % kLockLoop)]; };
    const uint32_t L = kLockLoop;
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.keep = true;
    auto bad = [&](int from)
    {
        int count = 0;
        for (uint32_t i = (uint32_t)from * L + 512; i < (uint32_t)(from + 1) * L; i++)
            count += differs(rig.out[2 * i], tape(i)) ? 1 : 0;
        return count;
    };
    rig.run((int)(2 * L / 128));
    CHECK(bad(1) == 0);
    for (int shape = 4; shape <= 6; shape++)
    {
        rig.press(Engine::kSetParam, 0, kMotionShape, shape);
        rig.press(Engine::kSetParam, 0, kMotionSync, 3);
        rig.press(Engine::kSetMod, 0, kPan, 100);
        int at = (int)(rig.out.size() / 2 / L);
        rig.run((int)(2 * L / 128));
        CHECK(bad(at + 1) > 1000);
        rig.press(Engine::kSetMod, 0, kPan, 0);
        at = (int)(rig.out.size() / 2 / L);
        rig.run((int)(2 * L / 128));
        CHECK(bad(at + 1) == 0);
    }

    // The second of the loop's four modulators, with its own knobs and a depth below zero,
    // while the first is linked to nothing. It reads back; unlinked it's gone; and a knob
    // that isn't an amount (the filter's Mode) can't be linked.
    {
        rig.press(Engine::kSetParam, 0, kMod2Type, 4);
        rig.press(Engine::kSetParam, 0, kMod2Sync, 3);
        rig.press(Engine::kSetMod, 0, 1 * kParamCount + kPan, -100);
        int at = (int)(rig.out.size() / 2 / L);
        rig.run((int)(2 * L / 128));
        CHECK(bad(at + 1) > 1000);
        CHECK(rig.engine->mod(0, 1, kPan) == -100 && rig.engine->mod(0, 0, kPan) == 0);
        rig.press(Engine::kSetMod, 0, 1 * kParamCount + kPan, 0);
        rig.press(Engine::kSetMod, 0, kFilterMode, 50);
        at = (int)(rig.out.size() / 2 / L);
        rig.run((int)(2 * L / 128));
        CHECK(bad(at + 1) == 0);
        CHECK(rig.engine->mod(0, 0, kFilterMode) == 0);
    }

    // What Follow listens to: loop 1 is playing, loop 4 is empty and nothing comes in.
    auto follows = [&](int source)
    {
        rig.press(Engine::kSetParam, 0, kMotionShape, 6);
        rig.press(Engine::kSetParam, 0, kMotionSource, source);
        rig.run(600);
        return (int)rig.engine->track(0).motionWave[0].load();
    };
    const int itself = follows(0), empty = follows(4), input = follows(5), pre = follows(6),
              mix = follows(7);
    printf("  follow: itself %d, an empty loop %d, a silent input %d, its tape %d, the mix %d\n",
           itself,
           empty,
           input,
           pre,
           mix);
    CHECK(itself > 10 && pre > 10 && mix > 10 && empty == 0 && input == 0);
    // Fall: after the loop stops, a slow one is still up when a quick one has let go.
    auto left = [&](int fall)
    {
        rig.press(Engine::kSetParam, 0, kMotionFall, fall);
        follows(0);
        rig.press(Engine::kPlayStop, 0);
        rig.run(150);
        const int now = rig.engine->track(0).motionWave[0].load();
        rig.press(Engine::kPlayStop, 0);
        return now;
    };
    const int quick = left(0), slow = left(100);
    printf("  follow, 0.4 s after the loop stops: %d with Fall at 0, %d with Fall at 100\n",
           quick,
           slow);
    CHECK(quick < 3 && slow > 10);

    // The grain marks the Grain page draws: with grains on loop 1 there are marks, all
    // loop 1's, spread along the loop; with the mix back at nothing they go.
    rig.press(Engine::kSetParam, 0, kGrainMix, 80);
    rig.press(Engine::kSetParam, 0, kGrainDensity, 100);
    rig.press(Engine::kSetParam, 0, kGrainSpread, 80);
    rig.run(400);
    int marks = 0, others = 0, nearest = 255, furthest = 0;
    for (int n = 0; n < kGrainPool; n++)
    {
        const uint32_t mark = rig.engine->view().grainMarks[n].load();
        if (mark >> 24 == 0xFF)
            continue;
        marks += mark >> 24 == 0 ? 1 : 0;
        others += mark >> 24 != 0 ? 1 : 0;
        const int x = (int)((mark >> 16) & 255);
        nearest = x < nearest ? x : nearest;
        furthest = x > furthest ? x : furthest;
    }
    printf("  grain marks: %d on loop 1, %d elsewhere, from %d to %d of 255 along the loop\n",
           marks,
           others,
           nearest,
           furthest);
    CHECK(marks >= 4 && others == 0 && furthest - nearest > 40);
    // The load guard's last resort switches Grain off on a loop: the marks go, and come
    // back when it lets go. (Steps 1 to 4 are Ring, 5 to 8 Grain, from loop 4 down.)
    auto sounding = [&]()
    {
        int count = 0;
        for (int n = 0; n < kGrainPool; n++)
            count += rig.engine->view().grainMarks[n].load() >> 24 != 0xFF ? 1 : 0;
        return count;
    };
    rig.engine->setLean(7);
    rig.run(400);
    CHECK(sounding() >= 4); // loop 1 is the last to go
    rig.engine->setLean(8);
    rig.run(400);
    CHECK(sounding() == 0);
    rig.engine->setLean(0);
    rig.run(400);
    CHECK(sounding() >= 4);
    rig.press(Engine::kSetParam, 0, kGrainMix, 0);
    rig.run(400);
    marks = 0;
    for (int n = 0; n < kGrainPool; n++)
        marks += rig.engine->view().grainMarks[n].load() >> 24 != 0xFF ? 1 : 0;
    CHECK(marks == 0);
}

void testMod()
{
    printf("mod: the tracker firmware's modulation module on a send\n");
    const std::vector<int16_t> source = lockSource();
    auto tape = [&](uint32_t i) { return (int)source[2 * (i % kLockLoop)]; };
    const uint32_t L = kLockLoop;
    Rig rig;
    loadLockLoop(rig, source);
    rig.press(Engine::kTransport);
    rig.keep = true;
    auto pass = [&](int from)
    {
        int bad = 0, loud = 0;
        for (uint32_t i = (uint32_t)from * L + 512; i < (uint32_t)(from + 1) * L; i++)
        {
            bad += differs(rig.out[2 * i], tape(i)) ? 1 : 0;
            loud = std::max(loud, std::abs((int)rig.out[2 * i]));
        }
        return std::make_pair(bad, loud);
    };
    rig.run((int)(2 * L / 128));
    CHECK(pass(1).first == 0); // nothing sent: the loop alone, and the module isn't run
    for (int type = 0; type < 7; type++)
    {
        // Every type adds something to the loop without blowing up.
        rig.press(Engine::kSetGlobal, 0, kModType, type);
        rig.press(Engine::kSetParam, 0, kModSend, 100);
        const int from = (int)(rig.out.size() / 2 / L);
        rig.run((int)(2 * L / 128));
        const auto heard = pass(from + 1);
        CHECK(heard.first > 1000);
        CHECK(heard.second < 30000);
        rig.press(Engine::kSetParam, 0, kModSend, 0);
        rig.run((int)(2 * L / 128)); // and rings out
    }
    {
        const int from = (int)(rig.out.size() / 2 / L);
        rig.run((int)(L / 128));
        CHECK(pass(from).first == 0);
        // From a Perform pad too.
        rig.press(Engine::kSetPunch, 0, kPunchMod, 8);
        rig.run((int)(L / 128));
        CHECK(pass(from + 1).first > 1000);
    }
}

// The load guard takes resonators off the top of the bank. All eight must be what it always
// was; with four the bank still rings, quieter at the top; and taking them and giving them
// back never jumps: the change fades over a block.
void testRingEases()
{
    printf("ring eases: resonators taken away under load fade out, and come back\n");
    auto render = [](int from, int to, int at, std::vector<float>& out)
    {
        Ring whole, eased;
        Rng rng;
        rng.s = 1234567u;
        float jump = 0.0f, differs = 0.0f, last = 0.0f;
        for (int b = 0; b < 400; b++)
        {
            float l[kBlock], r[kBlock], l2[kBlock], r2[kBlock];
            for (int i = 0; i < kBlock; i++)
                l[i] = r[i] = l2[i] = r2[i] = (rng.unit() - 0.5f) * 0.5f;
            eased.limit(b < at ? from : to);
            for (Ring* ring : { &whole, &eased })
            {
                float* left = ring == &whole ? l : l2;
                float* right = ring == &whole ? r : r2;
                ring->feed(left, right);
                ring->set(1.0f, 0.5f, 0, 0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.3f);
                ring->process(left, right);
            }
            for (int i = 0; i < kBlock; i++)
            {
                const float d = l2[i] - l[i];
                differs = (d < 0.0f ? -d : d) > differs ? (d < 0.0f ? -d : d) : differs;
                const float step = d - last;
                if (b >= at)
                    jump =
                      (step < 0.0f ? -step : step) > jump ? (step < 0.0f ? -step : step) : jump;
                last = d;
                out.push_back(l2[i]);
            }
        }
        printf("  %d to %d resonators: differs from all eight by up to %.4f, biggest step %.4f\n",
               from,
               to,
               (double)differs,
               (double)jump);
        return std::pair<float, float>(differs, jump);
    };
    std::vector<float> out;
    const auto same = render(8, 8, 0, out);
    CHECK(same.first == 0.0f);
    out.clear();
    const auto fewer = render(8, 4, 200, out);
    float loud = 0.0f;
    for (size_t i = out.size() - 4096; i < out.size(); i++)
        loud =
          (out[i] < 0.0f ? -out[i] : out[i]) > loud ? (out[i] < 0.0f ? -out[i] : out[i]) : loud;
    CHECK(fewer.first > 0.001f && fewer.second < 0.05f && loud > 0.01f);
    out.clear();
    const auto back = render(4, 8, 200, out);
    CHECK(back.second < 0.05f);
}

int main()
{
    testRingEases();
    testFreeTakeLoopsWithoutAClick();
    testOverdubSumsAndUndoIsExact();
    testSecondTrackLocksToTheBar();
    testMetronomeCountInAndWholeBars();
    testClearGivesTheMemoryBack();
    testRecordingStopsWhenMemoryRunsOut();
    testEffectsStayFinite();
    testEachEffectDoesSomething();
    testLoadingALoop();
    testStepLocks();
    testScenes();
    testDirections();
    testLive();
    testPunches();
    testLiveRing();
    testMod();
    testRing();
    testGrains();
    testCapture();
    testMorph();
    testClouds();
    testSoften();
    testOffSpeedQuality();
    testOverdubCeiling();
    testSpotAndThreshold();
    testOverdubFollowsTheHead();
    testPatterns();
    testRecLocks();
    testChanceChainsAndBounce();
    testGrainPin();
    testColor();
    testEchoAndMotion();
    testMidiClock();
    testResample();
    printf("%d checks, %d failed\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
