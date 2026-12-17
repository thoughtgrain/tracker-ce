#ifndef AUDIOENGINE_PERFORMENGINE_ENGINE_H_
#define AUDIOENGINE_PERFORMENGINE_ENGINE_H_

// The perform engine (docs/design/perform-moves-plan.md §3.2, §4): four slots of modules fed by
// two send buses, with movers (tempo-synced LFOs), throws and Hold/Mute per slot.
//
// Threading: process() and the live setters run in the audio interrupt. configure() and reset()
// run in the main loop. The main loop only ever runs while the interrupt isn't executing (one
// core), so configure() raises `configuring_` first; any block that lands mid-configure renders
// silence, and the next one fades back in.
//
// Memory: the engine owns no audio buffers. attachArena() hands it one block (on the Tracker,
// the short delay's 1.5 MB, which is idle while the engine is on) and configure() carves the
// shared bus histories and each slot's scratch from it, in slot order. A slot that doesn't fit
// is left empty and reports kNoMemory.

#include "PerformModules.h"

namespace perform
{

class PerformEngine;

// Builds a module that isn't a built-in (a real-time .ptfx). Placement-new into `storage`, which
// is kBuiltinStorageBytes long. Return nullptr when the name can't be resolved.
using ModuleResolver = Module* (*)(const char* name, void* storage, size_t storageBytes, int slot, PerformEngine& engine, void* user);

enum class SlotStatus : uint8_t
{
    kEmpty = 0,
    kOk,
    kNoMemory,
    kMissing, // a saved module name that couldn't be found (a .ptfx no longer on the card)
};

class PerformEngine
{
  public:
    static constexpr uint32_t kSharedHistoryLength = 262144; // per bus, samples (5.9 s)
    static constexpr uint32_t kPrivateHistoryLength = 131072; // A+B or Chain slots (2.97 s)
    static constexpr float kSampleRate = 44100.0f;

    // -- main loop ---------------------------------------------------------------------------
    void attachArena(void* memory, uint32_t bytes);
    void setResolver(ModuleResolver resolver, void* user);
    EngineSettings& settings() { return settings_; }
    const EngineSettings& settings() const { return settings_; }

    void loadDefaults();                 // the starter chain, engine off
    void setSlotModule(int slot, const char* id); // resets that slot's params and throws to the module's
    bool configure(uint32_t seed = 1);   // rebuilds every slot; false if any slot didn't fit
    bool validateSettings() const;       // magic, version, ranges, after loading a sidecar
    SlotStatus slotStatus(int slot) const { return status_[slot]; }
    const ModuleInfo* slotInfo(int slot) const { return modules_[slot] ? &modules_[slot]->info() : nullptr; }
    uint32_t arenaUsed() const { return arenaUsed_; }
    uint32_t arenaSize() const { return arenaBytes_; }
    // Only valid inside configure(), for a resolver that needs memory for plugin code.
    void* arenaAlloc(uint32_t bytes, uint32_t align = 32);

    // -- either context (single word writes) --------------------------------------------------
    bool enabled() const { return settings_.enabled != 0; }
    void setTempo(float bpm) { tempo_ = bpm > 10.0f ? bpm : 10.0f; }
    void setParam(int slot, int index, float value);
    void throwOn(int slot, int throwIndex);
    void throwOff(int slot);
    int activeThrow(int slot) const { return throwIndex_[slot]; }
    void setHold(int slot, bool on) { settings_.slots[slot].hold = on ? 1 : 0; }
    void setMute(int slot, bool on) { settings_.slots[slot].mute = on ? 1 : 0; }
    void resetMovers(); // transport start: every mover restarts on the downbeat

    // -- automation (Perform moves replay) ------------------------------------------------------
    // Replayed values override the saved ones without changing them, so stopping playback snaps
    // back to what the user set. Touching a control live takes it over: its automation is
    // dropped and replay leaves it alone until it's been still for about a second.
    void setAutomation(int slot, int index, float value);
    void clearAutomation();
    void touch(int slot, int index);
    bool isTouched(int slot, int index) const;

    // -- meters (written by the interrupt, read by the UI) ------------------------------------
    float slotLevel(int slot) const { return slotLevel_[slot]; }
    float outputLevel() const { return outLevel_; }
    float moverValue(int mover) const { return moverValue_[mover]; }
    // The value the slot's module is running with right now, after movers and throws.
    float liveParam(int slot, int index) const { return lastSent_[slot][index]; }

    // -- audio interrupt ---------------------------------------------------------------------
    void process(const int16_t* busA, const int16_t* busB, int16_t* outL, int16_t* outR);

    static float clampParam(const ParamDesc& d, float v);

  private:
    struct Ring
    {
        int16_t* data = nullptr;
        uint32_t length = 0;
        uint32_t writePos = 0;
        bool frozen = false;
        bool freezeRequest = false;

        void write(const int16_t* in);
    };

    void destroyModules();
    void resolveParams(int slot);
    void runMovers();
    void* allocate(uint32_t bytes, uint32_t align);

    EngineSettings settings_ = {};

    uint8_t* arena_ = nullptr;
    uint32_t arenaBytes_ = 0;
    uint32_t arenaUsed_ = 0;
    bool allocating_ = false;

    ModuleResolver resolver_ = nullptr;
    void* resolverUser_ = nullptr;

    alignas(8) uint8_t storage_[kSlots][kBuiltinStorageBytes];
    Module* modules_[kSlots] = {};
    SlotStatus status_[kSlots] = {};
    Ring shared_[2];         // bus A, bus B
    Ring private_[kSlots];   // A+B and Chain inputs, only for modules that want history
    float lastSent_[kSlots][kMaxParams] = {};
    bool pendingDefaults_[kSlots] = {};
    float automation_[kSlots][kMaxParams] = {};
    uint16_t automated_[kSlots] = {};           // bit per parameter
    uint32_t touchedUntil_[kSlots][kMaxParams] = {}; // block counter

    volatile bool configuring_ = true;
    float fade_ = 0.0f;
    float tempo_ = 120.0f;
    uint32_t blockCounter_ = 0;
    uint32_t transportBlocks_ = 0; // since the transport started or the engine was rebuilt

    int8_t throwIndex_[kSlots] = { -1, -1, -1, -1 };
    int8_t throwLast_[kSlots] = { -1, -1, -1, -1 };
    float throwBlend_[kSlots] = {};

    dsp::Lfo movers_[kMovers];
    float moverValue_[kMovers] = {};
    dsp::Random rnd_;

    float slotLevel_[kSlots] = {};
    float outLevel_ = 0.0f;

    int16_t slotOut_[kSlots][2][kBlock];
    int16_t mixAB_[kBlock];
    int16_t mono_[kBlock];
    int32_t accL_[kBlock]; // members, not locals: the audio interrupt's stack is small
    int32_t accR_[kBlock];
};

} // namespace perform

#endif
