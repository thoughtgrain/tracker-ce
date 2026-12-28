#include "StepPages.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr int kBodyTop = 32;
constexpr int kRowTop = kBodyTop + 46;
constexpr int kRowStep = 88;
constexpr int kCell = HomePage::kLaneWidth / kSteps;
constexpr int kNotePresets[8] = { -12, -7, -5, -2, 2, 5, 7, 12 };
constexpr const char* kLaneNames[kLanes] = { "Note", "FX 1", "FX 2" };

template<typename... Args>
void sayf(Ui& ui, const char* format, Args... args)
{
    char text[64];
    snprintf(text, sizeof(text), format, args...);
    ui.say(text);
}

void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}
} // namespace

// -- Note, FX 1, FX 2 --------------------------------------------------------------------------
const char* StepsPage::title() const
{
    return kLaneNames[lane_];
}

bool StepsPage::hasLoop(Ui& ui) const
{
    const TrackView& view = ui.engine->track(ui.track);
    if (view.length.load() > 0 && view.state.load() != TrackState::kRecording)
        return true;
    ui.say("Nothing recorded on this loop yet");
    return false;
}

bool StepsPage::key(Ui& ui, int index, bool down)
{
    if (!down || !hasLoop(ui))
        return true;
    const int now = lockOf(ui.steps[ui.track][step_][lane_]);
    // A key sets its value on the step; the same key again takes the lock off. With more
    // than one step chosen, what the cursor's step gets they all get.
    int word;
    if (lane_ == kLaneNote)
    {
        word = noteWord(kNotePresets[index]);
        word = now == word ? 0 : word;
    }
    else
    {
        const StepFx type = (StepFx)(index + 1);
        word = (now >> 8) == type ? 0 : fxWord(type, kStepFx[type].def);
    }
    for (int s = first(); s <= last(); s++)
        ui.setStep(ui.track, s, lane_, word);
    return true;
}

bool StepsPage::button(Ui& ui, Button button, bool down)
{
    if (pattern_ &&
        (button == kBtnUp || button == kBtnDown || button == kBtnLeft || button == kBtnRight))
    {
        // As in the Tracker's pattern: Up and Down along the steps, Left and Right across.
        if (!down)
            return true;
        if (button == kBtnUp || button == kBtnDown)
            step_ = end_ = (step_ + (button == kBtnDown ? 1 : kSteps - 1)) % kSteps;
        else
        {
            // Across a loop's three fields (note, effect, effect) and on into the next loop.
            const int count = ui.trackCount();
            int lane = (int)lane_ + (button == kBtnRight ? 1 : -1);
            if (lane < 0 || lane >= kLanes)
            {
                ui.track = (ui.track + (lane < 0 ? count - 1 : 1)) % count;
                lane = lane < 0 ? kLanes - 1 : 0;
            }
            lane_ = (Lane)lane;
        }
        return true;
    }
    if (button == kBtnRec && !ui.shift)
    {
        // Rec on a page of steps writes a step, the way it arms writing in the Tracker's
        // pattern: the chosen steps overdub when they come round. Again takes it off. It goes
        // in the effect field the cursor is in, or the second one from the note field.
        if (!down || !hasLoop(ui))
            return true;
        if (lane_ == kLaneNote)
            lane_ = kLaneFx2;
        const bool had = (lockOf(ui.steps[ui.track][step_][lane_]) >> 8) == kFxRec;
        for (int s = first(); s <= last(); s++)
            ui.setStep(ui.track, s, lane_, had ? 0 : fxWord(kFxRec, kStepFx[kFxRec].def));
        if (had)
            sayf(ui, "Loop %d: Rec off those steps", ui.track + 1);
        else if (first() != last())
            sayf(ui, "Steps %d to %d overdub once: turn for always", first() + 1, last() + 1);
        else
            sayf(ui, "Step %d overdubs once: turn for always", step_ + 1);
        return true;
    }
    if (button == kBtnInsert)
    {
        // Insert puts copied steps down from the cursor on. With nothing copied it's the
        // app's: what Rec puts into the loop.
        if (clipCount_ == 0)
            return false;
        if (!down || !hasLoop(ui))
            return true;
        int put = 0;
        for (; put < clipCount_ && step_ + put < kSteps; put++)
        {
            for (int l = 0; l < kLanes; l++)
                ui.setStep(ui.track, step_ + put, l, clip_[put][l]);
        }
        sayf(ui, "%d steps put on loop %d from step %d", put, ui.track + 1, step_ + 1);
        return true;
    }
    if (button == kBtnCopy && first() != last())
    {
        if (!down)
            return true;
        clipCount_ = 0;
        for (int s = first(); s <= last(); s++, clipCount_++)
        {
            for (int l = 0; l < kLanes; l++)
                clip_[clipCount_][l] = (uint16_t)ui.steps[ui.track][s][l];
        }
        sayf(ui, "Steps %d to %d copied: Insert puts them", first() + 1, last() + 1);
        return true;
    }
    if (button == kBtnCopy)
    {
        if (!down)
            return true;
        // The pattern carried on into the loop's next empty one, and that one played: the
        // way a variation is started.
        const int from = ui.engine->track(ui.track).pattern.load();
        for (int n = 1; n < kPatterns; n++)
        {
            const int to = (from + n) % kPatterns;
            bool empty = true;
            for (int i = 0; i < kSteps * kLanes && empty; i++)
                empty = ui.engine->bankStep(ui.track, to, i / kLanes, i % kLanes) == 0;
            if (!empty)
                continue;
            ui.engine->post(Engine::kCopyPattern, (uint8_t)ui.track, from, to);
            ui.engine->post(Engine::kSetPattern, (uint8_t)ui.track, to);
            sayf(ui, "Pattern %d copied to %d on loop %d", from + 1, to + 1, ui.track + 1);
            return true;
        }
        ui.say("All eight patterns of this loop are in use");
        return true;
    }
    if (button == kBtnLeft || button == kBtnRight)
    {
        if (down)
            step_ = end_ = (step_ + (button == kBtnRight ? 1 : kSteps - 1)) % kSteps;
        return true;
    }
    if (button != kBtnDelete)
        return false;
    if (!down)
        return true;
    // Delete takes the lock off the step; with Shift, every lock off the track.
    if (ui.shift)
    {
        for (int i = 0; i < kSteps * kLanes; i++)
            ui.setStep(ui.track, i / kLanes, i % kLanes, 0);
        ui.say("All locks off this loop");
    }
    else if (first() != last())
    {
        for (int s = first(); s <= last(); s++)
            ui.setStep(ui.track, s, lane_, 0);
    }
    else if (ui.steps[ui.track][step_][lane_] == 0)
    {
        ui.say("Nothing on this step");
    }
    else
    {
        ui.setStep(ui.track, step_, lane_, 0);
    }
    return true;
}

void StepsPage::pickPattern(Ui& ui, int track, int pattern)
{
    const TrackView& view = ui.engine->track(track);
    ui.engine->post(Engine::kSetPattern, (uint8_t)track, pattern);
    if (pattern == view.pattern.load())
        sayf(ui, "Loop %d stays on pattern %d", track + 1, pattern + 1);
    else if (ui.engine->view().running.load() && ui.engine->view().barFrames.load() != 0)
        sayf(ui, "Loop %d: pattern %d on the next bar", track + 1, pattern + 1);
    else
        sayf(ui, "Loop %d: pattern %d", track + 1, pattern + 1);
}

bool StepsPage::encoder(Ui& ui, int delta)
{
    if (!hasLoop(ui))
        return true;
    if (ui.shift)
    {
        // Shift: how often the lock under the cursor fires, in eighths. (Patterns, which
        // this used to step through, are Shift + a pad here and Pattern + a pad anywhere.)
        const int here = ui.steps[ui.track][step_][lane_];
        if (lockOf(here) == 0)
        {
            ui.say("Nothing on this step to leave to chance");
            return true;
        }
        int chance = chanceOf(here) - delta; // up is more often
        chance = chance < 0 ? 0 : (chance > kChanceMax ? kChanceMax : chance);
        for (int s = first(); s <= last(); s++)
            ui.setStep(ui.track, s, lane_, withChance(ui.steps[ui.track][s][lane_], chance));
        if (chance == 0)
            ui.say("It fires every time");
        else
            sayf(ui, "It fires %d%% of the time", kChancePercent[chance]);
        return true;
    }
    const int chance = chanceOf(ui.steps[ui.track][step_][lane_]);
    const int now = lockOf(ui.steps[ui.track][step_][lane_]);
    if (lane_ == kLaneNote)
    {
        // Turning on an empty step starts from the loop's own pitch.
        int semitones = (now == 0 ? 0 : noteOf((uint16_t)now)) + delta;
        semitones =
          semitones < -kNoteRange ? -kNoteRange : (semitones > kNoteRange ? kNoteRange : semitones);
        for (int s = first(); s <= last(); s++)
            ui.setStep(ui.track, s, lane_, withChance(noteWord(semitones), chance));
        return true;
    }
    const int type = now >> 8;
    if (type <= kFxNone || type >= kFxCount)
    {
        ui.say("Pick an effect for this step with the keys below");
        return true;
    }
    const StepFxInfo& info = kStepFx[type];
    if (info.max == info.min)
    {
        ui.say("Reverse has no amount to turn");
        return true;
    }
    // Shift turns the big knobs in tens.
    int value = (now & 0xFF) + delta * (ui.shift && info.max > 10 ? 10 : 1);
    value = value < info.min ? info.min : (value > info.max ? info.max : value);
    for (int s = first(); s <= last(); s++)
        ui.setStep(ui.track, s, lane_, withChance(fxWord((StepFx)type, value), chance));
    return true;
}

bool StepsPage::left(Ui&, int, int column, bool down)
{
    if (!down)
        return true;
    if (column < kLanes)
    {
        lane_ = (Lane)column;
        return true;
    }
    step_ = 0;
    end_ = kSteps - 1;
    return true;
}

void StepsPage::leftLeds(Ui& ui, uint8_t level[kTracks][4])
{
    for (int t = 0; t < ui.trackCount(); t++)
    {
        for (int c = 0; c < 4; c++)
            level[t][c] = t == ui.track && c == (int)lane_ ? led::kBright : led::kDim;
    }
}

bool StepsPage::leftHelp(Ui&, int, char names[4][12])
{
    static const char* const kNames[4] = { "Note", "Fx 1", "Fx 2", "All 8" };
    for (int n = 0; n < 4; n++)
        snprintf(names[n], 12, "%s", kNames[n]);
    return true;
}

bool StepsPage::strip(Ui& ui, int track, int step, bool down)
{
    const uint8_t bit = (uint8_t)(1 << step);
    const uint8_t others = (uint8_t)(padsDown_[track] & ~bit);
    padsDown_[track] = (uint8_t)(down ? padsDown_[track] | bit : padsDown_[track] & ~bit);
    if (!down)
        return true;
    // Shift + pad: the loop's patterns, one to eight along its row.
    if (ui.shift)
    {
        if (ui.engine->track(track).length.load() == 0)
            ui.say("Nothing recorded on this loop yet");
        else
            pickPattern(ui, track, step);
        return true;
    }
    if (others != 0)
    {
        // A second pad while one is held: every step from that one to this.
        int held = 0;
        while ((others & (1 << held)) == 0)
            held++;
        step_ = held;
        end_ = step;
        return true;
    }
    step_ = end_ = step;
    return true;
}

// The legend shows what each step holds on this lane, so the grid on screen is the loop's
// steps as they lie under the pads.
bool StepsPage::padHelp(Ui& ui, int row, bool shifted, char what[48], char names[8][12])
{
    if (row < 0 || row >= kTracks)
        return false;
    snprintf(what, 48, shifted ? "Which pattern the loop plays" : "Pick the step to write on");
    for (int s = 0; s < kSteps; s++)
    {
        char value[16];
        formatStep(lane_, ui.steps[row][s][lane_], value, sizeof(value));
        if (shifted)
            snprintf(names[s], 12, "Pat %d", s + 1);
        else if (value[0] != 0)
            snprintf(names[s], 12, "%.11s", value);
        else
            snprintf(names[s], 12, "Step %d", s + 1);
    }
    return true;
}

// The pattern: what the lanes hold, set out as the Tracker sets out a pattern. Steps run
// down, loops across, and a cell is the step's note and its two effects on one line.
void StepsPage::drawPattern(Ui& ui)
{
    Gfx& g = *ui.gfx;
    constexpr int kTop = kBodyTop + 40, kRowTall = 41, kNumberWide = 44;
    constexpr int kColWide = (Gfx::kWidth - kNumberWide - 8) / kTracks;
    constexpr int kField[kLanes] = { 10, 52, 118 };
    const int count = ui.trackCount();
    char text[24];
    for (int t = 0; t < count; t++)
    {
        const int x = kNumberWide + t * kColWide;
        const bool selected = t == ui.track;
        if (ui.loopName[t][0] != 0)
            snprintf(text, sizeof(text), "%s", ui.loopName[t]);
        else
            snprintf(text, sizeof(text), "Loop %d", t + 1);
        g.colour(selected ? colour::kWhite : colour::kMid);
        g.text(selected ? kFontBold17 : kFontLight17, x + 10, kBodyTop + 32, text);
        // Which of its patterns the loop plays, and the one waiting for the bar line.
        const TrackView& view = ui.engine->track(t);
        const int next = view.patternNext.load();
        if (next != 0xFF)
            snprintf(text, sizeof(text), "%d > %d", view.pattern.load() + 1, next + 1);
        else
            snprintf(text, sizeof(text), "Pat %d", view.pattern.load() + 1);
        g.colour(next != 0xFF ? colour::kAmber : (selected ? colour::kText : colour::kMid));
        g.text(kFontRegular14, x + kColWide - 14, kBodyTop + 36, text, kRight);
    }
    for (int s = 0; s < kSteps; s++)
    {
        const int y = kTop + 20 + s * kRowTall;
        // Every other pair of steps a shade apart, the way a pattern marks its beats.
        if ((s / 2) % 2 == 0)
        {
            g.colour(colour::kFaint);
            g.rect(0, y, Gfx::kWidth, kRowTall - 2);
        }
        snprintf(text, sizeof(text), "%d", s + 1);
        g.colour(chosen(s) ? colour::kWhite : colour::kMid);
        g.text(kFontRegular14, 16, y + 12, text);
        for (int t = 0; t < count; t++)
        {
            const TrackView& view = ui.engine->track(t);
            const int x = kNumberWide + t * kColWide;
            const bool here = t == ui.track && chosen(s);
            const bool playing = view.length.load() != 0 && view.step.load() == s;
            if (playing)
            {
                g.colour(colour::kAmber);
                g.rect(x + 2, y, 3, kRowTall - 2);
            }
            for (int l = 0; l < kLanes; l++)
            {
                char value[16];
                formatStep(l, ui.steps[t][s][l], value, sizeof(value));
                const bool active = l == lane_;
                if (value[0] == 0)
                {
                    g.colour(here && active ? colour::kText : colour::kMid);
                    g.text(kFontRegular14, x + kField[l], y + 12, l == kLaneNote ? "---" : "-----");
                    continue;
                }
                // A lock left to chance is greyer, with a question mark where there's room.
                const bool unsure = chanceOf(ui.steps[t][s][l]) != 0;
                if (unsure && strlen(value) <= 6)
                    strcat(value, "?");
                g.colour(unsure ? colour::kLabel : (active ? colour::kWhite : colour::kText));
                g.text(kFontRegular14, x + kField[l], y + 12, value);
            }
            if (here)
            {
                g.colour(colour::kWhite);
                g.outline(x + 6, y + 2, kColWide - 8, kRowTall - 6);
                // Which of the three the knob is on.
                g.rect(x + kField[lane_], y + kRowTall - 9, lane_ == kLaneNote ? 30 : 56, 2);
            }
        }
    }
}

void StepsPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;

    for (int l = 0; l < kLanes; l++)
    {
        g.colour(l == lane_ ? colour::kWhite : colour::kMid);
        g.text(l == lane_ ? kFontBold17 : kFontLight17, 16 + l * 96, kBodyTop + 4, kLaneNames[l]);
        if (l == lane_)
            g.rect(16 + l * 96, kBodyTop + 28, g.textWidth(kFontBold17, kLaneNames[l]), 2);
    }
    // What the knob is on, in words.
    char text[64], value[16];
    formatStep(lane_, ui.steps[ui.track][step_][lane_], value, sizeof(value));
    if (first() != last())
        snprintf(
          text, sizeof(text), "Loop %d  steps %d to %d", ui.track + 1, first() + 1, last() + 1);
    else if (chanceOf(ui.steps[ui.track][step_][lane_]) != 0)
        snprintf(text,
                 sizeof(text),
                 "Loop %d  step %d  %s  %d%%",
                 ui.track + 1,
                 step_ + 1,
                 value,
                 kChancePercent[chanceOf(ui.steps[ui.track][step_][lane_])]);
    else
        snprintf(text,
                 sizeof(text),
                 "Loop %d  step %d  %s",
                 ui.track + 1,
                 step_ + 1,
                 value[0] ? value : "empty");
    g.colour(colour::kText);
    g.text(kFontRegular14, Gfx::kWidth - 16, kBodyTop + 8, text, kRight);
    if (pattern_)
    {
        drawPattern(ui);
        return;
    }

    const int x0 = HomePage::kWaveX;
    for (int t = 0; t < kTracks; t++)
    {
        const TrackView& view = ui.engine->track(t);
        const TrackState state = view.state.load();
        const uint32_t length = view.length.load();
        const int y = kRowTop + t * kRowStep;
        const bool selected = t == ui.track;
        if (selected)
        {
            g.colour(colour::kPanel);
            g.rect(0, y, Gfx::kWidth, kRowStep - 6);
            g.colour(colour::kWhite);
            g.rect(0, y, 4, kRowStep - 6);
        }
        char number[4];
        snprintf(number, sizeof(number), "%d", t + 1);
        g.colour(selected ? colour::kWhite : colour::kMid);
        g.text(kFontBold17, 16, y + 28, number);

        if (length == 0 || state == TrackState::kRecording)
        {
            g.colour(colour::kDim);
            g.text(kFontRegular14,
                   x0,
                   y + 30,
                   state == TrackState::kRecording ? "recording" : "no loop");
            continue;
        }

        // The loop as on the Loops page, a block a step, faint: the locks are written on them.
        g.colour(colour::kFaint);
        g.beginRound(7);
        for (int s = 0; s < kSteps; s++)
            g.roundRect(x0 + s * kCell + 2, y + 5, kCell - 4, 68);
        g.endRound();

        const uint8_t playing = view.step.load();
        if (playing < kSteps)
        {
            g.colour(colour::kWhite);
            g.rect(x0 + playing * kCell + 1, y + 77, kCell - 2, 3);
        }

        for (int s = 0; s < kSteps; s++)
        {
            const int x = x0 + s * kCell;
            for (int l = 0; l < kLanes; l++)
            {
                const bool active = l == lane_;
                formatStep(l, ui.steps[t][s][l], value, sizeof(value));
                if (value[0] == 0)
                {
                    if (!active)
                        continue;
                    g.colour(colour::kMid);
                    g.text(kFontRegular12, x + 8, y + 10 + l * 23, "--");
                    continue;
                }
                g.colour(active ? (selected ? colour::kWhite : colour::kText) : colour::kMid);
                g.text(active ? kFontBold17 : kFontRegular12,
                       x + 8,
                       y + (active ? 5 : 10) + l * 23,
                       value);
            }
        }
        if (selected)
        {
            g.colour(colour::kWhite);
            g.outline(x0 + first() * kCell, y + 3, kCell * (last() - first() + 1), 72);
        }
        // The tape head. On a retouched step it visibly leaves the clock and comes back.
        g.colour(colour::kAmber);
        g.rect(
          x0 + (int)((uint64_t)view.position.load() * HomePage::kLaneWidth / length), y + 5, 2, 68);
    }
}

void StepsPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    const int now = lockOf(ui.steps[ui.track][step_][lane_]);
    for (int k = 0; k < 8; k++)
    {
        if (lane_ == kLaneNote)
        {
            snprintf(text[k], 14, "%+d", kNotePresets[k]);
            lit[k] = now == noteWord(kNotePresets[k]);
        }
        else
        {
            copyLabel(text[k], kStepFx[k + 1].name);
            lit[k] = (now >> 8) == k + 1;
        }
    }
}

// Dim: a step. Lit: it holds a lock on this lane. Bright: the loop is in it now. The cursor
// blinks.
void StepsPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    for (int t = 0; t < kTracks; t++)
    {
        const TrackView& view = ui.engine->track(t);
        if (view.length.load() == 0 || view.state.load() == TrackState::kRecording)
            continue;
        const uint8_t playing = view.step.load();
        for (int s = 0; s < kSteps; s++)
        {
            level[t][s] = ui.steps[t][s][lane_] != 0 ? led::kLit : led::kDim;
            if (s == playing)
                level[t][s] = led::kBright;
        }
        for (int s = first(); s <= last() && t == ui.track && ui.blink(300); s++)
            level[t][s] = level[t][s] == led::kBright ? led::kDim : led::kBright;
    }
}

// -- Focus -------------------------------------------------------------------------------------
bool FocusPage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    const uint8_t track = (uint8_t)ui.track;
    const TrackView& view = ui.engine->track(ui.track);
    switch (index)
    {
        case 0: home_->recordPressed(ui, ui.track); return true;
        case 1:
            if (view.state.load() == TrackState::kEmpty)
                HomePage::livePressed(ui, ui.track);
            else if (view.length.load() == 0)
                ui.say("Nothing recorded on this loop yet");
            else
                ui.engine->post(Engine::kPlayStop, track);
            return true;
        case 2: ui.engine->post(Engine::kMute, track); return true;
        case 3:
            if (view.undo.load() == 0)
                ui.say("Nothing to undo yet");
            else
                ui.engine->post(Engine::kUndo, track);
            return true;
        case 4: HomePage::directionPressed(ui, ui.track); return true;
        case 5: speedFocus_ = true; return true;
        case 6: zoom_ = (zoom_ + 1) % 4; return true;
        case 7: speedFocus_ = false; return true;
    }
    return false;
}

bool FocusPage::encoder(Ui& ui, int delta)
{
    const Param id = speedFocus_ ? kTapeSpeed : kLevel;
    ui.setParam(ui.track, id, ui.params[ui.track][id] + delta);
    return true;
}

void FocusPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const int t = ui.track;
    const TrackView& view = ui.engine->track(t);
    const TrackState state = view.state.load();
    const uint32_t length = view.length.load();
    const bool muted = view.muted.load();
    const bool red = state == TrackState::kRecording || state == TrackState::kOverdubbing ||
                     state == TrackState::kCountIn;
    static const char* const kStates[] = { "Empty", "Count", "Rec", "Play", "Dub", "Stop", "Load" };
    constexpr int x0 = 16, width = Gfx::kWidth - 32;
    constexpr int laneTop = kBodyTop + 62, laneHalf = 74, middle = laneTop + laneHalf;

    // Who and what, on one line.
    char text[48], value[16];
    snprintf(text, sizeof(text), "%d", t + 1);
    g.colour(colour::kWhite);
    g.text(kFontBold17, x0, kBodyTop + 6, text);
    g.colour(red ? colour::kRed : (muted ? colour::kMid : colour::kText));
    const bool live = view.live.load() && state == TrackState::kEmpty;
    if (live && !muted)
        g.colour(colour::kAmber);
    g.text(kFontBold17,
           x0 + 28,
           kBodyTop + 6,
           muted && !red ? "Muted" : (live ? "Live" : kStates[(int)state]));
    const uint32_t bar = ui.engine->view().barFrames.load();
    if (length > 0)
    {
        formatParam(kTapeSpeed, ui.params[t][kTapeSpeed], value, sizeof(value));
        if (bar > 0 && state != TrackState::kRecording)
            snprintf(text,
                     sizeof(text),
                     "%u bar%s   %s",
                     (unsigned)(length / bar),
                     length / bar == 1 ? "" : "s",
                     value);
        else
            snprintf(text,
                     sizeof(text),
                     "%u.%u s   %s",
                     (unsigned)(length / 44100),
                     (unsigned)(length % 44100 / 4410),
                     value);
        g.colour(colour::kMid);
        g.text(kFontRegular14, x0 + 110, kBodyTop + 9, text);
    }
    // Its chain, spelled out: lit where a device is doing something.
    bool active[6];
    chainActivity(ui.params[t], active);
    active[5] = ui.modLinks(t) != 0;
    int nameX = Gfx::kWidth - 16;
    for (int d = 5; d >= 0; d--)
    {
        nameX -= g.textWidth(kFontRegular14, kDeviceNames[d]);
        g.colour(active[d] ? colour::kAmber : colour::kDim);
        g.text(kFontRegular14, nameX, kBodyTop + 9, kDeviceNames[d]);
        nameX -= 14;
    }

    if (length == 0 || state == TrackState::kCountIn)
    {
        g.colour(colour::kDim);
        g.rect(x0, middle, width, 1);
        g.colour(colour::kMid);
        g.text(kFontLight17,
               Gfx::kWidth / 2,
               middle + 40,
               state == TrackState::kCountIn
                 ? "counting in"
                 : (live ? "The input, through this chain. Rec keeps a take of it."
                         : "Nothing here yet. Rec starts a take, Live plays the input."),
               kCentre);
        return;
    }

    // The window: the whole loop, or the half, quarter or eighth of it the head is in.
    const int zoom = state == TrackState::kRecording ? 0 : zoom_;
    const uint32_t head = view.position.load() < length ? view.position.load() : length - 1;
    const uint32_t frames = length >> zoom;
    const uint32_t window = (uint32_t)(((uint64_t)head << zoom) / length);
    const uint32_t start = (uint32_t)((uint64_t)window * length >> zoom);
    const uint32_t serial = view.peakSerial.load();
    const bool wave = ui.globals[kLaneStyle] == 1;
    const bool line = ui.globals[kLaneStyle] == 2;
    const bool changed =
      t != builtTrack_ || start != builtStart_ || frames != builtFrames_ || wave != builtWave_;
    // Measured again when what's shown changes, and no more than a few times a second while
    // a take is being written under it.
    if (changed || (serial != builtSerial_ && ui.nowMs - builtMs_ > 120))
    {
        builtTrack_ = t;
        builtStart_ = start;
        builtFrames_ = frames;
        builtSerial_ = serial;
        builtWave_ = wave;
        builtMs_ = ui.nowMs;
        if (wave)
        {
            HomePage::measureWave(*ui.engine, t, start, frames, length, home_->scratch());
            g.upload(Gfx::kBitmapBase, home_->scratch(), HomePage::kLaneBytes);
        }
        else
        {
            HomePage::measureBars(*ui.engine, t, start, frames, length, bars_);
        }
    }

    g.colour(red ? colour::kRed
                 : (muted || state == TrackState::kStopped ? colour::kMid : colour::kText));
    if (wave)
    {
        // The picture is a lane's size; the chip stretches it to the page.
        g.bitmap1Scaled(Gfx::kBitmapBase,
                        x0,
                        laneTop + laneHalf - 64,
                        HomePage::kLaneWidth,
                        HomePage::kLaneHeight,
                        HomePage::kLaneStride,
                        width,
                        128);
    }
    else if (line)
    {
        HomePage::drawOutline(g, x0, middle, width, laneHalf, HomePage::kLaneHeight / 2 - 1, bars_);
    }
    else
    {
        const int slot = width / HomePage::kBars;
        const int radius16 = slot * 16 * 3 / 10, radius = (radius16 + 8) / 16;
        g.beginLines(radius16);
        for (int b = 0; b < HomePage::kBars; b++)
        {
            int half = bars_[b] * laneHalf / (HomePage::kLaneHeight / 2 - 1);
            half = half > radius ? half - radius : 0;
            const int cx = x0 + b * slot + slot / 2;
            g.segment(cx, middle - half, cx, middle + half);
        }
        g.endLines();
    }
    if (state != TrackState::kRecording)
    {
        g.colour(colour::kWhite);
        g.rect(
          x0 + (int)((uint64_t)(head - start) * width / frames), laneTop - 6, 2, 2 * laneHalf + 12);
    }
    // Zoomed in, a strip under the lane shows which part of the loop this is.
    const int mapY = laneTop + 2 * laneHalf + 14;
    if (zoom > 0)
    {
        g.colour(colour::kDim);
        g.rect(x0, mapY, width, 3);
        g.colour(colour::kText);
        g.rect(x0 + (int)((uint64_t)start * width / length), mapY, width >> zoom, 3);
    }

    // The steps in view, each written out the way the Note and FX pages hold them.
    const int shown = kSteps >> zoom, first = (int)window * shown, cell = width / shown;
    const int cellTop = mapY + 12;
    const uint8_t playing = view.step.load();
    for (int i = 0; i < shown; i++)
    {
        const int s = first + i, x = x0 + i * cell;
        if (s == playing)
        {
            g.colour(colour::kWhite);
            g.rect(x + 1, cellTop, cell - 2, 3);
        }
        else
        {
            g.colour(colour::kDim);
            g.rect(x + 1, cellTop + 1, cell - 2, 1);
        }
        snprintf(text, sizeof(text), "%d", s + 1);
        g.colour(colour::kMid);
        g.text(kFontRegular12, x + 6, cellTop + 10, text);
        for (int l = 0; l < kLanes; l++)
        {
            formatStep(l, ui.steps[t][s][l], value, sizeof(value));
            if (value[0] == 0)
                continue;
            g.colour(l == kLaneNote ? colour::kWhite : colour::kText);
            g.text(
              l == kLaneNote ? kFontBold17 : kFontRegular14, x + 6, cellTop + 30 + l * 24, value);
        }
    }
}

void FocusPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    const TrackView& view = ui.engine->track(ui.track);
    const TrackState state = view.state.load();
    copyLabel(text[0],
              state == TrackState::kEmpty         ? "Rec"
              : state == TrackState::kCountIn     ? "Cancel"
              : state == TrackState::kRecording   ? "Close"
              : state == TrackState::kOverdubbing ? "End dub"
                                                  : "Overdub");
    lit[0] = state == TrackState::kRecording || state == TrackState::kOverdubbing;
    if (state == TrackState::kEmpty)
    {
        copyLabel(text[1], "Live");
        lit[1] = ui.params[ui.track][kTapeLive] != 0;
    }
    else
        copyLabel(text[1], state == TrackState::kStopped ? "Play" : "Stop");
    copyLabel(text[2], "Mute");
    lit[2] = view.muted.load();
    copyLabel(text[3], view.undo.load() == 2 ? "Redo" : "Undo");
    static const char* const kWays[kDirectionCount] = {
        "Forwards", "Reverse", "Ping-pong", "Random"
    };
    const int direction = ui.params[ui.track][kTapeDirection] % kDirectionCount;
    copyLabel(text[4], kWays[direction]);
    lit[4] = direction != kDirForward;
    char value[12];
    formatParam(kTapeSpeed, ui.params[ui.track][kTapeSpeed], value, sizeof(value));
    snprintf(text[5], 14, "Spd %.9s", value);
    lit[5] = speedFocus_;
    snprintf(text[6], 14, "Zoom x%d", 1 << zoom_);
    snprintf(text[7], 14, "Level %d", ui.params[ui.track][kLevel]);
    lit[7] = !speedFocus_;
}

void FocusPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

// -- Scenes
// ---------------------------------------------------------------------------------------------------------------------------------------------------------------------
bool ScenePage::key(Ui& ui, int index, bool down)
{
    if (index < 0 || index >= kScenes)
        return true;
    if (!down)
    {
        down_ = (uint8_t)(down_ & ~(1 << index));
        return true;
    }
    const uint8_t others = (uint8_t)(down_ & ~(1 << index));
    down_ = (uint8_t)(down_ | 1 << index);
    cursor_ = index;
    char text[48];
    const bool used = ui.engine->scene(index).used.load() != 0;
    if (used && !ui.shift && others != 0)
    {
        // A second scene while one is held: the two are a pair to morph between, and this
        // one isn't launched. Nothing moves until the encoder does.
        int first = 0;
        while ((others & (1 << first)) == 0)
            first++;
        if (ui.engine->scene(first).used.load() != 0)
        {
            if (blendA_ == index && blendB_ == first)
                blendAt_ = (int8_t)(100 - blendAt_); // the same pair held the other way round
            else if (blendA_ != first || blendB_ != index)
                blendAt_ = 0;
            blendA_ = (int8_t)first;
            blendB_ = (int8_t)index;
            armed_ = -1;
            char pair[64];
            snprintf(pair, sizeof(pair), "Scene %d to %d: turn the encoder", first + 1, index + 1);
            ui.say(pair);
            return true;
        }
    }
    blendA_ = blendB_ = -1;
    if (ui.shift || !used)
    {
        // Storing takes two taps on the same slot: the first asks, the second stores. One
        // tap was enough to write a scene by brushing a key, and to write over one with
        // Shift. The ask lapses after a few seconds or when another slot is touched.
        if (armed_ != index || ui.nowMs - armedMs_ > 2500)
        {
            armed_ = (int8_t)index;
            armedMs_ = ui.nowMs;
            snprintf(text,
                     sizeof(text),
                     used ? "Tap again to store over scene %d" : "Tap again to store scene %d",
                     index + 1);
            ui.say(text);
            return true;
        }
        armed_ = -1;
        ui.engine->post(Engine::kSceneStore, 0, index);
        snprintf(text, sizeof(text), used ? "Scene %d stored again" : "Scene %d stored", index + 1);
    }
    else
    {
        armed_ = -1;
        ui.engine->post(Engine::kSceneLaunch, 0, index);
        ui.sceneByHand = true;
        const EngineView& view = ui.engine->view();
        const bool waits = view.running.load() && view.barFrames.load() != 0;
        snprintf(text, sizeof(text), waits ? "Scene %d at the bar line" : "Scene %d", index + 1);
    }
    ui.say(text);
    return true;
}

bool ScenePage::button(Ui& ui, Button button, bool down)
{
    if (button != kBtnDelete)
        return false;
    if (!down)
        return true;
    char text[48];
    if (ui.engine->scene(cursor_).used.load() == 0)
    {
        snprintf(text, sizeof(text), "Scene %d is already empty", cursor_ + 1);
    }
    else
    {
        ui.engine->post(Engine::kSceneClear, 0, cursor_);
        snprintf(text, sizeof(text), "Scene %d emptied", cursor_ + 1);
    }
    ui.say(text);
    return true;
}

// The encoder is how long a launched scene takes to arrive.
bool ScenePage::encoder(Ui& ui, int delta)
{
    if (blending())
    {
        // Fifty clicks from one scene to the other; with Shift, ten.
        const int to = blendAt_ + (delta > 0 ? 1 : -1) * (ui.shift ? 10 : 2);
        blendAt_ = (int8_t)(to < 0 ? 0 : (to > 100 ? 100 : to));
        ui.engine->post(Engine::kSceneBlend, 0, blendA_ | blendB_ << 4, blendAt_);
        ui.sceneByHand = true;
        return true;
    }
    const int to = ui.globals[kSceneMorph] + (delta > 0 ? 1 : -1);
    ui.setGlobal(kSceneMorph, to < 0 ? 0 : (to > 4 ? 4 : to));
    static const char* const kSaid[] = { "Morph off: a scene is in on the bar line",
                                         "Morph: a scene glides in over 1 bar",
                                         "Morph: a scene glides in over 2 bars",
                                         "Morph: a scene glides in over 4 bars",
                                         "Morph: a scene glides in over 8 bars" };
    ui.say(kSaid[ui.globals[kSceneMorph]]);
    return true;
}

void ScenePage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const EngineView& view = ui.engine->view();
    const int current = view.scene.load(), pending = view.scenePending.load();
    const int rowTop = kBodyTop + 66, rowStep = 78, rowHeight = 72;

    // A row is a loop here too: a band each, with the loop's number and name along its top
    // edge, so a cell can be read as "this loop, in that scene" without counting down from
    // the top. The selected loop's band carries the same white bar as on the Loops page.
    for (int t = 0; t < kTracks; t++)
    {
        const int y = rowTop + t * rowStep;
        const bool selected = t == ui.track;
        g.colour(colour::kPanel);
        g.rect(0, y, Gfx::kWidth, rowHeight);
        if (selected)
        {
            g.colour(colour::kWhite);
            g.rect(0, y, 3, rowHeight);
        }
        char label[24];
        if (ui.loopName[t][0] != 0)
            snprintf(label, sizeof(label), "%d  %s", t + 1, ui.loopName[t]);
        else
            snprintf(label, sizeof(label), "Loop %d", t + 1);
        g.colour(selected ? colour::kText : colour::kMid);
        g.text(kFontRegular12, 10, y + 2, label);
    }
    {
        // Morph, where the eye is when a scene is launched: under the scenes, on the right.
        static const char* const kBars[] = { "off", "1 bar", "2 bars", "4 bars", "8 bars" };
        char morph[32];
        snprintf(morph, sizeof(morph), "Morph  %s", kBars[ui.globals[kSceneMorph] % 5]);
        g.colour(ui.globals[kSceneMorph] != 0 ? colour::kAmber : colour::kMid);
        g.text(kFontRegular14, Gfx::kWidth - 16, kBodyTop + 381, morph, kRight);
        g.colour(colour::kDim);
        g.text(kFontRegular12, Gfx::kWidth - 130, kBodyTop + 383, "encoder", kRight);
    }
    if (blendA_ >= 0)
    {
        // The pair being morphed by hand, on the same line: A, a track with the place on it, B.
        // Bright while both are held and the encoder is the morph; grey once it's parked.
        const bool live = blending();
        constexpr int kLeft = 96, kWide = 300, kY = kBodyTop + 381;
        char name[12];
        g.colour(live ? colour::kText : colour::kMid);
        snprintf(name, sizeof(name), "Scene %d", blendA_ + 1);
        g.text(kFontRegular14, kLeft - 12, kY, name, kRight);
        snprintf(name, sizeof(name), "Scene %d", blendB_ + 1);
        g.text(kFontRegular14, kLeft + kWide + 12, kY, name);
        g.colour(colour::kPanel);
        g.rect(kLeft, kY + 8, kWide, 4);
        g.colour(live ? colour::kAmber : colour::kMid);
        g.rect(kLeft, kY + 8, kWide * blendAt_ / 100, 4);
        g.colour(live ? colour::kWhite : colour::kMid);
        g.rect(kLeft + (kWide - 4) * blendAt_ / 100, kY + 2, 4, 16);
        // The middle is where the choices change hands.
        g.colour(colour::kDim);
        g.rect(kLeft + kWide / 2, kY + 14, 1, 5);
    }

    for (int k = 0; k < kScenes; k++)
    {
        const Scene& scene = ui.engine->scene(k);
        const bool used = scene.used.load() != 0;
        const int x = k * 100;
        char number[4];
        snprintf(number, sizeof(number), "%d", k + 1);

        if (k == current)
        {
            g.colour(colour::kWhite);
            g.rect(x + 6, kBodyTop + 6, 88, 34);
            g.colour(colour::kBlack);
        }
        else if (k == pending)
        {
            g.colour(colour::kAmber);
            if (ui.blink(240))
                g.outline(x + 6, kBodyTop + 6, 88, 34);
        }
        else
        {
            g.colour(used ? colour::kText : colour::kDim);
        }
        g.text(kFontBold17, x + 50, kBodyTop + 12, number, kCentre);
        g.colour(k == pending ? colour::kAmber : colour::kMid);
        g.text(kFontRegular12,
               x + 50,
               kBodyTop + 48,
               k == pending ? "next bar" : (k == current ? "current" : (used ? "" : "empty")),
               kCentre);
        if (!used)
            continue;

        for (int t = 0; t < kTracks; t++)
        {
            const int y = rowTop + t * rowStep;
            const uint8_t flags = scene.flags[t].load();
            const bool hasLoop = ui.engine->track(t).length.load() > 0;
            // A stored scene is a column of cells, the current one a shade lighter; an empty
            // slot leaves the bands bare. That's what tells the columns apart.
            g.colour(k == current ? colour::kDim : colour::kFaint);
            g.rect(x + 4, y + 18, 92, 50);
            // Filled: plays. Hollow: stopped. Grey: muted.
            g.colour((flags & Scene::kMuted) != 0 || !hasLoop ? colour::kMid : colour::kWhite);
            if ((flags & Scene::kPlaying) != 0)
                g.rect(x + 12, y + 25, 14, 14);
            else
                g.outline(x + 12, y + 25, 14, 14);

            // Which devices of its chain are doing something, as on the Loops page.
            uint8_t params[kParamCount];
            for (int p = 0; p < kParamCount; p++)
                params[p] = scene.params[t][p].load(std::memory_order_relaxed);
            bool active[6];
            chainActivity(params, active);
            g.colour(colour::kAmber);
            for (int d = 0; d < 6; d++)
            {
                const char letter[2] = { "TGFCEM"[d], 0 };
                if (active[d])
                    g.text(kFontRegular12, x + 34 + d * 10, y + 24, letter);
            }
            // Which of the loop's patterns the scene plays.
            {
                char pat[8];
                snprintf(pat, sizeof(pat), "P%d", scene.pattern[t].load() % kPatterns + 1);
                g.colour(colour::kMid);
                // Beside the square and under the letters, clear of both.
                g.text(kFontRegular12, x + 34, y + 38, pat);
            }
            // Its step locks, as one mark for each run of locked steps.
            for (int s = 0; s < kSteps; s++)
            {
                auto locked = [&](int step)
                {
                    // The scene plays one of the loop's patterns: that pattern as it is now.
                    const int k = scene.pattern[t].load() % kPatterns;
                    return (ui.engine->bankStep(t, k, step, 0) |
                            ui.engine->bankStep(t, k, step, 1) |
                            ui.engine->bankStep(t, k, step, 2)) != 0;
                };
                if (!locked(s))
                    continue;
                int end = s;
                while (end + 1 < kSteps && locked(end + 1))
                    end++;
                g.rect(x + 10 + s * 10, y + 54, (end - s + 1) * 10 - 2, 4);
                s = end;
            }
        }
    }
}

void ScenePage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    const int current = ui.engine->view().scene.load();
    for (int k = 0; k < kScenes; k++)
    {
        const bool used = ui.engine->scene(k).used.load() != 0;
        const bool asking = k == armed_ && ui.nowMs - armedMs_ <= 2500;
        snprintf(
          text[k], 14, asking ? "Again?" : (ui.shift || !used ? "Store %d" : "Scene %d"), k + 1);
        lit[k] = k == current || asking;
    }
}

// The pads are the scenes too, on every row: the hands are already there.
bool ScenePage::strip(Ui& ui, int, int step, bool down)
{
    return key(ui, step, down);
}
bool ScenePage::padHelp(Ui& ui, int, bool shifted, char what[48], char names[8][12])
{
    snprintf(what, 48, shifted ? "store what plays now" : "scenes, at the bar line");
    for (int n = 0; n < kScenes && n < 8; n++)
    {
        const bool used = ui.engine->scene(n).used.load() != 0;
        snprintf(names[n], 12, shifted || !used ? "Store %d" : "Scene %d", n + 1);
    }
    return true;
}
void ScenePage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    const int current = ui.engine->view().scene.load();
    for (int t = 0; t < kTracks; t++)
    {
        for (int s = 0; s < 8; s++)
        {
            const bool used = s < kScenes && ui.engine->scene(s).used.load() != 0;
            level[t][s] = s == current ? led::kBright : (used ? led::kDim : led::kOff);
        }
    }
}

// -- Perform -----------------------------------------------------------------------------------

// Works out, for every loop and effect, the value it should have now, and tells the engine
// what changed. Two columns with the same effect on the same loop: the one touched last wins.
// A scene brings its own punches, and a project its own columns. When either has happened the
// pads take up what the engine has on: a value shows as left on in the column that has its
// effect, its half and one of its loops. A punch no column can show is let go by the next
// sync, rather than left on with nothing on the page to turn it off.
void PerformPage::adopt(Ui& ui)
{
    const uint32_t now =
      ui.engine->view().punchSerial.load(std::memory_order_relaxed) + ui.performSerial;
    if (now == seen_)
        return;
    seen_ = now;
    for (int t = 0; t < kTracks; t++)
        for (int k = 0; k < kPunchKindCount; k++)
            sent_[t][k] = ui.engine->track(t).punchAt[k].load(std::memory_order_relaxed);
    for (int c = 0; c < kColumns; c++)
    {
        held_[c] = latched_[c] = 0;
        for (int t = 0; t < kTracks; t++)
        {
            const uint8_t at = sent_[t][kind(c)];
            if ((loops_[c] & (1 << t)) != 0 && at != 0 && (at - 1) / kCells == half(c))
            {
                latched_[c] = at;
                order_[c] = ++clock_;
            }
        }
    }
}

void PerformPage::sync(Ui& ui)
{
    adopt(ui);
    for (int t = 0; t < kTracks; t++)
    {
        for (int k = 0; k < kPunchKindCount; k++)
        {
            uint8_t want = 0;
            uint32_t newest = 0;
            for (int c = 0; c < kColumns; c++)
            {
                if (kind(c) == k && (loops_[c] & (1 << t)) != 0 && active(c) != 0 &&
                    order_[c] >= newest)
                {
                    want = active(c);
                    newest = order_[c];
                }
            }
            if (want != sent_[t][k] && ui.engine->post(Engine::kSetPunch, (uint8_t)t, k, want))
                sent_[t][k] = want;
        }
    }
}

void PerformPage::letGo(Ui& ui, bool latchedToo)
{
    for (int c = 0; c < kColumns; c++)
    {
        held_[c] = 0;
        if (latchedToo)
            latched_[c] = 0;
    }
    sync(ui);
}

void PerformPage::leave(Ui& ui)
{
    // A pad still down when the page changes would never be seen coming up.
    letGo(ui, false);
}

void PerformPage::setChoice(Ui& ui, int column, int choice)
{
    // The pads mean something else now, so nothing of the old effect stays on.
    held_[column] = latched_[column] = 0;
    choice_[column] = (uint8_t)((choice + kChoices) % kChoices);
    sync(ui);
}

bool PerformPage::pad(Ui& ui, int row, int column, bool down)
{
    if (down)
        column_ = column;
    const uint8_t value = (uint8_t)(half(column) * kCells + row + 1);
    if (down && (ui.shift || latch_))
    {
        latched_[column] = latched_[column] == value ? 0 : value;
        held_[column] = 0;
        order_[column] = ++clock_;
    }
    else if (down)
    {
        held_[column] = value;
        order_[column] = ++clock_;
    }
    else if (held_[column] == value)
    {
        held_[column] = 0;
    }
    sync(ui);
    return true;
}

bool PerformPage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    switch (index)
    {
        case 0:
        case 1:
        case 2:
        case 3:
            // Which loops the selected column is pointed at.
            loops_[column_] ^= (uint8_t)(1 << index);
            sync(ui);
            return true;
        case 4: setChoice(ui, column_, choice_[column_] - 1); return true;
        case 5: setChoice(ui, column_, choice_[column_] + 1); return true;
        case 6:
            latch_ = !latch_;
            ui.say(latch_ ? "Latch on: a pad stays on until it's pressed again"
                          : "Latch off: a pad is on only while it's down");
            return true;
        default:
            letGo(ui, true);
            ui.say("All effects released");
            return true;
    }
}

bool PerformPage::encoder(Ui& ui, int delta)
{
    setChoice(ui, column_, choice_[column_] + (delta > 0 ? 1 : -1));
    return true;
}

bool PerformPage::button(Ui& ui, Button button, bool down)
{
    if (button != kBtnLeft && button != kBtnRight && button != kBtnDelete)
        return false;
    if (!down)
        return true;
    if (button == kBtnLeft)
        column_ = (column_ + kColumns - 1) % kColumns;
    else if (button == kBtnRight)
        column_ = (column_ + 1) % kColumns;
    else
    {
        letGo(ui, true);
        ui.say("All effects released");
    }
    return true;
}

void PerformPage::draw(Ui& ui)
{
    adopt(ui);
    sync(ui);
    // The Tracker's Perform screen, for loops: along the top what each effect is doing now,
    // then its name up the column and the loops it's pointed at, then its four pads.
    Gfx& g = *ui.gfx;
    constexpr int kLeft = 4, kSlot = (Gfx::kWidth - 2 * kLeft) / kColumns; // 66
    constexpr int kNow = kBodyTop + 6, kBand = kBodyTop + 34, kBandHeight = 112;
    constexpr int kLoops = kBand + kBandHeight + 6, kTop = kLoops + 26, kStep = 57;

    // The selected column: the one the screen keys and the encoder are talking about.
    g.colour(colour::kPanel);
    g.rect(kLeft + column_ * kSlot, kBodyTop + 2, kSlot, 440 - kBodyTop - 6);
    g.colour(colour::kWhite);
    g.rect(kLeft + column_ * kSlot, kBodyTop + 2, kSlot, 3);

    bool there[kTracks];
    for (int t = 0; t < kTracks; t++)
        there[t] = ui.engine->track(t).length.load() > 0 || ui.engine->track(t).live.load();

    const int nameWide = g.fontHeight(kFontRegular14);
    for (int c = 0; c < kColumns; c++)
    {
        const int x = kLeft + c * kSlot, middle = x + kSlot / 2;
        const PunchInfo& info = kPunches[kind(c)];
        const uint8_t now = active(c);
        g.colour(now != 0 ? colour::kAmber : colour::kDim);
        g.text(kFontRegular14, middle, kNow, now != 0 ? info.labels[now - 1] : "---", kCentre);
        // The loops it's pointed at.
        for (int t = 0; t < kTracks; t++)
        {
            const char digit[2] = { (char)('1' + t), 0 };
            const bool on = (loops_[c] & (1 << t)) != 0;
            g.colour(on ? (there[t] ? colour::kAmber : colour::kMid) : colour::kDim);
            g.text(kFontRegular12, x + 11 + t * 13, kLoops, digit);
        }
    }
    for (int c = 0; c < kColumns; c++)
    {
        g.colour(c == column_ ? colour::kWhite : colour::kText);
        g.textUp(kFontRegular14,
                 kLeft + c * kSlot + (kSlot - nameWide) / 2,
                 kBand + kBandHeight,
                 kPunches[kind(c)].half[half(c)]);
    }

    // The pads. Three passes, a colour each: resting, left on, and under a finger.
    g.beginRound(6);
    for (int pass = 0; pass < 3; pass++)
    {
        g.colour(pass == 0 ? colour::kFaint : (pass == 1 ? colour::kText : colour::kAmber));
        for (int c = 0; c < kColumns; c++)
        {
            for (int r = 0; r < kCells; r++)
            {
                const uint8_t value = (uint8_t)(half(c) * kCells + r + 1);
                const int which = held_[c] == value ? 2 : (latched_[c] == value ? 1 : 0);
                if (which == pass)
                    g.roundRect(kLeft + c * kSlot + 2, kTop + r * kStep, kSlot - 4, kStep - 5);
            }
        }
    }
    g.endRound();
    for (int c = 0; c < kColumns; c++)
    {
        const PunchInfo& info = kPunches[kind(c)];
        for (int r = 0; r < kCells; r++)
        {
            const uint8_t value = (uint8_t)(half(c) * kCells + r + 1);
            const bool lit = held_[c] == value || latched_[c] == value;
            g.colour(lit ? colour::kBlack : (loops_[c] != 0 ? colour::kText : colour::kDim));
            g.text(kFontRegular12,
                   kLeft + c * kSlot + kSlot / 2,
                   kTop + r * kStep + 18,
                   info.labels[value - 1],
                   kCentre);
        }
    }
}

void PerformPage::labels(Ui&, char text[8][14], bool lit[8])
{
    for (int t = 0; t < kTracks; t++)
    {
        snprintf(text[t], 14, "Loop %d", (t & 3) + 1);
        lit[t] = (loops_[column_] & (1 << t)) != 0;
    }
    copyLabel(text[4], "< Effect");
    copyLabel(text[5], "Effect >");
    copyLabel(text[6], "Latch");
    lit[6] = latch_;
    copyLabel(text[7], "Release all");
}

bool PerformPage::padLeds(Ui&, uint8_t level[kTracks][12])
{
    for (int c = 0; c < kColumns; c++)
    {
        for (int r = 0; r < kCells; r++)
        {
            const uint8_t value = (uint8_t)(half(c) * kCells + r + 1);
            level[r][c] =
              held_[c] == value
                ? led::kBright
                : (latched_[c] == value ? led::kLit : (c == column_ ? led::kLit / 2 : led::kDim));
        }
    }
    return true;
}

} // namespace looper
