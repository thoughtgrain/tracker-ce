#include "PerformPtfxModule.h"

#include "performConfig.h"

#ifdef FEATURE_PERFORM

#include "PerformDsp.h"

#include <math.h>
#include <string.h>

namespace perform
{

namespace
{

// The block being processed. Only the audio interrupt reads or writes it, and only inside
// PtfxModule::process, so the host calls below always see the slot that's running.
const ProcessContext* gCtx = nullptr;
dsp::Random gRandom;

float hostTempo() { return gCtx ? gCtx->tempoBpm : 120.0f; }
uint32_t hostBlockCounter() { return gCtx ? gCtx->blockCounter : 0; }

const int16_t* hostHistory(uint32_t* length, uint32_t* writePos)
{
    const HistoryRing* h = gCtx ? gCtx->history : nullptr;
    if (!h || !h->data)
    {
        if (length)
            *length = 0;
        if (writePos)
            *writePos = 0;
        return nullptr;
    }
    if (length)
        *length = h->length;
    if (writePos)
        *writePos = h->writePos;
    return h->data;
}

// rand() from the C library keeps shared state the main loop uses too; a plugin gets its own.
int hostRand() { return (int)(gRandom.next() >> 1); }

// File calls would reach the SD card from the audio interrupt. They fail instead.
void noExtraSamples(uint32_t, uint32_t) {}
int32_t noReadFile(const char*, void*, uint32_t) { return -1; }
int32_t noWriteFile(const char*, const void*, uint32_t) { return -1; }
const int16_t* noSecondarySample(uint32_t* frames, uint8_t* channels)
{
    if (frames)
        *frames = 0;
    if (channels)
        *channels = 0;
    return nullptr;
}
const char* noPath(uint8_t) { return ""; }

float mSinf(float x) { return sinf(x); }
float mCosf(float x) { return cosf(x); }
float mTanf(float x) { return tanf(x); }
float mTanhf(float x) { return tanhf(x); }
float mPowf(float x, float y) { return powf(x, y); }
float mExpf(float x) { return expf(x); }
float mSqrtf(float x) { return sqrtf(x); }
float mLogf(float x) { return logf(x); }
float mLog10f(float x) { return log10f(x); }
float mFminf(float x, float y) { return fminf(x, y); }
float mFmaxf(float x, float y) { return fmaxf(x, y); }
float mFabsf(float x) { return fabsf(x); }
void* mMemcpy(void* d, const void* s, size_t n) { return memcpy(d, s, n); }
void* mMemset(void* d, int v, size_t n) { return memset(d, v, n); }

const PtfxHostApi kRealtimeApi = {
    44100,       mSinf,       mCosf,          mTanf,      mTanhf,         mPowf,
    mExpf,       mSqrtf,      mLogf,          mLog10f,    mFminf,         mFmaxf,
    mFabsf,      mMemcpy,     mMemset,        hostRand,   noExtraSamples, noReadFile,
    noWriteFile, noSecondarySample, noPath,   noPath,     hostTempo,      hostBlockCounter,
    hostHistory,
};

// Copies at most n-1 chars of a fixed field that may not be terminated, skipping leading spaces.
void copyField(char* dst, size_t n, const char* src, size_t srcLen)
{
    size_t i = 0;
    while (i < srcLen && src[i] == ' ')
        i++;
    size_t o = 0;
    for (; i < srcLen && src[i] && o + 1 < n; i++)
        dst[o++] = src[i];
    dst[o] = 0;
}

} // namespace

const PtfxHostApi* PtfxModule::realtimeApi() { return &kRealtimeApi; }

uint32_t PtfxModule::tablesBytes(const PtfxHeader& header)
{
    uint32_t n = header.num_params > kMaxParams ? kMaxParams : header.num_params;
    return n * (uint32_t)(sizeof(ParamDesc) + 8 + kListTextBytes);
}

bool PtfxModule::setup(const PtfxHeader& header,
                       const char* fileName,
                       const uint8_t* code,
                       const PtfxEntryPoints& entry,
                       void* tables,
                       const PtfxClock& clock)
{
    if (header.magic != PTFX_MAGIC || !(header.flags & PTFX_FLAG_REALTIME) || !entry.init ||
        !entry.setParam || !entry.process || header.num_params > kMaxParams ||
        (header.num_params && !tables))
        return false;

    const int n = header.num_params;
    params_ = (ParamDesc*)tables;
    char* text = (char*)tables + n * sizeof(ParamDesc);

    for (int i = 0; i < n; i++)
    {
        const PtfxParamDef& def = header.params[i];
        char* label = text + i * (8 + kListTextBytes);
        char* unit = label + 8;
        copyField(label, 8, def.label, sizeof(def.label));
        unit[0] = 0;

        ParamDesc& d = params_[i];
        d.label = label;
        d.min = def.min_val;
        d.max = def.max_val;
        d.def = def.default_val;
        d.step = def.step > 0.0f ? def.step : 1.0f;
        d.unit = unit;

        if (def.display_type == PARAM_LIST)
        {
            // unit[0..1] = offset of the item strings in the payload, unit[2] = item count.
            const uint32_t offset = (uint32_t)(uint8_t)def.unit[0] | ((uint32_t)(uint8_t)def.unit[1] << 8);
            const int count = (uint8_t)def.unit[2];
            d.type = ParamType::kList;
            d.min = 0.0f;
            d.max = count > 0 ? (float)(count - 1) : 0.0f;
            size_t o = 0;
            uint32_t p = offset;
            for (int item = 0; item < count && code && p < header.code_size; item++)
            {
                if (item > 0 && o + 1 < (size_t)kListTextBytes)
                    unit[o++] = '|';
                while (p < header.code_size && code[p] && o + 1 < (size_t)kListTextBytes)
                    unit[o++] = (char)code[p++];
                while (p < header.code_size && code[p])
                    p++; // the rest of an item that didn't fit
                p++;     // its terminator
            }
            unit[o] = 0;
        }
        else
        {
            d.type = def.display_type == PARAM_INT ? ParamType::kInt : ParamType::kFloat;
            copyField(unit, 8, def.unit, sizeof(def.unit));
        }
        if (!(d.max >= d.min))
            d.max = d.min;
        d.def = dsp::clampf(d.def, d.min, d.max);
    }

    copyField(id_, sizeof(id_), fileName ? fileName : "", fileName ? strlen(fileName) : 0);
    copyField(name_, sizeof(name_), header.display_name, sizeof(header.display_name));
    if (!name_[0])
        copyField(name_, sizeof(name_), id_, sizeof(id_));

    info_.id = id_;
    info_.name = name_;
    info_.numParams = (uint8_t)n;
    info_.params = params_;
    info_.scratchBytes = header.scratch_size;
    info_.wantsHistory = (header.flags & PTFX_FLAG_HISTORY) != 0;
    info_.holdParam = -1;
    info_.throws = nullptr;

    entry_ = entry;
    clock_ = clock;
    stereo_ = (header.flags & PTFX_FLAG_STEREO) != 0;
    bypassed_ = false;
    overruns_ = 0;
    return true;
}

void PtfxModule::init(void* scratch, uint32_t scratchBytes, uint32_t seed)
{
    gRandom.seed(seed);
    bypassed_ = false;
    overruns_ = 0;
    entry_.init(scratch, scratchBytes, &kRealtimeApi);
}

void PtfxModule::setParam(uint8_t index, float value)
{
    if (index < info_.numParams)
        entry_.setParam(index, value);
}

PERFORM_HOT void PtfxModule::process(const int16_t* inL,
                                     const int16_t* inR,
                                     int16_t* outL,
                                     int16_t* outR,
                                     const ProcessContext& ctx)
{
    if (bypassed_)
    {
        memset(outL, 0, kBlock * sizeof(int16_t));
        memset(outR, 0, kBlock * sizeof(int16_t));
        return;
    }

    const int16_t* in[2] = { inL, inR };
    int16_t* out[2] = { outL, outR };
    const bool timed = clock_.cycles && !(clock_.offline && *clock_.offline);
    const uint32_t start = timed ? clock_.cycles() : 0;

    gCtx = &ctx;
    int32_t done = entry_.process(in, out, kBlock, stereo_ ? 2 : 1);
    gCtx = nullptr;

    if (done <= 0)
        memset(outL, 0, kBlock * sizeof(int16_t));
    if (!stereo_ || done <= 0)
        memcpy(outR, outL, kBlock * sizeof(int16_t));

    if (timed)
    {
        const uint32_t used = clock_.cycles() - start;
        overruns_ = used > clock_.budgetCycles ? (uint8_t)(overruns_ + 1) : 0;
        if (overruns_ >= kOverrunBlocks)
            bypassed_ = true;
    }
}

} // namespace perform

#endif
