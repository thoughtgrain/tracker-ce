#include "SongPage.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr int kBodyTop = 32;
void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}
} // namespace

// The rows in use: up to the first empty one.
int SongPage::length(const Ui& ui) const
{
    int n = 0;
    while (n < Ui::kSongRows && ui.song[n] != 0)
        n++;
    return n;
}

void SongPage::start(Ui& ui)
{
    if (length(ui) == 0)
    {
        ui.say("The song is empty: tap scenes on the pads");
        return;
    }
    on_ = true;
    ui.sceneByHand = false;
    at_ = -1;
    next_ = 0;
    barsIn_ = 0;
    queued_ = true;
    lastPosition_ = ui.engine->view().barPosition.load();
    ui.engine->post(Engine::kSceneLaunch, 0, ui.song[0] - 1);
    // With nothing running the scene is in at once, and the first row has begun.
    const EngineView& view = ui.engine->view();
    if (!view.running.load() || view.barFrames.load() == 0)
    {
        at_ = 0;
        queued_ = false;
    }
}

void SongPage::run(Ui& ui)
{
    // A scene launched by hand wins: the song stops where it is and doesn't take it back
    // at the next row.
    if (ui.sceneByHand)
    {
        ui.sceneByHand = false;
        if (on_)
        {
            on_ = false;
            ui.say("Song stopped: you launched a scene");
        }
    }
    if (!on_)
        return;
    const int rows = length(ui);
    if (rows == 0)
    {
        on_ = false;
        return;
    }
    const EngineView& view = ui.engine->view();
    const uint32_t position = view.barPosition.load();
    const bool wrapped = view.running.load() && position < lastPosition_;
    lastPosition_ = position;
    if (wrapped)
    {
        if (queued_)
        {
            // The bar line the next scene was waiting for.
            at_ = next_;
            barsIn_ = 0;
            queued_ = false;
        }
        else
        {
            barsIn_++;
        }
    }
    if (at_ >= rows)
        at_ = 0;
    // In a row's last bar, ask for the row after it.
    if (!queued_ && at_ >= 0 && barsIn_ >= ui.songBars[at_] - 1)
    {
        next_ = at_ + 1 < rows ? at_ + 1 : 0;
        if (rows == 1)
        {
            barsIn_ = 0; // one row: nothing to change to
            return;
        }
        ui.engine->post(Engine::kSceneLaunch, 0, ui.song[next_] - 1);
        queued_ = true;
    }
}

bool SongPage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    const int rows = length(ui);
    switch (index)
    {
        case 0:
            if (on_)
            {
                on_ = false;
                ui.say("Song stopped: the scene that's playing stays");
            }
            else
            {
                start(ui);
            }
            return true;
        case 1:
            // A copy of this row under it.
            if (rows == 0 || rows >= Ui::kSongRows || cursor_ >= rows)
                return false;
            for (int r = Ui::kSongRows - 1; r > cursor_; r--)
            {
                ui.song[r] = ui.song[r - 1];
                ui.songBars[r] = ui.songBars[r - 1];
            }
            cursor_++;
            return true;
        case 2:
            if (cursor_ >= rows)
                return false;
            for (int r = cursor_; r < Ui::kSongRows - 1; r++)
            {
                ui.song[r] = ui.song[r + 1];
                ui.songBars[r] = ui.songBars[r + 1];
            }
            ui.song[Ui::kSongRows - 1] = 0;
            if (cursor_ > 0 && cursor_ >= rows - 1)
                cursor_--;
            return true;
        case 7: ui.go = Ui::kGoScenes; return true;
    }
    return false;
}

// Up and Down walk the list here, as they do on the Tracker's Song page.
bool SongPage::button(Ui& ui, Button button, bool down)
{
    if (button != kBtnUp && button != kBtnDown)
        return false;
    if (!down)
        return true;
    const int last = length(ui) < Ui::kSongRows ? length(ui) : Ui::kSongRows - 1;
    cursor_ += button == kBtnDown ? 1 : -1;
    cursor_ = cursor_ < 0 ? 0 : (cursor_ > last ? last : cursor_);
    return true;
}

// The encoder is the row's length in bars. With Shift it changes the row's scene.
bool SongPage::encoder(Ui& ui, int delta)
{
    if (cursor_ >= length(ui))
        return false;
    const int step = delta > 0 ? 1 : -1;
    if (ui.shift)
    {
        const int to = ui.song[cursor_] + step;
        ui.song[cursor_] = (uint8_t)(to < 1 ? 1 : (to > kScenes ? kScenes : to));
    }
    else
    {
        const int to = ui.songBars[cursor_] + step;
        ui.songBars[cursor_] = (uint8_t)(to < 1 ? 1 : (to > 32 ? 32 : to));
    }
    return true;
}

// The pads write the song: a scene's pad puts it on the row under the cursor and moves on,
// so tapping scenes in order is the arrangement.
bool SongPage::strip(Ui& ui, int track, int step, bool down)
{
    const uint8_t bit = (uint8_t)(1 << step);
    const uint8_t others = (uint8_t)(padsDown_[track] & ~bit);
    padsDown_[track] = (uint8_t)(down ? padsDown_[track] | bit : padsDown_[track] & ~bit);
    if (!down || step >= kScenes)
        return true;
    if (others != 0)
    {
        // A second pad while one is held: the held one is already on its row, and the
        // stored scenes from there to this one follow it, a row each, up or down.
        int held = 0;
        while ((others & (1 << held)) == 0)
            held++;
        const int way = step > held ? 1 : -1;
        for (int s = held + way; s != step + way; s += way)
        {
            if (ui.engine->scene(s).used.load() != 0 && !put(ui, s))
                break;
        }
        return true;
    }
    if (ui.engine->scene(step).used.load() == 0)
    {
        ui.say("That scene is empty: store it on the Scenes page");
        return true;
    }
    put(ui, step);
    return true;
}

bool SongPage::put(Ui& ui, int step)
{
    const int rows = length(ui);
    if (cursor_ > rows)
        cursor_ = rows;
    if (cursor_ >= Ui::kSongRows)
    {
        ui.say("The song is full");
        return false;
    }
    if (cursor_ == rows || ui.songBars[cursor_] == 0)
        ui.songBars[cursor_] = cursor_ > 0 ? ui.songBars[cursor_ - 1] : 4;
    ui.song[cursor_] = (uint8_t)(step + 1);
    if (cursor_ < Ui::kSongRows - 1)
        cursor_++;
    return true;
}

bool SongPage::padHelp(Ui& ui, int, bool shifted, char what[48], char names[8][12])
{
    if (shifted)
        return false;
    snprintf(what, 48, "Put that scene on the row, and move on");
    for (int n = 0; n < kScenes && n < 8; n++)
    {
        if (ui.engine->scene(n).used.load() != 0)
            snprintf(names[n], 12, "Scene %d", n + 1);
    }
    return true;
}

void SongPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const int rows = length(ui);
    // The list, eight rows to a column, two columns: the Tracker's song list.
    constexpr int kRowTall = 44, kColWide = 250;
    char text[32];
    for (int r = 0; r < Ui::kSongRows; r++)
    {
        const int x = 16 + (r / 8) * kColWide, y = kBodyTop + 12 + (r % 8) * kRowTall;
        const bool used = r < rows;
        const bool now = on_ && r == at_;
        if (now)
        {
            g.colour(colour::kWhite);
            g.rect(x, y, kColWide - 16, kRowTall - 6);
        }
        else if (used)
        {
            g.colour(colour::kPanel);
            g.rect(x, y, kColWide - 16, kRowTall - 6);
        }
        snprintf(text, sizeof(text), "%02d", r + 1);
        g.colour(now ? colour::kBlack : colour::kMid);
        g.text(kFontRegular14, x + 10, y + 10, text);
        if (used)
        {
            snprintf(text, sizeof(text), "Scene %d", ui.song[r]);
            g.colour(now ? colour::kBlack : colour::kWhite);
            g.text(kFontLight17, x + 48, y + 8, text);
            snprintf(
              text, sizeof(text), ui.songBars[r] == 1 ? "%d bar" : "%d bars", ui.songBars[r]);
            g.colour(now ? colour::kBlack : colour::kText);
            g.text(kFontRegular14, x + kColWide - 28, y + 10, text, kRight);
            if (now && ui.songBars[r] > 1)
            {
                // How far through the row it is.
                g.colour(colour::kDim);
                g.rect(x,
                       y + kRowTall - 9,
                       (kColWide - 16) * (barsIn_ < ui.songBars[r] ? barsIn_ : ui.songBars[r]) /
                         ui.songBars[r],
                       3);
            }
        }
        if (on_ && queued_ && r == next_ && ui.blink(240))
        {
            g.colour(colour::kAmber);
            g.outline(x, y, kColWide - 16, kRowTall - 6);
        }
        if (r == cursor_)
        {
            g.colour(colour::kFrame);
            g.outline(x - 2, y - 2, kColWide - 12, kRowTall - 2);
        }
    }

    // Beside the list: how it's played, in as few words as it takes.
    const int x = 16 + 2 * kColWide + 10;
    g.colour(colour::kText);
    g.text(kFontRegular14, x, kBodyTop + 20, on_ ? "Playing" : (rows == 0 ? "Empty" : "Stopped"));
    int bars = 0;
    for (int r = 0; r < rows; r++)
        bars += ui.songBars[r];
    snprintf(text, sizeof(text), "%d rows, %d bars", rows, bars);
    g.colour(colour::kMid);
    g.text(kFontRegular14, x, kBodyTop + 44, text);
    static const char* const kHow[] = { "Scene pads",      "  write the rows",
                                        "Encoder",         "  bars for the row",
                                        "Shift + encoder", "  the row's scene",
                                        "Up / Down",       "  move along the list" };
    for (int n = 0; n < 8; n++)
    {
        g.colour(n % 2 == 0 ? colour::kLabel : colour::kText);
        g.text(kFontRegular12, x, kBodyTop + 96 + n * 20 + (n / 2) * 8, kHow[n]);
    }
}

void SongPage::labels(Ui&, char text[8][14], bool lit[8])
{
    copyLabel(text[0], on_ ? "Stop song" : "Play song");
    lit[0] = on_;
    copyLabel(text[1], "Insert");
    copyLabel(text[2], "Delete");
    copyLabel(text[7], "Scenes");
}

void SongPage::leds(Ui& ui, uint8_t level[kTracks][8])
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
} // namespace looper
