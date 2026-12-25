#include "EditPage.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr int kBodyTop = 32;
constexpr int kEdge = 60, kWidth = 680, kWaveTop = kBodyTop + 86, kWaveHeight = 192;
// The editor's picture in the display's memory, after the loop page's four and the one-loop
// page's one.
constexpr uint32_t kPicture = Gfx::kBitmapBase + 5 * HomePage::kLaneBytes;
// A sixteenth of the loop, the grid the points snap to.
constexpr uint32_t kGrid = kTrimUnits / 16;
// The two points are never closer than this: a hundredth of the loop.
constexpr uint32_t kApart = kTrimUnits / 100;

void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}

void seconds(uint32_t frames, char* out, int size)
{
    const uint32_t ms = (uint32_t)((uint64_t)frames * 1000 / 44118);
    snprintf(out, size, "%u.%03u s", (unsigned)(ms / 1000), (unsigned)(ms % 1000));
}
} // namespace

uint32_t EditPage::point(const Ui& ui, int track, int which)
{
    return which == 0 ? trimUnits(ui.params[track][kTrimStart], ui.params[track][kTrimStartFine])
                      : trimUnits(ui.params[track][kTrimEnd], ui.params[track][kTrimEndFine]);
}

void EditPage::setPoint(Ui& ui, int track, int which, uint32_t units)
{
    ui.setParam(track, which == 0 ? kTrimStart : kTrimEnd, (int)(units / 200));
    ui.setParam(track, which == 0 ? kTrimStartFine : kTrimEndFine, (int)(units % 200));
}

// What the page shows: all of the loop, or a part of it round the point being moved.
void EditPage::view(Ui& ui, uint32_t& start, uint32_t& span) const
{
    span = kTrimUnits >> (2 * zoom_);
    const uint32_t centre = marker_ == 2 ? spot_[ui.track] : point(ui, ui.track, marker_);
    start = centre > span / 2 ? centre - span / 2 : 0;
    if (start + span > kTrimUnits)
        start = kTrimUnits - span;
}

bool EditPage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    const TrackView& track = ui.engine->track(ui.track);
    switch (index)
    {
        case 0:
        case 1: marker_ = (uint8_t)index; return true;
        case 6:
            if (track.length.load() == 0)
            {
                ui.say("Nothing recorded on this loop yet");
                return true;
            }
            // The spot: the dial scrolls through the loop from here on, and the loops move
            // with it, so what's turned past is heard.
            marker_ = 2;
            ui.engine->post(Engine::kSeek,
                            (uint8_t)ui.track,
                            (int32_t)trimFrames(track.length.load(), spot_[ui.track]));
            ui.say("Dial: scroll the loops. Rec: overdub from the spot");
            return true;
        case 2: snap_ = !snap_; return true;
        case 3: zoom_ = (uint8_t)((zoom_ + 1) % 3); return true;
        case 4: ui.askName("Loop name", ui.loopName[ui.track], Ui::kLoopName); return true;
        case 5:
            if (track.length.load() == 0)
                ui.say("Nothing recorded on this loop yet");
            else
                ui.engine->post(Engine::kPlayStop, (uint8_t)ui.track);
            return true;
        case 7:
            setPoint(ui, ui.track, 0, 0);
            setPoint(ui, ui.track, 1, kTrimUnits);
            ui.say("The whole loop plays again");
            return true;
    }
    return false;
}

bool EditPage::encoder(Ui& ui, int delta)
{
    // On the grid a click is a sixteenth of the loop (Shift: a 128th). Off it, a click is
    // a pixel of what's on show, so zooming in is what makes it finer (Shift: the finest).
    uint32_t start, span;
    view(ui, start, span);
    const uint32_t step = snap_ ? (ui.shift ? kGrid / 8 : kGrid) : (ui.shift ? 1 : span / kWidth);
    if (marker_ == 2)
    {
        // The spot can be anywhere in the recording; it goes round at the ends.
        const uint32_t length = ui.engine->track(ui.track).length.load();
        if (length == 0)
            return true;
        int64_t at = (int64_t)spot_[ui.track];
        if (snap_ && at % step != 0)
            at = delta > 0 ? at - at % step + step : at - at % step;
        else
            at += (int64_t)delta * (int64_t)(step ? step : 1);
        at = ((at % (int64_t)kTrimUnits) + kTrimUnits) % kTrimUnits;
        spot_[ui.track] = (uint32_t)at;
        ui.engine->post(
          Engine::kSeek, (uint8_t)ui.track, (int32_t)trimFrames(length, (uint32_t)at));
        return true;
    }
    const uint32_t from = point(ui, ui.track, 0), to = point(ui, ui.track, 1);
    int64_t at = (int64_t)(marker_ == 0 ? from : to);
    if (snap_ && at % step != 0)
        at = delta > 0 ? at - at % step + step : at - at % step; // first onto the grid
    else
        at += (int64_t)delta * (int64_t)(step ? step : 1);
    const int64_t low = marker_ == 0 ? 0 : (int64_t)from + kApart;
    const int64_t high = marker_ == 0 ? (int64_t)to - kApart : (int64_t)kTrimUnits;
    at = at < low ? low : (at > high ? high : at);
    setPoint(ui, ui.track, marker_, (uint32_t)at);
    return true;
}

// The pads of the selected loop's row put the point being moved on an eighth of the loop.
bool EditPage::strip(Ui& ui, int track, int step, bool down)
{
    const uint8_t bit = (uint8_t)(1 << step);
    const uint8_t others = (uint8_t)(padsDown_[track] & ~bit);
    padsDown_[track] = (uint8_t)(down ? padsDown_[track] | bit : padsDown_[track] & ~bit);
    if (!down)
        return true;
    if (track != ui.track)
        return false;
    if (others != 0)
    {
        // Two pads held: the loop's two points in one go, round the eighths between them.
        int first = 0;
        while ((others & (1 << first)) == 0)
            first++;
        const int low = first < step ? first : step, high = first < step ? step : first;
        setTrim(
          ui, track, (uint32_t)low * (kTrimUnits / 8), (uint32_t)(high + 1) * (kTrimUnits / 8));
        char text[64];
        snprintf(text, sizeof(text), "Start and End: eighths %d to %d", low + 1, high + 1);
        ui.say(text);
        return true;
    }
    if (marker_ == 2)
    {
        const uint32_t length = ui.engine->track(ui.track).length.load();
        spot_[ui.track] = (uint32_t)step * (kTrimUnits / 8);
        if (length != 0)
            ui.engine->post(
              Engine::kSeek, (uint8_t)ui.track, (int32_t)trimFrames(length, spot_[ui.track]));
        return true;
    }
    const uint32_t from = point(ui, ui.track, 0), to = point(ui, ui.track, 1);
    const uint32_t at = (uint32_t)(marker_ == 0 ? step : step + 1) * (kTrimUnits / 8);
    if (marker_ == 0 ? at + kApart <= to : at >= from + kApart)
        setPoint(ui, ui.track, marker_, at);
    return true;
}

void EditPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const TrackView& track = ui.engine->track(ui.track);
    const uint32_t length = track.length.load();
    const TrackState state = track.state.load();
    if (length == 0 || state == TrackState::kRecording || state == TrackState::kLoading ||
        state == TrackState::kCountIn)
    {
        g.colour(colour::kText);
        g.text(kFontLight17, 400, 200, "Nothing recorded on this loop yet", kCentre);
        g.colour(colour::kMid);
        g.text(
          kFontRegular14, 400, 236, "Record or load one, then set its loop points here", kCentre);
        return;
    }

    uint32_t start, span;
    view(ui, start, span);
    const uint32_t firstFrame = trimFrames(length, start);
    const uint32_t frames = trimFrames(length, span);
    const uint32_t serial = track.peakSerial.load();
    if (ui.track != builtTrack_ || start != builtStart_ || span != builtSpan_ ||
        (serial != builtSerial_ && ui.nowMs - builtMs_ > 250))
    {
        builtTrack_ = ui.track;
        builtStart_ = start;
        builtSpan_ = span;
        builtSerial_ = serial;
        builtMs_ = ui.nowMs;
        HomePage::measureWave(
          *ui.engine, ui.track, firstFrame, frames ? frames : 1, length, home_->scratch());
        g.upload(kPicture, home_->scratch(), HomePage::kLaneBytes);
    }

    const uint32_t from = point(ui, ui.track, 0), to = point(ui, ui.track, 1);
    // Where a place along the loop is on the page, or off either end of it.
    auto across = [&](uint32_t units)
    {
        if (units <= start)
            return kEdge;
        if (units >= start + span)
            return kEdge + kWidth;
        return kEdge + (int)((uint64_t)(units - start) * kWidth / span);
    };
    const int x0 = across(from), x1 = across(to);

    // The part that plays has the lighter ground; the rest of the recording is still there,
    // on black.
    g.colour(colour::kPanel);
    g.rect(x0, kWaveTop, x1 - x0, kWaveHeight);
    // The grid the points snap to.
    g.colour(colour::kDim);
    for (uint32_t line = 0; line <= 16; line++)
    {
        const uint32_t at = line * kGrid;
        if (at >= start && at <= start + span)
            g.rect(across(at), kWaveTop + kWaveHeight + 4, 1, line % 4 == 0 ? 10 : 5);
    }
    g.colour(track.muted.load() || state == TrackState::kStopped ? colour::kMid : colour::kText);
    g.bitmap1Scaled(kPicture,
                    kEdge,
                    kWaveTop,
                    HomePage::kLaneWidth,
                    HomePage::kLaneHeight,
                    HomePage::kLaneStride,
                    kWidth,
                    kWaveHeight);

    // The two points: a line down the waveform with a flag at the top, the one the encoder
    // moves in white.
    for (int which = 0; which < 2; which++)
    {
        const uint32_t at = which == 0 ? from : to;
        if (at < start || at > start + span)
            continue;
        const int x = which == 0 ? x0 : x1 - 2;
        g.colour(which == marker_ ? colour::kWhite : colour::kAmber);
        g.rect(x, kWaveTop - 14, 2, kWaveHeight + 14);
        g.rect(which == 0 ? x : x - 8, kWaveTop - 14, 10, 8);
    }
    // The spot: red, the colour of Rec, because that's where Rec will start writing.
    if (marker_ == 2 || spot_[ui.track] != 0)
    {
        const uint32_t at = spot_[ui.track];
        if (at >= start && at <= start + span)
        {
            g.colour(marker_ == 2 ? colour::kRed : colour::kFrame);
            g.rect(across(at), kWaveTop - 14, 2, kWaveHeight + 14);
            g.rect(across(at) - 4, kWaveTop - 14, 10, 4);
        }
    }
    const uint8_t armed = track.armed.load();
    if (armed != 0)
    {
        g.colour(colour::kRed);
        g.text(kFontRegular14,
               400,
               kWaveTop + kWaveHeight + 22,
               armed == 2 ? "Waiting for sound, then overdubbing from the spot"
                          : "Lead-in: overdub starts at the spot",
               kCentre);
    }
    if (state == TrackState::kPlaying || state == TrackState::kOverdubbing)
    {
        const uint32_t head = (uint32_t)((uint64_t)track.position.load() * kTrimUnits / length);
        if (head >= start && head <= start + span)
        {
            g.colour(colour::kWhite);
            g.rect(across(head), kWaveTop, 1, kWaveHeight);
        }
    }

    // Start, how much plays, end.
    char time[16], text[64];
    seconds(trimFrames(length, from), time, sizeof(time));
    g.colour(marker_ == 0 ? colour::kWhite : colour::kMid);
    g.text(kFontRegular14, kEdge, kBodyTop + 20, "Start");
    g.text(kFontLight17, kEdge, kBodyTop + 40, time);
    seconds(trimFrames(length, to), time, sizeof(time));
    g.colour(marker_ == 1 ? colour::kWhite : colour::kMid);
    g.text(kFontRegular14, kEdge + kWidth, kBodyTop + 20, "End", kRight);
    g.text(kFontLight17, kEdge + kWidth, kBodyTop + 40, time, kRight);
    seconds(trimFrames(length, to - from), time, sizeof(time));
    const uint32_t sixteenths = (to - from) / kGrid;
    if ((to - from) % kGrid == 0)
        snprintf(text, sizeof(text), "%s  (%u/16 of the loop)", time, (unsigned)sixteenths);
    else
        snprintf(text, sizeof(text), "%s", time);
    g.colour(from == 0 && to == kTrimUnits ? colour::kMid : colour::kText);
    g.text(kFontRegular14,
           400,
           kBodyTop + 20,
           from == 0 && to == kTrimUnits ? "All of it plays" : "Plays",
           kCentre);
    g.text(kFontLight17, 400, kBodyTop + 40, text, kCentre);
}

void EditPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    const TrackView& track = ui.engine->track(ui.track);
    copyLabel(text[0], "Start");
    copyLabel(text[1], "End");
    lit[marker_ == 2 ? 6 : marker_] = true;
    copyLabel(text[2], snap_ ? "Snap 1/16" : "Snap off");
    static const char* const kZooms[] = { "Zoom x1", "Zoom x4", "Zoom x16" };
    copyLabel(text[3], kZooms[zoom_ % 3]);
    copyLabel(text[4], "Name");
    copyLabel(text[5], track.state.load() == TrackState::kStopped ? "Play" : "Stop");
    copyLabel(text[6], "Spot");
    copyLabel(text[7], "Whole loop");
}

// Rec on this page, with the spot chosen, is an overdub that starts at the spot: the loops go
// back a bar, the click counts it in, and the writing begins there. (With Rec waits on, they
// stand at the spot until something is played.) Any other time Rec is what it always is.
bool EditPage::button(Ui& ui, Button button, bool down)
{
    if (button != kBtnRec || ui.shift || marker_ != 2)
        return false;
    const TrackView& track = ui.engine->track(ui.track);
    const TrackState state = track.state.load();
    if (track.armed.load() != 0 || state == TrackState::kOverdubbing || track.length.load() == 0)
        return false; // Rec calls it off, or ends the overdub, the usual way
    if (!down)
        return true;
    const uint8_t* p = ui.params[ui.track];
    if (p[kTapeSlice] != 0 || p[kTapeDirection] == kDirRandom)
    {
        ui.say("Overdub needs Slice off and a direction other than Rnd");
        return true;
    }
    ui.engine->post(Engine::kRecordAt,
                    (uint8_t)ui.track,
                    (int32_t)trimFrames(track.length.load(), spot_[ui.track]));
    ui.say(ui.globals[kRecThreshold] != 0 ? "Waiting for sound at the spot"
                                          : "A bar's lead-in, then overdub from the spot");
    return true;
}

// The selected row's pads are the eight eighths of the loop: lit where it plays.
void EditPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
    const uint32_t from = point(ui, ui.track, 0), to = point(ui, ui.track, 1);
    for (int s = 0; s < 8; s++)
    {
        const uint32_t a = (uint32_t)s * (kTrimUnits / 8), b = a + kTrimUnits / 8;
        level[ui.track][s] = a < to && b > from ? led::kLit : led::kDim;
    }
}
} // namespace looper

namespace looper
{
bool EditPage::left(Ui& ui, int track, int column, bool down)
{
    if (!down)
        return true;
    if (column < 3)
    {
        marker_ = (uint8_t)column;
        return true;
    }
    setTrim(ui, track, 0, kTrimUnits);
    char text[48];
    snprintf(text, sizeof(text), "Loop %d plays whole", track + 1);
    ui.say(text);
    return true;
}

void EditPage::leftLeds(Ui& ui, uint8_t level[kTracks][4])
{
    for (int t = 0; t < ui.trackCount(); t++)
    {
        for (int c = 0; c < 4; c++)
            level[t][c] = t == ui.track && c == marker_ ? led::kBright : led::kDim;
    }
}

bool EditPage::leftHelp(Ui&, int, char names[4][12])
{
    static const char* const kNames[4] = { "Start", "End", "Spot", "Whole" };
    for (int n = 0; n < 4; n++)
        snprintf(names[n], 12, "%s", kNames[n]);
    return true;
}

bool EditPage::padHelp(Ui&, int, bool shifted, char what[48], char names[8][12])
{
    if (shifted)
        return false;
    snprintf(what, 48, "Put the chosen point on that eighth");
    for (int n = 0; n < 8; n++)
        snprintf(names[n], 12, "%d/8", n);
    return true;
}
} // namespace looper
