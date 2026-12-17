#ifndef AUDIOENGINE_PERFORMENGINE_MODULES_H_
#define AUDIOENGINE_PERFORMENGINE_MODULES_H_

// The engine's five built-in modules (§4.2): Grain, Filter, Mod, Delay and Reverb. Each one is a
// perform::Module, the same interface a real-time .ptfx gets wrapped in, so the engine can't
// tell them apart. None of them allocates: buffers come from the scratch the engine carves out
// of its arena, and the objects themselves are placement-new'd into per-slot storage.

#include "PerformDsp.h"
#include "PerformEngineTypes.h"

namespace perform
{

// ---------------------------------------------------------------------------------------------
class GrainModule : public Module
{
  public:
    enum Param : uint8_t
    {
        kSize = 0,
        kDensity,
        kPitch,
        kSpray,
        kScan,
        kFeedback,
        kMix,
        kFreeze,
        kNumParams
    };
    static const ModuleInfo kInfo;

    const ModuleInfo& info() const override { return kInfo; }
    void init(void* scratch, uint32_t scratchBytes, uint32_t seed) override;
    void setParam(uint8_t index, float value) override;
    void process(const int16_t* inL, const int16_t* inR, int16_t* outL, int16_t* outR, const ProcessContext& ctx) override;

  private:
    static constexpr int kGrains = 16;
    static constexpr uint32_t kFeedbackLength = 32768; // samples, power of two
    static constexpr int kEnvSize = 512;

    struct Grain
    {
        uint32_t idx; // ring index of the current sample
        float frac;
        float ratio;
        uint32_t length;
        uint32_t age;
        float gainL, gainR;
        uint8_t fromFeedback;
    };

    void spawn(const ProcessContext& ctx, int offsetInBlock);

    float p_[kNumParams] = {};
    Grain grains_[kGrains] = {};
    uint32_t active_ = 0; // bit per grain
    float spawnAcc_ = 0.0f;
    float env_[kEnvSize] = {};
    int16_t* fb_ = nullptr;
    uint32_t fbWrite_ = 0;
    float prevMix_ = 1.0f;
    dsp::Random rnd_;
};

// ---------------------------------------------------------------------------------------------
class FilterModule : public Module
{
  public:
    enum Param : uint8_t
    {
        kType = 0,
        kCutoff,
        kResonance,
        kDrive,
        kFollow,
        kRate,
        kMix,
        kNumParams
    };
    static const ModuleInfo kInfo;

    const ModuleInfo& info() const override { return kInfo; }
    void init(void* scratch, uint32_t scratchBytes, uint32_t seed) override;
    void setParam(uint8_t index, float value) override;
    void process(const int16_t* inL, const int16_t* inR, int16_t* outL, int16_t* outR, const ProcessContext& ctx) override;

  private:
    float p_[kNumParams] = {};
    dsp::Svf svf_[2];
    float env_ = 0.0f;
    float lfoPhase_ = 0.0f;
    float prevMix_ = 1.0f;
    float prevDrive_ = 1.0f;
};

// ---------------------------------------------------------------------------------------------
class ModModule : public Module
{
  public:
    enum Param : uint8_t
    {
        kType = 0,
        kRate,
        kDepth,
        kShape,
        kColor,
        kStereo,
        kMix,
        kNumParams
    };
    enum Type : uint8_t
    {
        kChorus = 0,
        kFlange,
        kVibrato,
        kPhaser,
        kRing,
        kCrush,
        kNoise,
        kTypeCount
    };
    static const ModuleInfo kInfo;

    const ModuleInfo& info() const override { return kInfo; }
    void init(void* scratch, uint32_t scratchBytes, uint32_t seed) override;
    void setParam(uint8_t index, float value) override;
    void process(const int16_t* inL, const int16_t* inR, int16_t* outL, int16_t* outR, const ProcessContext& ctx) override;

  private:
    static constexpr uint32_t kLineLength = 2048; // per channel, power of two (46 ms)

    void processLine(const int16_t* in, int16_t* out, int ch, float lfo0, float lfo1, float mix0, float mix1);
    void processPhaser(const int16_t* in, int16_t* out, int ch, float lfo0, float lfo1, float mix0, float mix1);
    void processRing(const int16_t* in, int16_t* out, int ch, float lfo0, float mix0, float mix1);
    void processCrush(const int16_t* in, int16_t* out, int ch, float lfo0, float mix0, float mix1);
    void processNoise(const int16_t* in, int16_t* out, int ch, float lfo0, float lfo1, float mix0, float mix1);

    float p_[kNumParams] = {};
    float* line_[2] = { nullptr, nullptr };
    uint32_t write_ = 0;
    float fbState_[2] = {};
    float ap_[2][4] = {};
    float carrierRe_[2] = { 1.0f, 1.0f }, carrierIm_[2] = {};
    float crushHold_[2] = {};
    float crushCount_[2] = {};
    float env_[2] = {};
    dsp::OnePole noiseTone_[2];
    dsp::Lfo lfo_;
    float lastLfo_[2] = {};
    float prevMix_ = 0.5f;
    uint8_t lastType_ = 0xff;
    dsp::Random rnd_;
};

// ---------------------------------------------------------------------------------------------
class DelayModule : public Module
{
  public:
    enum Param : uint8_t
    {
        kTime = 0,
        kFeedback,
        kRate,
        kDepth,
        kTone,
        kSpread,
        kMix,
        kFreeze,
        kNumParams
    };
    static const ModuleInfo kInfo;
    static constexpr uint32_t kLineLength = 131072; // per channel, power of two (2.97 s)

    const ModuleInfo& info() const override { return kInfo; }
    void init(void* scratch, uint32_t scratchBytes, uint32_t seed) override;
    void setParam(uint8_t index, float value) override;
    void process(const int16_t* inL, const int16_t* inR, int16_t* outL, int16_t* outR, const ProcessContext& ctx) override;

  private:
    float p_[kNumParams] = {};
    int16_t* line_[2] = { nullptr, nullptr };
    uint32_t write_ = 0;
    float delay_ = 0.0f; // smoothed, samples
    bool primed_ = false;
    dsp::OnePole lp_[2], hp_[2];
    dsp::Lfo wow_;
    float lastWow_ = 0.0f;
    float prevMix_ = 1.0f;
    float prevIn_ = 1.0f;
    dsp::Random rnd_;
};

// ---------------------------------------------------------------------------------------------
class ReverbModule : public Module
{
  public:
    enum Param : uint8_t
    {
        kSize = 0,
        kDecay,
        kDiffuse,
        kRate,
        kDepth,
        kTone,
        kMix,
        kFreeze,
        kNumParams
    };
    static const ModuleInfo kInfo;
    static constexpr uint32_t kLineLength = 8192; // per FDN line, power of two
    static constexpr uint32_t kApLength = 1024;   // per diffuser, power of two

    const ModuleInfo& info() const override { return kInfo; }
    void init(void* scratch, uint32_t scratchBytes, uint32_t seed) override;
    void setParam(uint8_t index, float value) override;
    void process(const int16_t* inL, const int16_t* inR, int16_t* outL, int16_t* outR, const ProcessContext& ctx) override;

  private:
    void updateCoefficients(const ProcessContext& ctx);

    float p_[kNumParams] = {};
    bool dirty_ = true;
    float* line_[4] = {};
    float* ap_[4] = {};
    uint32_t write_ = 0;
    uint32_t apWrite_ = 0;
    float len_[4] = {};
    float lenTarget_[4] = {};
    float gain_[4] = {};
    float apGain_ = 0.5f;
    dsp::OnePole damp_[4];
    float lfoPhase_ = 0.0f;
    float lastMod_[4] = {};
    float prevMix_ = 1.0f;
    float prevIn_ = 1.0f;
};

// ---------------------------------------------------------------------------------------------
// Registry of built-ins, in picker order. The id is what projects store.
int builtinCount();
const ModuleInfo& builtinInfo(int index);
int findBuiltin(const char* id); // -1 if not a built-in
Module* createBuiltin(int index, void* storage);

template <typename A, typename B> constexpr size_t maxSize() { return sizeof(A) > sizeof(B) ? sizeof(A) : sizeof(B); }
constexpr size_t kBuiltinStorageBytes =
    maxSize<GrainModule, FilterModule>() > maxSize<ModModule, DelayModule>()
        ? (maxSize<GrainModule, FilterModule>() > sizeof(ReverbModule) ? maxSize<GrainModule, FilterModule>() : sizeof(ReverbModule))
        : (maxSize<ModModule, DelayModule>() > sizeof(ReverbModule) ? maxSize<ModModule, DelayModule>() : sizeof(ReverbModule));

} // namespace perform

#endif
