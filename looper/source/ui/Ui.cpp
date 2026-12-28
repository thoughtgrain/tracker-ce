#include "Ui.h"

#include <cmath>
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
    memset(steps, 0, sizeof(steps));
}

void Ui::setStep(int t, int step, int lane, int word)
{
    if (steps[t][step][lane] == word)
        return;
    steps[t][step][lane] = (uint16_t)word;
    engine->post(Engine::kSetStep, (uint8_t)t, step * kLanes + lane, word);
}

void Ui::pull()
{
    for (int t = 0; t < kTracks; t++)
    {
        for (int p = 0; p < kParamCount; p++)
            params[t][p] = engine->param(t, (Param)p);
        for (int m = 0; m < kModSlots; m++)
        {
            for (int p = 0; p < kParamCount; p++)
                mods[t][m][p] = engine->mod(t, m, (Param)p);
        }
        for (int n = 0; n < kSteps * kLanes; n++)
            steps[t][n / kLanes][n % kLanes] = engine->step(t, n / kLanes, n % kLanes);
    }
}

void Ui::setParam(int t, Param id, int value)
{
    const int max = kParams[id].max;
    value = value < 0 ? 0 : (value > max ? max : value);
    if (id == kGrainCount)
    {
        // The loops share one pool of grains: a loop can have what the others haven't taken.
        int others = 0;
        for (int o = 0; o < kTracks; o++)
            others += o == t ? 0 : params[o][kGrainCount];
        if (value > kGrainPool - others)
        {
            value = kGrainPool - others;
            say("The other loops have the rest: lower theirs first");
        }
        value = value < 1 ? 1 : value;
    }
    if (params[t][id] == value)
        return;
    params[t][id] = (uint8_t)value;
    engine->post(Engine::kSetParam, (uint8_t)t, id, value);
}

int Ui::modLinks(int t) const
{
    int count = 0;
    for (int m = 0; m < kModSlots; m++)
    {
        for (int p = 0; p < kParamCount; p++)
            count += mods[t][m][p] != 0 ? 1 : 0;
    }
    return count;
}

void Ui::setMod(int t, int slot, Param id, int depth)
{
    depth = depth < -100 ? -100 : (depth > 100 ? 100 : depth);
    if (mods[t][slot][id] == depth)
        return;
    if (mods[t][slot][id] == 0 && modLinks(t) >= kModLinks)
    {
        say("A loop's modulators reach 24 knobs: free one first");
        return;
    }
    mods[t][slot][id] = (int8_t)depth;
    engine->post(Engine::kSetMod, (uint8_t)t, slot * kParamCount + id, depth);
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

void Ui::solo()
{
    const int count = trackCount();
    bool alone = !engine->track(track).muted.load();
    for (int t = 0; t < count && alone; t++)
        alone = t == track || engine->track(t).muted.load();
    for (int t = 0; t < count; t++)
    {
        const bool want = alone ? false : t != track;
        if (engine->track(t).muted.load() != want)
            engine->post(Engine::kMute, (uint8_t)t);
    }
    char text[48];
    if (alone)
        snprintf(text, sizeof(text), "All loops back");
    else
        snprintf(text, sizeof(text), "Loop %d on its own", track + 1);
    say(text);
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
    static const char* const kTimes[] = {
        "1/16", "1/8", "3/16", "1/4", "3/8", "1/2", "3/4", "1 bar"
    };
    switch (modBase(id))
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
        case kTapeDirection:
        {
            static const char* const kWays[] = { "Fwd", "Rev", "Pong", "Rnd" };
            snprintf(out, size, "%s", kWays[value & 3]);
            break;
        }
        case kRecordFrom:
        {
            static const char* const kFrom[] = { "Input", "Loops", "Both" };
            snprintf(out, size, "%s", kFrom[value % 3]);
            break;
        }
        case kTapeLive:
        {
            static const char* const kSources[] = { "Loop", "Input", "Loops", "Both" };
            snprintf(out, size, "%s", kSources[value & 3]);
            break;
        }
        case kTapeSlice: snprintf(out, size, "%s", kSlices[value % 6]); break;
        case kGrainPitch:
        case kFilterPitch: snprintf(out, size, "%+d st", value - 24); break;
        case kGrainContour:
        case kFilterSlope:
        case kFilterTilt: snprintf(out, size, "%+d", value - 50); break;
        case kFilterScale:
        {
            static const char* const kScales[] = { "Harm",  "Fifths", "Major",
                                                   "Minor", "Penta",  "Whole" };
            snprintf(out, size, "%s", kScales[value % 6]);
            break;
        }
        case kFilterMode: snprintf(out, size, "%s", kModes[value % 3]); break;
        case kFx1Type:
        case kFx2Type: snprintf(out, size, "%s", kFxNames[value % kFxKindCount]); break;
        case kTremRate:
        {
            static const char* const kRates[] = { "1 bar", "1/2", "1/4", "1/8", "1/16", "1/32" };
            snprintf(out, size, "%s", kRates[value % 6]);
            break;
        }
        case kChorusModel:
        {
            static const char* const kModels[] = { "Chorus", "Ensemble", "Flanger", "Cross" };
            snprintf(out, size, "%s", kModels[value & 3]);
            break;
        }
        case kChorusFeedback: snprintf(out, size, "%+d", (value - 50) * 2); break;
        case kTremShape:
        {
            static const char* const kShapes[] = { "Sine", "Gate", "Pluck", "Swell" };
            snprintf(out, size, "%s", kShapes[value & 3]);
            break;
        }
        case kEchoTime: snprintf(out, size, "%s", kTimes[value & 7]); break;
        case kMotionShape:
        {
            static const char* const kAll[] = { "Sine",   "Tri",  "Steps", "Drift",
                                                "Square", "Ramp", "Follow" };
            snprintf(out, size, "%s", kAll[value % 7]);
            break;
        }
        case kMotionSync:
        {
            static const char* const kSyncs[] = { "Free", "1 bar", "1/2", "1/4", "1/8", "1/16" };
            snprintf(out, size, "%s", kSyncs[value % 6]);
            break;
        }
        case kMotionSource:
        {
            static const char* const kSources[] = { "Itself", "Loop 1", "Loop 2", "Loop 3",
                                                    "Loop 4", "Input",  "Tape",   "Mix" };
            snprintf(out, size, "%s", kSources[value & 7]);
            break;
        }
        case kMotionTarget:
        case kMotionTarget2:
            snprintf(out,
                     size,
                     "%s",
                     value <= 0 || value >= kMotionTargetCount ? "Off" : kMotionTargetNames[value]);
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

void chainActivity(const uint8_t* p, bool active[6])
{
    active[0] = p[kTapeSpeed] != kParams[kTapeSpeed].def || p[kTapeSlice] != 0 ||
                p[kTapeWow] != 0 || p[kTapeDirection] != kDirForward;
    // Only what's in one of the loop's two slots can be doing anything.
    const auto in = [p](uint8_t kind) { return p[kFx1Type] == kind || p[kFx2Type] == kind; };
    active[1] = p[kGrainMix] != 0;
    active[2] = p[kFilterCutoff] != 100 || p[kFilterReso] != 0 || p[kFilterMode] != 0 ||
                p[kFilterRing] != 0 || p[kFilterSlope] != 50;
    active[3] = p[kColorDrive] != 0 || p[kColorCrush] != 0 || p[kColorTilt] != 50 ||
                p[kColorCompress] != 0 || p[kColorNoise] != 0;
    active[1] = active[1] && in(kFxGrain);
    active[2] = (in(kFxFilter) && (p[kFilterCutoff] != 100 || p[kFilterReso] != 0 ||
                                   p[kFilterMode] != 0 || p[kFilterSlope] != 50)) ||
                (in(kFxRing) && p[kFilterRing] != 0);
    active[3] =
      (in(kFxColor) && (p[kColorDrive] != 0 || p[kColorTilt] != 50 || p[kColorCompress] != 0)) ||
      (in(kFxLofi) && (p[kColorCrush] != 0 || p[kColorNoise] != 0)) ||
      (in(kFxTrem) && p[kTremDepth] != 0) || (in(kFxChorus) && p[kChorusMix] != 0) ||
      (in(kFxFold) && (p[kFoldAmount] != 0 || p[kFoldBias] != 0));
    active[4] = p[kEchoMix] != 0;
    active[5] = false; // the modulators' links aren't knobs: Ui::modLinks() knows
}

void formatStep(int lane, int word, char* out, int size)
{
    out[0] = 0;
    word = lockOf(word); // (how often it fires is the page's to show)
    if (word == 0)
        return;
    if (lane == kLaneNote)
    {
        snprintf(out, size, "%+d", noteOf((uint16_t)word));
        return;
    }
    const int type = word >> 8, value = word & 0xFF;
    if (type <= kFxNone || type >= kFxCount)
        return;
    if (type == kFxReverse)
        snprintf(out, size, "%s", kStepFx[type].brief);
    else if (type == kFxRec)
        snprintf(out, size, value == 2 ? "Rec" : "Rec 1");
    else if (type == kFxRepeat)
        snprintf(out,
                 size,
                 "%s 1/%d",
                 kStepFx[type].brief,
                 1 << (value < 1 ? 1 : (value > 4 ? 4 : value)));
    else
        snprintf(out, size, "%s %d", kStepFx[type].brief, value);
}

void formatGlobal(Global id, int value, char* out, int size)
{
    switch (id)
    {
        case kTempo: snprintf(out, size, "%d", value); break;
        case kSharedEchoTime:
        {
            static const char* const kTimes[] = { "1/16", "1/8", "3/16", "1/4",
                                                  "3/8",  "1/2", "3/4",  "1 bar" };
            snprintf(out, size, "%s", kTimes[value & 7]);
            break;
        }
        case kMidiChannel:
            if (value == 0)
                snprintf(out, size, "Any");
            else
                snprintf(out, size, "%d", value);
            break;
        case kMidiClockOut:
        case kMidiTransportIn:
        case kMidiNotesIn:
        case kMetronome:
        case kMonitor: snprintf(out, size, "%s", value ? "On" : "Off"); break;
        case kLaneStyle:
            snprintf(out, size, "%s", value == 2 ? "Line" : (value ? "Wave" : "Bars"));
            break;
        case kInputSource: snprintf(out, size, "%s", value ? "Radio" : "Line in"); break;
        case kRadioFreq: snprintf(out, size, "%d.%02d", value / 100, value % 100); break;
        case kRadioRegion:
        {
            static const char* const kRegions[] = { "Europe", "Americas", "Australia", "Japan" };
            snprintf(out, size, "%s", kRegions[value & 3]);
            break;
        }
        case kModType:
        {
            static const char* const kTypes[] = { "Chorus", "Flange", "Vibrato", "Phaser",
                                                  "Ring",   "Crush",  "Noise",   "Clouds" };
            snprintf(out, size, "%s", kTypes[value < 0 || value > kModClouds ? 0 : value]);
            break;
        }
        case kModShape:
        {
            static const char* const kShapes[] = { "Sine",   "Tri",   "Ramp", "Saw",
                                                   "Square", "Steps", "Drift" };
            snprintf(out, size, "%s", kShapes[value < 0 || value > 6 ? 0 : value]);
            break;
        }
        case kModRate:
        {
            // The module's own curve, 0.05 Hz to 12 Hz, in hundredths so no float is printed.
            const int hundredths = (int)(5.0f * powf(240.0f, (float)value * 0.01f) + 0.5f);
            snprintf(out, size, "%d.%02d Hz", hundredths / 100, hundredths % 100);
            break;
        }
        case kCloudFreeze: snprintf(out, size, "%s", value ? "Frozen" : "Off"); break;
        case kPedalCc:
            if (value == 0)
                snprintf(out, size, "Off");
            else
                snprintf(out, size, "CC %d", value);
            break;
        case kRecThreshold:
            if (value == 0)
                snprintf(out, size, "Off");
            else
                snprintf(out, size, "%d dB", -54 + value * 6);
            break;
        case kCloudPitch: snprintf(out, size, "%+d", value - 24); break;
        case kCloudDensity:
            // The middle is silence: to its left grains come evenly, to its right at random.
            if (value > 47 && value < 53)
                snprintf(out, size, "none");
            else
                snprintf(out,
                         size,
                         value < 50 ? "even %d" : "rnd %d",
                         value < 50 ? (47 - value) * 2 + 6 : (value - 53) * 2 + 6);
            break;
        case kLatency: snprintf(out, size, "%d.%d ms", value * 10 / 441, (value * 100 / 441) % 10); break;
        default: snprintf(out, size, "%d", value); break;
    }
}

} // namespace looper
