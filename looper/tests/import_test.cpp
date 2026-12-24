// The tracker import, on the host: a project built in memory the way the tracker writes one
// (the layouts in core/source/mtStructs.h and mtSequencer.h), rendered, and the audio checked.
#include "import/TrackerRender.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace looper;

static int checks = 0, failed = 0;
#define CHECK(x)                                                                                   \
    do                                                                                             \
    {                                                                                              \
        checks++;                                                                                  \
        if (!(x))                                                                                  \
        {                                                                                          \
            failed++;                                                                              \
            printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #x);                                  \
        }                                                                                          \
    } while (0)

struct MemoryCard final : ImportCard
{
    std::map<std::string, std::vector<uint8_t>> files;
    const std::vector<uint8_t>* open_ = nullptr;
    bool exists(const char* path) override { return files.count(path) != 0; }
    bool open(const char* path) override
    {
        auto it = files.find(path);
        open_ = it == files.end() ? nullptr : &it->second;
        return open_ != nullptr;
    }
    uint32_t size() override { return open_ ? (uint32_t)open_->size() : 0; }
    int32_t readAt(uint32_t at, void* dest, uint32_t bytes) override
    {
        if (open_ == nullptr || at >= open_->size())
            return open_ == nullptr ? -1 : 0;
        const uint32_t n = at + bytes > open_->size() ? (uint32_t)open_->size() - at : bytes;
        memcpy(dest, open_->data() + at, n);
        return (int32_t)n;
    }
    void close() override { open_ = nullptr; }
    bool findNumbered(const char* dir, int number, char* out, int size) override
    {
        for (const auto& f : files)
        {
            const std::string& p = f.first;
            if (p.compare(0, strlen(dir), dir) != 0 || p.size() < 4 ||
                p.substr(p.size() - 4) != ".pti")
                continue;
            const std::string name = p.substr(strlen(dir) + 1);
            if (atoi(name.c_str()) == number && name.find(' ') != std::string::npos)
            {
                snprintf(out, (size_t)size, "%s", p.c_str());
                return true;
            }
        }
        return false;
    }
};

static void put16(std::vector<uint8_t>& v, size_t at, uint16_t x)
{
    v[at] = (uint8_t)x;
    v[at + 1] = (uint8_t)(x >> 8);
}
static void put32(std::vector<uint8_t>& v, size_t at, uint32_t x)
{
    put16(v, at, (uint16_t)x);
    put16(v, at + 2, (uint16_t)(x >> 16));
}
static void putF(std::vector<uint8_t>& v, size_t at, float f)
{
    uint32_t b;
    memcpy(&b, &f, 4);
    put32(v, at, b);
}

struct Step
{
    int note = -1, instrument = 0, fx0 = 0, v0 = 0, fx1 = 0, v1 = 0, volume = -1, micro = -1;
};

// A version 6 pattern with 12 tracks, as the original Tracker writes it.
static std::vector<uint8_t> pattern(int steps,
                                    const std::map<int, std::map<int, Step>>& tracks,
                                    bool old = false)
{
    const int stepBytes = old ? 6 : 8, perTrack = 1 + 128 * stepBytes;
    std::vector<uint8_t> v(28 + 12 * perTrack + 4, 0);
    v[0] = 'K';
    v[1] = 'S';
    v[8] = old ? 5 : 6;
    for (int t = 0; t < 12; t++)
    {
        const size_t base = 28 + (size_t)t * perTrack;
        v[base] = (uint8_t)(steps - 1);
        for (int s = 0; s < 128; s++)
        {
            Step st;
            auto tr = tracks.find(t);
            if (tr != tracks.end() && tr->second.count(s))
                st = tr->second.at(s);
            uint8_t* p = &v[base + 1 + (size_t)s * stepBytes];
            p[0] = (uint8_t)st.note;
            p[1] = (uint8_t)st.instrument;
            p[2] = (uint8_t)st.fx0;
            p[3] = (uint8_t)st.v0;
            p[4] = (uint8_t)st.fx1;
            p[5] = (uint8_t)st.v1;
            if (!old)
            {
                p[6] = (uint8_t)st.volume;
                p[7] = (uint8_t)st.micro;
            }
        }
    }
    return v;
}

struct Inst
{
    int playMode = 0, volume = 50, pan = 50, tune = 0;
    uint16_t start = 0, loop1 = 1, loop2 = 65534, end = 65535;
    bool env = false;
    uint16_t attack = 0, decay = 0, release = 0;
    float sustain = 1.0f;
    bool filter = false;
    float cutoff = 1.0f;
    std::vector<uint16_t> slices;
};

static std::vector<uint8_t> instrumentStruct(const Inst& in, uint32_t frames)
{
    std::vector<uint8_t> v(16 + 372 + 4, 0);
    v[0] = 'T';
    v[1] = 'I';
    v[8] = 9;
    put16(v, 12, 372);
    const size_t p = 16;
    v[p] = 1;
    put32(v, p + 44, frames);
    v[p + 60] = (uint8_t)in.playMode;
    put16(v, p + 62, in.start);
    put16(v, p + 64, in.loop1);
    put16(v, p + 66, in.loop2);
    put16(v, p + 68, in.end);
    putF(v, p + 76, 1.0f);
    put16(v, p + 76 + 6, in.attack);
    put16(v, p + 76 + 10, in.decay);
    putF(v, p + 76 + 12, in.sustain);
    put16(v, p + 76 + 16, in.release);
    v[p + 76 + 19] = in.env ? 1 : 0;
    putF(v, p + 244, in.cutoff);
    v[p + 253] = in.filter ? 1 : 0;
    v[p + 254] = (uint8_t)in.tune;
    v[p + 256] = (uint8_t)in.volume;
    put16(v, p + 260, (uint16_t)in.pan);
    for (size_t i = 0; i < in.slices.size(); i++)
        put16(v, p + 264 + i * 2, in.slices[i]);
    v[p + 360] = (uint8_t)in.slices.size();
    v[p + 370] = 16;
    return v;
}

static std::vector<uint8_t> pti(const Inst& in, const std::vector<int16_t>& audio)
{
    std::vector<uint8_t> v = instrumentStruct(in, (uint32_t)audio.size());
    const size_t at = v.size();
    v.resize(at + audio.size() * 2);
    memcpy(&v[at], audio.data(), audio.size() * 2);
    return v;
}

static std::vector<int16_t> sine(double hz, int frames, double amp = 8000.0)
{
    std::vector<int16_t> v((size_t)frames);
    for (int i = 0; i < frames; i++)
        v[(size_t)i] = (int16_t)(amp * sin(2.0 * M_PI * hz * i / 44100.0));
    return v;
}

struct Bench
{
    MemoryCard card;
    TrackerRender render;
    std::vector<uint8_t> work;
    std::vector<int16_t> out;
    Bench(float tempo = 150.0f)
    {
        work.resize(TrackerRender::kWorkBytes + 16);
        render.init(&card, work.data());
        std::vector<uint8_t> project(2324, 0);
        project[0] = 'M';
        project[1] = 'T';
        project[8] = 18;
        putF(project, 448, tempo);
        project[1273] = 1;
        memcpy(&project[2064], "Test song", 10);
        card.files["/Projects/Test/project.mt"] = project;
    }
    bool run(int pattern, int track)
    {
        out.clear();
        if (!render.openProject("/Projects/Test") || !render.begin(pattern, track))
            return false;
        int16_t block[1024 * 2];
        uint32_t got = 0;
        bool more = true;
        while (more)
        {
            more = render.render(block, 1024, got);
            out.insert(out.end(), block, block + got * 2);
        }
        render.end();
        return true;
    }
    double rms(size_t from, size_t to, int channel = 0) const
    {
        double sum = 0;
        for (size_t i = from; i < to && i * 2 + 1 < out.size(); i++)
            sum += (double)out[i * 2 + (size_t)channel] * out[i * 2 + (size_t)channel];
        return sqrt(sum / (double)(to - from));
    }
    // Zero crossings a second, as a pitch.
    double hz(size_t from, size_t to) const
    {
        int crossings = 0;
        for (size_t i = from + 1; i < to; i++)
            crossings += out[(i - 1) * 2] < 0 && out[i * 2] >= 0;
        return crossings * 44100.0 / (double)(to - from);
    }
};

int main()
{
    printf("tracker import\n");
    const std::vector<int16_t> tone = sine(441.0, 44100); // a second of it
    const uint32_t step = 44100 * 15 / 150;               // a sixteenth at 150

    {
        // Notes land on their steps, at their pitch, and stop where the sample ends.
        Bench b;
        Inst in;
        in.end = 65535 / 8; // an eighth of a second
        b.card.files["/Projects/Test/instruments/1 tone.pti"] = pti(in, tone);
        Step a, c;
        a.note = 60;
        c.note = 72;
        b.card.files["/Projects/Test/patterns/pattern_01.mtp"] =
          pattern(16, { { 2, { { 0, a }, { 8, c } } } });
        TrackerRender::PatternInfo info;
        CHECK(b.render.openProject("/Projects/Test"));
        CHECK(b.render.tempo() == 150.0f && strcmp(b.render.projectName(), "Test song") == 0);
        CHECK(b.render.patternExists(1) && !b.render.patternExists(2));
        CHECK(b.render.inspect(1, info) && info.steps == 16 && info.notes[2] == 2 &&
              info.notes[0] == 0);
        CHECK(b.run(1, 2));
        CHECK(b.out.size() / 2 == 16 * step);
        CHECK(b.render.totalFrames() == 16 * step);
        printf("  note 60: %.0f Hz, note 72: %.0f Hz\n",
               b.hz(200, 5000),
               b.hz(8 * step + 200, 8 * step + 5000));
        CHECK(fabs(b.hz(200, 5000) - 441.0) < 12.0);
        CHECK(fabs(b.hz(8 * step + 200, 8 * step + 2700) - 882.0) < 24.0);
        CHECK(b.rms(100, 5000) > 5000.0 && b.rms(100, 5000) < 6000.0);
        CHECK(b.rms(6000, 8 * step - 10) < 1.0);          // the one-shot has ended
        CHECK(b.rms(8 * step - 200, 8 * step - 1) < 1.0); // and nothing before the second note
        CHECK(b.rms(8 * step + 50, 8 * step + 2000) > 5000.0);
        CHECK(b.render.skipped() == 0);
    }
    {
        // Volume and pan: step volume replaces the instrument's, pan left takes the right down.
        Bench b;
        Inst in;
        in.pan = 0;
        b.card.files["/Projects/Test/instruments/01 tone.pti"] = pti(in, tone);
        Step a, c;
        a.note = 60;
        c.note = 60;
        c.volume = 25; // -12 dB
        b.card.files["/Projects/Test/patterns/pattern_03.mtp"] =
          pattern(32, { { 0, { { 0, a }, { 16, c } } } });
        CHECK(b.run(3, 0));
        const double loud = b.rms(1000, 9000), quiet = b.rms(16 * step + 1000, 16 * step + 9000);
        printf("  volume 25 against 50: %.1f dB\n", 20.0 * log10(quiet / loud));
        CHECK(fabs(20.0 * log10(quiet / loud) + 12.0) < 0.3);
        CHECK(b.rms(1000, 9000, 1) < 1.0);
    }
    {
        // A looped sample rings until its note off, then the envelope lets it go. And what
        // rings past the end of the pattern is there at the start, as when it comes round.
        Bench b;
        Inst in;
        in.playMode = 1;
        in.env = true;
        in.release = 100;
        in.loop1 = 6553;
        in.loop2 = 13107; // 0.1 s to 0.2 s: whole cycles of 441 Hz
        b.card.files["/Projects/Test/instruments/5 pad.pti"] = pti(in, tone);
        Step a, off;
        a.note = 60;
        a.instrument = 4;
        off.note = -4;
        b.card.files["/Projects/Test/patterns/pattern_02.mtp"] =
          pattern(16, { { 1, { { 12, a }, { 4, off } } } });
        CHECK(b.run(2, 1));
        CHECK(b.rms(0, 4 * step) > 5000.0);                   // still ringing from the end
        CHECK(b.rms(4 * step + 4410 + 200, 12 * step) < 1.0); // released
        CHECK(b.rms(4 * step, 4 * step + 2000) > 2000.0);
        CHECK(b.rms(12 * step + 100, 16 * step) > 5000.0);
        CHECK(fabs(b.hz(13 * step, 15 * step) - 441.0) < 6.0);
    }
    {
        // Slices by note (beat slice), a filter effect, a tempo effect, and a version 5 pattern.
        Bench b;
        Inst in;
        in.playMode = 5;
        in.slices = { 0, 32768 };
        std::vector<int16_t> two = sine(441.0, 22050);
        const std::vector<int16_t> high = sine(1764.0, 22050);
        two.insert(two.end(), high.begin(), high.end());
        b.card.files["/Projects/Test/instruments/2 cut.pti"] = pti(in, two);
        Step a, c;
        a.note = 24;
        a.instrument = 1;
        c.note = 25;
        c.instrument = 1;
        b.card.files["/Projects/Test/patterns/pattern_04.mtp"] =
          pattern(16, { { 7, { { 0, a }, { 8, c } } } }, true);
        CHECK(b.run(4, 7));
        printf("  slices: %.0f Hz then %.0f Hz\n",
               b.hz(500, 5000),
               b.hz(8 * step + 500, 8 * step + 5000));
        CHECK(fabs(b.hz(500, 5000) - 441.0) < 12.0);
        CHECK(fabs(b.hz(8 * step + 500, 8 * step + 5000) - 1764.0) < 30.0);
        // Low pass at a low cutoff takes the high slice down a long way.
        c.fx0 = 27;
        c.v0 = 30;
        b.card.files["/Projects/Test/patterns/pattern_05.mtp"] =
          pattern(16, { { 7, { { 0, a }, { 8, c } } } });
        const double open = b.rms(8 * step + 1000, 8 * step + 5000);
        CHECK(b.run(5, 7));
        CHECK(b.rms(8 * step + 1000, 8 * step + 5000) < open * 0.2);
        // Tempo 60 from step 8, written on another track: those steps are twice as long.
        Step t;
        t.fx1 = 15;
        t.v1 = 30;
        b.card.files["/Projects/Test/patterns/pattern_06.mtp"] =
          pattern(16, { { 7, { { 0, a } } }, { 3, { { 8, t } } } });
        CHECK(b.run(6, 7));
        CHECK(b.out.size() / 2 == 8 * step + 8 * 11025);
        CHECK((b.render.skipped() & TrackerRender::kSkipTempo) != 0);
    }
    {
        // An older project: the instrument as .mti with its audio as a WAV beside it.
        Bench b;
        Inst in;
        std::vector<uint8_t> mti = instrumentStruct(in, 44100);
        b.card.files["/Projects/Test/instruments/instrument_03.mti"] = mti;
        std::vector<uint8_t> wav(44 + tone.size() * 2, 0);
        memcpy(&wav[0], "RIFF", 4);
        memcpy(&wav[8], "WAVEfmt ", 8);
        put32(wav, 16, 16);
        put16(wav, 20, 1);
        put16(wav, 22, 1);
        put32(wav, 24, 44100);
        put16(wav, 34, 16);
        memcpy(&wav[36], "data", 4);
        put32(wav, 40, (uint32_t)tone.size() * 2);
        memcpy(&wav[44], tone.data(), tone.size() * 2);
        b.card.files["/Projects/Test/samples/instr03.wav"] = wav;
        Step a;
        a.note = 48;
        a.instrument = 2;
        b.card.files["/Projects/Test/patterns/pattern_01.mtp"] =
          pattern(8, { { 0, { { 0, a } } } });
        CHECK(b.run(1, 0));
        CHECK(fabs(b.hz(500, 8000) - 220.5) < 6.0);
        // A missing instrument is said, not silent about.
        a.instrument = 9;
        b.card.files["/Projects/Test/patterns/pattern_02.mtp"] =
          pattern(8, { { 0, { { 0, a } } } });
        CHECK(b.run(2, 0));
        CHECK((b.render.skipped() & TrackerRender::kSkipMissing) != 0);
        CHECK(b.rms(0, 8 * step) < 1.0);
    }
    printf("import: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
