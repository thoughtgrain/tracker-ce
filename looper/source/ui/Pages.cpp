#include "Pages.h"

#include "FxPresets.h"

#include "Platform.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr int kBodyTop = 32;
constexpr int kLaneStep = 102;
constexpr int kWaveX = HomePage::kWaveX;

void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}

const char* stateWord(TrackState state, bool closing, bool muted)
{
    switch (state)
    {
        case TrackState::kEmpty: return "Empty";
        case TrackState::kCountIn: return "Count";
        case TrackState::kRecording: return closing ? "To bar" : "Rec";
        case TrackState::kOverdubbing: return "Dub";
        case TrackState::kPlaying: return muted ? "Muted" : "Play";
        case TrackState::kStopped: return "Stop";
        case TrackState::kLoading: return "Load";
    }
    return "";
}

// A value bar the way the Tracker draws them: a dim track with a bright fill.
} // namespace

// -- Home --------------------------------------------------------------------------------------
void HomePage::enter(Ui&)
{
    clearArmed_ = -1;
}

// How many frames the lane's width stands for. A loop fills its lane; a take in progress
// grows into whole bars (or, before there is a bar, into a doubling window).
uint32_t HomePage::span(Ui& ui, int track) const
{
    const TrackView& view = ui.engine->track(track);
    const uint32_t length = view.length.load();
    if (view.state.load() != TrackState::kRecording)
        return length;
    const uint32_t bar = ui.engine->view().barFrames.load();
    if (bar > 0)
        return (length / bar + 1) * bar;
    uint32_t window = 4 * 44100;
    while (window < length)
        window *= 2;
    return window;
}

// How tall a sample of a given size is drawn (index: its magnitude / 256). A gentle curve, so
// quiet playing is visible without flattening loud playing into a block.
static const uint8_t* heightCurve()
{
    static uint8_t curve[129];
    if (curve[128] == 0)
    {
        for (int i = 0; i <= 128; i++)
            curve[i] =
              (uint8_t)(powf((float)i / 128.0f, 0.6f) * (float)(HomePage::kLaneHeight / 2 - 1) +
                        0.5f);
    }
    return curve;
}

// The simplified picture: a stretch of a loop as kBars rounded bars, each as tall as that slice
// is loud. Measured from the samples, so a zoomed view shows what it's zoomed on.
void HomePage::measureBars(const Engine& engine,
                           int track,
                           uint32_t start,
                           uint32_t frames,
                           uint32_t length,
                           uint8_t* out)
{
    const uint8_t* curve = heightCurve();
    const uint8_t* peaks = engine.peaks(track);
    const uint32_t stride = frames / kBars / 96 + 1; // at most 96 samples a bar
    for (int b = 0; b < kBars; b++)
    {
        const uint32_t from = start + (uint32_t)((uint64_t)b * frames / kBars);
        uint32_t to = start + (uint32_t)((uint64_t)(b + 1) * frames / kBars);
        to = to > length ? length : to;
        int loudest = 0;
        bool sampled = from < to;
        for (uint32_t f = from; f < to && sampled; f += stride)
        {
            const uint16_t chunk = engine.chunkOf(track, f >> kChunkShift);
            if (chunk == kNoChunk)
            {
                sampled = false; // on the card: the peak table knows
                break;
            }
            const int16_t* frame = engine.chunkMemory(chunk) + 2 * (f & kChunkMask);
            const int v = (frame[0] + frame[1]) / 2;
            loudest = (v < 0 ? -v : v) > loudest ? (v < 0 ? -v : v) : loudest;
        }
        if (!sampled && from < to)
        {
            loudest = 0;
            for (uint32_t c = from >> Engine::kPeakShift; c <= (to - 1) >> Engine::kPeakShift; c++)
                loudest = peaks[c] * 128 > loudest ? peaks[c] * 128 : loudest;
        }
        out[b] = curve[(loudest > 32767 ? 32767 : loudest) >> 8];
    }
}

void HomePage::drawOutline(Gfx& g,
                           int x,
                           int middle,
                           int width,
                           int half,
                           int full,
                           const uint8_t* bars)
{
    for (int side = -1; side <= 1; side += 2)
    {
        g.beginStrip(14);
        for (int b = 0; b < kBars; b++)
            g.point(x + (b * width + width / 2) / kBars,
                    middle + side * (1 + bars[b] * half / full));
        g.endStrip();
    }
}

// The waveform of a stretch of a loop: the lowest and highest sample of each column, the way a
// sample editor draws it. Where the audio is on the card rather than in memory the peak table
// stands in (one loudest value per 512 frames, no sign), so those columns are symmetric.
void HomePage::measureWave(const Engine& engine,
                           int track,
                           uint32_t start,
                           uint32_t frames,
                           uint32_t length,
                           uint8_t* bits)
{
    memset(bits, 0, kLaneBytes);
    const uint8_t* curve = heightCurve();
    const uint8_t* peaks = engine.peaks(track);
    const int middle = kLaneHeight / 2;
    // At most 48 samples a column: enough to catch the shape, cheap enough for one pass.
    const uint32_t stride = frames / kLaneWidth / 48 + 1;
    int prevTop = middle, prevBottom = middle;
    for (int x = 0; x < kLaneWidth; x++)
    {
        const uint32_t from = start + (uint32_t)((uint64_t)x * frames / kLaneWidth);
        uint32_t to = start + (uint32_t)((uint64_t)(x + 1) * frames / kLaneWidth);
        if (from >= length)
            break;
        to = to <= from ? from + 1 : (to > length ? length : to);
        int low = 32767, high = -32768;
        bool sampled = true;
        for (uint32_t f = from; f < to; f += stride)
        {
            const uint16_t chunk = engine.chunkOf(track, f >> kChunkShift);
            if (chunk == kNoChunk)
            {
                sampled = false;
                break;
            }
            const int16_t* frame = engine.chunkMemory(chunk) + 2 * (f & kChunkMask);
            const int v = (frame[0] + frame[1]) / 2;
            low = v < low ? v : low;
            high = v > high ? v : high;
        }
        if (!sampled)
        {
            int loudest = 0;
            for (uint32_t c = from >> Engine::kPeakShift; c <= (to - 1) >> Engine::kPeakShift; c++)
                loudest = peaks[c] * 128 > loudest ? peaks[c] * 128 : loudest;
            high = loudest > 32767 ? 32767 : loudest;
            low = -high;
        }
        auto row = [&](int v)
        {
            const int h = curve[(v < 0 ? -v : v) >> 8];
            return v < 0 ? middle + h : middle - h;
        };
        int top = row(high), bottom = row(low);
        // Joined to the column before, so a slow wave is a line and not a row of dots.
        if (x > 0)
        {
            top = top > prevBottom ? prevBottom : top;
            bottom = bottom < prevTop ? prevTop : bottom;
        }
        prevTop = row(high);
        prevBottom = row(low);
        const uint8_t mask = (uint8_t)(0x80 >> (x & 7));
        for (int y = top; y <= bottom; y++)
            bits[y * kLaneStride + (x >> 3)] |= mask;
    }
}

bool HomePage::clearPressed(Ui& ui, int track, bool all)
{
    const int want = all ? kTracks : track;
    if (clearArmed_ == want && ui.nowMs - clearArmedMs_ < 2000)
    {
        clearArmed_ = -1;
        // A cleared loop gives its name up with its audio.
        if (all)
        {
            ui.engine->post(Engine::kClearAll);
            memset(ui.loopName, 0, sizeof(ui.loopName));
        }
        else
        {
            ui.engine->post(Engine::kClear, (uint8_t)track);
            ui.loopName[track][0] = 0;
        }
        ui.say(all ? "All loops cleared" : "Loop cleared. Clear again resets its effects");
        return true;
    }
    // Clear on a loop that's already empty goes one further: the effects, knobs, modulators
    // and patterns it still has go back to how they start, so the next take or bounce into
    // it is clean. Armed the same way, with its own number so it can't follow from a clear.
    const bool empty = !all && ui.engine->track(track).state.load() == TrackState::kEmpty;
    if (empty && clearArmed_ == kTracks + 1 + track && ui.nowMs - clearArmedMs_ < 2000)
    {
        clearArmed_ = -1;
        ui.engine->post(Engine::kResetLoop, (uint8_t)track);
        ui.loopName[track][0] = 0;
        ui.say("Loop reset: effects, knobs, modulators and patterns");
        return true;
    }
    clearArmed_ = empty ? kTracks + 1 + track : want;
    clearArmedMs_ = ui.nowMs;
    ui.say(all ? "Press again to clear ALL loops"
               : (empty ? "Empty. Press again to reset its effects and knobs"
                        : "Press again to clear this loop"));
    return true;
}

void HomePage::directionPressed(Ui& ui, int track)
{
    static const char* const kSaid[kDirectionCount] = {
        "Forwards", "Reverse", "Ping-pong: there and back", "Random: a step of the loop at a time"
    };
    const int next = (ui.params[track][kTapeDirection] + 1) % kDirectionCount;
    ui.setParam(track, kTapeDirection, next);
    ui.say(kSaid[next]);
}

// Rec, the first screen key and the first pad of a row all come here.
void HomePage::livePressed(Ui& ui, int track)
{
    const bool on = ui.params[track][kTapeLive] == 0;
    ui.setParam(track, kTapeLive, on ? 1 : 0);
    ui.say(on ? "Live: the input plays through this loop's effects" : "Live off");
}

void HomePage::recordPressed(Ui& ui, int track)
{
    const uint8_t* p = ui.params[track];
    if (ui.engine->track(track).state.load() == TrackState::kPlaying &&
        (p[kTapeSlice] != 0 || p[kTapeDirection] == kDirRandom))
        ui.say("Overdub needs Slice off and a direction other than Rnd");
    else if (ui.engine->track(track).state.load() == TrackState::kEmpty && ui.engine->view().freeFrames.load() < 22050)
        ui.say("Loop memory is full");
    else
        ui.engine->post(Engine::kRecord, (uint8_t)track);
}

bool HomePage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    const uint8_t track = (uint8_t)ui.track;
    const TrackView& view = ui.engine->track(ui.track);
    if (ui.shift)
    {
        switch (index)
        {
            case 1: ui.engine->post(Engine::kTransport); return true;
            case 4: return clearPressed(ui, ui.track, true);
            default: return false;
        }
    }
    switch (index)
    {
        case 0: recordPressed(ui, ui.track); return true;
        case 1:
            // A track with no loop has nothing to stop: the key makes it live instead.
            if (view.state.load() == TrackState::kEmpty)
                livePressed(ui, ui.track);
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
        case 4: return clearPressed(ui, ui.track, false);
        case 5: {
            tempoFocus_ = true;
            if (ui.engine->view().barFrames.load() != 0)
            {
                ui.say("The loops set the tempo now");
                return true;
            }
            // Three taps or more set the tempo from their spacing.
            if (taps_ > 0 && ui.nowMs - tapMs_[(taps_ - 1) & 3] > 2000)
                taps_ = 0;
            tapMs_[taps_ & 3] = ui.nowMs;
            taps_++;
            if (taps_ >= 3)
            {
                const uint32_t first = tapMs_[(taps_ - 3) & 3];
                const uint32_t gap = (ui.nowMs - first) / 2;
                if (gap > 0)
                    ui.setGlobal(kTempo, (int)(60000 / gap));
            }
            return true;
        }
        case 6: ui.setGlobal(kMetronome, ui.globals[kMetronome] ? 0 : 1); return true;
        case 7: tempoFocus_ = false; return true;
    }
    return false;
}

bool HomePage::encoder(Ui& ui, int delta)
{
    if (tempoFocus_)
    {
        if (ui.engine->view().barFrames.load() != 0)
        {
            ui.say("The loops set the tempo now");
            return true;
        }
        ui.setGlobal(kTempo, ui.globals[kTempo] + delta);
        return true;
    }
    ui.setParam(ui.track, kLevel, ui.params[ui.track][kLevel] + delta);
    return true;
}

uint32_t trimPoint(const Ui& ui, int track, int which)
{
    return which == 0 ? trimUnits(ui.params[track][kTrimStart], ui.params[track][kTrimStartFine])
                      : trimUnits(ui.params[track][kTrimEnd], ui.params[track][kTrimEndFine]);
}

void setTrim(Ui& ui, int track, uint32_t from, uint32_t to)
{
    auto set = [&](int which, uint32_t units)
    {
        ui.setParam(track, which == 0 ? kTrimStart : kTrimEnd, (int)(units / 200));
        ui.setParam(track, which == 0 ? kTrimStartFine : kTrimEndFine, (int)(units % 200));
    };
    // The end first when the new stretch lies past the old one, so the start never passes it.
    const bool endFirst = from >= trimPoint(ui, track, 1);
    set(endFirst ? 1 : 0, endFirst ? to : from);
    set(endFirst ? 0 : 1, endFirst ? from : to);
}

// One pad is a place and two are a span. A pad alone jumps the loop to that eighth, in time.
// Two held in a row make the loop play only what lies between them, still on the bar clock,
// so letting go puts it back where it would have been. With Shift the span stays, and it is
// then the loop's Start and End like any set on the Edit page: a scene stores it, the project
// keeps it. Either end pad of a span that's staying lets it go.
bool HomePage::strip(Ui& ui, int track, int step, bool down)
{
    const uint8_t bit = (uint8_t)(1 << step);
    constexpr uint32_t kEighth = kTrimUnits / 8;
    char text[64];
    if (!down)
    {
        padsDown_[track] = (uint8_t)(padsDown_[track] & ~bit);
        const bool two = (padsDown_[track] & (padsDown_[track] - 1)) != 0;
        if (spanHeld_[track] && !two)
        {
            spanHeld_[track] = false;
            if (!spanKept_[track])
                setTrim(ui, track, back_[track].from, back_[track].to);
        }
        return true;
    }
    if (ui.engine->track(track).length.load() == 0)
    {
        ui.say("Nothing recorded on this loop yet");
        return true;
    }
    const uint8_t others = (uint8_t)(padsDown_[track] & ~bit);
    padsDown_[track] = (uint8_t)(padsDown_[track] | bit);
    const uint32_t from = trimPoint(ui, track, 0), to = trimPoint(ui, track, 1);
    if (others != 0)
    {
        int first = 0;
        while ((others & (1 << first)) == 0)
            first++;
        const int low = first < step ? first : step, high = first < step ? step : first;
        if (!spanHeld_[track])
            back_[track] = { from, to };
        if (ui.shift && !spanKept_[track])
        {
            before_[track] = back_[track];
            haveBefore_[track] = true;
        }
        spanHeld_[track] = true;
        spanKept_[track] = ui.shift;
        setTrim(ui, track, (uint32_t)low * kEighth, (uint32_t)(high + 1) * kEighth);
        snprintf(text,
                 sizeof(text),
                 ui.shift ? "Loop %d stays on eighths %d to %d" : "Loop %d: eighths %d to %d",
                 track + 1,
                 low + 1,
                 high + 1);
        ui.say(text);
        return true;
    }
    const bool trimmed = from != 0 || to != kTrimUnits;
    if (trimmed && from % kEighth == 0 && to % kEighth == 0 &&
        ((uint32_t)step == from / kEighth || (uint32_t)step + 1 == to / kEighth))
    {
        // An end of a span that stayed: the loop goes back to what it played before it.
        const Span whole;
        const Span& then = haveBefore_[track] ? before_[track] : whole;
        setTrim(ui, track, then.from, then.to);
        spanKept_[track] = haveBefore_[track] = false;
        snprintf(text, sizeof(text), "Loop %d: the span is let go", track + 1);
        ui.say(text);
        return true;
    }
    ui.engine->post(Engine::kJump, (uint8_t)track, step);
    return true;
}

void HomePage::refreshBars(Ui& ui)
{
    // Live tracks scroll: a bar every 60 ms, so the row holds about four seconds.
    if (ui.nowMs - liveMs_ >= 60)
    {
        liveMs_ = ui.nowMs;
        for (int i = 0; i < kTracks; i++)
        {
            const TrackView& view = ui.engine->track(i);
            memmove(live_[i], live_[i] + 1, kBars - 1);
            live_[i][kBars - 1] =
              view.live.load() ? (uint8_t)(view.level.load() * (kLaneHeight / 2 - 1) / 255) : 0;
        }
    }
    // At most one row is measured again per frame, and a take in progress a few times a
    // second: measuring reads the samples.
    const bool wave = ui.globals[kLaneStyle] == 1;
    if (style_ != ui.globals[kLaneStyle])
    {
        style_ = (uint8_t)ui.globals[kLaneStyle];
        for (int i = 0; i < kTracks; i++)
            serial_[i] = ~0u;
    }
    for (int n = 0; n < kTracks; n++)
    {
        const int i = (int)((ui.nowMs / 16 + (uint32_t)n) % kTracks);
        const TrackView& view = ui.engine->track(i);
        const uint32_t serial = view.peakSerial.load();
        const uint32_t frames = span(ui, i);
        const bool recording = view.state.load() == TrackState::kRecording ||
                               view.state.load() == TrackState::kOverdubbing;
        // The waveform costs more to measure and has to be sent to the display, so a take
        // in progress refreshes it less often than the bars.
        if ((serial != serial_[i] || frames != span_[i]) &&
            (!recording || ui.nowMs - builtMs_[i] > (wave ? 250u : 120u)))
        {
            serial_[i] = serial;
            span_[i] = frames;
            builtMs_[i] = ui.nowMs;
            const uint32_t length = view.length.load();
            memset(bars_[i], 0, sizeof(bars_[i]));
            if (length > 0 && frames > 0)
            {
                if (wave)
                {
                    // Each loop keeps its own picture in the display's memory, after the
                    // one the one-loop page uses.
                    measureWave(*ui.engine, i, 0, frames, length, bits_);
                    ui.gfx->upload(
                      Gfx::kBitmapBase + (uint32_t)(1 + i) * kLaneBytes, bits_, kLaneBytes);
                }
                else
                {
                    measureBars(*ui.engine, i, 0, frames, length, bars_[i]);
                }
            }
            break;
        }
    }
}

void HomePage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const uint32_t bar = ui.engine->view().barFrames.load();
    refreshBars(ui);

    for (int i = 0; i < kTracks; i++)
    {
        const TrackView& view = ui.engine->track(i);
        const TrackState state = view.state.load();
        const bool muted = view.muted.load();
        const uint32_t length = view.length.load();
        const int y = kBodyTop + i * kLaneStep;
        const bool red = state == TrackState::kRecording || state == TrackState::kOverdubbing ||
                         state == TrackState::kCountIn;
        const bool selected = i == ui.track;

        if (i >= ui.trackCount())
        {
            // Switched off by the Loops setting on the System page.
            char number[4];
            snprintf(number, sizeof(number), "%d", i + 1);
            g.colour(colour::kDim);
            g.text(kFontBold17, 16, y + 10, number);
            g.text(kFontRegular14, 40, y + 12, "Off");
            continue;
        }
        if (selected)
        {
            g.colour(colour::kPanel);
            g.rect(0, y, Gfx::kWidth, kLaneStep - 4);
            g.colour(colour::kWhite);
            g.rect(0, y, 4, kLaneStep - 4);
        }

        char text[24];
        snprintf(text, sizeof(text), "%d", i + 1);
        g.colour(selected ? colour::kWhite : colour::kMid);
        g.text(kFontBold17, 16, y + 10, text);
        g.colour(red ? colour::kRed : (state == TrackState::kPlaying && !muted ? colour::kText : colour::kMid));
        const bool live = view.live.load() && state == TrackState::kEmpty;
        if (live)
            g.colour(muted ? colour::kMid : colour::kAmber);
        g.text(kFontRegular14,
               40,
               y + 12,
               live ? (muted ? "Muted" : "Live") : stateWord(state, view.closing.load(), muted));

        if (view.armed.load() == 2)
        {
            snprintf(text, sizeof(text), "waits");
        }
        else if (view.armed.load() == 1)
        {
            snprintf(text, sizeof(text), "to spot");
        }
        else if (state == TrackState::kCountIn && bar > 0)
        {
            const uint32_t beat = bar / 4;
            snprintf(text, sizeof(text), "in %u", (unsigned)(view.countIn.load() / (beat ? beat : 1) + 1));
        }
        else if (live)
        {
            static const char* const kFrom[] = { "input", "input", "loops", "in + loops" };
            snprintf(text, sizeof(text), "%s", kFrom[ui.params[i][kTapeLive] & 3]);
        }
        else if (length == 0)
            text[0] = 0;
        else if (bar > 0 && state != TrackState::kRecording)
            snprintf(text, sizeof(text), "%u bar%s", (unsigned)(length / bar), length / bar == 1 ? "" : "s");
        else
            snprintf(text, sizeof(text), "%u.%u s", (unsigned)(length / 44100), (unsigned)(length % 44100 / 4410));
        g.colour(colour::kMid);
        g.text(kFontRegular12, 16, y + 40, text);
        // A loop running backwards says so: tracks can each go their own way.
        static const char* const kWays[kDirectionCount] = { "", "rev", "pong", "rnd" };
        const uint8_t direction = ui.params[i][kTapeDirection] % kDirectionCount;
        const bool backward = view.backward.load();
        if (length > 0 && (direction != kDirForward || backward))
        {
            g.colour(colour::kAmber);
            g.text(kFontRegular12,
                   16 + g.textWidth(kFontRegular12, text) + 8,
                   y + 40,
                   direction != kDirForward ? kWays[direction] : "rev");
        }

        // The loop's level, as a number and as a bar up the lane's left edge, on every lane:
        // a mix is four of these side by side, and the Level key only shows the selected one.
        {
            const int level = ui.params[i][kLevel];
            char number[8];
            snprintf(number, sizeof(number), "%d", level);
            g.colour(selected ? colour::kWhite : colour::kMid);
            g.text(kFontRegular12, 100, y + 40, number, kRight);
            const int tall = kLaneHeight * level / kParams[kLevel].max;
            g.colour(colour::kPanel);
            g.rect(kWaveX - 8, y + 17, 3, kLaneHeight);
            g.colour(muted ? colour::kMid : (selected ? colour::kWhite : colour::kText));
            g.rect(kWaveX - 8, y + 17 + kLaneHeight - tall, 3, tall);
        }

        // (Its two effects by name, in order, lit when they're doing something; then a
        // mark for a tape that's been changed and one for modulators.)
        static const char* const kShort[kFxKindCount] = { "-",    "Filt", "Grain", "Drive", "Reso",
                                                          "Lofi", "Trem", "Chor",  "Fold" };
        static const uint8_t kLetterOf[kFxKindCount] = { 0, 2, 1, 3, 2, 3, 3, 3, 3 };
        bool active[6];
        chainActivity(ui.params[i], active);
        int at = 16;
        for (int slot = 0; slot < 2; slot++)
        {
            const uint8_t kind = ui.params[i][slot == 0 ? kFx1Type : kFx2Type] % kFxKindCount;
            g.colour(kind != kFxOff && active[kLetterOf[kind]] ? colour::kAmber : colour::kDim);
            g.text(kFontRegular12, at, y + 64, kShort[kind]);
            at += g.textWidth(kFontRegular12, kShort[kind]) + 7;
        }
        if (active[0])
        {
            g.colour(colour::kAmber);
            g.text(kFontRegular12, at, y + 64, "T");
            at += 12;
        }
        if (ui.modLinks(i) != 0)
        {
            g.colour(colour::kAmber);
            g.text(kFontRegular12, at, y + 64, "M");
        }
        // The loop as 64 rounded bars, eight to a step, each as tall as that slice is loud:
        // the pattern editor's sample strip on its side. Red is recording, grey is a loop
        // that's stopped or muted. The head follows the tape, so it shows the direction.
        const int waveY = y + 17;
        if (live)
        {
            // Nothing is kept, so there's no loop to draw: the last few seconds of what the
            // track put out instead, newest on the right.
            constexpr int kSlot = kLaneWidth / kBars;
            constexpr int kRadius16 = kSlot * 16 * 3 / 10, kRadius = (kRadius16 + 8) / 16;
            const int middle = waveY + kLaneHeight / 2;
            g.colour(muted ? colour::kMid : colour::kAmber);
            if (ui.globals[kLaneStyle] == 2)
            {
                drawOutline(g,
                            kWaveX,
                            middle,
                            kLaneWidth,
                            kLaneHeight / 2 - 1,
                            kLaneHeight / 2 - 1,
                            live_[i]);
            }
            else
            {
                g.beginLines(kRadius16);
                for (int b = 0; b < kBars; b++)
                {
                    const int half = live_[i][b] > kRadius ? live_[i][b] - kRadius : 0;
                    const int cx = kWaveX + (b * kLaneWidth + kLaneWidth / 2) / kBars;
                    g.segment(cx, middle - half, cx, middle + half);
                }
                g.endLines();
            }
        }
        else if (length == 0)
        {
            g.colour(colour::kDim);
            g.rect(kWaveX, waveY + kLaneHeight / 2, kLaneWidth, 1);
        }
        else if (span_[i] > 0)
        {
            g.colour(red ? colour::kRed
                         : (muted || state == TrackState::kStopped ? colour::kMid : colour::kText));
            // Each bar is a line with round ends, a little over half its slot wide. The ends
            // add the line's own half width, so the line itself stops that much short.
            constexpr int kSlot = kLaneWidth / kBars;
            constexpr int kRadius16 = kSlot * 16 * 3 / 10, kRadius = (kRadius16 + 8) / 16;
            const int middle = waveY + kLaneHeight / 2;
            if (ui.globals[kLaneStyle] == 1)
            {
                g.bitmap1(Gfx::kBitmapBase + (uint32_t)(1 + i) * kLaneBytes,
                          kWaveX,
                          waveY,
                          kLaneWidth,
                          kLaneHeight,
                          kLaneStride);
            }
            else if (ui.globals[kLaneStyle] == 2)
            {
                drawOutline(g,
                            kWaveX,
                            middle,
                            kLaneWidth,
                            kLaneHeight / 2 - 1,
                            kLaneHeight / 2 - 1,
                            bars_[i]);
            }
            else
            {
                g.beginLines(kRadius16);
                for (int b = 0; b < kBars; b++)
                {
                    const int half = bars_[i][b] > kRadius ? bars_[i][b] - kRadius : 0;
                    const int cx = kWaveX + (b * kLaneWidth + kLaneWidth / 2) / kBars;
                    g.segment(cx, middle - half, cx, middle + half);
                }
                g.endLines();
            }
            const uint32_t from = trimPoint(ui, i, 0), to = trimPoint(ui, i, 1);
            if (from != 0 || to != kTrimUnits)
            {
                // The part that plays, when it isn't all of it: a bracket over the lane.
                const int a = kWaveX + (int)((uint64_t)from * kLaneWidth / kTrimUnits);
                const int b = kWaveX + (int)((uint64_t)to * kLaneWidth / kTrimUnits);
                g.colour(colour::kAmber);
                g.rect(a, waveY - 5, b - a, 2);
                g.rect(a, waveY - 5, 2, 9);
                g.rect(b - 2, waveY - 5, 2, 9);
            }
            if (state != TrackState::kRecording)
            {
                const uint32_t head = view.position.load();
                const int x = kWaveX + (int)((uint64_t)(head < length ? head : length - 1) *
                                             kLaneWidth / length);
                g.colour(colour::kWhite);
                g.rect(x, waveY - 4, 2, kLaneHeight + 8);
            }
        }
        // Steps that hold a lock, marked under the lane where they act.
        if (length > 0 && state != TrackState::kRecording)
        {
            g.colour(colour::kAmber);
            for (int s = 0; s < kSteps; s++)
            {
                if (ui.anyLock(i, s))
                    g.rect(kWaveX + s * kLaneWidth / kSteps + 2,
                           waveY + kLaneHeight + 6,
                           kLaneWidth / kSteps - 4,
                           3);
            }
        }
        {
            // The loop's name, as a label stuck on the corner of its tape; and after it,
            // which of its eight patterns it's on once that isn't the first, where it's going
            // at the bar line, or the run of them it's stepping through.
            const uint8_t pattern = view.pattern.load(), next = view.patternNext.load();
            char label[40], which[16];
            which[0] = 0;
            if (length == 0)
                ;
            else if (view.chainTo.load() != 0xFF)
                snprintf(which,
                         sizeof(which),
                         "P%d of %d-%d",
                         pattern + 1,
                         view.chainFrom.load() + 1,
                         view.chainTo.load() + 1);
            else if (next != 0xFF)
                snprintf(which, sizeof(which), "P%d>%d", pattern + 1, next + 1);
            else if (pattern != 0)
                snprintf(which, sizeof(which), "P%d", pattern + 1);
            snprintf(label,
                     sizeof(label),
                     "%s%s%s",
                     ui.loopName[i],
                     ui.loopName[i][0] != 0 && which[0] != 0 ? "  " : "",
                     which);
            if (label[0] != 0)
            {
                const int wide = g.textWidth(kFontRegular12, label) + 12;
                g.colour(colour::kBlack);
                g.rect(kWaveX, y + 2, wide, 18);
                g.colour(selected ? colour::kWhite : colour::kText);
                g.text(kFontRegular12, kWaveX + 6, y + 4, label);
            }
        }
        // Output meter down the right edge.
        const int meter = view.level.load() * (kLaneStep - 12) / 255;
        if (meter > 0)
        {
            g.colour(colour::kMid);
            g.rect(Gfx::kWidth - 5, y + kLaneStep - 8 - meter, 3, meter);
        }
    }
}

void HomePage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    if (ui.shift)
    {
        copyLabel(text[1], ui.engine->view().running.load() ? "Stop all" : "Start all");
        copyLabel(text[4], clearArmed_ == kTracks && ui.nowMs - clearArmedMs_ < 2000 ? "Sure?" : "Clear all");
        return;
    }
    const TrackView& view = ui.engine->track(ui.track);
    switch (view.state.load())
    {
        case TrackState::kEmpty: copyLabel(text[0], "Rec"); break;
        case TrackState::kCountIn: copyLabel(text[0], "Cancel"); break;
        case TrackState::kRecording: copyLabel(text[0], "Close"); break;
        case TrackState::kOverdubbing: copyLabel(text[0], "End dub"); break;
        default: copyLabel(text[0], "Overdub"); break;
    }
    lit[0] = view.state.load() == TrackState::kRecording || view.state.load() == TrackState::kOverdubbing;
    if (view.state.load() == TrackState::kEmpty)
    {
        copyLabel(text[1], "Live");
        lit[1] = ui.params[ui.track][kTapeLive] != 0;
    }
    else
        copyLabel(text[1], view.state.load() == TrackState::kStopped ? "Play" : "Stop");
    copyLabel(text[2], "Mute");
    lit[2] = view.muted.load();
    copyLabel(text[3], view.undo.load() == 2 ? "Redo" : "Undo");
    const bool armedNow = (clearArmed_ == ui.track || clearArmed_ == kTracks + 1 + ui.track) &&
                          ui.nowMs - clearArmedMs_ < 2000;
    copyLabel(text[4],
              armedNow ? "Sure?" : (view.state.load() == TrackState::kEmpty ? "Reset" : "Clear"));
    const unsigned tempo = ui.engine->view().tempoTenths.load();
    snprintf(text[5], 14, "%u.%u bpm", tempo / 10, tempo % 10);
    lit[5] = tempoFocus_;
    copyLabel(text[6], "Click");
    lit[6] = ui.globals[kMetronome] != 0;
    snprintf(text[7], 14, "Level %d", ui.params[ui.track][kLevel]);
    lit[7] = !tempoFocus_;
}

// Where each loop is, an eighth at a time. Every page that has no better use for the strips
// shows this, and App makes the pads jump there, so the pads read the same almost everywhere.
void loopLeds(Ui& ui, uint8_t level[kTracks][8])
{
    for (int i = 0; i < kTracks; i++)
    {
        const TrackView& view = ui.engine->track(i);
        const uint32_t length = view.length.load();
        if (length == 0 || view.state.load() == TrackState::kRecording)
            continue;
        const uint32_t eighth = (uint32_t)((uint64_t)view.position.load() * 8 / length);
        const bool playing = view.state.load() != TrackState::kStopped;
        // A loop playing less than all of itself shows which part on its pads.
        const uint32_t from = trimPoint(ui, i, 0), to = trimPoint(ui, i, 1);
        const bool trimmed = from != 0 || to != kTrimUnits;
        for (int s = 0; s < 8; s++)
        {
            const uint32_t a = (uint32_t)s * (kTrimUnits / 8), b = a + kTrimUnits / 8;
            level[i][s] = trimmed && a < to && b > from ? led::kLit : led::kDim;
            if ((uint32_t)s == eighth && playing)
                level[i][s] = led::kBright;
        }
    }
}

void HomePage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

// -- Chain -------------------------------------------------------------------------------------
// A slot's page is the page of whatever effect the selected loop has in it.
void ChainPage::followFx(Ui& ui)
{
    if (fx_ < 0)
        return;
    kind_ = ui.params[ui.track][fx_ == 0 ? kFx1Type : kFx2Type] % kFxKindCount;
    if (fxKnobs(kind_) <= 6)
        second_ = false;
    device_ = kind_ == kFxGrain && second_ ? kDevGrain2 : fxDevice(kind_);
}

Device ChainPage::fxDevice(uint8_t kind)
{
    static constexpr Device kOf[kFxKindCount] = { kDevNone,  kDevFilter,  kDevGrain,
                                                  kDevColor, kDevFilter2, kDevLofi,
                                                  kDevTrem,  kDevChorus,  kDevFold };
    return kOf[kind % kFxKindCount];
}

bool ChainPage::fxOwns(uint8_t kind, int param)
{
    const Device first = fxDevice(kind), d = kParams[param].device;
    return first != kDevNone && (d == first || (first == kDevGrain && d == kDevGrain2));
}

// One of the effect's eight starting points, on one loop: every knob of the effect back to
// where it starts, then the few the preset moves.
void ChainPage::applyPreset(Ui& ui, int track, int preset)
{
    const uint8_t kind = ui.params[track][fx_ == 0 ? kFx1Type : kFx2Type] % kFxKindCount;
    if (kind == kFxOff)
    {
        ui.say("Choose an effect for this slot first");
        return;
    }
    const FxPreset& chosen = kFxPresetTable[kind][preset % kFxPresets];
    for (int p = 0; p < kParamCount; p++)
    {
        if (fxOwns(kind, p))
            ui.setParam(track, (Param)p, kParams[p].def);
    }
    for (const auto& one : chosen.set)
    {
        if (one.param == kEnd)
            break;
        if (fxOwns(kind, one.param))
            ui.setParam(track, (Param)one.param, one.value);
    }
    char text[48];
    snprintf(text, sizeof(text), "%s: %s on loop %d", kFxNames[kind], chosen.name, track + 1);
    ui.say(text);
}

void ChainPage::userPreset(Ui& ui, int track, int slot)
{
    const uint8_t kind = ui.params[track][fx_ == 0 ? kFx1Type : kFx2Type] % kFxKindCount;
    if (kind == kFxOff || ui.userPresets == nullptr)
    {
        ui.say("Choose an effect for this slot first");
        return;
    }
    UserPreset& preset = ui.userPresets->at(kind, slot);
    userSlot_ = (int8_t)slot;
    char text[48];
    if (preset.used)
    {
        for (int p = 0; p < kParamCount; p++)
        {
            if (fxOwns(kind, p))
                ui.setParam(track, (Param)p, kParams[p].def);
        }
        for (int k = 0; k < preset.count; k++)
        {
            if (fxOwns(kind, preset.param[k]))
                ui.setParam(track, (Param)preset.param[k], preset.value[k]);
        }
        snprintf(text, sizeof(text), "%s: %s on loop %d", kFxNames[kind], preset.name, track + 1);
        ui.say(text);
        return;
    }
    // An empty slot takes this loop's settings for the effect, as they are now.
    preset.count = 0;
    for (int p = 0; p < kParamCount && preset.count < UserPreset::kKnobs; p++)
    {
        if (!fxOwns(kind, p))
            continue;
        preset.param[preset.count] = (uint8_t)p;
        preset.value[preset.count] = ui.params[track][p];
        preset.count++;
    }
    preset.used = 1;
    preset.name[0] = 0; // typed from nothing; left empty it becomes "User n"
    // Saved once the name is in: the keyboard comes back here, and draw() sees it done.
    naming_ = true;
    ui.askName("Preset name", preset.name, UserPreset::kName);
}

// Shift + Delete with the Effect column chosen: the user preset last touched is emptied.
bool ChainPage::deleteUserPreset(Ui& ui, Button button, bool down)
{
    if (button != kBtnDelete || !ui.shift || fx_ < 0 || column_[device_] != 0 || kind_ == kFxOff ||
        userSlot_ < 0 || ui.userPresets == nullptr)
        return false;
    if (!down)
        return true;
    UserPreset& preset = ui.userPresets->at(kind_, userSlot_);
    if (!preset.used)
        return false;
    char text[48];
    snprintf(text, sizeof(text), "%s preset %s deleted", kFxNames[kind_], preset.name);
    preset.used = 0;
    preset.name[0] = 0;
    ui.say(ui.userPresets->save() ? text : "Couldn't write to the card");
    return true;
}

// How many knobs an effect has: more than six is two pages.
int ChainPage::fxKnobs(uint8_t kind)
{
    const Device first = fxDevice(kind);
    int count = 0;
    for (int p = 0; p < kParamCount; p++)
    {
        const Device d = kParams[p].device;
        if (first != kDevNone && (d == first || (first == kDevGrain && d == kDevGrain2)))
            count++;
    }
    return count;
}

int ChainPage::columns(Param out[8]) const
{
    if (fx_ >= 0)
    {
        // The effect's knobs, six to a page beside the column that chooses it: the eighth
        // key is Reset. An effect with two devices' worth of knobs runs them together.
        const Device first = fxDevice(kind_);
        const Device more = first == kDevGrain ? kDevGrain2 : kDevNone;
        int count = 0, seen = 0;
        out[count++] = fx_ == 0 ? kFx1Type : kFx2Type;
        for (int pass = 0; pass < 2 && first != kDevNone; pass++)
        {
            const Device d = pass == 0 ? first : more;
            for (int p = 0; p < kParamCount && d != kDevNone; p++)
            {
                if (kParams[p].device != d)
                    continue;
                if (seen / 6 == (second_ ? 1 : 0) && count < 7)
                    out[count++] = (Param)p;
                seen++;
            }
        }
        return count;
    }
    if (device_ == kDevMotion)
    {
        // First the list of the loop's four modulators, chosen like any other list on a
        // page. Then the knobs of the one chosen, which depend on what kind it is: a wave
        // has its speed, Follow has what it listens to and how it's smoothed. What it moves
        // isn't here: that's set on the knobs themselves.
        static constexpr uint8_t kWave[] = { kLfoType, kLfoRate, kLfoSync };
        static constexpr uint8_t kFollow[] = { kLfoType, kLfoSource, kLfoRise, kLfoFall };
        const int count = follow_ ? 4 : 3;
        out[0] = kSlotColumn;
        for (int c = 0; c < count; c++)
            out[c + 1] = modParam(slot_, follow_ ? kFollow[c] : kWave[c]);
        return count + 1;
    }
    if (device_ == kDevMix)
    {
        // The loop's place in the mix, then its three sends to the shared effects.
        static constexpr Param kMix[] = { kLevel, kPan, kEchoMix, kSpaceSend, kModSend };
        for (int c = 0; c < 5; c++)
            out[c] = kMix[c];
        return 5;
    }
    int count = 0;
    for (int p = 0; p < kParamCount && count < 7; p++)
    {
        if (kParams[p].device == device_)
            out[count++] = (Param)p;
    }
    return count;
}

Param ChainPage::selected() const
{
    Param list[8];
    const int count = columns(list);
    return list[column_[device_] < count ? column_[device_] : 0];
}

bool ChainPage::key(Ui& ui, int index, bool down)
{
    followFx(ui);
    if (!down)
    {
        if (held_ == index)
            held_ = -1;
        return true;
    }
    Param list[8];
    const int count = columns(list);
    if (index < count)
    {
        column_[device_] = (uint8_t)index;
        held_ = (int8_t)index;
        link_ = 0;
        return true;
    }
    if (device_ == kDevMotion && (index == 5 || index == 6))
    {
        // What the modulator moves, set here where the modulator is: key 6 has the list of
        // the loop's knobs, key 7 how far this modulator moves the one under the cursor.
        link_ = (int8_t)(index - 4);
        return true;
    }
    if (fx_ >= 0 && kind_ == kFxGrain && index == (count <= 6 ? 6 : 7) && second_ && ui.shift &&
        ui.track < kTracks)
    {
        // Freeze, in the line of Clouds: the grains stop following the loop and stay on
        // what's under the head now. On a live track nothing new comes in while it's on.
        const bool to = !frozen_[ui.track];
        frozen_[ui.track] = to;
        ui.engine->post(Engine::kGrainFreeze, (uint8_t)ui.track, to ? 1 : 0);
        ui.say(frozen_[ui.track] ? "Grains frozen where the loop was"
                                 : "Grains follow the loop again");
        return true;
    }
    if (fx_ >= 0 && kind_ == kFxGrain && index == (count <= 6 ? 6 : 7) && second_)
    {
        pinMode_ = !pinMode_;
        if (!pinMode_)
        {
            for (int t = 0; t < kTracks; t++)
            {
                pinned_[t] = -1;
                pinLatched_[t] = false;
                ui.engine->post(Engine::kGrainPin, (uint8_t)t, -1);
            }
        }
        ui.say(pinMode_ ? "Pads place the grains. Shift and a pad holds them there"
                        : "Grains follow the loop again");
        return true;
    }
    // The Mix page has room for the two things a mixer has beside its faders.
    if (device_ == kDevMix && (index == 5 || index == 6))
    {
        if (index == 5)
            ui.engine->post(Engine::kMute, (uint8_t)ui.track);
        else
            ui.solo();
        return true;
    }
    if (index == 7)
    {
        // Back to how the device starts: on this track, or with Shift on all four.
        for (int t = 0; t < kTracks; t++)
        {
            if (!ui.shift && t != ui.track)
                continue;
            if (device_ == kDevMotion)
            {
                // A modulator starts with nothing linked to it. All six of its knobs go
                // back, whichever are on show.
                for (int f = 0; f < kLfoFieldCount; f++)
                    ui.setParam(t, modParam(slot_, f), kParams[modParam(slot_, f)].def);
                for (int p = 0; p < kParamCount; p++)
                    ui.setMod(t, slot_, (Param)p, 0);
                continue;
            }
            for (int c = 0; c < count; c++)
            {
                ui.setParam(t, list[c], kParams[list[c]].def);
                for (int m = 0; m < kModSlots; m++)
                    ui.setMod(t, m, list[c], 0);
            }
        }
        ui.say(ui.shift ? "Reset on all loops" : "Reset on this loop");
        return true;
    }
    return false;
}

bool ChainPage::button(Ui& ui, Button button, bool down)
{
    if (deleteUserPreset(ui, button, down))
        return true;
    if (button != kBtnLeft && button != kBtnRight)
        return false;
    if (!down)
        return true;
    // With a knob's key held the arrows pick which modulator the encoder is linking.
    if (held_ >= 0 && device_ != kDevMotion)
        slot_ = (uint8_t)((slot_ + (button == kBtnRight ? 1 : kModSlots - 1)) % kModSlots);
    else if (fx_ >= 0)
    {
        // Left and right are the two slots, in the order the loop runs through them.
        fx_ = (int8_t)(button == kBtnRight ? 1 : 0);
        second_ = false;
    }
    else
        device_ = chainStep(device_, button == kBtnRight ? 1 : -1);
    return true;
}

bool ChainPage::encoder(Ui& ui, int delta)
{
    followFx(ui);
    Param list[8];
    const int count = columns(list);
    if (held_ >= 0 && held_ < count && device_ != kDevMotion)
    {
        // The knob's key is held: the encoder sets how far the modulator moves this knob,
        // either way from where the knob is. Zero unlinks it.
        const Param knob = list[held_];
        if (!modulatable(knob))
        {
            ui.say("A modulator can't move this one");
            return true;
        }
        for (int t = 0; t < kTracks; t++)
        {
            if (ui.shift || t == ui.track)
                ui.setMod(t, slot_, knob, ui.mods[t][slot_][knob] + delta);
        }
        return true;
    }
    if (device_ == kDevMotion && link_ != 0)
    {
        Param knobs[kParamCount];
        const int offered = targets(ui, knobs);
        if (offered == 0)
            return true;
        if (target_ >= offered)
            target_ = (uint8_t)(offered - 1);
        if (link_ == 1)
        {
            const int to = target_ + (delta > 0 ? 1 : -1);
            target_ = (uint8_t)(to < 0 ? 0 : (to >= offered ? offered - 1 : to));
        }
        else
        {
            for (int t = 0; t < kTracks; t++)
            {
                if (ui.shift || t == ui.track)
                    ui.setMod(t, slot_, knobs[target_], ui.mods[t][slot_][knobs[target_]] + delta);
            }
        }
        return true;
    }
    const Param id = selected();
    if (id == kSlotColumn)
    {
        const int to = slot_ + delta;
        slot_ = (uint8_t)(to < 0 ? 0 : (to >= kModSlots ? kModSlots - 1 : to));
        follow_ = ui.params[ui.track][modParam(slot_, kLfoType)] == 6;
        return true;
    }
    if (id == kFx1Type || id == kFx2Type)
    {
        // A loop has one of each effect, so the list steps over the one the other slot
        // holds. (Shift with FX1 or FX2 swaps the two slots.)
        const Param other = id == kFx1Type ? kFx2Type : kFx1Type;
        for (int t = 0; t < kTracks; t++)
        {
            if (!ui.shift && t != ui.track)
                continue;
            const int step = delta > 0 ? 1 : -1;
            int to = ui.params[t][id] + step;
            if (to != kFxOff && to == ui.params[t][other])
                to += step;
            if (to >= 0 && to < kFxKindCount)
                ui.setParam(t, id, to);
        }
        second_ = false;
        return true;
    }
    // Shift turns the same knob on all four tracks, each from where it is.
    for (int t = 0; t < kTracks; t++)
    {
        if (ui.shift || t == ui.track)
            ui.setParam(t, id, ui.params[t][id] + delta);
    }
    return true;
}

// The twelve pads of a row are twelve places of the selected knob on that row's loop, low to
// high. Two held together are the low and the high of a swing: the knob goes to the middle
// and the modulator on show is linked to it by as much as carries it from one to the other.
int ChainPage::placeValue(Param id, int at)
{
    if (id == kTapeSpeed)
    {
        // Speeds worth landing on: -2, -1, -1/2, -1/4, stop, 1/4, 1/2, 3/4, 1, 1.25, 1.5, 2.
        static const uint8_t kSpeeds[12] = { 0, 40, 60, 70, 80, 90, 100, 110, 120, 130, 140, 160 };
        return kSpeeds[at];
    }
    const int max = kParams[id].max;
    // A stepped parameter with fewer values than pads uses the leftmost ones.
    return max < 11 ? (at > max ? max : at) : (at * max + 5) / 11;
}

bool ChainPage::strip(Ui& ui, int track, int step, bool down)
{
    return place(ui, track, step + 4, down);
}

bool ChainPage::left(Ui& ui, int track, int column, bool down)
{
    return place(ui, track, column, down);
}

bool ChainPage::place(Ui& ui, int track, int at, bool down)
{
    const uint16_t bit = (uint16_t)(1 << at);
    const uint16_t others = (uint16_t)(placesDown_[track] & ~bit);
    placesDown_[track] = (uint16_t)(down ? placesDown_[track] | bit : placesDown_[track] & ~bit);
    const int step = at - 4;
    if (fx_ >= 0 && kind_ == kFxGrain && pinMode_)
    {
        if (step < 0)
            return false;
        // Playing the grains: a pad holds that loop's cloud to an eighth of the loop for as
        // long as it's down. With Shift it stays there; the same pad again lets it go.
        if (down)
        {
            const bool release = pinLatched_[track] && pinned_[track] == step;
            pinned_[track] = (int8_t)(release ? -1 : step);
            pinLatched_[track] = !release && ui.shift;
        }
        else if (!pinLatched_[track] && pinned_[track] == step)
        {
            pinned_[track] = -1;
        }
        ui.engine->post(Engine::kGrainPin, (uint8_t)track, pinned_[track]);
        return true;
    }
    if (!down)
        return true;
    const Param id = selected();
    if (id == kSlotColumn)
    {
        if (at >= kModSlots)
            return false;
        slot_ = (uint8_t)at;
        return true;
    }
    if (id == kFx1Type || id == kFx2Type)
    {
        if (step < 0)
            return false;
        // With the Effect column chosen the pads are the effect's presets, on that row's loop:
        // the built-in eight, and with Shift your own eight.
        if (ui.shift)
            userPreset(ui, track, step);
        else
            applyPreset(ui, track, step);
        return true;
    }
    if (id >= kParamCount)
        return false;
    const int max = kParams[id].max;
    if (max < 11 && at > max)
        return false;
    const int value = placeValue(id, at);
    if (others != 0 && max >= 11 && modulatable(id))
    {
        int first = 0;
        while ((others & (1 << first)) == 0)
            first++;
        const int other = placeValue(id, first);
        const int low = other < value ? other : value, high = other < value ? value : other;
        // (A link's full depth swings a knob half its travel either way.)
        const int depth = (high - low) * 100 / max;
        ui.setParam(track, id, (low + high) / 2);
        ui.setMod(track, slot_, id, depth < 1 ? 1 : depth);
        char from[12], to[12], text[64];
        formatParam(id, low, from, sizeof(from));
        formatParam(id, high, to, sizeof(to));
        snprintf(text,
                 sizeof(text),
                 "Mod %d moves %s from %s to %s",
                 slot_ + 1,
                 kParams[id].name,
                 from,
                 to);
        ui.say(text);
        return true;
    }
    ui.setParam(track, id, value);
    return true;
}

namespace
{
// Knobs that rest in the middle and go both ways from it.
bool bipolar(Param id)
{
    return id == kTapeSpeed || id == kGrainPitch || id == kFilterPitch || id == kGrainContour ||
           id == kFilterSlope || id == kFilterTilt || id == kColorTilt || id == kPan;
}

// The Tracker's own parameter bar: a dark track with a white block rising from the bottom,
// and a thin line where the block would have no height. `rest` >= 0 is a knob that rests
// part of the way up and fills away from there, the way Panning and Tune do.
constexpr int kBarInset = 11, kBarWidth = 78;
void bar(Gfx& g, int x, int y, int height, int value, int max, int rest, uint32_t on)
{
    g.colour(colour::kPanel);
    g.rect(x + kBarInset, y, kBarWidth, height);
    int from = 0, to = value * height / max;
    if (rest >= 0)
    {
        from = rest * height / max;
        if (to < from)
        {
            const int swap = from;
            from = to;
            to = swap;
        }
    }
    if (to - from < 2)
        to = from + 2 > height ? (from = height - 2, height) : from + 2;
    g.colour(on);
    g.rect(x + kBarInset, y + height - to, kBarWidth, to - from);
}
} // namespace

// The chain pages: one device on one loop, as a whole Tracker parameter page. A column is a
// knob and sits over its screen key: a full-height bar for an amount, a list for a choice, its
// name and value in the footer, the red frame on the one the encoder turns. The last column
// is the four loops as a list with the white frame on the one this page is showing; Up and
// Down move between them. While Shift is held the knob turns on every loop, so every loop
// in the list gets the frame.
void ChainPage::draw(Ui& ui)
{
    if (naming_ && ui.go == Ui::kGoNowhere)
    {
        // Back from the keyboard. OK or Cancel, the preset is kept (Cancel leaves it "User n").
        naming_ = false;
        if (ui.userPresets != nullptr && userSlot_ >= 0 && kind_ != kFxOff)
        {
            UserPreset& preset = ui.userPresets->at(kind_, userSlot_);
            if (preset.used && preset.name[0] == 0)
                snprintf(preset.name, sizeof(preset.name), "User %d", (userSlot_ & 7) + 1);
        }
        if (ui.userPresets != nullptr)
            ui.say(ui.userPresets->save() ? "Preset saved to the card"
                                          : "Couldn't write to the card");
    }
    Gfx& g = *ui.gfx;
    followFx(ui);
    follow_ = ui.params[ui.track][modParam(slot_, kLfoType)] == 6;
    Param list[8];
    const int count = columns(list);
    // Motion gives the top of its page to a picture of what it's doing.
    constexpr int kScope = 96;
    const bool grainPage = device_ == kDevGrain || device_ == kDevGrain2;
    // Every effect has its picture, the empty slot too, so the knobs sit at the same height
    // whichever effect is on show and nothing jumps when one is swapped for another.
    // Tape and Mix have theirs as well: the loop's whole route, from the tape to the output.
    const int scope = kScope;
    const bool off = ui.track >= ui.trackCount();
    const int top = kBodyTop + 36 + scope, height = 356 - scope;

    // The chain along the top, in signal order. The device on show has the white frame the
    // Tracker puts on a chosen list item; a device doing nothing to this loop is greyed, as
    // the Tracker greys a parameter that isn't in effect.
    bool active[6] = {};
    chainActivity(ui.params[ui.track], active);
    active[5] = ui.modLinks(ui.track) != 0;
    const Device group = chainGroup(device_);
    // A slot's page shows the two slots instead, in the order the loop runs through them.
    for (int n = 0, x = 12; n < 2 && fx_ >= 0; n++)
    {
        const uint8_t kind = ui.params[ui.track][n == 0 ? kFx1Type : kFx2Type] % kFxKindCount;
        char name[20];
        snprintf(name, sizeof(name), "%d  %s", n + 1, kFxNames[kind]);
        const int width = g.textWidth(kFontLight17, name);
        const bool shown = n == fx_;
        const bool pages = fxKnobs(kind) > 6;
        g.colour(shown ? colour::kWhite : (kind != kFxOff ? colour::kText : colour::kLabel));
        g.text(kFontLight17, x, kBodyTop + 5, name);
        for (int dot = 0; dot < 2 && pages; dot++)
        {
            g.colour(shown && second_ == (dot == 1) ? colour::kWhite : colour::kMid);
            g.rect(x + width + 7 + dot * 9, kBodyTop + 14, 5, 5);
        }
        if (shown)
        {
            g.colour(colour::kWhite);
            g.outline(x - 9, kBodyTop + 2, width + (pages ? 36 : 18), 28);
        }
        x += width + (pages ? 36 : 18) + 30;
    }
    for (int at = 0, stop = 0; at < kChainCount && fx_ < 0; at++)
    {
        const Device d = kChainOrder[at];
        if (chainGroup(d) != d)
            continue; // a second page is part of its first page's stop
        const bool shown = d == group;
        const int x = 12 + stop * 112, width = g.textWidth(kFontLight17, kDeviceNames[d]);
        g.colour(shown ? colour::kWhite : (d < 6 && active[d] ? colour::kText : colour::kLabel));
        g.text(kFontLight17, x, kBodyTop + 5, kDeviceNames[d]);
        const bool pages = d == kDevGrain || d == kDevFilter;
        if (pages)
        {
            // Two pages, shown the way the Tracker shows them: two dots, this page's lit.
            for (int n = 0; n < 2; n++)
            {
                g.colour(shown && (device_ != d) == (n == 1) ? colour::kWhite : colour::kMid);
                g.rect(x + width + 7 + n * 9, kBodyTop + 14, 5, 5);
            }
        }
        if (shown)
        {
            g.colour(colour::kWhite);
            g.outline(x - 9, kBodyTop + 2, width + (pages ? 36 : 18), 28);
        }
        stop++;
    }

    char text[16];
    for (int c = 0; c < count && !off; c++)
    {
        const Param id = list[c];
        if (id == kSlotColumn)
        {
            // The loop's modulators as a list, the one on show framed. One with nothing
            // linked to it is greyed, as a device doing nothing is in the chain above.
            for (int m = 0; m < kModSlots; m++)
            {
                bool linked = false;
                for (int k = 0; k < kParamCount; k++)
                    linked = linked || ui.mods[ui.track][m][k] != 0;
                snprintf(text, sizeof(text), "Mod %d", m + 1);
                g.colour(m == slot_ ? colour::kWhite : (linked ? colour::kText : colour::kLabel));
                g.text(kFontLight17, c * 100 + 13, top + 9 + m * 27, text);
            }
            g.colour(colour::kWhite);
            g.outline(c * 100 + 4, top + 5 + slot_ * 27, 90, 27);
            continue;
        }
        const int x = c * 100, value = ui.params[ui.track][id], max = kParams[id].max;
        // A knob that picks from names is a list however many names there are; one too long
        // for the page scrolls to keep what's chosen in sight.
        const bool choice = max <= 8 || id == kMotionTarget || id == kMotionTarget2;
        if (!choice)
        {
            bar(g,
                x,
                top + 8,
                height - 16,
                value,
                max,
                bipolar(id) ? kParams[id].def : -1,
                colour::kWhite);
            // A knob with a modulator on it: beside the bar, how far it's being swung, and
            // a mark that rides where the knob is right now.
            int below = 0, above = 0, now = 0;
            for (int m = 0; m < kModSlots; m++)
            {
                const int depth = ui.mods[ui.track][m][id];
                if (depth == 0)
                    continue;
                const bool oneWay = ui.params[ui.track][modParam(m, kLfoType)] == 6;
                const int reach = (depth < 0 ? -depth : depth) * (oneWay ? 2 : 1);
                above += depth > 0 || !oneWay ? reach : 0;
                below += depth < 0 || !oneWay ? reach : 0;
                now += ui.engine->track(ui.track).motionWave[m].load() * depth * (oneWay ? 2 : 1);
            }
            if (above != 0 || below != 0)
            {
                // Depths are in half-percents of the knob's travel; the wave is in 127ths.
                const int tall = height - 16, at = value * tall / max;
                auto clip = [&](int v) { return v < 0 ? 0 : (v > tall ? tall : v); };
                const int low = clip(at - below * tall / 200), high = clip(at + above * tall / 200);
                const int live = clip(at + now * tall / (200 * 127));
                g.colour(colour::kAmber);
                g.rect(x + 4, top + 8 + tall - high, 3, high - low > 2 ? high - low : 2);
                g.rect(x + 2, top + 8 + tall - live - 1, 13, 3);
                // Which of the four are on it: their numbers on a dark chip at the top of
                // the bar, so they read whether the bar behind is filled or not.
                char who[2 * kModSlots] = "";
                int n = 0;
                for (int m = 0; m < kModSlots; m++)
                {
                    if (ui.mods[ui.track][m][id] == 0)
                        continue;
                    if (n > 0)
                        who[n++] = ' ';
                    who[n++] = (char)('1' + m);
                }
                who[n] = 0;
                const int wide = g.textWidth(kFontRegular12, who) + 26;
                g.colour(colour::kBlack);
                g.rect(x + kBarInset, top + 8, wide, 18);
                g.colour(colour::kAmber);
                g.text(kFontRegular12, x + kBarInset + 4, top + 10, "M");
                g.text(kFontRegular12, x + kBarInset + 18, top + 10, who);
            }
            if (held_ == c && modulatable(id))
            {
                // Its key is held: the encoder is setting this modulator's depth on it. Said
                // on the bar in white, over the numbers, linked yet or not.
                snprintf(text, sizeof(text), "Mod %d %+d", slot_ + 1, ui.mods[ui.track][slot_][id]);
                g.colour(colour::kBlack);
                g.rect(x + kBarInset, top + 8, kBarWidth, 18);
                g.colour(colour::kWhite);
                g.text(kFontRegular12, x + kBarInset + 4, top + 10, text);
            }
            continue;
        }
        const int kRows = (height - 14) / 27;
        int first = 0;
        if (max + 1 > kRows)
        {
            first = value - kRows / 2;
            first = first < 0 ? 0 : (first > max + 1 - kRows ? max + 1 - kRows : first);
        }
        for (int i = first; i <= max && i < first + kRows; i++)
        {
            formatParam(id, i, text, sizeof(text));
            g.colour(i == value ? colour::kWhite : colour::kText);
            // A word wider than the column ("Resonator") goes a size down, not off the edge.
            const bool wide = g.textWidth(kFontLight17, text) > 76;
            g.text(wide ? kFontRegular14 : kFontLight17,
                   x + 13,
                   top + (wide ? 11 : 9) + (i - first) * 27,
                   text);
        }
        g.colour(colour::kWhite);
        g.outline(x + 4, top + 5 + (value - first) * 27, 90, 27);
        // More above or below: a mark at that edge.
        g.colour(colour::kMid);
        if (first > 0)
            g.rect(x + 44, top, 10, 2);
        if (first + kRows <= max)
            g.rect(x + 44, top + 9 + kRows * 27, 10, 2);
    }

    if (scope != 0 && !off)
    {
        const int y = top - scope, tall = scope - 6;
        if (grainPage)
            drawGrains(ui, y, tall);
        else if (fx_ < 0 && (device_ == kDevTape || device_ == kDevMix))
            drawRoute(ui, y, tall);
        else if (device_ == kDevMotion)
            drawMotion(ui, y, tall);
        else if (kind_ == kFxFilter)
            drawFilter(ui, y, tall);
        else if (kind_ == kFxTrem)
            drawTremolo(ui, y, tall);
        else if (kind_ == kFxRing)
            drawRing(ui, y, tall);
        else if (kind_ == kFxChorus)
            drawChorus(ui, y, tall);
        else if (kind_ == kFxOff)
        {
            // Nothing in the slot: the loop as it goes through, untouched.
            ui.gfx->colour(colour::kPanel);
            ui.gfx->rect(8, y, 684, tall);
            drawWave(ui, y, tall, colour::kMid);
            // The words on a patch of the panel, so the waveform doesn't run through them.
            ui.gfx->colour(colour::kPanel);
            ui.gfx->rect(8 + 684 - 196, y + 2, 194, 18);
            ui.gfx->colour(colour::kLabel);
            ui.gfx->text(
              kFontRegular12, 8 + 684 - 8, y + 4, "no effect: the loop as it is", kRight);
        }
        else
            drawShape(ui, y, tall);
    }
    if (device_ == kDevMotion && !off)
        drawLinks(ui, top, height);
    if (device_ == kDevMix && fx_ < 0)
    {
        // The desk: all four loops side by side in the room the knobs leave, so one loop's
        // fader is set against the other three. A dark track per loop, how loud it is now
        // rising in it, and a mark across it where its Level is set.
        constexpr int kDesk = 512, kStrip = 36, kGap = 9;
        const int tall = height - 44;
        char number[2] = { '1', 0 };
        for (int t = 0; t < ui.trackCount(); t++)
        {
            const TrackView& view = ui.engine->track(t);
            const int x = kDesk + t * (kStrip + kGap), y = top + 8;
            const bool muted = view.muted.load();
            g.colour(colour::kPanel);
            g.rect(x, y, kStrip, tall);
            const int loud = view.level.load() * tall / 255;
            if (loud > 0)
            {
                g.colour(muted ? colour::kDim
                               : (loud > tall * 15 / 16 ? colour::kRed : colour::kText));
                g.rect(x + 12, y + tall - loud, kStrip - 24, loud);
            }
            const int fader = ui.params[t][kLevel] * (tall - 3) / kParams[kLevel].max;
            g.colour(muted ? colour::kMid : colour::kWhite);
            g.rect(x, y + tall - 3 - fader, kStrip, 3);
            number[0] = (char)('1' + t);
            g.colour(t == ui.track ? colour::kWhite : colour::kText);
            g.text(kFontRegular14, x + kStrip / 2, y + tall + 8, number, kCentre);
            if (muted)
            {
                g.colour(colour::kAmber);
                g.text(kFontRegular12, x + kStrip / 2, y + tall + 24, "M", kCentre);
            }
        }
    }

    // The loops: number, what each is doing, and a line for how loud it is right now, so the
    // page isn't deaf to what the knobs do.
    for (int t = 0; t < kTracks; t++)
    {
        const int y = top + 5 + t * 34;
        const bool gone = t >= ui.trackCount();
        const TrackView& view = ui.engine->track(t);
        const TrackState state = view.state.load();
        const bool red = state == TrackState::kRecording || state == TrackState::kOverdubbing ||
                         state == TrackState::kCountIn;
        const bool live = view.live.load() && state == TrackState::kEmpty;
        snprintf(text,
                 sizeof(text),
                 "%d %s",
                 t + 1,
                 gone ? "Off"
                      : (live ? "Live" : stateWord(state, view.closing.load(), view.muted.load())));
        g.colour(gone ? colour::kDim
                      : (red ? colour::kRed : (t == ui.track ? colour::kWhite : colour::kText)));
        g.text(kFontLight17, 713, y + 3, text);
        const int level = gone ? 0 : view.level.load() * 72 / 255;
        if (level > 2)
        {
            g.colour(view.muted.load() ? colour::kMid : colour::kWhite);
            g.rect(713, y + 28, level, 2);
        }
        if (t == ui.track || (ui.shift && !gone))
        {
            g.colour(colour::kWhite);
            g.outline(704, y, 90, 32);
        }
    }

    if (!off && column_[device_] < count && !(device_ == kDevMotion && link_ != 0))
    {
        g.colour(colour::kFrame);
        g.outline(column_[device_] * 100, top, 98, height);
    }
}

// What Motion is doing to this loop, drawn across the top of its page. A shape that repeats
// is drawn as it is: two turns of it when it runs free, or a bar's worth when it's synced,
// with a line where it is now. The ones that don't repeat (Steps, Drift, Follow) are drawn
// as what they just did, newest on the right. Grey is the shape at full reach, white is
// what Depth lets through, which is what the target gets.
void ChainPage::drawMotion(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    const uint8_t* p = ui.params[ui.track];
    const TrackView& view = ui.engine->track(ui.track);
    const int shape = p[modParam(slot_, kLfoType)], sync = p[modParam(slot_, kLfoSync)];
    const bool repeats = shape == 0 || shape == 1 || shape == 4 || shape == 5;
    const bool oneWay = shape == 6;
    constexpr int kLeft = 8, kWidth = 684, kStep = 4;
    const int points = kWidth / kStep + 1;
    // Follow only rises, so its zero is the floor; the rest swing about the middle.
    const int reach = oneWay ? height - 12 : (height - 12) / 2;
    const int zero = oneWay ? top + height - 6 : top + height / 2;

    g.colour(colour::kPanel);
    g.rect(kLeft, top, kWidth, height);
    g.colour(colour::kDim);
    g.rect(kLeft, zero, kWidth, 1);

    // Keep the record going whatever is on show, so switching shape doesn't start blank.
    if (traceTrack_ != ui.track || traceShape_ != shape + slot_ * 16)
    {
        memset(trace_, 0, sizeof(trace_));
        traceTrack_ = ui.track;
        traceShape_ = shape + slot_ * 16;
    }
    trace_[traceAt_] = view.motionWave[slot_].load();
    traceAt_ = (traceAt_ + 1) % kTrace;

    const uint32_t bar = ui.engine->view().barFrames.load();
    const bool synced = sync > 0 && bar != 0;
    const int turns = synced ? 1 << (sync - 1) : 2;
    auto waveAt = [&](int i) -> float
    {
        if (repeats)
        {
            const float along = (float)i * (float)turns / (float)(points - 1);
            return Motion::curve(along - (float)(int)along, shape);
        }
        return (float)trace_[(traceAt_ + i) % kTrace] * (1.0f / 127.0f);
    };
    {
        g.colour(colour::kWhite);
        g.beginStrip(16);
        int lastY = zero - (int)(waveAt(0) * (float)reach);
        g.point(kLeft, lastY);
        for (int i = 1; i < points; i++)
        {
            const int y = zero - (int)(waveAt(i) * (float)reach);
            const int x = kLeft + i * kStep;
            // A square's edge is upright, not a slope across one step.
            if (shape == 4 && y != lastY)
                g.point(x, lastY);
            g.point(x, y);
            lastY = y;
        }
        g.endStrip();
    }
    char text[24];
    if (repeats)
    {
        // Where it is now: along the bar when synced, in the first turn when free.
        const float along =
          synced ? (float)(ui.engine->view().barPosition.load() % bar) / (float)bar
                 : (float)view.motionPhase[slot_].load() * (1.0f / 255.0f) / (float)turns;
        g.colour(colour::kAmber);
        g.rect(kLeft + (int)(along * (float)(kWidth - 2)), top + 2, 2, height - 4);
        snprintf(text, sizeof(text), "%s", synced ? "one bar" : "two turns");
    }
    else
    {
        snprintf(text, sizeof(text), "the last %d s", kTrace * 33 / 1000);
    }
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kLeft + kWidth - 8, top + 4, text, kRight);
}

// What the modulator on show moves, down the right of the Motion page: each knob it's linked
// to and how far. The links are made on the knobs, so with none this says how.
// The knobs a modulator can move on this loop: the tape's, the mix's, and those of the two
// effects the loop has. A knob it already moves stays in the list whatever happens to the
// effect, so a link can always be found and taken off.
int ChainPage::targets(Ui& ui, Param* out) const
{
    const uint8_t* p = ui.params[ui.track];
    const uint8_t one = p[kFx1Type] % kFxKindCount, two = p[kFx2Type] % kFxKindCount;
    int count = 0;
    for (int id = 0; id < kParamCount; id++)
    {
        if (!modulatable((Param)id))
            continue;
        bool anEffects = false;
        for (int kind = 1; kind < kFxKindCount && !anEffects; kind++)
            anEffects = fxOwns((uint8_t)kind, id);
        if (!anEffects || fxOwns(one, id) || fxOwns(two, id) || ui.mods[ui.track][slot_][id] != 0)
            out[count++] = (Param)id;
    }
    return count;
}

// What the modulator on show moves, as a list of the loop's knobs with how far it moves
// each. Key 6 walks the list, key 7 sets the depth: the whole of a modulator is on its page.
void ChainPage::drawLinks(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    constexpr int kX = 512, kEdge = 686, kRow = 38;
    const int rows = (height - 34) / kRow;
    Param knobs[kParamCount];
    const int offered = targets(ui, knobs);
    if (target_ >= offered && offered > 0)
        target_ = (uint8_t)(offered - 1);
    char text[24];
    snprintf(text, sizeof(text), "Mod %d moves", slot_ + 1);
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kX, top + 8, text);
    int first = target_ - rows / 2;
    first = first > offered - rows ? offered - rows : first;
    first = first < 0 ? 0 : first;
    for (int n = first; n < offered && n < first + rows; n++)
    {
        const Param id = knobs[n];
        const int depth = ui.mods[ui.track][slot_][id];
        const int y = top + 40 + (n - first) * kRow;
        // The device small above the knob's name: several devices have a Mix or a Tilt.
        g.colour(colour::kLabel);
        g.text(kFontRegular12, kX, y - 9, kDeviceNames[chainGroup(kParams[id].device)]);
        g.colour(depth != 0 ? colour::kWhite : colour::kMid);
        g.text(kFontLight17, kX, y + 4, kParams[id].name);
        if (depth != 0)
        {
            snprintf(text, sizeof(text), "%+d", depth);
            g.colour(colour::kAmber);
            g.text(kFontLight17, kEdge, y + 4, text, kRight);
        }
        if (n == target_)
        {
            // The frame the Tracker puts on what the encoder turns, when it has the list or
            // the depth; a plain one otherwise, so the cursor is never lost.
            g.colour(link_ != 0 ? colour::kFrame : colour::kDim);
            if (link_ == 2)
                g.outline(kEdge - 52, y - 2, 56, 30);
            else
                g.outline(kX - 8, y - 12, kEdge - kX + 14, kRow);
        }
    }
    g.colour(colour::kMid);
    if (first > 0)
        g.rect(kEdge - 10, top + 12, 10, 2);
    if (first + rows < offered)
        g.rect(kEdge - 10, top + 34 + rows * kRow, 10, 2);
}

// Where the grains are, across the top of the Grain pages. The loop is laid out left to
// right as a faint outline of its loudness, with the tape head as a line. Every grain this
// loop has sounding is a mark where it's reading from: up the strip is the right-hand side
// of the stereo, down is the left, and the mark is tall in the middle of the grain's life
// and short at its ends, so a cloud flickers the way it sounds.
// The filter as what it does to each pitch: low on the left, 18 kHz on the right, the line
// rising above the middle where resonance adds and falling where the filter takes away.
void ChainPage::drawFilter(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    constexpr int kEdge = 8, kWide = 684, kPoints = 115;
    g.colour(colour::kPanel);
    g.rect(kEdge, top, kWide, height);
    const uint8_t* p = ui.params[ui.track];
    const float cutoff = (float)p[kFilterCutoff] * 0.01f;
    const float reso = (float)p[kFilterReso] * 0.01f;
    float slope = 0.5f * (float)p[kFilterMode] + ((float)p[kFilterSlope] * 0.01f - 0.5f) * 2.0f;
    slope = slope < 0.0f ? 0.0f : (slope > 1.0f ? 1.0f : slope);
    const float low = slope < 0.5f ? 1.0f - 2.0f * slope : 0.0f;
    const float high = slope > 0.5f ? 2.0f * slope - 1.0f : 0.0f;
    const float band = 1.0f - low - high;
    const float k = 2.0f - 1.96f * reso;
    const float trim = k >= 1.0f ? 1.0f : sqrtf(k) * sqrtf(sqrtf(k));
    // Unity is a third of the way down: 12 dB above it, 30 below.
    const int unity = top + height * 12 / 42;
    g.colour(colour::kDim);
    g.rect(kEdge, unity, kWide, 1);
    g.colour(colour::kWhite);
    g.beginStrip(14);
    for (int i = 0; i < kPoints; i++)
    {
        // Both on the same exponential scale, so the ratio is just the difference.
        const float x = powf(2.0f, ((float)i / (kPoints - 1) - cutoff) * 9.23f);
        const float real = low - high * x * x, imaginary = band * x;
        const float under = (1.0f - x * x) * (1.0f - x * x) + k * k * x * x;
        const float gain =
          trim * sqrtf((real * real + imaginary * imaginary) / (under > 1e-9f ? under : 1e-9f));
        float db = 8.686f * logf(gain > 1e-4f ? gain : 1e-4f);
        db = db > 12.0f ? 12.0f : (db < -30.0f ? -30.0f : db);
        g.point(kEdge + i * (kWide - 1) / (kPoints - 1), unity - (int)(db * (float)height / 42.0f));
    }
    g.endStrip();
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kEdge + 6, top + height - 16, "30 Hz");
    g.text(kFontRegular12, kEdge + kWide - 6, top + height - 16, "18 kHz", kRight);
}

// One bar of the tremolo: how loud each side is as the bar goes by.
void ChainPage::drawTremolo(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    constexpr int kEdge = 8, kWide = 684, kPoints = 172;
    g.colour(colour::kPanel);
    g.rect(kEdge, top, kWide, height);
    const uint8_t* p = ui.params[ui.track];
    const float depth = (float)p[kTremDepth] * 0.01f;
    const float cycles = (float)(1 << (p[kTremRate] % 6));
    const int shape = p[kTremShape] & 3;
    const float apart = (float)p[kTremWidth] * 0.005f;
    for (int side = apart > 0.0f ? 1 : 0; side >= 0; side--)
    {
        g.colour(side ? colour::kAmber : colour::kWhite);
        g.beginStrip(14);
        for (int i = 0; i < kPoints; i++)
        {
            float phase = (float)i / (kPoints - 1) * cycles + (side ? apart : 0.0f);
            phase -= (float)(int)phase;
            const float open = shape == 0 ? 0.5f + 0.5f * cosf(6.2832f * phase)
                                          : (shape == 1 ? (phase < 0.5f ? 1.0f : 0.0f)
                                                        : (shape == 2 ? 1.0f - phase : phase));
            const float gain = 1.0f - depth * (1.0f - open);
            g.point(kEdge + i * (kWide - 1) / (kPoints - 1),
                    top + height - 6 - (int)(gain * (float)(height - 12)));
        }
        g.endStrip();
    }
    // Where the bar is now.
    const uint32_t bar = ui.engine->view().barFrames.load();
    if (bar > 0 && ui.engine->view().running.load())
    {
        g.colour(colour::kMid);
        g.rect(kEdge + (int)((uint64_t)ui.engine->view().barPosition.load() * (kWide - 1) / bar),
               top,
               1,
               height);
    }
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kEdge + kWide - 6, top + 4, "1 bar", kRight);
}

void ChainPage::drawGrains(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    const Engine& engine = *ui.engine;
    const TrackView& view = engine.track(ui.track);
    constexpr int kLeft = 8, kWidth = 684;

    g.colour(colour::kPanel);
    g.rect(kLeft, top, kWidth, height);

    const uint32_t length = view.length.load();
    if (length != 0)
    {
        // The loop itself, sample for sample as the Loops page shows it, so a grain's mark
        // sits on the sound it was cut from.
        drawWave(ui, top, height, colour::kMid);
        g.colour(colour::kText);
        g.rect(kLeft + (int)((uint64_t)(view.position.load() % length) * (kWidth - 1) / length),
               top + 2,
               1,
               height - 4);
    }

    int mine = 0;
    g.colour(colour::kWhite);
    for (int n = 0; n < kGrainPool; n++)
    {
        const uint32_t mark = engine.view().grainMarks[n].load(std::memory_order_relaxed);
        if ((int)(mark >> 24) != ui.track)
            continue;
        mine++;
        const int x = kLeft + (int)((mark >> 16) & 255u) * (kWidth - 4) / 255;
        const int life = (int)((mark >> 8) & 255u);
        const int tall = 3 + (life < 128 ? life : 255 - life) * 12 / 128;
        const int y = top + height - 9 - (int)(mark & 255u) * (height - 18) / 255;
        g.rect(x, y - tall / 2, 3, tall);
    }
    char text[24];
    snprintf(text, sizeof(text), "%d of %d grains", mine, (int)ui.params[ui.track][kGrainCount]);
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kLeft + kWidth - 8, top + 4, text, kRight);
    if (ui.params[ui.track][kGrainMix] == 0)
        g.text(kFontRegular12, kLeft + 8, top + 4, "Mix is 0: no grains");
}

// The loop's waveform, measured the way the Loops page measures it and kept in the display's
// memory after the pictures the other pages keep there. Measured again only when the loop
// on show or its audio changes, and a few times a second at most while a take is running.
void ChainPage::drawWave(Ui& ui, int top, int height, uint32_t tint)
{
    constexpr uint32_t kPicture = Gfx::kBitmapBase + 6 * HomePage::kLaneBytes;
    if (home_ == nullptr || ui.track >= kTracks)
        return;
    const TrackView& view = ui.engine->track(ui.track);
    const uint32_t length = view.length.load();
    if (length == 0)
    {
        waveTrack_ = -1;
        return;
    }
    const uint32_t serial = view.peakSerial.load();
    const bool other = waveTrack_ != ui.track || waveLength_ != length;
    if (other || (serial != waveSerial_ && ui.nowMs - waveMs_ > 250))
    {
        waveTrack_ = (int8_t)ui.track;
        waveLength_ = length;
        waveSerial_ = serial;
        waveMs_ = ui.nowMs;
        HomePage::measureWave(*ui.engine, ui.track, 0, length, length, home_->scratch());
        ui.gfx->upload(kPicture, home_->scratch(), HomePage::kLaneBytes);
    }
    ui.gfx->colour(tint);
    ui.gfx->bitmap1(kPicture,
                    10,
                    top + (height - HomePage::kLaneHeight) / 2,
                    HomePage::kLaneWidth,
                    HomePage::kLaneHeight,
                    HomePage::kLaneStride);
}

// Drive, Lo-fi and Fold bend the wave itself, so their picture is two cycles of a sine going
// in (dim) and what comes out (white), worked out with the same sums the effect uses.
// The loop's route: the tape, its two effects, its level, and what it sends to the three
// shared effects, left to right as the sound goes. A box that is doing nothing to the loop is
// grey; a send's line is as bright as the send is open; an amber M marks what a modulator is
// moving. It's the map the other pages are places on.
void ChainPage::drawRoute(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    constexpr int kEdge = 8, kWide = 684;
    g.colour(colour::kPanel);
    g.rect(kEdge, top, kWide, height);
    const uint8_t* p = ui.params[ui.track];
    // Which stage has a modulator on one of its knobs.
    bool moved[kDeviceCount] = {};
    for (int id = 0; id < kParamCount; id++)
    {
        for (int m = 0; m < kModSlots; m++)
        {
            if (ui.mods[ui.track][m][id] != 0)
                moved[chainGroup(kParams[id].device)] = true;
        }
    }
    const auto fxDevice = [](int kind) -> Device
    {
        switch (kind)
        {
            case kFxFilter: return kDevFilter;
            case kFxGrain: return kDevGrain;
            case kFxColor: return kDevColor;
            case kFxRing: return kDevFilter2;
            case kFxLofi: return kDevLofi;
            case kFxTrem: return kDevTrem;
            case kFxChorus: return kDevChorus;
            case kFxFold: return kDevFold;
            default: return kDevNone;
        }
    };
    char speed[16];
    formatParam(kTapeSpeed, p[kTapeSpeed], speed, sizeof(speed));
    char level[16];
    snprintf(level, sizeof(level), "%d", p[kLevel]);
    struct Box
    {
        const char* name;
        const char* value;
        bool on, here, moved;
    };
    const Box boxes[4] = {
        { "Tape", speed, true, device_ == kDevTape, moved[kDevTape] },
        { kFxNames[p[kFx1Type]],
          "FX 1",
          p[kFx1Type] != kFxOff,
          false,
          moved[fxDevice(p[kFx1Type])] },
        { kFxNames[p[kFx2Type]],
          "FX 2",
          p[kFx2Type] != kFxOff,
          false,
          moved[fxDevice(p[kFx2Type])] },
        { "Level", level, p[kLevel] != 0, device_ == kDevMix, moved[kDevMix] },
    };
    constexpr int kBoxWide = 104, kBoxTall = 50, kStep = 124;
    const int y = top + 20, x0 = kEdge + 10;
    for (int b = 0; b < 4; b++)
    {
        const int x = x0 + b * kStep;
        g.colour(boxes[b].on ? colour::kFaint : colour::kBlack);
        g.rect(x, y, kBoxWide, kBoxTall);
        g.colour(boxes[b].here ? colour::kWhite : colour::kDim);
        g.outline(x, y, kBoxWide, kBoxTall);
        g.colour(boxes[b].on ? colour::kWhite : colour::kMid);
        g.text(kFontRegular14, x + 8, y + 5, boxes[b].name);
        g.colour(colour::kMid);
        g.text(kFontRegular12, x + 8, y + 26, boxes[b].value);
        if (boxes[b].moved)
        {
            g.colour(colour::kAmber);
            g.text(kFontRegular12, x + kBoxWide - 8, y + 26, "M", kRight);
        }
        // On to the next stage.
        g.colour(colour::kText);
        g.rect(x + kBoxWide, y + kBoxTall / 2, kStep - kBoxWide, 2);
    }
    // After the level the loop goes to the output, and by its sends to the shared effects.
    const int split = x0 + 4 * kStep - 8;
    g.colour(colour::kText);
    g.rect(split, y + kBoxTall / 2, kEdge + kWide - 60 - split, 2);
    g.text(kFontRegular12, kEdge + kWide - 10, y + kBoxTall / 2 - 7, "out", kRight);
    const bool clouds = ui.globals[kModType] == kModClouds;
    const struct
    {
        const char* name;
        Param send;
    } sends[3] = { { "Echo", kEchoMix },
                   { "Space", kSpaceSend },
                   { clouds ? "Clouds" : "Mod", kModSend } };
    for (int s = 0; s < 3; s++)
    {
        const int amount = p[sends[s].send];
        const int x = split + 18 + s * 60, down = y + kBoxTall / 2;
        const int shade = amount == 0 ? 0x38 : 0x60 + amount * 0x9F / 100;
        g.colour((uint32_t)(shade << 16 | shade << 8 | shade));
        g.rect(x, top + 16, 2, down - top - 16);
        g.text(kFontRegular12, x - 14, top + 2, sends[s].name);
        if (amount != 0)
        {
            char text[8];
            snprintf(text, sizeof(text), "%d", amount);
            g.text(kFontRegular12, x + 6, top + 20, text);
        }
        if (ui.mods[ui.track][0][sends[s].send] != 0 || ui.mods[ui.track][1][sends[s].send] != 0 ||
            ui.mods[ui.track][2][sends[s].send] != 0 || ui.mods[ui.track][3][sends[s].send] != 0)
        {
            g.colour(colour::kAmber);
            g.text(kFontRegular12, x + 30, top + 20, "M");
        }
    }
}

void ChainPage::drawShape(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    constexpr int kEdge = 8, kWide = 684, kPoints = 172;
    g.colour(colour::kPanel);
    g.rect(kEdge, top, kWide, height);
    const uint8_t* p = ui.params[ui.track];
    const int middle = top + height / 2, reach = height / 2 - 8;
    float held = 0.0f, since = 1e9f;
    for (int pass = 0; pass < 2; pass++)
    {
        g.colour(pass == 0 ? colour::kDim : colour::kWhite);
        g.beginStrip(14);
        for (int i = 0; i < kPoints; i++)
        {
            const float in = sinf(6.2832f * 2.0f * (float)i / (kPoints - 1));
            float out = in;
            if (pass == 1 && kind_ == kFxColor)
            {
                const float drive = (float)p[kColorDrive] * 0.01f;
                const float pre = 1.0f + drive * drive * 15.0f;
                out = tanhf(pre * in * 0.8f);
            }
            else if (pass == 1 && kind_ == kFxFold)
            {
                const float a = (float)p[kFoldAmount] * 0.01f;
                const float gain = 1.0f + a * (1.0f + 7.0f * a);
                const float level = 0.5f + 0.5f / (gain * gain);
                float turn = (gain * in * 0.8f + (float)p[kFoldBias] * 0.01f) * 0.25f + 0.25f;
                turn -= floorf(turn);
                const float folded = level * (1.0f - fabsf(4.0f * turn - 2.0f));
                const float mix = (float)p[kFoldMix] * 0.01f;
                out = in * 0.8f * (1.0f - mix) + folded * mix;
            }
            else if (pass == 1)
            {
                // Lo-fi holds each sample: up to 48 frames, and a cycle here is 44 of them.
                const float crush = (float)p[kColorCrush] * 0.01f;
                const float hold = (1.0f + crush * crush * 47.0f) * (kPoints - 1) / 88.0f;
                since += 1.0f;
                if (since >= hold)
                {
                    since = 0.0f;
                    held = in * 0.8f;
                }
                out = held;
            }
            else
            {
                out = in * 0.8f;
            }
            g.point(kEdge + i * (kWide - 1) / (kPoints - 1), middle - (int)(out * (float)reach));
        }
        g.endStrip();
    }
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kEdge + kWide - 8, top + 4, "a sine in, and what comes out", kRight);
}

// The resonator's eight strings, each where it is tuned on the filter page's scale: taller
// rings louder, and Tilt leans them towards the low or the high ones.
void ChainPage::drawRing(Ui& ui, int top, int height)
{
    static const float kScales[6][8] = {
        { 0.0f, 12.0f, 19.02f, 24.0f, 27.86f, 31.02f, 33.69f, 36.0f },
        { 0.0f, 7.0f, 12.0f, 19.0f, 24.0f, 31.0f, 36.0f, 43.0f },
        { 0.0f, 7.0f, 12.0f, 16.0f, 19.0f, 24.0f, 28.0f, 31.0f },
        { 0.0f, 7.0f, 12.0f, 15.0f, 19.0f, 24.0f, 27.0f, 31.0f },
        { 0.0f, 12.0f, 14.0f, 16.0f, 19.0f, 21.0f, 24.0f, 28.0f },
        { 0.0f, 12.0f, 14.0f, 16.0f, 18.0f, 20.0f, 22.0f, 24.0f },
    };
    Gfx& g = *ui.gfx;
    constexpr int kEdge = 8, kWide = 684;
    g.colour(colour::kPanel);
    g.rect(kEdge, top, kWide, height);
    const uint8_t* p = ui.params[ui.track];
    const float tilt = ((float)p[kFilterTilt] * 0.01f - 0.5f) * 2.0f;
    const float decay = (float)p[kFilterDecay] * 0.01f;
    const float ring = (float)p[kFilterRing] * 0.01f;
    const int floorY = top + height - 8;
    g.colour(colour::kDim);
    g.rect(kEdge, floorY, kWide, 1);
    for (int k = 0; k < 8; k++)
    {
        // C2 is 65.4 Hz; the picture runs 30 Hz to 18 kHz, 9.23 octaves, as the filter's does.
        const float semis = (float)p[kFilterPitch] - 24.0f + kScales[p[kFilterScale] % 6][k];
        const float octaves = 1.1245f + semis / 12.0f;
        const int x = kEdge + (int)(octaves / 9.23f * (float)(kWide - 1));
        if (x < kEdge + 2 || x > kEdge + kWide - 4)
            continue;
        float loud = 1.0f + tilt * ((float)k / 7.0f - 0.5f) * 1.6f;
        loud = (loud < 0.1f ? 0.1f : (loud > 1.8f ? 1.8f : loud)) / 1.8f;
        const int tall = 4 + (int)(loud * (0.35f + 0.65f * decay) * (float)(height - 26));
        g.colour(ring > 0.0f ? colour::kWhite : colour::kMid);
        g.rect(x - 1, floorY - tall, 3, tall);
    }
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kEdge + 6, top + 4, "30 Hz");
    g.text(kFontRegular12,
           kEdge + kWide - 6,
           top + 4,
           ring > 0.0f ? "18 kHz" : "Ring is 0   18 kHz",
           kRight);
}

// The chorus's voices: how far behind the loop each one is as its sweep goes round. Depth is
// how far they swing, Rate how often, Time where they sit.
void ChainPage::drawChorus(Ui& ui, int top, int height)
{
    static const uint8_t kVoices[4] = { 2, 3, 1, 2 };
    Gfx& g = *ui.gfx;
    constexpr int kEdge = 8, kWide = 684, kPoints = 115;
    g.colour(colour::kPanel);
    g.rect(kEdge, top, kWide, height);
    const uint8_t* p = ui.params[ui.track];
    const int model = p[kChorusModel] & 3;
    const float depth = (float)p[kChorusDepth] * 0.01f;
    const float cycles = 1.0f + (float)p[kChorusRate] * 0.05f;
    const float sits = (float)p[kChorusTime] * 0.01f;
    // The loop itself is the line along the bottom: no delay.
    g.colour(colour::kDim);
    g.rect(kEdge, top + height - 8, kWide, 1);
    const int reach = height - 30;
    for (int v = 0; v < kVoices[model]; v++)
    {
        g.colour(v == 0 ? colour::kWhite : (v == 1 ? colour::kAmber : colour::kText));
        g.beginStrip(14);
        for (int i = 0; i < kPoints; i++)
        {
            const float phase =
              (float)i / (kPoints - 1) * cycles + (float)v / (float)kVoices[model];
            float behind = 0.15f + 0.6f * sits + 0.22f * depth * sinf(6.2832f * phase);
            behind = behind < 0.0f ? 0.0f : (behind > 1.0f ? 1.0f : behind);
            g.point(kEdge + i * (kWide - 1) / (kPoints - 1),
                    top + height - 10 - (int)(behind * (float)reach));
        }
        g.endStrip();
    }
    g.colour(colour::kLabel);
    g.text(kFontRegular12, kEdge + kWide - 8, top + 4, "how far behind each voice is", kRight);
}

void ChainPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    Param list[8];
    const int count = columns(list);
    for (int c = 0; c < count; c++)
    {
        copyLabel(text[c], list[c] == kSlotColumn ? "Modulator" : kParams[list[c]].name);
        // The third send is named after what it goes into.
        if (list[c] == kModSend && ui.globals[kModType] == kModClouds)
            copyLabel(text[c], "Clouds");
    }
    if (device_ != kDevMotion && held_ >= 0 && held_ < count && modulatable(list[held_]))
        snprintf(text[held_], 14, "Mod %d on it", slot_ + 1);
    if (device_ == kDevMotion)
    {
        copyLabel(text[5], "Moves");
        copyLabel(text[6], "Depth");
        lit[5] = link_ == 1;
        lit[6] = link_ == 2;
    }
    if (device_ == kDevMix)
    {
        copyLabel(text[5], "Mute");
        copyLabel(text[6], "Solo");
        lit[5] = ui.track < ui.trackCount() && ui.engine->track(ui.track).muted.load();
    }
    copyLabel(text[7], "Reset");
    if (fx_ >= 0 && kind_ == kFxGrain && second_)
    {
        // Grain's second page is full of knobs since Soften, so its key takes the last place
        // and Reset stays on the first page. (With Shift the key is Freeze, for the loop on
        // show.)
        const int at = count <= 6 ? 6 : 7;
        const bool frozen = ui.track < kTracks && frozen_[ui.track];
        copyLabel(text[at],
                  ui.shift ? (frozen ? "Unfreeze" : "Freeze")
                           : (frozen ? "Frozen" : "Play grains"));
        lit[at] = ui.shift ? frozen : (pinMode_ || frozen);
    }
}

bool ChainPage::values(Ui& ui, char text[8][14])
{
    followFx(ui);
    Param list[8];
    const int count = columns(list);
    for (int c = 0; c < count && ui.track < ui.trackCount(); c++)
    {
        if (list[c] == kSlotColumn)
            snprintf(text[c], 14, "Mod %d", slot_ + 1);
        else
            formatParam(list[c], ui.params[ui.track][list[c]], text[c], 14);
    }
    if (device_ != kDevMotion && held_ >= 0 && held_ < count && modulatable(list[held_]) &&
        ui.track < ui.trackCount())
        snprintf(text[held_], 14, "%+d", ui.mods[ui.track][slot_][list[held_]]);
    if (device_ == kDevMotion && ui.track < ui.trackCount())
    {
        Param knobs[kParamCount];
        const int offered = targets(ui, knobs);
        if (offered > 0)
        {
            const Param id = knobs[target_ < offered ? target_ : offered - 1];
            copyLabel(text[5], kParams[id].name);
            const int depth = ui.mods[ui.track][slot_][id];
            if (depth != 0)
                snprintf(text[6], 14, "%+d", depth);
            else
                copyLabel(text[6], "off");
        }
    }
    return true;
}

bool ChainPage::padHelp(Ui& ui, int, bool shifted, char what[48], char names[8][12])
{
    followFx(ui);
    const Param id = selected();
    if (shifted)
    {
        if ((id != kFx1Type && id != kFx2Type) || kind_ == kFxOff || ui.userPresets == nullptr)
            return false;
        snprintf(what, 48, "Your %s presets", kFxNames[kind_]);
        for (int n = 0; n < 8; n++)
        {
            const UserPreset& preset = ui.userPresets->at(kind_, n);
            snprintf(names[n], 12, "%s", preset.used ? preset.name : "Save");
        }
        return true;
    }
    if (fx_ >= 0 && kind_ == kFxGrain && pinMode_)
    {
        snprintf(what, 48, "Hold the grains at that place");
        for (int n = 0; n < 8; n++)
            snprintf(names[n], 12, "%d/8", n + 1);
        return true;
    }
    if ((id == kFx1Type || id == kFx2Type) && kind_ != kFxOff)
    {
        snprintf(what, 48, "%s presets", kFxNames[kind_]);
        for (int n = 0; n < 8; n++)
            snprintf(names[n], 12, "%s", kFxPresetTable[kind_][n].name);
        return true;
    }
    if (id == kSlotColumn)
    {
        snprintf(what, 48, "The loop's four modulators");
        return true;
    }
    if (id >= kParamCount)
        return false;
    snprintf(what, 48, "Set %s", kParams[id].name);
    const int max = kParams[id].max;
    for (int n = 4; n < 12; n++)
    {
        if (max < 11 && n > max)
            continue;
        formatParam(id, placeValue(id, n), names[n - 4], 12);
    }
    return true;
}

bool ChainPage::leftHelp(Ui& ui, int, char names[4][12])
{
    followFx(ui);
    if (fx_ >= 0 && kind_ == kFxGrain && pinMode_)
        return true;
    const Param id = selected();
    if (id == kSlotColumn)
    {
        for (int n = 0; n < kModSlots && n < 4; n++)
            snprintf(names[n], 12, "Mod %d", n + 1);
        return true;
    }
    if (id == kFx1Type || id == kFx2Type || id >= kParamCount)
        return true;
    const int max = kParams[id].max;
    for (int n = 0; n < 4 && n <= max; n++)
        formatParam(id, placeValue(id, n), names[n], 12);
    return true;
}

const char* ChainPage::pairHelp(Ui& ui)
{
    followFx(ui);
    if (fx_ >= 0 && kind_ == kFxGrain && pinMode_)
        return nullptr;
    const Param id = selected();
    if (id >= kParamCount || id == kFx1Type || id == kFx2Type || kParams[id].max < 11 ||
        !modulatable(id))
        return nullptr;
    return "Two pads in a row: the modulator swings the knob between them";
}

void ChainPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    uint8_t all[kTracks][12];
    placeLeds(ui, all);
    for (int t = 0; t < kTracks; t++)
        memcpy(level[t], all[t] + 4, 8);
}

void ChainPage::leftLeds(Ui& ui, uint8_t level[kTracks][4])
{
    uint8_t all[kTracks][12];
    placeLeds(ui, all);
    for (int t = 0; t < kTracks; t++)
        memcpy(level[t], all[t], 4);
}

void ChainPage::placeLeds(Ui& ui, uint8_t level[kTracks][12])
{
    followFx(ui);
    memset(level, led::kOff, kTracks * 12);
    if (fx_ >= 0 && column_[device_] == 0 && kind_ != kFxOff && !(kind_ == kFxGrain && pinMode_))
    {
        // The Effect column: the pads are presets, and a preset isn't a state to show.
        for (int t = 0; t < kTracks; t++)
        {
            for (int s = 4; s < 12; s++)
                level[t][s] = led::kDim;
        }
        return;
    }
    if (fx_ >= 0 && kind_ == kFxGrain && pinMode_)
    {
        for (int t = 0; t < kTracks; t++)
        {
            for (int s = 4; s < 12; s++)
                level[t][s] = s - 4 == pinned_[t] ? led::kBright : led::kDim;
        }
        return;
    }
    const Param id = selected();
    if (id == kSlotColumn)
    {
        // The first four pads of each row are the four modulators.
        for (int t = 0; t < kTracks; t++)
        {
            for (int s = 0; s < kModSlots; s++)
                level[t][s] = s == slot_ ? led::kBright : led::kDim;
        }
        return;
    }
    if (id >= kParamCount)
        return;
    const int max = kParams[id].max;
    for (int t = 0; t < kTracks; t++)
    {
        // The place whose value the knob has reached.
        int at = 0;
        for (int s = 1; s < 12 && (max >= 11 || s <= max); s++)
        {
            if (placeValue(id, s) <= ui.params[t][id])
                at = s;
        }
        for (int s = 0; s < 12; s++)
        {
            if (max < 11 && s > max)
                level[t][s] = led::kOff;
            else
                level[t][s] = s == at ? led::kBright : (s < at ? led::kLit : led::kDim);
        }
    }
}

// -- Settings ----------------------------------------------------------------------------------
bool SettingsPage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    if (index >= count_)
        return false;
    const Global id = ids_[index];
    // An on/off setting flips on its key; the rest are picked, then turned.
    if (kGlobals[id].max - kGlobals[id].min == 1)
        ui.setGlobal(id, ui.globals[id] ? 0 : 1);
    column_ = index;
    return true;
}

bool SettingsPage::encoder(Ui& ui, int delta)
{
    const Global id = ids_[column_];
    if (id == kTempo && ui.engine->view().barFrames.load() != 0)
    {
        ui.say("The loops set the tempo now");
        return true;
    }
    if (id == kRadioFreq)
    {
        // A station at a time; with Shift, on to the next one the radio can hear.
        Radio* radio = ui.platform->getRadio();
        if (ui.shift && radio != nullptr && ui.globals[kInputSource] != 0)
        {
            if (!radio->isinitialized())
            {
                ui.say("The radio isn't answering");
                return true;
            }
            radio->seek(delta > 0 ? Radio::kUp : Radio::kDown);
            ui.say(delta > 0 ? "Seeking up" : "Seeking down");
            return true;
        }
        const int spacing = radio != nullptr ? (int)(radio->getSpacing() * 100.0f + 0.5f) : 0;
        ui.setGlobal(id, ui.globals[id] + delta * (spacing > 0 ? spacing : 10));
        return true;
    }
    ui.setGlobal(id, ui.globals[id] + delta * (id == kLatency && !ui.shift ? 8 : 1));
    return true;
}

// The pages of settings shared by all loops (Input, Space), laid out as a Tracker parameter
// page: a column per screen key with its name and value in the footer, a bar for an amount, a
// list with the chosen item framed in white for a choice, and the red frame on the column
// the encoder turns.
// Starting points for the echo and reverb every loop sends to: with Shift, the pads.
struct SpacePreset
{
    const char* name;
    uint8_t time, feedback, tone, wash, size, damp, shimmer;
};
constexpr SpacePreset kSpacePresets[8] = {
    { "Room", 1, 20, 60, 10, 30, 55, 0 },  { "Hall", 3, 30, 55, 30, 70, 40, 0 },
    { "Slap", 0, 15, 70, 0, 20, 60, 0 },   { "Dub", 2, 62, 40, 20, 50, 50, 0 },
    { "Tape", 3, 75, 32, 10, 40, 60, 0 },  { "Shimmer", 5, 45, 60, 50, 80, 30, 60 },
    { "Wash", 4, 55, 50, 85, 85, 35, 20 }, { "Church", 7, 35, 45, 60, 100, 25, 35 },
};

void SettingsPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const int top = kBodyTop + 2, height = 390;
    char text[16];
    for (int c = 0; c < count_; c++)
    {
        const Global id = ids_[c];
        const int x = c * 100;
        const int range = kGlobals[id].max - kGlobals[id].min,
                  value = ui.globals[id] - kGlobals[id].min;
        if (range > 8)
        {
            bar(g, x, top + 8, height - 16, value, range, -1, colour::kWhite);
            continue;
        }
        for (int i = 0; i <= range; i++)
        {
            formatGlobal(id, kGlobals[id].min + i, text, sizeof(text));
            g.colour(i == value ? colour::kWhite : colour::kText);
            g.text(kFontLight17, x + 13, top + 9 + i * 27, text);
        }
        g.colour(colour::kWhite);
        g.outline(x + 4, top + 5 + value * 27, 90, 27);
    }
    g.colour(colour::kFrame);
    g.outline(column_ * 100, top, 98, height);

    // The input meter, where the eye already is when setting the gain.
    const int meter = ui.engine->view().inputLevel.load() * 310 / 255;
    if (meter > 0)
    {
        g.colour(meter > 290 ? colour::kRed : colour::kText);
        g.rect(Gfx::kWidth - 2, kBodyTop + 380 - meter, 2, meter);
    }
}

void SettingsPage::labels(Ui&, char text[8][14], bool[8])
{
    for (int c = 0; c < count_; c++)
        copyLabel(text[c], kGlobals[ids_[c]].name);
}

bool SettingsPage::values(Ui& ui, char text[8][14])
{
    for (int c = 0; c < count_; c++)
        formatGlobal(ids_[c], ui.globals[ids_[c]], text[c], 14);
    return true;
}

// A setting that's an amount or a short list is set from the pads, low to high, as a loop's
// knobs are. The ones that are a number to dial in (tempo, station, latency) aren't.
static bool padSetting(Global id)
{
    return id != kTempo && id != kRadioFreq && id != kLatency &&
           kGlobals[id].max > kGlobals[id].min;
}

bool SettingsPage::strip(Ui& ui, int, int step, bool down)
{
    if (ids_[0] == kSharedEchoTime && ui.shift)
    {
        if (down)
        {
            const SpacePreset& p = kSpacePresets[step & 7];
            ui.setGlobal(kSharedEchoTime, p.time);
            ui.setGlobal(kSharedEchoFeedback, p.feedback);
            ui.setGlobal(kSharedEchoTone, p.tone);
            ui.setGlobal(kEchoWash, p.wash);
            ui.setGlobal(kSpaceSize, p.size);
            ui.setGlobal(kSpaceDamp, p.damp);
            ui.setGlobal(kSpaceShimmer, p.shimmer);
            char text[40];
            snprintf(text, sizeof(text), "Echo and Space: %s", p.name);
            ui.say(text);
        }
        return true;
    }
    const Global id = ids_[column_];
    if (!padSetting(id))
        return false;
    if (down)
    {
        const int low = kGlobals[id].min, range = kGlobals[id].max - low;
        ui.setGlobal(id,
                     low + (range < 7 ? (step > range ? range : step) : (step * range + 3) / 7));
    }
    return true;
}

bool SettingsPage::padHelp(Ui&, int, bool shifted, char what[48], char names[8][12])
{
    if (shifted)
    {
        if (ids_[0] != kSharedEchoTime)
            return false;
        snprintf(what, 48, "Echo and Space presets");
        for (int n = 0; n < 8; n++)
            snprintf(names[n], 12, "%s", kSpacePresets[n].name);
        return true;
    }
    const Global id = ids_[column_];
    if (!padSetting(id))
        return false;
    snprintf(what, 48, "Set %s", kGlobals[id].name);
    const int low = kGlobals[id].min, range = kGlobals[id].max - low;
    for (int n = 0; n < 8; n++)
    {
        if (range < 7 && n > range)
            continue;
        formatGlobal(id, low + (range < 7 ? n : (n * range + 3) / 7), names[n], 12);
    }
    return true;
}

void SettingsPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    const Global id = ids_[column_];
    if (!padSetting(id))
    {
        loopLeds(ui, level);
        return;
    }
    const int low = kGlobals[id].min, range = kGlobals[id].max - low;
    const int value = ui.globals[id] - low;
    const int at = range < 7 ? value : (value * 7 + range / 2) / range;
    for (int t = 0; t < kTracks; t++)
    {
        for (int s = 0; s < 8; s++)
            level[t][s] = range < 7 && s > range
                            ? led::kOff
                            : (s == at ? led::kBright : (s < at ? led::kLit : led::kDim));
    }
}

} // namespace looper

// -- Master: the echo, the reverb, the Mod send's effect ---------------------------------------
namespace looper
{
namespace
{
constexpr Global kNone = kGlobalCount;
constexpr int kPicTop = kBodyTop + 8, kPicTall = 118, kPicEdge = 8, kPicWide = 784;
constexpr int kKnobTop = kBodyTop + 134, kKnobTall = 268;
constexpr const char* kMasterTitles[MasterPage::kViewCount] = { "Echo", "Space", "Mod", "Clouds" };

// The Mod module's sweep shapes, as the module draws them: phase 0..1 in, -1..1 out.
float modShape(int shape, float phase)
{
    phase -= floorf(phase);
    switch (shape)
    {
        case 1: return phase < 0.5f ? 4.0f * phase - 1.0f : 3.0f - 4.0f * phase;
        case 2: return 2.0f * phase - 1.0f;
        case 3: return 1.0f - 2.0f * phase;
        case 4: return phase < 0.5f ? 1.0f : -1.0f;
        case 5:
        {
            // Steps: eight held values a sweep, the same ones every time so it stands still.
            static const int8_t kHeld[8] = { 60, -90, 20, 100, -40, -70, 85, -10 };
            return (float)kHeld[(int)(phase * 8.0f) & 7] * 0.01f;
        }
        case 6: return 0.6f * sinf(6.2832f * phase) + 0.4f * sinf(6.2832f * 2.7f * phase + 1.0f);
        default: return sinf(6.2832f * phase);
    }
}

void picturePanel(Gfx& g, int top, int height, const char* caption)
{
    g.colour(colour::kPanel);
    g.rect(kPicEdge, top, kPicWide, height);
    g.colour(colour::kMid);
    g.text(kFontRegular12, kPicEdge + kPicWide - 8, top + 6, caption, kRight);
}
} // namespace

const char* MasterPage::title() const
{
    return kMasterTitles[view_];
}

void MasterPage::next(Ui& ui)
{
    const bool clouds = ui.globals[kModType] == kModClouds;
    view_ = (View)((view_ + 1) % (clouds ? kViewCount : kMore));
}

// What each key holds on the page showing. The level of the page's effect is always key 7
// and the master level key 8, so a hand finds them without looking.
void MasterPage::ids(Ui& ui, Global out[8]) const
{
    static constexpr Global kEchoIds[8] = { kSharedEchoTime, kSharedEchoFeedback,
                                            kSharedEchoTone, kEchoWash,
                                            kNone,           kNone,
                                            kSpaceReturn,    kMasterLevel };
    static constexpr Global kSpaceIds[8] = { kSpaceSize, kSpaceDamp, kSpaceShimmer, kNone,
                                             kNone,      kNone,      kSpaceReturn,  kMasterLevel };
    static constexpr Global kModIds[8] = { kModType,  kModRate,   kModDepth,  kModShape,
                                           kModColor, kModStereo, kModReturn, kMasterLevel };
    static constexpr Global kCloudIds[8] = {
        kModType,      kCloudPosition, kCloudSize, kCloudPitch,
        kCloudDensity, kCloudTexture,  kModReturn, kMasterLevel
    };
    static constexpr Global kMoreIds[8] = { kCloudFeedback, kCloudSpread, kCloudReverb,
                                            kCloudFreeze,   kNone,        kNone,
                                            kModReturn,     kMasterLevel };
    const bool clouds = ui.globals[kModType] == kModClouds;
    const Global* from =
      view_ == kEcho ? kEchoIds
                     : (view_ == kSpace
                          ? kSpaceIds
                          : (view_ == kMore && clouds ? kMoreIds : (clouds ? kCloudIds : kModIds)));
    for (int k = 0; k < 8; k++)
        out[k] = from[k];
    // Vibrato has no feedback, and a ring modulator's carrier doesn't sweep in a shape the
    // ear would name: a knob that does nothing is left off the page.
    if (from == kModIds && ui.globals[kModType] == 2)
        out[4] = kNone;
}

bool MasterPage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    Global id[8];
    ids(ui, id);
    if (id[index] == kNone)
        return false;
    if (kGlobals[id[index]].max - kGlobals[id[index]].min == 1)
        ui.setGlobal(id[index], ui.globals[id[index]] ? 0 : 1);
    column_[view_] = (uint8_t)index;
    return true;
}

bool MasterPage::encoder(Ui& ui, int delta)
{
    Global id[8];
    ids(ui, id);
    const Global at = id[column_[view_]];
    if (at == kNone)
        return true;
    const int range = kGlobals[at].max - kGlobals[at].min;
    ui.setGlobal(at, ui.globals[at] + delta * (ui.shift && range > 20 ? 10 : 1));
    return true;
}

bool MasterPage::strip(Ui& ui, int, int step, bool down)
{
    if ((view_ == kEcho || view_ == kSpace) && ui.shift)
    {
        if (down)
        {
            const SpacePreset& p = kSpacePresets[step & 7];
            ui.setGlobal(kSharedEchoTime, p.time);
            ui.setGlobal(kSharedEchoFeedback, p.feedback);
            ui.setGlobal(kSharedEchoTone, p.tone);
            ui.setGlobal(kEchoWash, p.wash);
            ui.setGlobal(kSpaceSize, p.size);
            ui.setGlobal(kSpaceDamp, p.damp);
            ui.setGlobal(kSpaceShimmer, p.shimmer);
            char text[40];
            snprintf(text, sizeof(text), "Echo and Space: %s", p.name);
            ui.say(text);
        }
        return true;
    }
    Global id[8];
    ids(ui, id);
    const Global at = id[column_[view_]];
    if (at == kNone)
        return false;
    if (down)
    {
        const int low = kGlobals[at].min, range = kGlobals[at].max - low;
        ui.setGlobal(at,
                     low + (range < 8 ? (step > range ? range : step) : (step * range + 3) / 7));
    }
    return true;
}

bool MasterPage::padHelp(Ui& ui, int, bool shifted, char what[48], char names[8][12])
{
    if (shifted)
    {
        if (view_ != kEcho && view_ != kSpace)
            return false;
        snprintf(what, 48, "Echo and Space presets");
        for (int n = 0; n < 8; n++)
            snprintf(names[n], 12, "%s", kSpacePresets[n].name);
        return true;
    }
    Global id[8];
    ids(ui, id);
    const Global at = id[column_[view_]];
    if (at == kNone)
        return false;
    char text[8][14];
    bool lit[8];
    labels(ui, text, lit);
    snprintf(what, 48, "Set %s", text[column_[view_]]);
    const int low = kGlobals[at].min, range = kGlobals[at].max - low;
    for (int n = 0; n < 8; n++)
    {
        if (range < 8 && n > range)
            continue;
        formatGlobal(at, low + (range < 8 ? n : (n * range + 3) / 7), names[n], 12);
    }
    return true;
}

void MasterPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    Global id[8];
    ids(ui, id);
    const Global at = id[column_[view_]];
    if (at == kNone)
    {
        loopLeds(ui, level);
        return;
    }
    const int low = kGlobals[at].min, range = kGlobals[at].max - low;
    const int value = ui.globals[at] - low;
    const int lit = range < 8 ? value : (value * 7 + range / 2) / range;
    for (int t = 0; t < kTracks; t++)
    {
        for (int s = 0; s < 8; s++)
            level[t][s] = range < 8 && s > range
                            ? led::kOff
                            : (s == lit ? led::kBright : (s < lit ? led::kLit : led::kDim));
    }
}

void MasterPage::labels(Ui& ui, char text[8][14], bool[8])
{
    Global id[8];
    ids(ui, id);
    // The Mod module's Colour is a different knob on each of its effects.
    static const char* const kColour[] = { "Feedback", "Feedback", "",    "Feedback",
                                           "Pitch",    "Bits",     "Tone" };
    for (int k = 0; k < 8; k++)
    {
        if (id[k] == kNone)
            text[k][0] = 0;
        else if (id[k] == kModColor)
            copyLabel(text[k], kColour[ui.globals[kModType] > 6 ? 0 : ui.globals[kModType]]);
        else if (id[k] == kModReturn)
            copyLabel(text[k], "Level");
        else if (id[k] == kModType)
            copyLabel(text[k], "Effect");
        else
            copyLabel(text[k], kGlobals[id[k]].name);
    }
}

bool MasterPage::values(Ui& ui, char text[8][14])
{
    Global id[8];
    ids(ui, id);
    for (int k = 0; k < 8; k++)
    {
        if (id[k] == kNone)
            text[k][0] = 0;
        else
            formatGlobal(id[k], ui.globals[id[k]], text[k], 14);
    }
    return true;
}

// One bar, and the repeats falling across it: each as loud as Feedback leaves it and as
// bright as Tone leaves it.
void MasterPage::drawEcho(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    picturePanel(g, top, height, "two bars: the hit, then its repeats");
    static constexpr float kBars[8] = {
        0.0625f, 0.125f, 0.1875f, 0.25f, 0.375f, 0.5f, 0.75f, 1.0f
    };
    const float time = kBars[ui.globals[kSharedEchoTime] & 7];
    const float feedback = (float)ui.globals[kSharedEchoFeedback] * 0.01f;
    const float tone = (float)ui.globals[kSharedEchoTone] * 0.01f;
    const int left = kPicEdge + 14, wide = kPicWide - 28, floor = top + height - 12,
              reach = height - 34;
    // The beats of the two bars.
    g.colour(colour::kDim);
    for (int beat = 0; beat <= 8; beat++)
        g.rect(left + beat * wide / 8, floor, 1, beat % 4 == 0 ? 8 : 4);
    g.colour(colour::kWhite);
    g.rect(left, floor - reach, 4, reach);
    float level = 1.0f, bright = 1.0f;
    for (int n = 1; n < 40; n++)
    {
        level *= feedback;
        bright *= 0.45f + 0.55f * tone;
        const float at = time * (float)n * 0.5f; // of the two bars
        if (at > 1.0f || level < 0.03f)
            break;
        const int tall = (int)(level * (float)reach);
        const int shade = 0x40 + (int)(bright * 175.0f);
        g.colour((uint32_t)(shade << 16 | shade << 8 | shade));
        g.rect(left + (int)(at * (float)wide), floor - tall, 4, tall < 2 ? 2 : tall);
    }
    // What goes on into the reverb.
    const int wash = ui.globals[kEchoWash] * (wide / 2) / 100;
    if (wash > 0)
    {
        g.colour(colour::kAmber);
        g.rect(left, top + 8, wash, 2);
        g.text(kFontRegular12, left + wash + 6, top + 2, "to Space");
    }
}

// The reverb's tail: how long it rings, how much sooner its top end goes, and with Shimmer
// the octave above coming up inside it.
void MasterPage::drawSpace(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    picturePanel(g, top, height, "the tail: white the body, grey the top end");
    const float size = (float)ui.globals[kSpaceSize] * 0.01f;
    const float damp = (float)ui.globals[kSpaceDamp] * 0.01f;
    const float shimmer = (float)ui.globals[kSpaceShimmer] * 0.01f;
    const int left = kPicEdge + 14, wide = kPicWide - 28, floor = top + height - 12,
              reach = height - 34;
    constexpr int kPoints = 96;
    const float body = 0.04f + size * size * 0.55f; // of the picture's width
    for (int pass = 0; pass < 3; pass++)
    {
        if (pass == 2 && shimmer <= 0.0f)
            break;
        const float decay = pass == 1 ? body * (1.0f - damp * 0.8f) : body;
        g.colour(pass == 0 ? colour::kWhite : (pass == 1 ? colour::kMid : colour::kAmber));
        g.beginStrip(pass == 0 ? 16 : 12);
        for (int i = 0; i < kPoints; i++)
        {
            const float t = (float)i / (kPoints - 1);
            float level = expf(-t / decay);
            if (pass == 2)
                level = shimmer * (t / body) * expf(1.0f - t / body) * 0.6f;
            g.point(left + (int)(t * (float)wide), floor - (int)(level * (float)reach));
        }
        g.endStrip();
    }
    g.colour(colour::kDim);
    g.rect(left, floor + 1, wide, 1);
}

// The Mod send's effect. The three that sweep a delay draw the sweep, a side a line; the
// phaser draws where its notch is going; the rest draw a sine going in and what comes out.
void MasterPage::drawMod(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    const int type = ui.globals[kModType];
    static const char* const kCaption[] = { "the delay being swept: white left, grey right",
                                            "the delay being swept: white left, grey right",
                                            "the delay being swept: white left, grey right",
                                            "the notch moving up and down the spectrum",
                                            "a sine in, and what comes out",
                                            "a sine in, and what comes out",
                                            "a sine in, and what comes out" };
    picturePanel(g, top, height, kCaption[type > 6 ? 0 : type]);
    const float depth = (float)ui.globals[kModDepth] * 0.01f;
    const float colour = (float)ui.globals[kModColor] * 0.01f;
    const float stereo = (float)ui.globals[kModStereo] * 0.01f;
    const int shape = ui.globals[kModShape];
    const float hz = 0.05f * powf(240.0f, (float)ui.globals[kModRate] * 0.01f);
    const int left = kPicEdge + 14, wide = kPicWide - 28, middle = top + height / 2 + 6,
              reach = height / 2 - 16;
    constexpr int kPoints = 160;
    // Four seconds across, so a faster sweep is visibly more waves.
    constexpr float kSeconds = 4.0f;
    const float now = (float)(ui.nowMs % 400000u) * 0.001f;
    g.colour(colour::kDim);
    g.rect(left, middle, wide, 1);
    if (type <= 2)
    {
        for (int side = 1; side >= 0; side--)
        {
            g.colour(side == 0 ? colour::kWhite : colour::kMid);
            g.beginStrip(side == 0 ? 16 : 12);
            for (int i = 0; i < kPoints; i++)
            {
                const float t = (float)i / (kPoints - 1) * kSeconds;
                const float y = modShape(shape, t * hz + (side ? stereo * 0.5f : 0.0f)) * depth;
                g.point(left + i * wide / (kPoints - 1), middle - (int)(y * (float)reach));
            }
            g.endStrip();
        }
        // Where the sweep is now.
        const float at = now * hz;
        const float phase = (at - floorf(at)) / (hz * kSeconds);
        if (phase <= 1.0f)
        {
            g.colour(colour::kAmber);
            g.rect(left + (int)(phase * (float)wide), top + 22, 2, height - 30);
        }
        return;
    }
    if (type == 3)
    {
        // The spectrum left to right, 20 Hz to 20 kHz, with the notch where the sweep has it.
        const float sweep = modShape(shape, now * hz);
        const float centre = 0.25f + colour * 0.5f + sweep * depth * 0.2f;
        g.colour(colour::kWhite);
        g.beginStrip(16);
        for (int i = 0; i < kPoints; i++)
        {
            const float f = (float)i / (kPoints - 1);
            float level = 1.0f;
            for (int notch = 0; notch < 2; notch++)
            {
                const float d = (f - centre - (float)notch * 0.22f) * 14.0f;
                level *= d * d / (1.0f + d * d);
            }
            g.point(left + i * wide / (kPoints - 1),
                    middle + reach - (int)(level * 2.0f * (float)reach));
        }
        g.endStrip();
        return;
    }
    float held = 0.0f, since = 1e9f;
    uint32_t seed = 0x1234567u;
    for (int pass = 0; pass < 2; pass++)
    {
        g.colour(pass == 0 ? colour::kDim : colour::kWhite);
        g.beginStrip(14);
        for (int i = 0; i < kPoints; i++)
        {
            const float x = (float)i / (kPoints - 1);
            const float in = sinf(6.2832f * 2.0f * x) * 0.8f;
            float out = in;
            if (pass == 1 && type == 4)
                out = in * sinf(6.2832f * (3.0f + colour * 28.0f) * x) * (0.3f + 0.7f * depth) +
                      in * (1.0f - (0.3f + 0.7f * depth));
            else if (pass == 1 && type == 5)
            {
                since += 1.0f;
                if (since >= 1.0f + depth * 9.0f)
                {
                    const float steps = 2.0f + (1.0f - colour) * 30.0f;
                    held = floorf(in * steps + 0.5f) / steps;
                    since = 0.0f;
                }
                out = held;
            }
            else if (pass == 1)
            {
                seed = seed * 1664525u + 1013904223u;
                out = in + ((float)(seed >> 16) * (1.0f / 32768.0f) - 1.0f) * depth * 0.5f;
            }
            g.point(left + i * wide / (kPoints - 1), middle - (int)(out * (float)reach));
        }
        g.endStrip();
    }
}

// Clouds' recording, the newest sound at the right, and the place the grains are being cut
// from: Position moves the bracket back in time, Size makes it wider.
void MasterPage::drawClouds(Ui& ui, int top, int height)
{
    Gfx& g = *ui.gfx;
    const bool frozen = ui.globals[kCloudFreeze] != 0;
    picturePanel(g,
                 top,
                 height,
                 frozen ? "frozen: the grains play what is held"
                        : "the last three seconds, now at the right");
    const Clouds& clouds = ui.engine->clouds();
    const int left = kPicEdge + 14, wide = kPicWide - 28, floor = top + height - 14,
              reach = height - 40;
    const int cellWide = wide / Clouds::kCells;
    const int head = clouds.headCell();
    g.colour(frozen ? colour::kAmber : colour::kText);
    for (int n = 0; n < Clouds::kCells; n++)
    {
        // Oldest first: the cell after the one being written is the oldest there is.
        const int cell = (head + 1 + n) % Clouds::kCells;
        const int tall = 2 + clouds.cell(cell) * (reach - 2) / 255;
        g.rect(left + n * cellWide, floor - tall, cellWide - 2, tall);
    }
    const float position = (float)ui.globals[kCloudPosition] * 0.01f;
    const float size = (float)ui.globals[kCloudSize] * 0.01f;
    // The module's grain runs from about a sixtieth of a second to a second.
    const float grain = 0.016f * powf(60.0f, size) / 2.97f;
    const int grainWide = (int)(grain * (float)wide) < 6 ? 6 : (int)(grain * (float)wide);
    const int at = left + wide - grainWide - (int)(position * (float)(wide - grainWide));
    g.colour(colour::kWhite);
    g.outline(at, top + 22, grainWide, height - 30);
    char text[16];
    snprintf(text, sizeof(text), "%+d st", ui.globals[kCloudPitch] - 24);
    g.text(kFontRegular12, at + 4, top + 24, ui.globals[kCloudPitch] != 24 ? text : "");
}

void MasterPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const bool clouds = ui.globals[kModType] == kModClouds;
    if (view_ == kMore && !clouds)
        view_ = kMod;
    // The effects, named along the top with the one on show in white: Master walks them.
    // Clouds has two pages and says so the way the effect pages do: two dots after its name,
    // this page's lit. It stays one name, not a second label.
    for (int v = 0; v < kMore; v++)
    {
        const bool shown = v == view_ || (v == kMod && view_ == kMore);
        const char* name = v == kMod && clouds ? "Clouds" : kMasterTitles[v];
        const Font font = shown ? kFontBold17 : kFontLight17;
        const int x = 16 + v * 110;
        g.colour(shown ? colour::kWhite : colour::kMid);
        g.text(font, x, kBodyTop + 2, name);
        if (v == kMod && clouds)
        {
            const int width = g.textWidth(font, name);
            for (int n = 0; n < 2; n++)
            {
                g.colour(shown && (view_ == kMore) == (n == 1) ? colour::kWhite : colour::kMid);
                g.rect(x + width + 7 + n * 9, kBodyTop + 11, 5, 5);
            }
        }
    }
    const int top = kPicTop + 26, tall = kPicTall - 26;
    if (view_ == kEcho)
        drawEcho(ui, top, tall);
    else if (view_ == kSpace)
        drawSpace(ui, top, tall);
    else if (clouds)
        drawClouds(ui, top, tall);
    else
        drawMod(ui, top, tall);

    Global id[8];
    ids(ui, id);
    char text[16];
    for (int c = 0; c < 8; c++)
    {
        if (id[c] == kNone)
            continue;
        const int x = c * 100;
        const int range = kGlobals[id[c]].max - kGlobals[id[c]].min,
                  value = ui.globals[id[c]] - kGlobals[id[c]].min;
        if (range > 8)
        {
            // Pitch rests in the middle and fills away from it, as the Tracker's Tune does.
            bar(g,
                x,
                kKnobTop + 8,
                kKnobTall - 16,
                value,
                range,
                id[c] == kCloudPitch || id[c] == kCloudDensity ? range / 2 : -1,
                colour::kWhite);
            continue;
        }
        for (int i = 0; i <= range; i++)
        {
            formatGlobal(id[c], kGlobals[id[c]].min + i, text, sizeof(text));
            g.colour(i == value ? colour::kWhite : colour::kText);
            g.text(kFontLight17, x + 13, kKnobTop + 9 + i * 27, text);
        }
        g.colour(colour::kWhite);
        g.outline(x + 4, kKnobTop + 5 + value * 27, 90, 27);
    }
    if (id[column_[view_]] == kNone)
        column_[view_] = 7;
    g.colour(colour::kFrame);
    g.outline(column_[view_] * 100, kKnobTop, 98, kKnobTall);

    // The output meter, beside the master level it answers to.
    const int meter = ui.engine->view().outputLevel.load() * (kKnobTall - 16) / 255;
    if (meter > 0)
    {
        g.colour(meter > kKnobTall - 36 ? colour::kRed : colour::kText);
        g.rect(Gfx::kWidth - 6, kKnobTop + kKnobTall - 8 - meter, 3, meter);
    }
}
} // namespace looper
