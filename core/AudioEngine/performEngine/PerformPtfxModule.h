#ifndef AUDIOENGINE_PERFORMENGINE_PTFX_MODULE_H_
#define AUDIOENGINE_PERFORMENGINE_PTFX_MODULE_H_

// A real-time .ptfx (PTFX_FLAG_REALTIME) as an engine module. The engine only sees the Module
// interface; this adapter turns the plugin's header into a ModuleInfo, hands it scratch from the
// arena and calls its three entry points.
//
// Loading the code is someone else's job (PerformPtfx.cpp on the device, the host test with
// native functions), so this file has no file or platform calls and runs on the host.
//
// A plugin runs in the audio interrupt and could be slow. The adapter times every block when a
// cycle counter is given; a plugin that goes over its budget for kOverrunBlocks blocks in a row
// is bypassed (silent) until the slot is rebuilt, so one bad effect can't glitch everything else.

#include "../../effector/tracker_plugin.h"
#include "PerformEngineTypes.h"

#include <stddef.h>
#include <stdint.h>

namespace perform
{

struct PtfxEntryPoints
{
    PtfxInitFunc init = nullptr;
    PtfxSetParamFunc setParam = nullptr;
    PtfxProcessBlockFunc process = nullptr;
};

// Cycle counter for the budget; null in tests. While *offline is true (an export renders
// faster or slower than real time) nothing is timed, so a render never bypasses a slot.
struct PtfxClock
{
    uint32_t (*cycles)() = nullptr;
    uint32_t budgetCycles = 0;
    const bool* offline = nullptr;
};

class PtfxModule final : public Module
{
  public:
    static constexpr int kOverrunBlocks = 8;
    static constexpr int kListTextBytes = 96; // '|' joined list items, per list parameter

    // `code` is the loaded payload (list item strings are read from it). `tables` is memory for
    // the parameter descriptions that lives as long as the module: tablesBytes(header) bytes.
    static uint32_t tablesBytes(const PtfxHeader& header);
    bool setup(const PtfxHeader& header,
               const char* fileName,
               const uint8_t* code,
               const PtfxEntryPoints& entry,
               void* tables,
               const PtfxClock& clock);

    const ModuleInfo& info() const override { return info_; }
    void init(void* scratch, uint32_t scratchBytes, uint32_t seed) override;
    void setParam(uint8_t index, float value) override;
    void process(const int16_t* inL,
                 const int16_t* inR,
                 int16_t* outL,
                 int16_t* outR,
                 const ProcessContext& ctx) override;

    bool bypassed() const { return bypassed_; }

    // The host API a real-time plugin gets: math, memory, tempo and history; file calls fail.
    static const PtfxHostApi* realtimeApi();

  private:
    ModuleInfo info_ {};
    ParamDesc* params_ = nullptr;
    char id_[kModuleNameLength] {}; // the file name, what the project stores
    char name_[32] {};             // the header's display name
    PtfxEntryPoints entry_;
    PtfxClock clock_;
    bool stereo_ = false;
    volatile bool bypassed_ = false;
    uint8_t overruns_ = 0;
};

} // namespace perform

#endif
