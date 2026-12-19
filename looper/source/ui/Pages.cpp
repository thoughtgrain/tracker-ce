#include "Pages.h"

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
void bar(Gfx& g, int x, int y, int w, int h, int value, int max, uint32_t fill)
{
    g.colour(colour::kDim);
    g.rect(x, y, w, h);
    const int filled = max > 0 ? (w * value + max / 2) / max : 0;
    if (filled > 0)
    {
        g.colour(fill);
        g.rect(x, y, filled, h);
    }
}

void column(Gfx& g, int x, int y, int w, int h, int value, int min, int max, uint32_t fill)
{
    g.colour(colour::kDim);
    g.rect(x, y, w, h);
    const int filled = max > min ? (h * (value - min) + (max - min) / 2) / (max - min) : 0;
    if (filled > 0)
    {
        g.colour(fill);
        g.rect(x, y + h - filled, w, filled);
    }
}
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

// The simplified picture: the loop as kBars rounded bars, each as tall as that slice is loud.
// It's the pattern editor's sample strip turned on its side, and it costs no bitmap upload.
void HomePage::buildBars(Ui& ui, int track, uint32_t length, uint32_t frames)
{
    measureBars(*ui.engine, track, 0, frames, length, bars_[track]);
}

// kBars heights (0 .. kLaneHeight / 2 - 1) for `frames` of a loop from `start`: any window of
// it, so a zoomed view measures what it shows instead of stretching a picture.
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

// A lane short enough that a pixel is less than one peak cell is drawn from the audio itself:
// the lowest and highest sample of each column, the way a sample editor draws a waveform. The
// peak table (one loudest value per 512 frames, no sign) is for loops too long for that, and
// for audio that's on the card rather than in memory.
bool HomePage::buildLaneFromSamples(Ui& ui, int track, uint32_t length, uint32_t frames)
{
    if (frames / kLaneWidth >= Engine::kPeakFrames || frames < (uint32_t)kLaneWidth)
        return false;
    const uint8_t* curve = heightCurve();
    const Engine& engine = *ui.engine;
    const int middle = kLaneHeight / 2;
    // At most 48 samples a column: enough to catch the shape, cheap enough for one pass.
    const uint32_t perColumn = frames / kLaneWidth;
    const uint32_t stride = perColumn / 48 + 1;
    int prevTop = middle, prevBottom = middle;
    for (int x = 0; x < kLaneWidth; x++)
    {
        const uint32_t from = (uint32_t)((uint64_t)x * frames / kLaneWidth);
        uint32_t to = (uint32_t)((uint64_t)(x + 1) * frames / kLaneWidth);
        if (from >= length)
            break;
        if (to > length)
            to = length;
        int low = 32767, high = -32768;
        for (uint32_t f = from; f < to; f += stride)
        {
            const uint16_t chunk = engine.chunkOf(track, f >> kChunkShift);
            if (chunk == kNoChunk)
                return false; // part of the loop is on the card: use the peak table
            const int16_t* frame = engine.chunkMemory(chunk) + 2 * (f & kChunkMask);
            const int v = (frame[0] + frame[1]) / 2;
            low = v < low ? v : low;
            high = v > high ? v : high;
        }
        if (low > high)
            continue;
        auto row = [&](int v)
        {
            const int h = curve[(v < 0 ? -v : v) >> 8];
            return v < 0 ? middle + h : middle - h;
        };
        int top = row(high), bottom = row(low);
        // Joined to the column before, so a slow wave is a line and not a row of dots.
        if (x > 0)
        {
            if (top > prevBottom)
                top = prevBottom;
            if (bottom < prevTop)
                bottom = prevTop;
        }
        prevTop = row(high);
        prevBottom = row(low);
        const uint8_t mask = (uint8_t)(0x80 >> (x & 7));
        for (int y = top; y <= bottom; y++)
            bits_[y * kLaneStride + (x >> 3)] |= mask;
    }
    return true;
}

void HomePage::buildLane(Ui& ui, int track)
{
    const uint32_t length = ui.engine->track(track).length.load();
    const uint32_t frames = span_[track];
    memset(bars_[track], 0, sizeof(bars_[track]));
    if (length > 0 && frames >= (uint32_t)kBars)
        buildBars(ui, track, length, frames);
    if (barsStyle(ui))
        return; // no picture to make or send
    memset(bits_, 0, kLaneBytes);
    if (length > 0 && frames > 0 && buildLaneFromSamples(ui, track, length, frames))
    {
        // drawn
    }
    else if (length > 0 && frames > 0)
    {
        memset(bits_, 0, kLaneBytes);
        const uint8_t* peaks = ui.engine->peaks(track);
        const uint32_t cells = (length + Engine::kPeakFrames - 1) >> Engine::kPeakShift;
        const uint32_t spanCells = (frames + Engine::kPeakFrames - 1) >> Engine::kPeakShift;
        for (int x = 0; x < kLaneWidth; x++)
        {
            uint32_t from = (uint32_t)((uint64_t)x * spanCells / kLaneWidth);
            uint32_t to = (uint32_t)((uint64_t)(x + 1) * spanCells / kLaneWidth);
            if (to <= from)
                to = from + 1;
            if (from >= cells)
                break;
            if (to > cells)
                to = cells;
            uint8_t peak = 0;
            for (uint32_t c = from; c < to; c++)
            {
                if (peaks[c] > peak)
                    peak = peaks[c];
            }
            // Quiet audio still shows: the scale is a square root, not a straight line.
            int half = 0;
            while ((half + 1) * (half + 1) * 255 <= (int)peak * (kLaneHeight / 2 - 1) * (kLaneHeight / 2 - 1))
                half++;
            const uint8_t mask = (uint8_t)(0x80 >> (x & 7));
            for (int y = kLaneHeight / 2 - half; y <= kLaneHeight / 2 + half; y++)
                bits_[y * kLaneStride + (x >> 3)] |= mask;
        }
    }
    ui.gfx->upload(Gfx::kBitmapBase + (uint32_t)track * 0x2000, bits_, kLaneBytes);
}

bool HomePage::clearPressed(Ui& ui, int track, bool all)
{
    const int want = all ? kTracks : track;
    if (clearArmed_ == want && ui.nowMs - clearArmedMs_ < 2000)
    {
        clearArmed_ = -1;
        if (all)
            ui.engine->post(Engine::kClearAll);
        else
            ui.engine->post(Engine::kClear, (uint8_t)track);
        ui.say(all ? "All tracks cleared" : "Track cleared");
        return true;
    }
    if (!all && ui.engine->track(track).state.load() == TrackState::kEmpty)
    {
        ui.say("Nothing to clear");
        return true;
    }
    clearArmed_ = want;
    clearArmedMs_ = ui.nowMs;
    ui.say(all ? "Press again to clear ALL tracks" : "Press again to clear this track");
    return true;
}

void HomePage::reversePressed(Ui& ui, int track)
{
    const int speed = ui.params[track][kTapeSpeed];
    if (speed == 80)
    {
        ui.say("The tape is stopped: turn Speed first");
        return;
    }
    // Speed runs -2x .. +2x either side of 80, so the other direction is its mirror image.
    ui.setParam(track, kTapeSpeed, 160 - speed);
    ui.say(speed > 80 ? "Backwards" : "Forwards");
}

// Rec, the first screen key and the first pad of a row all come here.
void HomePage::recordPressed(Ui& ui, int track)
{
    const uint8_t* p = ui.params[track];
    if (ui.engine->track(track).state.load() == TrackState::kPlaying &&
        (p[kTapeSpeed] != kParams[kTapeSpeed].def || p[kTapeSlice] != 0))
        ui.say("Overdub needs Speed x1.00 and Slice off");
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
        case 1: ui.engine->post(Engine::kPlayStop, track); return true;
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

bool HomePage::strip(Ui& ui, int track, int step, bool down)
{
    if (!down)
        return true;
    if (ui.engine->track(track).length.load() == 0)
    {
        ui.say("No loop on this track yet");
        return true;
    }
    ui.engine->post(Engine::kJump, (uint8_t)track, step);
    return true;
}

void HomePage::refreshLanes(Ui& ui)
{
    // The waveform pictures aren't kept up while the bars are showing: make them again.
    if (style_ != ui.globals[kLaneStyle])
    {
        style_ = ui.globals[kLaneStyle];
        for (uint32_t& serial : serial_)
            serial = ~serial;
    }
    // At most one lane's picture is rebuilt per frame: an upload is a few milliseconds.
    for (int n = 0; n < kTracks; n++)
    {
        const int i = (int)((ui.nowMs / 16 + (uint32_t)n) % kTracks);
        const TrackView& view = ui.engine->track(i);
        const uint32_t serial = view.peakSerial.load();
        const uint32_t frames = span(ui, i);
        const bool recording = view.state.load() == TrackState::kRecording ||
                               view.state.load() == TrackState::kOverdubbing;
        if ((serial != serial_[i] || frames != span_[i]) && (!recording || ui.nowMs - builtMs_[i] > 120))
        {
            serial_[i] = serial;
            span_[i] = frames;
            builtMs_[i] = ui.nowMs;
            buildLane(ui, i);
            break;
        }
    }
}

bool HomePage::drawLane(Ui& ui, int track, int x, int y, int bars)
{
    if (ui.engine->track(track).length.load() == 0 || span_[track] == 0)
        return false;
    Gfx& g = *ui.gfx;
    if (!barsStyle(ui))
    {
        g.bitmap1(
          Gfx::kBitmapBase + (uint32_t)track * 0x2000, x, y, kLaneWidth, kLaneHeight, kLaneStride);
        return true;
    }
    // Each bar is a line with round ends, a little over half its slot wide. The ends add the
    // line's own half width, so the line itself stops that much short.
    const int group = kBars / bars, slot = kLaneWidth / bars;
    const int radius16 = slot * 16 * 3 / 10, radius = (radius16 + 8) / 16;
    const int middle = y + kLaneHeight / 2;
    g.beginLines(radius16);
    for (int b = 0; b < bars; b++)
    {
        int half = 0;
        for (int i = 0; i < group; i++)
            half = bars_[track][b * group + i] > half ? bars_[track][b * group + i] : half;
        half = half > radius ? half - radius : 0;
        const int cx = x + (b * kLaneWidth + kLaneWidth / 2) / bars;
        g.segment(cx, middle - half, cx, middle + half);
    }
    g.endLines();
    return true;
}

void HomePage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const uint32_t bar = ui.engine->view().barFrames.load();

    refreshLanes(ui);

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
        g.text(kFontRegular14, 40, y + 12, stateWord(state, view.closing.load(), muted));

        if (state == TrackState::kCountIn && bar > 0)
        {
            const uint32_t beat = bar / 4;
            snprintf(text, sizeof(text), "in %u", (unsigned)(view.countIn.load() / (beat ? beat : 1) + 1));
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
        if (length > 0 && ui.params[i][kTapeSpeed] < 80)
        {
            g.colour(colour::kAmber);
            g.text(kFontRegular12, 16 + g.textWidth(kFontRegular12, text) + 8, y + 40, "rev");
        }

        // Which devices of the chain are doing something: T G F C E M.
        static const char kLetters[] = "TGFCEM";
        bool active[6];
        chainActivity(ui.params[i], active);
        for (int d = 0; d < 6; d++)
        {
            const char letter[2] = { kLetters[d], 0 };
            g.colour(active[d] ? colour::kAmber : colour::kDim);
            g.text(kFontRegular12, 16 + d * 14, y + 64, letter);
        }

        const int waveY = y + 17;
        if (!barsStyle(ui) || length == 0)
        {
            g.colour(colour::kDim);
            g.rect(kWaveX, waveY + HomePage::kLaneHeight / 2, kLaneWidth, 1);
        }
        if (length > 0 && span_[i] > 0)
        {
            g.colour(red ? colour::kRed : (muted || state == TrackState::kStopped ? colour::kMid : colour::kText));
            drawLane(ui, i, kWaveX, waveY);
            // Bar lines are cut out of the waveform, so they show however loud it is. (The
            // rounded bars already fall on the steps; lines through them would only be noise.)
            if (!barsStyle(ui) && bar > 0 && span_[i] / bar <= 32)
            {
                g.colour(selected ? colour::kPanel : colour::kBlack);
                for (uint32_t b = 1; b * bar < span_[i]; b++)
                {
                    const int x = kWaveX + (int)((uint64_t)b * bar * kLaneWidth / span_[i]);
                    g.rect(x, waveY, 2, kLaneHeight);
                }
            }
            if (state != TrackState::kRecording)
            {
                const int x = kWaveX + (int)((uint64_t)view.position.load() * kLaneWidth / length);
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
    copyLabel(text[1], view.state.load() == TrackState::kStopped ? "Play" : "Stop");
    copyLabel(text[2], "Mute");
    lit[2] = view.muted.load();
    copyLabel(text[3], view.undo.load() == 2 ? "Redo" : "Undo");
    copyLabel(text[4], clearArmed_ == ui.track && ui.nowMs - clearArmedMs_ < 2000 ? "Sure?" : "Clear");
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
        for (int s = 0; s < 8; s++)
            level[i][s] = (uint32_t)s == eighth && playing ? led::kBright : led::kDim;
    }
}

void HomePage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

// -- Chain -------------------------------------------------------------------------------------
int ChainPage::columns(Param out[8]) const
{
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
    if (!down)
        return true;
    Param list[8];
    const int count = columns(list);
    if (index < count)
    {
        column_[device_] = (uint8_t)index;
        return true;
    }
    if (index == 7)
    {
        // Back to how the device starts: on this track, or with Shift on all four.
        for (int t = 0; t < kTracks; t++)
        {
            if (!ui.shift && t != ui.track)
                continue;
            for (int c = 0; c < count; c++)
                ui.setParam(t, list[c], kParams[list[c]].def);
        }
        ui.say(ui.shift ? "Device reset on all tracks" : "Device reset on this track");
        return true;
    }
    return false;
}

bool ChainPage::button(Ui&, Button button, bool down)
{
    if (button != kBtnLeft && button != kBtnRight)
        return false;
    if (down)
        device_ = (Device)((device_ + (button == kBtnRight ? 1 : kDeviceCount - 1)) % kDeviceCount);
    return true;
}

bool ChainPage::encoder(Ui& ui, int delta)
{
    const Param id = selected();
    // Shift turns the same knob on all four tracks, each from where it is.
    for (int t = 0; t < kTracks; t++)
    {
        if (ui.shift || t == ui.track)
            ui.setParam(t, id, ui.params[t][id] + delta);
    }
    return true;
}

bool ChainPage::strip(Ui& ui, int track, int step, bool down)
{
    if (!down)
        return true;
    const Param id = selected();
    const int max = kParams[id].max;
    // The eight pads are eight positions of the knob, low to high. A stepped parameter with
    // fewer values than pads uses the leftmost ones.
    int value = max < 7 ? (step > max ? max : step) : (step * max + 3) / 7;
    if (id == kTapeSpeed)
    {
        // Speeds worth landing on: -2, -1, -1/2, stop, 1/2, 1, 1.5, 2.
        static const uint8_t kSpeeds[8] = { 0, 40, 60, 80, 100, 120, 140, 160 };
        value = kSpeeds[step];
    }
    ui.setParam(track, id, value);
    return true;
}

void ChainPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    // The chain along the top, in signal order.
    for (int d = 0; d < kDeviceCount; d++)
    {
        g.colour(d == device_ ? colour::kWhite : colour::kMid);
        g.text(d == device_ ? kFontBold17 : kFontLight17, 16 + d * 112, kBodyTop + 4, kDeviceNames[d]);
        if (d == device_)
            g.rect(16 + d * 112, kBodyTop + 28, g.textWidth(kFontBold17, kDeviceNames[d]), 2);
    }

    Param list[8];
    const int count = columns(list);
    const int top = kBodyTop + 46;
    const int rowStep = 88;
    for (int t = 0; t < kTracks; t++)
    {
        const int y = top + t * rowStep;
        const bool selectedTrack = t == ui.track;
        if (selectedTrack)
        {
            g.colour(colour::kPanel);
            g.rect(0, y, Gfx::kWidth, rowStep - 6);
            g.colour(colour::kWhite);
            g.rect(0, y, 4, rowStep - 6);
        }
        for (int c = 0; c < count; c++)
        {
            const Param id = list[c];
            const int x = c * 100 + 14;
            const bool focus = selectedTrack && c == column_[device_];
            char text[16];
            formatParam(id, ui.params[t][id], text, sizeof(text));
            g.colour(focus ? colour::kWhite : (selectedTrack ? colour::kText : colour::kMid));
            g.text(focus ? kFontBold17 : kFontLight17, x, y + 12, text);
            bar(g, x, y + 50, 76, 8, ui.params[t][id], kParams[id].max,
                focus ? colour::kWhite : (selectedTrack ? colour::kText : colour::kMid));
        }
        char number[4];
        snprintf(number, sizeof(number), "%d", t + 1);
        g.colour(selectedTrack ? colour::kWhite : colour::kMid);
        g.text(kFontBold17, 770, y + 28, number);
    }
}

void ChainPage::labels(Ui&, char text[8][14], bool lit[8])
{
    Param list[8];
    const int count = columns(list);
    for (int c = 0; c < count; c++)
    {
        copyLabel(text[c], kParams[list[c]].name);
        lit[c] = c == column_[device_];
    }
    copyLabel(text[7], "Reset");
}

void ChainPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    const Param id = selected();
    const int max = kParams[id].max;
    for (int t = 0; t < kTracks; t++)
    {
        const int value = ui.params[t][id];
        const int at = max < 7 ? value : (value * 7 + max / 2) / max;
        for (int s = 0; s < 8; s++)
        {
            if (max < 7 && s > max)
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
    ui.setGlobal(id, ui.globals[id] + delta * (id == kLatency && !ui.shift ? 8 : 1));
    return true;
}

void SettingsPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    for (int c = 0; c < count_; c++)
    {
        const Global id = ids_[c];
        const int x = c * 100;
        const bool focus = c == column_;
        char text[16];
        formatGlobal(id, ui.globals[id], text, sizeof(text));
        if (focus)
        {
            g.colour(colour::kPanel);
            g.rect(x + 2, kBodyTop + 8, 96, 400);
        }
        g.colour(focus ? colour::kWhite : colour::kText);
        g.text(focus ? kFontBold17 : kFontLight17, x + 50, kBodyTop + 24, text, kCentre);
        column(g, x + 38, kBodyTop + 70, 24, 310, ui.globals[id], kGlobals[id].min, kGlobals[id].max,
               focus ? colour::kWhite : colour::kMid);
    }
    // The input meter, where the eye already is when setting the gain.
    const int meter = ui.engine->view().inputLevel.load() * 310 / 255;
    g.colour(colour::kDim);
    g.rect(Gfx::kWidth - 14, kBodyTop + 70, 6, 310);
    if (meter > 0)
    {
        g.colour(meter > 290 ? colour::kRed : colour::kAmber);
        g.rect(Gfx::kWidth - 14, kBodyTop + 380 - meter, 6, meter);
    }
}

void SettingsPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    for (int c = 0; c < count_; c++)
    {
        copyLabel(text[c], kGlobals[ids_[c]].name);
        const Global id = ids_[c];
        lit[c] = kGlobals[id].max - kGlobals[id].min == 1 ? ui.globals[id] != 0 : c == column_;
    }
}

void SettingsPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

} // namespace looper
