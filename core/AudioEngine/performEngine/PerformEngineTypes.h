#ifndef AUDIOENGINE_PERFORMENGINE_TYPES_H_
#define AUDIOENGINE_PERFORMENGINE_TYPES_H_

// Shared types for the perform engine (docs/design/perform-moves-plan.md §3.2, §4).
// Nothing here knows about the audio graph, the UI or the file system, so the engine and its
// modules build on the host for tests (tests/perform-engine) as well as for the firmware.

#include <stddef.h>
#include <stdint.h>

#if defined(__arm__)
#include "config.h"
// Hot loops go in ITCM on IMX; on MK66 AUDIO_CORE_RAM lands in flash, which is fine there.
#define PERFORM_HOT AUDIO_CORE_RAM
#else
#define PERFORM_HOT
#endif

namespace perform
{

constexpr int kBlock = 128;     // AUDIO_BLOCK_SAMPLES
constexpr int kSlots = 4;       // matches the four pad rows
constexpr int kMaxParams = 12;  // matches PtfxHeader::params, so a .ptfx module fits a slot
constexpr int kPageParams = 7;  // bars per page after the host's own Input bar
constexpr int kThrows = 10;     // throw pads per row; the other two are Hold and Mute
constexpr int kMovers = 4;
constexpr int kSources = 12;    // 8 sample tracks, 3 synth parts, line in
constexpr int kModuleNameLength = 32;

enum class ParamType : uint8_t
{
    kFloat = 'f',
    kInt = 'd',
    kList = 'l',
};

struct ParamDesc
{
    const char* label; // up to 7 characters, like PtfxParamDef::label
    float min;
    float max;
    float def;
    float step;        // encoder step
    const char* unit;  // for kList: '|' separated item names
    ParamType type;
};

// A preset a throw pad pushes the module towards while held. mask bit n = params[n] is set.
struct ThrowPreset
{
    const char* name;
    uint16_t mask;
    float values[kMaxParams];
};

// What the host has written to a slot's input history: the shared bus ring for inputs A and B,
// or the slot's own ring for A + B and Chain. Grain (and plugins that ask for it) read from here
// instead of keeping a buffer of their own (§4.5).
struct HistoryRing
{
    const int16_t* data = nullptr;
    uint32_t length = 0;   // samples, a power of two
    uint32_t writePos = 0; // index the next sample will be written to
    bool frozen = false;
};

struct ProcessContext
{
    const HistoryRing* history; // nullptr unless the module's info asks for history
    float sampleRate;
    float tempoBpm;
    uint32_t blockCounter; // blocks since the transport started (or the engine was rebuilt)
    // A module may freeze its input history (Grain's Freeze). For the shared bus rings this
    // freezes them for every slot reading that bus, which is the documented trade (§4.6).
    bool* requestFreeze;
};

struct ModuleInfo
{
    const char* id;    // stored in projects; never change a built-in's id
    const char* name;  // shown in the strip and the picker
    uint8_t numParams; // up to kMaxParams
    const ParamDesc* params;
    uint32_t scratchBytes; // carved from the engine arena
    bool wantsHistory;
    int8_t holdParam;          // the parameter Hold pushes to its max (Freeze), or -1
    const ThrowPreset* throws; // kThrows entries, or nullptr
};

// The one interface between the engine and a module. Built-ins implement it directly; a
// real-time .ptfx is wrapped by an adapter that calls its init/set_param/process_block (§4.7).
class Module
{
  public:
    virtual ~Module() {}
    virtual const ModuleInfo& info() const = 0;
    // scratch is zeroed by the host before init.
    virtual void init(void* scratch, uint32_t scratchBytes, uint32_t seed) = 0;
    virtual void setParam(uint8_t index, float value) = 0;
    // Mono or stereo input (inL == inR for a bus input), stereo output. Never allocates.
    virtual void process(const int16_t* inL,
                         const int16_t* inR,
                         int16_t* outL,
                         int16_t* outR,
                         const ProcessContext& ctx) = 0;
};

// ----------------------------------------------------------------------------------------------
// Settings: everything about the engine a project saves (the engine sidecar, §4.4).
// Fixed layout with a version, read and written whole. Append only.
// ----------------------------------------------------------------------------------------------
enum SlotInput : uint8_t
{
    kInputBusA = 0,
    kInputBusB,
    kInputBusAB,
    kInputChain,
    kInputCount
};

enum MoverShape : uint8_t
{
    kMoverSine = 0,
    kMoverTriangle,
    kMoverRampUp,
    kMoverRampDown,
    kMoverSquare,
    kMoverRandomStep,
    kMoverRandomSmooth,
    kMoverShapeCount
};

constexpr int kMoverDivisions = 10; // 4 bars, 2 bars, 1 bar, 1/2, 1/4, 1/8, 1/16, 1/4T, 1/8T, 1/16T

struct SlotSettings
{
    char module[kModuleNameLength]; // built-in id, or a .ptfx file name in /Effects/Engine
    uint8_t input;
    uint8_t mute;
    uint8_t hold;
    uint8_t reserved0;
    float params[kMaxParams];
    uint8_t moverIdx[kMaxParams];  // 0 = none, 1..kMovers
    int8_t moverDepth[kMaxParams]; // -100..100 % of the parameter's range
    uint16_t throwMask[kThrows];
    float throwValues[kThrows][kMaxParams];
};

struct MoverSettings
{
    uint8_t shape;
    uint8_t division;
    uint8_t reserved[2];
};

constexpr uint32_t kSettingsMagic = 0x45545250; // "PRTE"
constexpr uint16_t kSettingsVersion = 1;

struct EngineSettings
{
    uint32_t magic;
    uint16_t version;
    uint8_t enabled;
    uint8_t reserved0;
    float outLevel; // 0..1.5
    uint8_t sendA[kSources]; // 0..100
    uint8_t sendB[kSources];
    MoverSettings movers[kMovers];
    SlotSettings slots[kSlots];
};

static_assert(sizeof(SlotSettings) == 32 + 4 + 48 + 12 + 12 + 20 + 480, "SlotSettings layout");
static_assert(sizeof(EngineSettings) == 12 + 24 + 16 + 4 * sizeof(SlotSettings), "EngineSettings layout");

} // namespace perform

#endif
