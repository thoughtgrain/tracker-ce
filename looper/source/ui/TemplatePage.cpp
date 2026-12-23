#include "TemplatePage.h"

#include "FxPresets.h"
#include "Pages.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr int kBodyTop = 32;

// One loop of a template: its two effects and the preset each starts on, what the track
// plays while it has no loop (the Tape page's Source), and its sends.
struct LoopSetup
{
    uint8_t fx1, preset1, fx2, preset2;
    uint8_t source; // 0 loop, 1 input, 2 the other loops, 3 both
    uint8_t echo, space, wow;
};

struct Template
{
    const char* name;
    const char* about[2];
    LoopSetup loop[kTracks];
};

constexpr LoopSetup kPlain = { kFxFilter, 0, kFxGrain, 0, 0, 0, 0, 0 };

constexpr Template kTemplates[] = {
    { "Four loops",
      { "Four clean loops, a filter and grains ready on each.", "Where a new project starts." },
      { kPlain, kPlain, kPlain, kPlain } },
    { "Dub station",
      { "Warm filter into tape drive on every loop, each with a",
        "little of the shared echo and room." },
      { { kFxFilter, 1, kFxColor, 5, 0, 25, 15, 0 },
        { kFxFilter, 1, kFxColor, 5, 0, 35, 15, 0 },
        { kFxFilter, 2, kFxColor, 1, 0, 45, 25, 0 },
        { kFxFilter, 5, kFxColor, 1, 0, 55, 35, 0 } } },
    { "Radio cloud",
      { "Loop 4 plays the input through a grain cloud: tune a radio",
        "into it, and catch phrases on loops 1 to 3." },
      { kPlain, kPlain, kPlain, { kFxGrain, 2, kFxFilter, 1, 1, 20, 50, 0 } } },
    { "Grain bus",
      { "Loops 1 to 3 feed loop 4, which is grains and resonators.",
        "Turn a loop's Level down to hear it only through 4." },
      { { kFxFilter, 0, kFxColor, 0, 0, 0, 0, 0 },
        { kFxFilter, 0, kFxColor, 0, 0, 0, 0, 0 },
        { kFxFilter, 0, kFxColor, 0, 0, 0, 0, 0 },
        { kFxGrain, 2, kFxRing, 1, 2, 15, 45, 0 } } },
    { "Worn tape",
      { "Dust, hiss and tape drive on every loop, and a wobble", "that's different on each." },
      { { kFxLofi, 2, kFxColor, 5, 0, 0, 10, 15 },
        { kFxLofi, 3, kFxColor, 5, 0, 0, 10, 25 },
        { kFxLofi, 4, kFxColor, 1, 0, 10, 20, 35 },
        { kFxLofi, 7, kFxColor, 1, 0, 20, 30, 20 } } },
    { "Drones",
      { "Each loop rings a chord of its own and swells with the", "bar. Feed them anything." },
      { { kFxRing, 3, kFxTrem, 4, 0, 10, 40, 0 },
        { kFxRing, 1, kFxTrem, 4, 0, 10, 40, 0 },
        { kFxRing, 2, kFxTrem, 5, 0, 20, 50, 0 },
        { kFxRing, 4, kFxFilter, 1, 0, 30, 60, 0 } } },
    { "Chopper",
      { "Gates and plucks at four speeds into a peaking filter:", "rhythm out of anything held." },
      { { kFxTrem, 2, kFxFilter, 7, 0, 0, 10, 0 },
        { kFxTrem, 3, kFxFilter, 1, 0, 20, 10, 0 },
        { kFxTrem, 6, kFxFilter, 5, 0, 30, 20, 0 },
        { kFxTrem, 1, kFxGrain, 5, 0, 20, 30, 0 } } },
};
constexpr int kTemplateCount = (int)(sizeof(kTemplates) / sizeof(kTemplates[0]));

void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}

void applyFx(Ui& ui, int track, Param slot, uint8_t kind, uint8_t preset)
{
    ui.setParam(track, slot, kind);
    if (kind == kFxOff)
        return;
    for (const auto& one : kFxPresetTable[kind][preset % kFxPresets].set)
    {
        if (one.param == kEnd)
            break;
        if (ChainPage::fxOwns(kind, one.param))
            ui.setParam(track, (Param)one.param, one.value);
    }
}
} // namespace

void TemplatePage::apply(Ui& ui)
{
    const Template& chosen = kTemplates[chosen_];
    for (int t = 0; t < kTracks; t++)
    {
        const LoopSetup& loop = chosen.loop[t];
        // Every knob back to where it starts, but for the loop points and the fader: those
        // belong to the audio that's there, not to the setup.
        for (int p = 0; p < kParamCount; p++)
        {
            if (p == kTrimStart || p == kTrimStartFine || p == kTrimEnd || p == kTrimEndFine ||
                p == kLevel || p == kPan)
                continue;
            ui.setParam(t, (Param)p, kParams[p].def);
        }
        // (The second slot first: its effect is then out of the first slot's way.)
        ui.setParam(t, kFx1Type, kFxOff);
        applyFx(ui, t, kFx2Type, loop.fx2, loop.preset2);
        applyFx(ui, t, kFx1Type, loop.fx1, loop.preset1);
        ui.setParam(t, kTapeLive, loop.source);
        ui.setParam(t, kEchoMix, loop.echo);
        ui.setParam(t, kSpaceSend, loop.space);
        ui.setParam(t, kTapeWow, loop.wow);
    }
    char text[48];
    snprintf(text, sizeof(text), "%s set up on the four loops", chosen.name);
    ui.say(text);
}

bool TemplatePage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    if (index == 0)
        apply(ui);
    else if (index == 7)
        ui.go = Ui::kGoFile;
    return index == 0 || index == 7;
}

bool TemplatePage::encoder(Ui&, int delta)
{
    const int to = chosen_ + (delta > 0 ? 1 : -1);
    chosen_ = to < 0 ? 0 : (to >= kTemplateCount ? kTemplateCount - 1 : to);
    return true;
}

// Any row's pads choose a template straight away.
bool TemplatePage::strip(Ui&, int, int step, bool down)
{
    if (down && step < kTemplateCount)
        chosen_ = step;
    return true;
}

bool TemplatePage::padHelp(Ui&, bool shifted, char what[48], char names[8][12])
{
    if (shifted)
        return false;
    snprintf(what, 48, "Pads 5-12: choose a template");
    static const char* const kShort[] = {
        "Four", "Dub", "Radio", "Bus", "Worn", "Drones", "Chopper"
    };
    for (int n = 0; n < kTemplateCount && n < 8; n++)
        snprintf(names[n], 12, "%s", kShort[n]);
    return true;
}

void TemplatePage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    // The list, the Tracker's way: the chosen one framed.
    for (int n = 0; n < kTemplateCount; n++)
    {
        g.colour(n == chosen_ ? colour::kWhite : colour::kText);
        g.text(kFontLight17, 24, kBodyTop + 22 + n * 30, kTemplates[n].name);
    }
    g.colour(colour::kWhite);
    g.outline(14, kBodyTop + 18 + chosen_ * 30, 200, 29);

    const Template& chosen = kTemplates[chosen_];
    g.colour(colour::kText);
    g.text(kFontRegular14, 250, kBodyTop + 24, chosen.about[0]);
    g.text(kFontRegular14, 250, kBodyTop + 46, chosen.about[1]);
    // Each loop as its signal path: what it plays, then its two effects.
    static const char* const kSources[] = { "Loop", "Input", "Loops 1-3", "Input + loops" };
    for (int t = 0; t < kTracks; t++)
    {
        const LoopSetup& loop = chosen.loop[t];
        const int y = kBodyTop + 96 + t * 62;
        g.colour(colour::kPanel);
        g.rect(250, y, 520, 52);
        char text[48];
        snprintf(text, sizeof(text), "%d", t + 1);
        g.colour(colour::kWhite);
        g.text(kFontBold17, 264, y + 15, text);
        g.colour(loop.source ? colour::kAmber : colour::kMid);
        g.text(kFontRegular14, 296, y + 8, kSources[loop.source & 3]);
        int x = 296;
        for (int slot = 0; slot < 2; slot++)
        {
            const uint8_t kind = slot == 0 ? loop.fx1 : loop.fx2;
            const uint8_t preset = slot == 0 ? loop.preset1 : loop.preset2;
            snprintf(
              text, sizeof(text), "%s  %s", kFxNames[kind], kFxPresetTable[kind][preset].name);
            g.colour(colour::kText);
            g.text(kFontRegular14, x, y + 28, text);
            x += g.textWidth(kFontRegular14, text) + 14;
            if (slot == 0)
            {
                g.colour(colour::kMid);
                g.text(kFontRegular14, x, y + 28, ">");
                x += 22;
            }
        }
        if (loop.echo || loop.space)
        {
            snprintf(text, sizeof(text), "echo %d  space %d", loop.echo, loop.space);
            g.colour(colour::kMid);
            g.text(kFontRegular12, 756, y + 10, text, kRight);
        }
    }
}

void TemplatePage::labels(Ui&, char text[8][14], bool lit[8])
{
    copyLabel(text[0], "Use");
    lit[0] = true;
    copyLabel(text[7], "Back");
}

void TemplatePage::leds(Ui&, uint8_t level[kTracks][8])
{
    for (int t = 0; t < kTracks; t++)
    {
        for (int s = 0; s < 8; s++)
            level[t][s] =
              s == chosen_ ? led::kBright : (s < kTemplateCount ? led::kDim : led::kOff);
    }
}
} // namespace looper
