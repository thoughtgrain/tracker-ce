#include "Ui.h"

#include <cstdio>
#include <cstring>

namespace looper
{
void Ui::reset()
{
    for (int t = 0; t < kTracks; t++)
    {
        for (int p = 0; p < kParamCount; p++)
            params[t][p] = kParams[p].def;
    }
    for (int g = 0; g < kGlobalCount; g++)
        globals[g] = kGlobals[g].def;
}

void Ui::setParam(int t, Param id, int value)
{
    const int max = kParams[id].max;
    value = value < 0 ? 0 : (value > max ? max : value);
    if (params[t][id] == value)
        return;
    params[t][id] = (uint8_t)value;
    engine->post(Engine::kSetParam, (uint8_t)t, id, value);
}

void Ui::setGlobal(Global id, int value)
{
    const GlobalInfo& info = kGlobals[id];
    value = value < info.min ? info.min : (value > info.max ? info.max : value);
    if (globals[id] == value)
        return;
    globals[id] = (int16_t)value;
    engine->post(Engine::kSetGlobal, 0, id, value);
}

void Ui::say(const char* text)
{
    strncpy(hint, text, sizeof(hint) - 1);
    hint[sizeof(hint) - 1] = 0;
    hintUntilMs = nowMs + 1500;
}

void formatParam(Param id, int value, char* out, int size)
{
    static const char* const kSlices[] = { "Off", "1/2", "1/4", "1/8", "1/16", "1/32" };
    static const char* const kModes[] = { "LP", "BP", "HP" };
    static const char* const kTimes[] = { "1/16", "1/8", "3/16", "1/4", "3/8", "1/2", "3/4", "1 bar" };
    static const char* const kShapes[] = { "Sine", "Tri", "Steps", "Drift" };
    switch (id)
    {
        case kTapeSpeed: {
            // 0..160 is -2.000..+2.000 in steps of 0.025: print without floats.
            const int thousandths = (value - 80) * 25;
            const int whole = (thousandths < 0 ? -thousandths : thousandths) / 1000;
            const int rest = ((thousandths < 0 ? -thousandths : thousandths) % 1000) / 10;
            if (thousandths == 0)
                snprintf(out, size, "Stop");
            else
                snprintf(out, size, "%sx%d.%02d", thousandths < 0 ? "-" : "", whole, rest);
            break;
        }
        case kTapeSlice: snprintf(out, size, "%s", kSlices[value % 6]); break;
        case kGrainPitch: snprintf(out, size, "%+d st", value - 24); break;
        case kFilterMode: snprintf(out, size, "%s", kModes[value % 3]); break;
        case kEchoTime: snprintf(out, size, "%s", kTimes[value & 7]); break;
        case kMotionShape: snprintf(out, size, "%s", kShapes[value & 3]); break;
        case kMotionTarget:
            if (value <= 0 || value >= kMotionTargetCount)
                snprintf(out, size, "Off");
            else
                snprintf(out, size, "%s", kParams[kMotionTargets[value]].name);
            break;
        case kPan:
        case kColorTilt:
            if (value == 50)
                snprintf(out, size, id == kPan ? "C" : "Flat");
            else if (id == kPan)
                snprintf(out, size, "%c%d", value < 50 ? 'L' : 'R', value < 50 ? 50 - value : value - 50);
            else
                snprintf(out, size, "%+d", value - 50);
            break;
        default: snprintf(out, size, "%d", value); break;
    }
}

void formatGlobal(Global id, int value, char* out, int size)
{
    switch (id)
    {
        case kTempo: snprintf(out, size, "%d", value); break;
        case kMetronome:
        case kMonitor: snprintf(out, size, "%s", value ? "On" : "Off"); break;
        case kLatency: snprintf(out, size, "%d.%d ms", value * 10 / 441, (value * 100 / 441) % 10); break;
        default: snprintf(out, size, "%d", value); break;
    }
}

} // namespace looper
