// Host test for the sample reader: WAVs in every format the looper takes, built in memory,
// have to come out as the same sound at the looper's rate, with no step at a slice edge.
#include "ui/SampleFile.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace looper;

static int checks = 0, failed = 0;
#define CHECK(what, ...)                                                                           \
    do                                                                                             \
    {                                                                                              \
        checks++;                                                                                  \
        if (!(what))                                                                               \
        {                                                                                          \
            failed++;                                                                              \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                            \
            printf(__VA_ARGS__);                                                                   \
            printf("\n");                                                                          \
        }                                                                                          \
    } while (0)

class MemorySource final : public SampleSource
{
  public:
    std::vector<uint8_t> bytes;
    size_t at = 0;
    bool isOpen = false;
    bool open(const char*) override
    {
        at = 0;
        isOpen = true;
        return !bytes.empty();
    }
    int32_t read(void* dest, uint32_t count) override
    {
        const size_t n = count < bytes.size() - at ? count : bytes.size() - at;
        memcpy(dest, bytes.data() + at, n);
        at += n;
        return (int32_t)n;
    }
    bool skip(uint32_t count) override
    {
        if (count > bytes.size() - at)
            return false;
        at += count;
        return true;
    }
    void close() override { isOpen = false; }
};

static void put(std::vector<uint8_t>& b, uint32_t v, int n)
{
    for (int i = 0; i < n; i++)
        b.push_back((uint8_t)(v >> (8 * i)));
}

constexpr double kTone = 441.0;
constexpr double kLevel = 0.5;

// A sine on the left and the same an octave up on the right (mono: just the sine).
static std::vector<uint8_t> makeWav(uint32_t rate,
                                    int bits,
                                    int channels,
                                    bool isFloat,
                                    bool extensible,
                                    double seconds)
{
    std::vector<uint8_t> data;
    const uint32_t frames = (uint32_t)(rate * seconds);
    for (uint32_t i = 0; i < frames; i++)
    {
        for (int c = 0; c < channels; c++)
        {
            const double v = kLevel * sin(2.0 * M_PI * kTone * (c + 1) * i / rate);
            if (isFloat)
            {
                const float f = (float)v;
                uint32_t u;
                memcpy(&u, &f, 4);
                put(data, u, 4);
            }
            else if (bits == 8)
                put(data, (uint32_t)(128 + lround(v * 127)), 1);
            else
                put(data,
                    (uint32_t)(int32_t)llround(v * (double)((1ll << (bits - 1)) - 1)),
                    bits / 8);
        }
    }
    const uint32_t frameBytes = (uint32_t)(channels * bits / 8);
    std::vector<uint8_t> fmt;
    put(fmt, extensible ? 0xFFFE : (isFloat ? 3 : 1), 2);
    put(fmt, (uint32_t)channels, 2);
    put(fmt, rate, 4);
    put(fmt, rate * frameBytes, 4);
    put(fmt, frameBytes, 2);
    put(fmt, (uint32_t)bits, 2);
    if (extensible)
    {
        put(fmt, 22, 2);
        put(fmt, (uint32_t)bits, 2);
        put(fmt, 3, 4);
        put(fmt, isFloat ? 3 : 1, 2);
        for (int i = 0; i < 14; i++)
            fmt.push_back(0);
    }
    std::vector<uint8_t> out;
    auto tag = [&](const char* t) { out.insert(out.end(), t, t + 4); };
    tag("RIFF");
    put(out, 0, 4);
    tag("WAVE");
    // A chunk of odd length before the format, as editors leave them.
    tag("LIST");
    put(out, 5, 4);
    for (int i = 0; i < 6; i++)
        out.push_back('x');
    tag("fmt ");
    put(out, (uint32_t)fmt.size(), 4);
    out.insert(out.end(), fmt.begin(), fmt.end());
    tag("data");
    put(out, (uint32_t)data.size(), 4);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

static void format(uint32_t rate,
                   int bits,
                   int channels,
                   bool isFloat,
                   bool extensible,
                   double tolerance)
{
    alignas(4) static uint8_t work[SampleFile::kWorkBytes];
    MemorySource source;
    const double seconds = 1.3;
    source.bytes = makeWav(rate, bits, channels, isFloat, extensible, seconds);
    SampleFile file;
    file.init(&source, work);
    char name[64];
    snprintf(name,
             sizeof(name),
             "%u Hz %d bit%s %s%s",
             rate,
             bits,
             isFloat ? " float" : "",
             channels == 2 ? "stereo" : "mono",
             extensible ? " (extensible)" : "");
    CHECK(file.open("x.wav"), "%s: didn't open", name);
    if (!file.isOpen())
        return;
    const uint32_t want =
      (uint32_t)((uint64_t)(uint32_t)(rate * seconds) * SampleFile::kRate / rate);
    CHECK(file.info().frames == want, "%s: %u frames, wanted %u", name, file.info().frames, want);
    CHECK(file.info().channels == channels && file.info().bits == bits && file.info().rate == rate,
          "%s: wrong info",
          name);

    // Read in odd-sized pieces, so slice edges in the reader and in the caller never line up.
    std::vector<int16_t> out(2 * (size_t)want + 64, 0x55);
    uint32_t got = 0;
    for (uint32_t piece = 777;; piece = piece * 3 % 1999 + 1)
    {
        const uint32_t n = file.read(out.data() + 2 * got, piece);
        got += n;
        if (n < piece)
            break;
    }
    CHECK(got == want, "%s: read %u frames, wanted %u", name, got, want);
    CHECK(file.read(out.data(), 16) == 0, "%s: more after the end", name);
    // Against the tone itself at the looper's rate. The last few frames have nothing after
    // them to interpolate towards, so they're left out.
    double worst = 0;
    for (uint32_t i = 0; i + 8 < got; i++)
    {
        const double l = kLevel * sin(2.0 * M_PI * kTone * i / SampleFile::kRate);
        const double r =
          channels == 2 ? kLevel * sin(2.0 * M_PI * kTone * 2 * i / SampleFile::kRate) : l;
        worst = fmax(worst, fabs(out[2 * i] / 32768.0 - l));
        worst = fmax(worst, fabs(out[2 * i + 1] / 32768.0 - r));
    }
    CHECK(worst < tolerance, "%s: off by %.5f at worst", name, worst);
    if (rate != SampleFile::kRate)
        printf("  %s: within %.5f of the tone\n", name, worst);
    file.close();
    CHECK(!source.isOpen, "%s: left open", name);
}

int main()
{
    // 16 bit and up are exact to a step or two; 8 bit has 8 bit's noise.
    format(44100, 16, 2, false, false, 0.0002);
    format(44100, 16, 1, false, false, 0.0002);
    format(44100, 24, 2, false, false, 0.0002);
    format(44100, 24, 2, false, true, 0.0002);
    format(44100, 32, 1, false, false, 0.0002);
    format(44100, 32, 2, true, false, 0.0002);
    format(44100, 8, 1, false, false, 0.009);
    // A change of rate: cubic interpolation of a 441 Hz tone (882 on the right).
    format(48000, 16, 2, false, false, 0.0003);
    format(48000, 24, 2, false, true, 0.0003);
    format(96000, 32, 1, true, false, 0.0003);
    format(22050, 16, 1, false, false, 0.0006);
    format(32000, 16, 2, false, false, 0.0006);

    // What must be turned away.
    alignas(4) static uint8_t work[SampleFile::kWorkBytes];
    MemorySource source;
    SampleFile file;
    file.init(&source, work);
    source.bytes = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'j', 'u', 'n', 'k' };
    CHECK(!file.open("x"), "junk opened");
    CHECK(!source.isOpen, "junk left open");
    source.bytes = makeWav(44100, 16, 2, false, false, 0.1);
    source.bytes[30] = 6; // six channels
    CHECK(!file.open("x"), "six channels opened");
    source.bytes = makeWav(44100, 16, 2, false, false, 0.1);
    source.bytes.resize(source.bytes.size() - 4000); // cut short: silence, not an early end
    CHECK(file.open("x"), "a short file didn't open");
    static int16_t out[2 * 8192];
    CHECK(file.read(out, 8192) == 4410, "a short file gave the wrong length");
    CHECK(out[2 * 4400] == 0 && out[2 * 25] != 0, "a short file's missing end isn't silence");

    printf("sample: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
