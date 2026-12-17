// Perform engine sub pages: Engine (slot modules and their parameters), Sends (per-source trims
// into the two engine buses) and Movers (the four tempo-synced LFOs).
//
// They sit on top of the Perform FX screen instead of being a module of their own, because
// leaving Perform mode clears every Perform FX that's held. Shift+Perform steps through the
// pages; Perform alone goes back to Perform FX. While a sub page is up the stock screen keeps its
// state (pad FX, MIDI CC) but doesn't draw: the draw calls in gPerformance.cpp and the pad lights
// check onSubPage().
//
// Everything here is main loop. Edits that change a slot's module or input rebuild the engine
// (configure()), which drops tails, so those are the only edits that aren't instant.

#include "core/interface.h"
#include "mtConfig.h"
#include "mtPadsBacklight.h"
#include "mtSequencer.h"

#include "performanceEngine.h"
#include "performanceMode.h"

#ifdef FEATURE_PERFORM
#include "performEngine/PerformHost.h"
#include "performEngine/PerformModules.h"
#include "performEngine/PerformMoves.h"
#include "performEngine/PerformPtfx.h"
#include "performEngine/PerformResample.h"

#include <stdio.h>
#include <string.h>

using namespace perform;

static cPerformanceMode* PM = &performanceMode;

namespace
{

constexpr uint8_t kInputBar = 7;
constexpr int kPickerMax = 6 + performPtfx::kMaxPlugins; // built-ins, plugins, "Empty"

const char* const kInputNames[kInputCount] = { "Bus A", "Bus B", "A + B", "Chain" };
const char* const kShapeNames[kMoverShapeCount] = { "Sine",   "Tri", "Ramp up", "Ramp dn",
                                                    "Square", "S+H", "Drift" };
const char* const kDivisionNames[kMoverDivisions] = { "4 bars", "2 bars", "1 bar", "1/2",  "1/4",
                                                      "1/8",    "1/16",   "1/4T",  "1/8T", "1/16T" };

const char* gPickerNames[kPickerMax];
const char* gPickerIds[kPickerMax]; // what a slot stores; null for "Empty"
int gPickerCount = 0;

// Sends page pads, row 2: a source held into both buses at full level until release.
uint16_t gSendThrowHeld = 0;
uint8_t gSendThrowBefore[2][kSources];

PerformEngine* eng() { return performHost::engine(); }

bool shiftHeld() { return PM->buttons->isButtonPressed(interfaceButtonShift); }

// The i-th '|' separated item of a list parameter's unit string.
void listItem(const char* items, int index, char* out, size_t n)
{
    out[0] = 0;
    if (!items)
        return;
    const char* p = items;
    for (int i = 0; i < index && p; i++)
    {
        p = strchr(p, '|');
        if (p)
            p++;
    }
    if (!p)
        return;
    size_t len = 0;
    while (p[len] && p[len] != '|' && len + 1 < n)
        len++;
    memcpy(out, p, len);
    out[len] = 0;
}

void formatParam(const ParamDesc& d, float v, char* out, size_t n)
{
    if (d.type == ParamType::kList)
    {
        listItem(d.unit, (int)(v + 0.5f), out, n);
        return;
    }
    int iv = (int)(v < 0.0f ? v - 0.5f : v + 0.5f);
    if (d.unit && d.unit[0])
        snprintf(out, n, "%d %s", iv, d.unit);
    else
        snprintf(out, n, "%d", iv);
}

int barPercent(const ParamDesc& d, float v)
{
    float span = d.max - d.min;
    if (span <= 0.0f)
        return 0;
    float p = (v - d.min) * 100.0f / span;
    return p < 0.0f ? 0 : (p > 100.0f ? 100 : (int)(p + 0.5f));
}

const char* sourceName(int src, char* buf, size_t n)
{
    if (src < 8)
    {
        // Track names aren't always terminated inside their array (see getPerfTrackName).
        snprintf(buf, n, "%.7s", &mtProject.values.TrackNames[src][0]);
        if (!buf[0])
            snprintf(buf, n, "Track %d", src + 1);
    }
    else if (src < performHost::kSourceLineIn)
        snprintf(buf, n, "Synth %d", src - performHost::kSourceFirstSynth + 1);
    else
        snprintf(buf, n, "Line in");
    return buf;
}

int sendsSource(uint8_t bar) { return PM->sendsGroup * 8 + bar; }

uint8_t& sendLevel(int bus, int src)
{
    EngineSettings& s = eng()->settings();
    return bus == 0 ? s.sendA[src] : s.sendB[src];
}

void buildPicker()
{
    gPickerCount = 0;
    for (int i = 0; i < builtinCount() && gPickerCount < kPickerMax - 1; i++)
    {
        gPickerIds[gPickerCount] = builtinInfo(i).id;
        gPickerNames[gPickerCount++] = builtinInfo(i).name;
    }
    // Real-time .ptfx in /System/Effects/Engine. Scanned each time the picker opens, so a
    // plugin copied onto the card shows up without a restart.
    const int plugins = performPtfx::scan();
    for (int i = 0; i < plugins && gPickerCount < kPickerMax - 1; i++)
    {
        gPickerIds[gPickerCount] = performPtfx::fileName(i);
        gPickerNames[gPickerCount++] = performPtfx::displayName(i);
    }
    gPickerIds[gPickerCount] = nullptr;
    gPickerNames[gPickerCount++] = "Empty";
}

void refreshAllBars()
{
    for (uint8_t i = 0; i < 8; i++)
    {
        PM->subShown[i] = INT16_MIN;
        PM->showSubPageBar(i);
    }
}

void openPicker()
{
    buildPicker();
    const char* current = eng()->settings().slots[PM->engineSlot].module;
    PM->pickerPos = (uint8_t)(gPickerCount - 1);
    for (int i = 0; i < gPickerCount - 1; i++)
    {
        if (current[0] && strcmp(gPickerIds[i], current) == 0)
            PM->pickerPos = (uint8_t)i;
    }
    PM->pickerOpen = true;
    PM->showSubPage();
}

void closePicker(bool apply)
{
    if (apply)
    {
        const char* id = PM->pickerPos < gPickerCount ? gPickerIds[PM->pickerPos] : nullptr;
        eng()->setSlotModule(PM->engineSlot, id);
        // Rebuilds the slots so the new module gets its defaults; tails drop.
        performHost::applyConfiguration();
        performHost::markDirty();
    }
    PM->pickerOpen = false;
    PM->showSubPage();
}

void editEngineBar(int delta)
{
    PerformEngine* e = eng();
    const int slot = PM->engineSlot;
    SlotSettings& ss = e->settings().slots[slot];

    if (PM->subBarSel == kInputBar)
    {
        int in = (int)ss.input + (delta > 0 ? 1 : -1);
        if (in < 0 || in >= kInputCount)
            return;
        ss.input = (uint8_t)in;
        performHost::applyConfiguration();
        performHost::markDirty();
        PM->showSubPageBar(kInputBar);
        return;
    }

    const ModuleInfo* info = e->slotInfo(slot);
    const int idx = PM->subBarSel;
    if (!info || idx >= info->numParams || idx >= kPageParams)
        return;
    const ParamDesc& d = info->params[idx];

    if (shiftHeld())
    {
        // Shift + encoder: how far the assigned mover swings this parameter.
        int depth = ss.moverDepth[idx] + delta;
        depth = depth < -100 ? -100 : (depth > 100 ? 100 : depth);
        ss.moverDepth[idx] = (int8_t)depth;
        if (ss.moverIdx[idx] == 0 && depth != 0)
            ss.moverIdx[idx] = 1;
    }
    else
    {
        float v = ss.params[idx] + (float)delta * d.step;
        e->setParam(slot, idx, v);
        e->touch(slot, idx); // the hand wins over replayed automation for about a second
        const float stored = ss.params[idx];
        performMoves::recordEngine(kMoveParam, (uint8_t)((slot << 4) | idx),
                                   (int16_t)(stored * 10.0f + (stored < 0.0f ? -0.5f : 0.5f)));
    }
    performHost::markDirty();
    PM->showSubPageBar(PM->subBarSel);
}

void editSendsBar(int delta)
{
    const int src = sendsSource(PM->subBarSel);
    if (src >= kSources)
        return;
    int v = sendLevel(PM->sendsBus, src) + delta;
    v = v < 0 ? 0 : (v > 100 ? 100 : v);
    performHost::setSendTrim((performHost::Bus)PM->sendsBus, src, (uint8_t)v);
    performMoves::recordEngine(kMoveSend, (uint8_t)((PM->sendsBus << 4) | src), (int16_t)v);
    PM->showSubPageBar(PM->subBarSel);
}

void editMoversBar(int delta)
{
    MoverSettings& m = eng()->settings().movers[PM->subBarSel / 2];
    if (PM->subBarSel & 1)
    {
        int d = (int)m.division + (delta > 0 ? 1 : -1);
        if (d < 0 || d >= kMoverDivisions)
            return;
        m.division = (uint8_t)d;
    }
    else
    {
        int s = (int)m.shape + (delta > 0 ? 1 : -1);
        if (s < 0 || s >= kMoverShapeCount)
            return;
        m.shape = (uint8_t)s;
    }
    performHost::markDirty();
    PM->showSubPageBar(PM->subBarSel);
}

void selectBar(uint8_t bar)
{
    uint8_t old = PM->subBarSel;
    PM->subBarSel = bar;
    PM->showSubPageBar(old);
    PM->showSubPageBar(bar);
}

// -- input -------------------------------------------------------------------------------------

void subEncoder(int16_t value, uint8_t state)
{
    (void)state;
    if (!eng())
        return;
    if (PM->pickerOpen)
    {
        int p = PM->pickerPos + (value > 0 ? 1 : -1);
        if (p >= 0 && p < gPickerCount)
        {
            PM->pickerPos = (uint8_t)p;
            display.setControlValue(PM->subList, p);
            display.refreshControl(PM->subList);
        }
        return;
    }
    switch (PM->subPage)
    {
        case cPerformanceMode::kSubPageEngine: editEngineBar(value); break;
        case cPerformanceMode::kSubPageSends: editSendsBar(value); break;
        case cPerformanceMode::kSubPageMovers: editMoversBar(value); break;
        default: break;
    }
}

void subButton(uint8_t button, uint8_t state)
{
    if (state != buttonPress || button > 7 || !eng())
        return;

    if (PM->pickerOpen)
    {
        closePicker(true);
        return;
    }

    if (shiftHeld() && PM->subPage == cPerformanceMode::kSubPageEngine)
    {
        if (button < kSlots)
        {
            PM->engineSlot = button;
            PM->showSubPage();
        }
        else if (button == 6)
        {
            openPicker();
        }
        else if (button == 7)
        {
            performHost::setEnabled(!performHost::enabled());
            performHost::markDirty();
            PM->showSubPage();
        }
        return;
    }

    selectBar(button);
}

void subUpDown(int dir)
{
    if (!eng())
        return;
    if (PM->pickerOpen)
    {
        subEncoder((int16_t)-dir, 0);
        return;
    }
    switch (PM->subPage)
    {
        case cPerformanceMode::kSubPageEngine:
        {
            if (shiftHeld() && PM->subBarSel < kPageParams)
            {
                // Shift + Up/Down: which mover (or none) drives the selected parameter.
                SlotSettings& ss = eng()->settings().slots[PM->engineSlot];
                int m = (int)ss.moverIdx[PM->subBarSel] + dir;
                if (m < 0 || m > kMovers)
                    return;
                ss.moverIdx[PM->subBarSel] = (uint8_t)m;
                performHost::markDirty();
                PM->showSubPageBar(PM->subBarSel);
                return;
            }
            int s = (int)PM->engineSlot - dir; // Up goes to the slot above
            if (s < 0 || s >= kSlots)
                return;
            PM->engineSlot = (uint8_t)s;
            PM->showSubPage();
            break;
        }
        case cPerformanceMode::kSubPageSends:
            PM->sendsBus = dir > 0 ? 0 : 1;
            PM->showSubPage();
            break;
        default: subEncoder((int16_t)dir, 0); break;
    }
}

void subUp() { subUpDown(1); }
void subDown() { subUpDown(-1); }

void subLeftRight(int dir)
{
    if (!eng())
        return;
    if (PM->pickerOpen)
    {
        closePicker(false);
        return;
    }
    if (PM->subPage == cPerformanceMode::kSubPageSends)
    {
        uint8_t g = dir > 0 ? 1 : 0;
        if (g != PM->sendsGroup)
        {
            PM->sendsGroup = g;
            PM->showSubPage();
        }
        return;
    }
    int b = (int)PM->subBarSel + dir;
    if (b >= 0 && b < 8)
        selectBar((uint8_t)b);
}

void subLeft() { subLeftRight(-1); }
void subRight() { subLeftRight(1); }

void subCopy()
{
    // Copy starts and stops a resample take on the engine pages.
    if (performResample::state() == performResample::State::kRecording)
        performResample::stop();
    else
        performResample::start();
    PM->showSubPageTitle();
}

void subDelete()
{
    // Delete undoes the last recorded pass; Shift+Delete clears the pattern's moves, and that
    // can be undone the same way. Both stay off the Perform page, where Delete keeps its job.
    if (shiftHeld())
        performMoves::clearPattern();
    else if (performMoves::canUndo())
        performMoves::undo();
    else
        return;
    PM->showSubPageTitle();
}

void subShift(uint8_t value)
{
    (void)value;
    // Shift shows mover depths on the Engine page; redraw the labels.
    if (PM->subPage == cPerformanceMode::kSubPageEngine && !PM->pickerOpen)
        refreshAllBars();
}

void enginePad(uint8_t pad, uint8_t state)
{
    PerformEngine* e = eng();
    const int slot = pad / 12;
    const int col = pad % 12;
    if (slot >= kSlots)
        return;
    SlotSettings& ss = e->settings().slots[slot];

    if (col < kThrows)
    {
        const ModuleInfo* info = e->slotInfo(slot);
        if (!info || !info->throws)
            return;
        if (state == buttonPress)
        {
            e->throwOn(slot, col);
            performMoves::recordEngine(kMoveThrow, (uint8_t)slot, (int16_t)col);
        }
        else if (e->activeThrow(slot) == col)
        {
            e->throwOff(slot);
            performMoves::recordEngine(kMoveThrow, (uint8_t)slot, -1);
        }
        return;
    }

    if (state != buttonPress)
        return;
    if (col == kThrows) // Hold
    {
        e->setHold(slot, !ss.hold);
        performMoves::recordEngine(kMoveHold, (uint8_t)slot, ss.hold);
    }
    else // Mute
    {
        e->setMute(slot, !ss.mute);
        performMoves::recordEngine(kMoveMute, (uint8_t)slot, ss.mute);
    }
    performHost::markDirty();
    if (slot == PM->engineSlot)
        PM->showSubPageTitle();
}

void setSendFromPad(int bus, int src, uint8_t v)
{
    performHost::setSendTrim((performHost::Bus)bus, src, v);
    performMoves::recordEngine(kMoveSend, (uint8_t)((bus << 4) | src), (int16_t)v);
}

void sendsPad(uint8_t pad, uint8_t state)
{
    const int row = pad / 12;
    const int src = pad % 12;
    if (row < 2)
    {
        if (state != buttonPress)
            return;
        setSendFromPad(row, src, sendLevel(row, src) > 0 ? 0 : 100);
    }
    else if (row == 2)
    {
        const uint16_t bit = (uint16_t)(1u << src);
        if (state == buttonPress && !(gSendThrowHeld & bit))
        {
            gSendThrowHeld |= bit;
            for (int b = 0; b < 2; b++)
            {
                gSendThrowBefore[b][src] = sendLevel(b, src);
                setSendFromPad(b, src, 100);
            }
        }
        else if (state == buttonRelease && (gSendThrowHeld & bit))
        {
            gSendThrowHeld &= (uint16_t)~bit;
            for (int b = 0; b < 2; b++)
                setSendFromPad(b, src, gSendThrowBefore[b][src]);
        }
    }
    else
    {
        return;
    }
    if (row != 3 && PM->sendsGroup == src / 8)
        PM->showSubPageBar((uint8_t)(src % 8));
}

void subPads(uint8_t pad, uint8_t state, int16_t velo)
{
    (void)velo;
    if (state > buttonPress || !eng())
        return;
    if (PM->subPage == cPerformanceMode::kSubPageEngine)
        enginePad(pad, state);
    else if (PM->subPage == cPerformanceMode::kSubPageSends)
        sendsPad(pad, state);
    PM->lightSubPagePads();
}

} // namespace

// ----------------------------------------------------------------------------------------------

bool cPerformanceMode::handlePerformButton()
{
    if (!eng())
        return false;
    if (buttons->isButtonPressed(interfaceButtonShift))
    {
        enterSubPage((uint8_t)((subPage + 1) % kSubPageCount));
        return true;
    }
    if (onSubPage())
    {
        enterSubPage(kSubPagePerform);
        return true;
    }
    return false;
}

void cPerformanceMode::initSubPageControls()
{
    for (uint8_t i = 0; i < 5; i++)
        localBarColors[i] = display.getTheme().activeBarColors[i];

    strControlProperties prop;
    for (uint8_t i = 0; i < 8; i++)
    {
        // Same geometry and style as the instrument editor's value bars.
        prop.value = 0;
        prop.text = nullptr;
        prop.data = nullptr;
        prop.colors = display.getTheme().inactiveBarColors;
        prop.x = (800 / 8) * i + 1;
        prop.y = 29;
        prop.w = 800 / 8 - 3;
        prop.h = 394;
        prop.style = controlStyleValue_0_100 | controlStyleBackground |
                     (display.getTheme().barShadow > 0 ? controlStyleGradient : 0) |
                     (display.getTheme().bottomScreenShadow > 0 ? controlStyleBottomShadow : 0);
        subBar[i] = display.createControl<cBar>(&prop);
        display.setControlHide(subBar[i]);
    }

    subListData.linesCount = kPickerMax;
    subListData.start = 0;
    subListData.length = 0;
    subListData.data = (char**)gPickerNames;
    prop.colors = nullptr;
    prop.style = controlStyleBackground |
                 (display.getTheme().bottomScreenShadow > 0 ? controlStyleBottomShadow : 0);
    prop.x = 1;
    prop.y = 29;
    prop.w = 2 * (800 / 8) - 3;
    prop.h = 394;
    prop.data = &subListData;
    subList = display.createControl<cList>(&prop);
    display.setControlHide(subList);

    // The controls are new every time the module starts, so the page starts at Perform FX.
    subPage = kSubPagePerform;
    pickerOpen = false;
}

void cPerformanceMode::setSubPageFunct()
{
    setDefaultScreenFunct(); // Play, Rec (Shift+Rec arms moves) and the rest stay as they are
    ip->setButtonObj(interfaceButtonCopy, buttonPress, subCopy);
    ip->setButtonObj(interfaceButtonDelete, buttonPress, subDelete);
    ip->setButtonObj(interfaceButtonShift, subShift);
    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
        ip->setButtonObj(b, subButton);
    ip->setPadsGlobal(subPads);
    ip->setPotObj(interfacePot0, subEncoder, false); // Shift + encoder edits mover depth
    ip->setButtonObj(interfaceButtonLeft, buttonPress, subLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, subRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, subUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, subDown);
}

void cPerformanceMode::enterSubPage(uint8_t page)
{
    if (page == subPage)
        return;
    const bool wasPerform = !onSubPage();
    subPage = page;
    pickerOpen = false;
    subBarSel = 0;

    if (page == kSubPagePerform)
    {
        leaveSubPages();
        return;
    }

    if (wasPerform)
    {
        // Hide the Perform FX columns; the labels and background stay and get new text.
        hideEditFrame(performanceEditPlace);
        display.setControlHide(frameControl);
        display.refreshControl(frameControl);
        for (uint8_t i = 0; i < 12; i++)
        {
            display.setControlHide(textLabel[i]);
            display.refreshControl(textLabel[i]);
            display.setControlHide(value1Label[i]);
            display.refreshControl(value1Label[i]);
        }
        performanceEditState = 0;
        performance.setEditState(0);
        padsBacklight.clearGlobalPads(1, 1, 1);
        setSubPageFunct();
    }
    showSubPage();
}

void cPerformanceMode::leaveSubPages()
{
    subPage = kSubPagePerform;
    pickerOpen = false;
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlHide(subBar[i]);
        display.refreshControl(subBar[i]);
    }
    display.setControlHide(subList);
    display.refreshControl(subList);
    releaseSubPageHolds();

    padsBacklight.clearGlobalPads(1, 1, 1);
    setDefaultScreenFunct();
    // The Perform page never had Delete; don't leave ours behind.
    ip->clearButton(interfaceButtonDelete);
    setPerformanceFxes();
    performanceEditState = 0;
    performance.setEditState(0);
    showPerformanceFxes();
    for (uint8_t i = 0; i < 12; i++)
    {
        display.setControlShow(value1Label[i]);
        display.refreshControl(value1Label[i]);
    }
}

void cPerformanceMode::releaseSubPageHolds()
{
    // A take ends with the pages that started it; its file still finishes writing.
    performResample::stop();

    // Release anything held on the sub page's pads so nothing sticks once they stop listening.
    if (PerformEngine* e = eng())
    {
        for (int s = 0; s < kSlots; s++)
        {
            if (e->activeThrow(s) >= 0)
            {
                e->throwOff(s);
                performMoves::recordEngine(kMoveThrow, (uint8_t)s, -1);
            }
        }
        for (int src = 0; src < kSources; src++)
        {
            if (gSendThrowHeld & (1u << src))
                for (int b = 0; b < 2; b++)
                    setSendFromPad(b, src, gSendThrowBefore[b][src]);
        }
        gSendThrowHeld = 0;
    }
}

void cPerformanceMode::showSubPageTitle()
{
    static char title[72];
    PerformEngine* e = eng();
    if (!e)
        return;
    const bool on = performHost::enabled();
    switch (subPage)
    {
        case kSubPageEngine:
        {
            // One line for the whole chain, the slot being edited in brackets.
            int n = snprintf(title, sizeof(title), "Engine %s ", on ? "on" : "off");
            for (int s = 0; s < kSlots && n < (int)sizeof(title); s++)
            {
                const ModuleInfo* info = e->slotInfo(s);
                const SlotSettings& ss = e->settings().slots[s];
                const char* name = info ? info->name : "-";
                if (ss.module[0] && e->slotStatus(s) == SlotStatus::kMissing)
                    name = "missing";
                else if (ss.module[0] && e->slotStatus(s) == SlotStatus::kNoMemory)
                    name = "no memory";
                // ! a plugin over its time budget, m muted, h held
                const char* flag = performPtfx::bypassed(s) ? "!" : (ss.mute ? "m" : (ss.hold ? "h" : ""));
                n += snprintf(title + n, sizeof(title) - n, s == engineSlot ? " [%d %s%s]" : "  %d %s%s",
                              s + 1, name, flag);
            }
            break;
        }
        case kSubPageSends:
            snprintf(title, sizeof(title), "Engine sends  -  bus %c  -  %s", sendsBus ? 'B' : 'A',
                     sendsGroup ? "9-12" : "1-8");
            break;
        case kSubPageMovers: snprintf(title, sizeof(title), "Engine movers"); break;
        default: return;
    }
    if (pickerOpen)
        snprintf(title, sizeof(title), "Module for slot %d", engineSlot + 1);
    else if (performMoves::armed())
    {
        size_t n = strlen(title);
        snprintf(title + n, sizeof(title) - n, "  -  rec (%d)", performMoves::count());
    }
    if (!pickerOpen)
    {
        size_t n = strlen(title);
        switch (performResample::state())
        {
            case performResample::State::kRecording:
            {
                uint32_t s = performResample::seconds();
                snprintf(title + n, sizeof(title) - n, "  -  resample %u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
                break;
            }
            case performResample::State::kSaving:
                snprintf(title + n, sizeof(title) - n, "  -  saving %s", performResample::lastFileName());
                break;
            default:
                if (performResample::lastSaveFailed())
                    snprintf(title + n, sizeof(title) - n, "  -  resample failed");
                break;
        }
    }
    titleBar->setTitle(title);
}

void cPerformanceMode::showSubPage()
{
    showSubPageTitle();

    if (pickerOpen)
    {
        for (uint8_t i = 0; i < 8; i++)
        {
            if (i < 2)
                display.setControlHide(subBar[i]);
            else
                display.setControlShow(subBar[i]);
            display.refreshControl(subBar[i]);
        }
        subListData.length = (uint16_t)gPickerCount;
        subListData.start = pickerPos;
        display.setControlData(subList, &subListData);
        display.setControlValue(subList, pickerPos);
        display.setControlShow(subList);
        display.refreshControl(subList);
        display.setControlText(label[0], "Module");
        display.setControlText2(label[0], "");
        display.setControlText(label[1], "");
        display.setControlText2(label[1], "");
        for (uint8_t i = 0; i < 2; i++)
            display.refreshControl(label[i]);
        return;
    }

    display.setControlHide(subList);
    display.refreshControl(subList);
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlColors(label[i], display.getTheme().activeLabelsColors);
        display.setControlStyle(label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.setControlStyle2(label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont2);
        display.setControlShow(subBar[i]);
    }
    refreshAllBars();
    lightSubPagePads();
}

void cPerformanceMode::showSubPageBar(uint8_t bar)
{
    PerformEngine* e = eng();
    if (!e || bar > 7 || pickerOpen || !onSubPage())
        return;

    int value = 0;
    bool active = true;
    subName[bar][0] = 0;
    subValue[bar][0] = 0;

    if (subPage == kSubPageEngine)
    {
        const SlotSettings& ss = e->settings().slots[engineSlot];
        if (bar == kInputBar)
        {
            snprintf(subName[bar], sizeof(subName[bar]), "Input");
            snprintf(subValue[bar], sizeof(subValue[bar]), "%s",
                     kInputNames[ss.input < kInputCount ? ss.input : 0]);
            value = ss.input * 100 / (kInputCount - 1);
        }
        else
        {
            const ModuleInfo* info = e->slotInfo(engineSlot);
            if (info && bar < info->numParams)
            {
                const ParamDesc& d = info->params[bar];
                const uint8_t mover = ss.moverIdx[bar];
                // While the engine runs, show what it's actually using (movers, throws, replay).
                const float v = performHost::enabled() ? e->liveParam(engineSlot, bar) : ss.params[bar];
                if (mover)
                    snprintf(subName[bar], sizeof(subName[bar]), "%s ~%d", d.label, mover);
                else
                    snprintf(subName[bar], sizeof(subName[bar]), "%s", d.label);
                if (shiftHeld())
                    snprintf(subValue[bar], sizeof(subValue[bar]), mover ? "%+d %%" : "no mover",
                             ss.moverDepth[bar]);
                else
                    formatParam(d, v, subValue[bar], sizeof(subValue[bar]));
                value = barPercent(d, v);
            }
            else
            {
                active = false;
            }
        }
    }
    else if (subPage == kSubPageSends)
    {
        const int src = sendsSource(bar);
        if (src < kSources)
        {
            sourceName(src, subName[bar], sizeof(subName[bar]));
            value = sendLevel(sendsBus, src);
            snprintf(subValue[bar], sizeof(subValue[bar]), "%d", value);
        }
        else
        {
            active = false;
        }
    }
    else if (subPage == kSubPageMovers)
    {
        const int m = bar / 2;
        const MoverSettings& ms = e->settings().movers[m];
        if (bar & 1)
        {
            snprintf(subName[bar], sizeof(subName[bar]), "Rate %d", m + 1);
            snprintf(subValue[bar], sizeof(subValue[bar]), "%s",
                     kDivisionNames[ms.division < kMoverDivisions ? ms.division : 0]);
            value = ms.division * 100 / (kMoverDivisions - 1);
        }
        else
        {
            snprintf(subName[bar], sizeof(subName[bar]), "Mover %d", m + 1);
            snprintf(subValue[bar], sizeof(subValue[bar]), "%s",
                     kShapeNames[ms.shape < kMoverShapeCount ? ms.shape : 0]);
            // The shape bar moves with the mover itself, so you can see what it's doing.
            const float mv = performHost::enabled() ? e->moverValue(m) : 0.0f;
            value = (int)(50.0f + mv * 50.0f);
        }
    }

    subShown[bar] = (int16_t)(active ? value : -1); // updateSubPage redraws when this moves

    display.setControlColors(subBar[bar], bar == subBarSel ? localBarColors
                                                            : display.getTheme().inactiveBarColors);
    display.setControlValue(subBar[bar], active ? value : 0);
    display.refreshControl(subBar[bar]);

    display.setControlText(label[bar], subName[bar]);
    display.setControlText2(label[bar], subValue[bar]);
    display.setControlColors(label[bar], active ? display.getTheme().activeLabelsColors
                                                : display.getTheme().inactiveLabelsColors);
    display.refreshControl(label[bar]);
}

void cPerformanceMode::updateSubPage()
{
    // The title carries the resample clock, so it ticks while a take records or saves.
    static uint32_t lastResample = UINT32_MAX;
    const uint32_t resampleKey = ((uint32_t)performResample::state() << 24) | performResample::seconds();
    if (resampleKey != lastResample)
    {
        lastResample = resampleKey;
        showSubPageTitle();
    }

    // Called every 100 ms: redraw the bars that follow the engine (movers, throws, replay).
    if (pickerOpen || !performHost::enabled())
        return;
    for (uint8_t i = 0; i < 8; i++)
    {
        PerformEngine* e = eng();
        if (!e)
            return;
        int v = -1;
        if (subPage == kSubPageEngine && i < kInputBar)
        {
            const ModuleInfo* info = e->slotInfo(engineSlot);
            if (info && i < info->numParams)
                v = barPercent(info->params[i], e->liveParam(engineSlot, i));
        }
        else if (subPage == kSubPageMovers && !(i & 1))
        {
            v = (int)(50.0f + e->moverValue(i / 2) * 50.0f);
        }
        if (v >= 0 && v != subShown[i])
            showSubPageBar(i);
    }
    lightSubPagePads();
}

void cPerformanceMode::lightSubPagePads()
{
    PerformEngine* e = eng();
    if (!e)
        return;
    const uint8_t back = mtConfig.values.padsLightBack;
    const uint8_t front = mtConfig.values.padsLightFront;
    for (uint8_t pad = 0; pad < 48; pad++)
    {
        const int row = pad / 12;
        const int col = pad % 12;
        bool lit = false;
        bool hot = false;
        if (subPage == kSubPageEngine)
        {
            const SlotSettings& ss = e->settings().slots[row];
            const ModuleInfo* info = e->slotInfo(row);
            if (col < kThrows)
            {
                lit = info && info->throws;
                hot = e->activeThrow(row) == col;
            }
            else
            {
                hot = col == kThrows ? ss.hold : ss.mute;
                lit = true;
            }
        }
        else if (subPage == kSubPageSends)
        {
            if (row < 2)
            {
                lit = true;
                hot = sendLevel(row, col) > 0;
            }
            else if (row == 2)
            {
                lit = true;
                hot = (gSendThrowHeld >> col) & 1;
            }
        }
        padsBacklight.setBackLayer(lit && !hot, back, pad);
        padsBacklight.setFrontLayer(hot, front, pad);
    }
}

#endif
