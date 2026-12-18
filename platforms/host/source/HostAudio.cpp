#include "HostAudio.h"
#include "HostPlatform.h"
#include "HostRuntime.h"
#include "Tracker.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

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
}

void renderBlock()
{
    if (gTracker == nullptr)
        return;
    for (int i = 0; i < hostRuntime::kBlockSamples; i++)
    {
        int16_t left = 0, right = 0;
        if (gToneHz > 0.0f)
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
