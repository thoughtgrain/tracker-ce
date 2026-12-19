#include "HostAudio.h"
#include "HostPlatform.h"
#include "HostRuntime.h"
#include "Tracker.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
Tracker* gTracker = nullptr;
int16_t gLeft[hostRuntime::kBlockSamples];
int16_t gRight[hostRuntime::kBlockSamples];
int16_t gInterleaved[hostRuntime::kBlockSamples * 2];
// Codec input: stereo 16-bit frames packed in 32-bit words, as the I2S DMA delivers them.
uint32_t gInput[hostRuntime::kBlockSamples];
std::vector<int16_t> gRecording;
bool gRecordingOn = false;
int gPeak = 0;
float gToneHz = 0.0f, gToneLevel = 0.0f;
double gTonePhase = 0.0, gTonePhaseRight = 0.0;

// Input patterns: 0 none, 1 beat, 2 pluck. Eighth notes at 120 bpm are 11,025 frames.
int gPattern = 0;
uint64_t gPatternFrame = 0;
uint32_t gNoise = 0x1234567u;
float gNoiseBefore = 0.0f;
double gKickPhase = 0.0, gPluckPhase = 0.0;
constexpr uint32_t kEighth = 11025;

float noise()
{
    gNoise = gNoise * 1664525u + 1013904223u;
    return (float)(int32_t)gNoise * (1.0f / 2147483648.0f);
}

void patternSample(float& left, float& right)
{
    const uint32_t eighth = (uint32_t)(gPatternFrame / kEighth) % 8;
    const float t = (float)(gPatternFrame % kEighth) / 44100.0f; // since this eighth started
    left = right = 0.0f;
    if (gPattern == 1)
    {
        static const bool kKick[8] = { true, false, false, true, true, false, false, false };
        static const bool kSnare[8] = { false, false, true, false, false, false, true, true };
        if (kKick[eighth])
        {
            if (gPatternFrame % kEighth == 0)
                gKickPhase = 0.0;
            gKickPhase += (45.0 + 120.0 * std::exp(-t * 30.0)) / 44100.0;
            const float kick =
              (float)std::sin(gKickPhase * 6.283185307179586) * std::exp(-t * 9.0f);
            left += kick;
            right += kick;
        }
        const float n = noise();
        if (kSnare[eighth])
        {
            const float snare =
              n * std::exp(-t * 18.0f) * 0.55f +
              (float)std::sin(t * 190.0 * 6.283185307179586) * std::exp(-t * 26.0f) * 0.4f;
            left += snare * 0.8f;
            right += snare;
        }
        // Hats: the noise with its lows taken out, short, louder off the beat.
        const float hat = (n - gNoiseBefore) * std::exp(-t * ((eighth & 1) ? 35.0f : 70.0f)) *
                          ((eighth & 1) ? 0.22f : 0.12f);
        gNoiseBefore = n;
        left += hat;
        right += hat * 0.6f;
    }
    else if (gPattern == 2)
    {
        static const float kRatio[8] = { 1.0f, 1.5f, 2.0f, 1.5f, 1.25f, 1.5f, 2.0f, 3.0f };
        gPluckPhase += 110.0 * kRatio[eighth] / 44100.0;
        gPluckPhase -= std::floor(gPluckPhase);
        float v = 0.0f;
        for (int k = 1; k <= 5; k++)
            v += (float)std::sin(gPluckPhase * k * 6.283185307179586) *
                 std::exp(-t * 3.5f * (float)k) / (float)k;
        const float attack = t < 0.004f ? t / 0.004f : 1.0f;
        left = v * attack * ((eighth & 1) ? 0.7f : 1.0f);
        right = v * attack * ((eighth & 1) ? 1.0f : 0.7f);
    }
    gPatternFrame++;
}

void put16(FILE* f, uint16_t v)
{
    fputc(v & 255, f);
    fputc(v >> 8, f);
}
void put32(FILE* f, uint32_t v)
{
    put16(f, (uint16_t)v);
    put16(f, (uint16_t)(v >> 16));
}
} // namespace

namespace hostAudio
{
void init(Tracker* tracker)
{
    gTracker = tracker;
}

void setInputTone(float hz, float level)
{
    gToneHz = hz;
    gToneLevel = level;
    gPattern = 0;
}

void setInputPattern(const char* name, float level)
{
    gPattern = strcmp(name, "beat") == 0 ? 1 : (strcmp(name, "pluck") == 0 ? 2 : 0);
    gPatternFrame = 0;
    gToneHz = 0.0f;
    gToneLevel = level;
}

void renderBlock()
{
    if (gTracker == nullptr)
        return;
    for (int i = 0; i < hostRuntime::kBlockSamples; i++)
    {
        int16_t left = 0, right = 0;
        if (gPattern != 0)
        {
            float l, r;
            patternSample(l, r);
            l = std::fmax(-1.0f, std::fmin(1.0f, l * gToneLevel));
            r = std::fmax(-1.0f, std::fmin(1.0f, r * gToneLevel));
            left = (int16_t)(l * 32767.0f);
            right = (int16_t)(r * 32767.0f);
        }
        else if (gToneHz > 0.0f)
        {
            left = (int16_t)(std::sin(gTonePhase * 6.283185307179586) * gToneLevel * 32767.0);
            right = (int16_t)(std::sin(gTonePhaseRight * 6.283185307179586) * gToneLevel * 32767.0);
            gTonePhase += gToneHz / 44100.0;
            gTonePhaseRight += gToneHz * 1.5 / 44100.0;
            gTonePhase -= std::floor(gTonePhase);
            gTonePhaseRight -= std::floor(gTonePhaseRight);
        }
        gInput[i] = (uint16_t)left | ((uint32_t)(uint16_t)right << 16);
    }
    gTracker->updateInputAudioBuffers(gInput, nullptr, hostRuntime::kBlockSamples);

    UsbAudio* usbAudio = hostPlatform().getUsbAudio();
    usbAudio->beginFillData();
    gTracker->updateAudioBuffers(gLeft, gRight, hostRuntime::kBlockSamples);
    usbAudio->finishFillData();

    int peak = 0;
    for (int i = 0; i < hostRuntime::kBlockSamples; i++)
    {
        gInterleaved[2 * i] = gLeft[i];
        gInterleaved[2 * i + 1] = gRight[i];
        peak = std::max(peak, std::max(std::abs((int)gLeft[i]), std::abs((int)gRight[i])));
    }
    gPeak = peak;
    if (gRecordingOn)
        gRecording.insert(gRecording.end(), gInterleaved, gInterleaved + 2 * hostRuntime::kBlockSamples);
}

const int16_t* lastBlock()
{
    return gInterleaved;
}

void startRecording()
{
    gRecording.clear();
    gRecordingOn = true;
}

bool isRecording()
{
    return gRecordingOn;
}

int peak()
{
    return gPeak;
}

bool stopRecording(const std::string& path)
{
    gRecordingOn = false;
    FILE* f = fopen(path.c_str(), "wb");
    if (f == nullptr)
        return false;
    const uint32_t dataBytes = (uint32_t)(gRecording.size() * 2);
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + dataBytes);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1); // PCM
    put16(f, 2);
    put32(f, hostRuntime::kSampleRate);
    put32(f, hostRuntime::kSampleRate * 4);
    put16(f, 4);
    put16(f, 16);
    fwrite("data", 1, 4, f);
    put32(f, dataBytes);
    for (int16_t s : gRecording)
        put16(f, (uint16_t)s);
    const bool ok = ferror(f) == 0;
    fclose(f);
    gRecording.clear();
    return ok;
}
} // namespace hostAudio
