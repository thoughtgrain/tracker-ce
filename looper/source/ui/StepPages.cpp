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
    ui.say("No loop on this track yet");
    return false;
}

bool StepsPage::key(Ui& ui, int index, bool down)
{
    if (!down || !hasLoop(ui))
        return true;
    const int now = ui.steps[ui.track][step_][lane_];
    // A key sets its value on the step; the same key again takes the lock off.
    if (lane_ == kLaneNote)
    {
        const int word = noteWord(kNotePresets[index]);
        ui.setStep(ui.track, step_, lane_, now == word ? 0 : word);
        return true;
    }
    const StepFx type = (StepFx)(index + 1);
    ui.setStep(ui.track, step_, lane_, (now >> 8) == type ? 0 : fxWord(type, kStepFx[type].def));
    return true;
}

bool StepsPage::button(Ui& ui, Button button, bool down)
{
    if (button == kBtnLeft || button == kBtnRight)
    {
        if (down)
            step_ = (step_ + (button == kBtnRight ? 1 : kSteps - 1)) % kSteps;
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
        ui.say("All locks off this track");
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

bool StepsPage::encoder(Ui& ui, int delta)
{
    if (!hasLoop(ui))
        return true;
    const int now = ui.steps[ui.track][step_][lane_];
    if (lane_ == kLaneNote)
    {
        // Turning on an empty step starts from the loop's own pitch.
        int semitones = (now == 0 ? 0 : noteOf((uint16_t)now)) + delta;
        semitones =
          semitones < -kNoteRange ? -kNoteRange : (semitones > kNoteRange ? kNoteRange : semitones);
        ui.setStep(ui.track, step_, lane_, noteWord(semitones));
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
    ui.setStep(ui.track, step_, lane_, fxWord((StepFx)type, value));
    return true;
}

bool StepsPage::strip(Ui& ui, int track, int step, bool down)
{
    if (!down)
        return true;
    step_ = step;
    // Shift + pad wipes the step's lock without having to go there first.
    if (ui.shift)
        ui.setStep(track, step, lane_, 0);
    return true;
}

void StepsPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    home_->refreshLanes(ui);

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
    snprintf(text,
             sizeof(text),
             "Track %d  step %d  %s",
             ui.track + 1,
             step_ + 1,
             value[0] ? value : "empty");
    g.colour(colour::kText);
    g.text(kFontRegular14, Gfx::kWidth - 16, kBodyTop + 8, text, kRight);

    const int x0 = HomePage::kWaveX;
    for (int t = 0; t < kTracks; t++)
    {
        const TrackView& view = ui.engine->track(t);
        const TrackState state = view.state.load();
        const uint32_t length = view.length.load();
        const int y = kRowTop + t * kRowStep;
        const bool selected = t == ui.track;
        const uint32_t back = selected ? colour::kPanel : colour::kBlack;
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

        // The loop itself, faint, cut into its eight steps: the locks are written on the tape.
        // (As bars it's four to a step, the way the tracker's sample strip is four to a row.)
        g.colour(colour::kDim);
        home_->drawLane(ui, t, x0, y + 9, 4 * kSteps);
        if (!HomePage::barsStyle(ui))
        {
            g.colour(back);
            for (int s = 1; s < kSteps; s++)
                g.rect(x0 + s * kCell - 1, y + 9, 2, HomePage::kLaneHeight);
        }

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
            g.outline(x0 + step_ * kCell, y + 3, kCell, 72);
        }
        // The tape head. On a retouched step it visibly leaves the clock and comes back.
        g.colour(colour::kAmber);
        g.rect(
          x0 + (int)((uint64_t)view.position.load() * HomePage::kLaneWidth / length), y + 5, 2, 68);
    }
}

void StepsPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    const int now = ui.steps[ui.track][step_][lane_];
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
        if (t == ui.track && ui.blink(300))
            level[t][step_] = level[t][step_] == led::kBright ? led::kDim : led::kBright;
    }
}

// -- Scenes ------------------------------------------------------------------------------------
bool ScenePage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    cursor_ = index;
    char text[48];
    const bool used = ui.engine->scene(index).used.load() != 0;
    if (ui.shift || !used)
    {
        // An empty slot takes what's playing now, so building a set is one press a scene.
        ui.engine->post(Engine::kSceneStore, 0, index);
        snprintf(text, sizeof(text), used ? "Scene %d stored again" : "Scene %d stored", index + 1);
    }
    else
    {
        ui.engine->post(Engine::kSceneLaunch, 0, index);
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

void ScenePage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const EngineView& view = ui.engine->view();
    const int current = view.scene.load(), pending = view.scenePending.load();
    const int rowTop = kBodyTop + 76, rowStep = 82;

    // A row is a track here too.
    g.colour(colour::kPanel);
    g.rect(0, rowTop + ui.track * rowStep, Gfx::kWidth, rowStep - 6);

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
            // Filled: plays. Hollow: stopped. Grey: muted.
            g.colour((flags & Scene::kMuted) != 0 || !hasLoop ? colour::kMid : colour::kWhite);
            if ((flags & Scene::kPlaying) != 0)
                g.rect(x + 10, y + 10, 14, 14);
            else
                g.outline(x + 10, y + 10, 14, 14);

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
                    g.text(kFontRegular12, x + 32 + d * 10, y + 9, letter);
            }
            // Its step locks, as one mark for each run of locked steps.
            for (int s = 0; s < kSteps; s++)
            {
                auto locked = [&](int step)
                {
                    return (scene.steps[t][step][0].load() | scene.steps[t][step][1].load() |
                            scene.steps[t][step][2].load()) != 0;
                };
                if (!locked(s))
                    continue;
                int end = s;
                while (end + 1 < kSteps && locked(end + 1))
                    end++;
                g.rect(x + 10 + s * 10, y + 38, (end - s + 1) * 10 - 2, 4);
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
        snprintf(text[k], 14, ui.shift || !used ? "Store %d" : "Scene %d", k + 1);
        lit[k] = k == current;
    }
}

void ScenePage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

} // namespace looper
