#include "ImportPage.h"

#include "Pages.h"
#include "Platform.h"
#include "Project.h"
#include "SystemPages.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace looper
{
namespace
{
constexpr int kBodyTop = 32;
constexpr char kProjects[] = "/Projects";
constexpr char kOut[] = "/Loopsie/Import";

void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}
} // namespace

// -- The card ----------------------------------------------------------------------------------
bool ImportFiles::exists(const char* path)
{
    return fs_->isSdCardInserted() && fs_->exists(path);
}

bool ImportFiles::open(const char* path)
{
    close();
    if (!exists(path))
        return false;
    auto [ok, handle] = fs_->openFile(path, FileSystem::kRead);
    file_ = ok ? handle : nullptr;
    size_ = file_ != nullptr ? (uint32_t)fs_->getFileSize(file_) : 0;
    at_ = 0;
    return file_ != nullptr;
}

int32_t ImportFiles::readAt(uint32_t at, void* dest, uint32_t bytes)
{
    if (file_ == nullptr)
        return -1;
    if (at != at_ && !fs_->seekFile(at, file_))
        return -1;
    const int32_t got = fs_->readFile(dest, bytes, file_);
    at_ = at + (got > 0 ? (uint32_t)got : 0);
    return got;
}

void ImportFiles::close()
{
    if (file_ != nullptr)
        fs_->closeFile(file_);
    file_ = nullptr;
}

bool ImportFiles::findNumbered(const char* dir, int number, char* out, int size)
{
    if (!fs_->isSdCardInserted() || !fs_->nesDir_open(dir))
        return false;
    bool found = false;
    char name[256];
    uint8_t isDir = 0, hidden = 0;
    uint32_t bytes = 0;
    while (!found && fs_->nesDir_readItem(name, &isDir, &hidden, &bytes))
    {
        const size_t n = strlen(name);
        if (isDir || n < 5 || strcmp(name + n - 4, ".pti") != 0 || name[0] < '0' || name[0] > '9')
            continue;
        // "7 Kick.pti" or "07 Kick.pti": the number, then a space.
        char* rest = nullptr;
        if (strtol(name, &rest, 10) == number && rest != nullptr && *rest == ' ')
            found = snprintf(out, (size_t)size, "%s/%s", dir, name) < size;
    }
    fs_->nesDir_close();
    return found;
}

// -- The page ----------------------------------------------------------------------------------
void ImportPage::init(Project* project, FileSystem* fs, uint8_t* work)
{
    project_ = project;
    fs_ = fs;
    files_.init(fs);
    render_.init(&files_, work);
    names_ = reinterpret_cast<char*>(work + TrackerRender::kWorkBytes);
    block_ = reinterpret_cast<int16_t*>(work + TrackerRender::kWorkBytes + kNames * kName);
}

void ImportPage::enter(Ui& ui)
{
    armed_ = false;
    if (state_ != kWork)
    {
        state_ = kList;
        list(ui);
    }
}

// The tracker's projects: the folders in /Projects that hold a project.mt.
void ImportPage::list(Ui& ui)
{
    count_ = 0;
    if (!fs_->isSdCardInserted() || !fs_->nesDir_open(kProjects))
    {
        ui.say("No /Projects folder on the card");
        return;
    }
    char name[256];
    uint8_t isDir = 0, hidden = 0;
    uint32_t bytes = 0;
    while (count_ < kNames && fs_->nesDir_readItem(name, &isDir, &hidden, &bytes))
    {
        if (!isDir || hidden || strlen(name) >= (size_t)kName)
            continue;
        strcpy(names_ + count_ * kName, name);
        count_++;
    }
    fs_->nesDir_close();
    // Only the ones that are projects. (Checked after the listing: the card does one thing
    // at a time.)
    int kept = 0;
    for (int i = 0; i < count_; i++)
    {
        char path[TrackerRender::kPath + 32];
        snprintf(path, sizeof(path), "%s/%s/project.mt", kProjects, names_ + i * kName);
        if (fs_->exists(path))
        {
            if (kept != i)
                memmove(names_ + kept * kName, names_ + i * kName, kName);
            kept++;
        }
    }
    count_ = kept;
    chosen_ = chosen_ >= count_ ? 0 : chosen_;
    if (count_ == 0)
        ui.say("No tracker projects in /Projects");
}

void ImportPage::look(Ui& ui, int pattern)
{
    if (infoOf_ == pattern && info_.found)
        return;
    infoOf_ = pattern;
    if (!render_.inspect(pattern, info_))
    {
        info_ = TrackerRender::PatternInfo();
        ui.say("That pattern can't be read");
    }
}

void ImportPage::openProject(Ui& ui)
{
    if (count_ == 0)
        return;
    snprintf(folder_, sizeof(folder_), "%s/%s", kProjects, names_ + chosen_ * kName);
    if (!render_.openProject(folder_))
    {
        ui.say("Not a tracker project the looper can read");
        return;
    }
    int first = 0;
    for (int p = 1; p <= TrackerRender::kPatterns && first == 0; p++)
        first = render_.patternExists(p) ? p : 0;
    if (first == 0)
    {
        ui.say("That project has no patterns");
        return;
    }
    for (int t = 0; t < kTracks; t++)
    {
        pattern_[t] = (uint8_t)first;
        track_[t] = 0;
    }
    infoOf_ = 0;
    look(ui, first);
    autoFill();
    row_ = 0;
    field_ = 0;
    state_ = kRoute;
}

// The loops take the first tracks of their pattern that have sample notes on them.
void ImportPage::autoFill()
{
    int next = 0;
    for (int t = 0; t < kTracks; t++)
    {
        track_[t] = 0;
        if (pattern_[t] != infoOf_)
            continue;
        while (next < TrackerRender::kTracks && info_.notes[next] == 0)
            next++;
        if (next < TrackerRender::kTracks)
            track_[t] = (uint8_t)(++next);
    }
}

void ImportPage::stepPattern(Ui& ui, int delta)
{
    int p = pattern_[row_];
    for (int tries = 0; tries < TrackerRender::kPatterns; tries++)
    {
        p += delta > 0 ? 1 : -1;
        p = p < 1 ? TrackerRender::kPatterns : (p > TrackerRender::kPatterns ? 1 : p);
        if (render_.patternExists(p))
            break;
    }
    pattern_[row_] = (uint8_t)p;
    look(ui, p);
    if (track_[row_] != 0 && info_.notes[track_[row_] - 1] == 0)
        track_[row_] = 0;
}

bool ImportPage::encoder(Ui& ui, int delta)
{
    if (state_ == kWork || delta == 0)
        return true;
    if (state_ == kList)
    {
        if (count_ > 0)
            chosen_ = (chosen_ + (delta > 0 ? 1 : count_ - 1)) % count_;
        return true;
    }
    armed_ = false;
    if (field_ == 0)
    {
        stepPattern(ui, delta);
        return true;
    }
    // Track: Off, then the tracks of this pattern that have sample notes.
    look(ui, pattern_[row_]);
    int t = track_[row_];
    for (int tries = 0; tries <= TrackerRender::kTracks; tries++)
    {
        t = (t + (delta > 0 ? 1 : TrackerRender::kTracks)) % (TrackerRender::kTracks + 1);
        if (t == 0 || info_.notes[t - 1] != 0)
            break;
    }
    track_[row_] = (uint8_t)t;
    return true;
}

bool ImportPage::button(Ui& ui, Button button, bool down)
{
    if (!down || state_ != kRoute)
        return false;
    if (button == kBtnUp || button == kBtnDown)
    {
        row_ = (row_ + (button == kBtnDown ? 1 : kTracks - 1)) % kTracks;
        look(ui, pattern_[row_]);
        return true;
    }
    if (button == kBtnLeft || button == kBtnRight)
    {
        field_ ^= 1;
        return true;
    }
    return false;
}

bool ImportPage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    if (state_ == kWork)
    {
        ui.say("Importing: it goes back to the loops when it's done");
        return true;
    }
    if (state_ == kList)
    {
        if (index == 0)
            openProject(ui);
        else if (index == 7)
            ui.go = Ui::kGoFile;
        else
            return false;
        return true;
    }
    switch (index)
    {
        case 0: field_ = 0; break;
        case 1: field_ = 1; break;
        case 2:
            row_ = (row_ + 1) % kTracks;
            look(ui, pattern_[row_]);
            break;
        case 3: track_[row_] = 0; break;
        case 4:
            // Every loop on this loop's pattern, a track each.
            for (int t = 0; t < kTracks; t++)
                pattern_[t] = pattern_[row_];
            look(ui, pattern_[row_]);
            autoFill();
            break;
        case 6: state_ = kList; break;
        case 7:
        {
            int any = 0;
            for (int t = 0; t < kTracks; t++)
                any += track_[t] != 0;
            if (any == 0)
            {
                ui.say("Give at least one loop a track first");
                return true;
            }
            if (armed_ && ui.nowMs - armedMs_ < 2500)
            {
                armed_ = false;
                start(ui);
                return true;
            }
            armed_ = true;
            armedMs_ = ui.nowMs;
            ui.say("Press again: Import starts a new project");
            return true;
        }
        default: return false;
    }
    armed_ = false;
    return true;
}

// -- The work ----------------------------------------------------------------------------------
void ImportPage::start(Ui& ui)
{
    if (project_->busy())
    {
        ui.say("The card is busy: try again in a moment");
        return;
    }
    // A new project first, at the tracker project's tempo. The bar itself comes from the
    // first loop loaded, which is exact; the tempo knob only holds whole numbers.
    FilePage::newProject(ui);
    int bpm = (int)(render_.tempo() + 0.5f);
    bpm = bpm < kGlobals[kTempo].min ? kGlobals[kTempo].min
                                     : (bpm > kGlobals[kTempo].max ? kGlobals[kTempo].max : bpm);
    ui.setGlobal(kTempo, bpm);
    strncpy(ui.projectName, render_.projectName(), sizeof(ui.projectName) - 1);
    ui.projectName[sizeof(ui.projectName) - 1] = 0;
    fs_->mkdir(0, "/Loopsie");
    fs_->mkdir(0, kOut);
    state_ = kWork;
    workRow_ = -1;
    phase_ = 0;
    loaded_ = 0;
    skipped_ = 0;
}

// The next loop that has a track: its render begins. False when there are none left.
bool ImportPage::startRow(Ui& ui)
{
    for (workRow_++; workRow_ < kTracks; workRow_++)
    {
        if (track_[workRow_] == 0)
            continue;
        if (!render_.begin(pattern_[workRow_], track_[workRow_] - 1))
            continue;
        // Named as the loop will be: the pattern and the track it came from.
        snprintf(
          wav_, sizeof(wav_), "%s/P%02d T%d.wav", kOut, pattern_[workRow_], track_[workRow_]);
        auto [ok, handle] = fs_->openFile(wav_, FileSystem::kWriteCreateNew);
        if (!ok || handle == nullptr)
        {
            ui.say("Can't write to the card");
            return false;
        }
        out_ = handle;
        // The header, for the length the render says it will be.
        const uint32_t bytes = render_.totalFrames() * 4;
        alignas(4) uint8_t h[44];
        const auto put32 = [&h](int at, uint32_t v) { memcpy(h + at, &v, 4); };
        const auto put16 = [&h](int at, uint16_t v) { memcpy(h + at, &v, 2); };
        memcpy(h, "RIFF", 4);
        put32(4, 36 + bytes);
        memcpy(h + 8, "WAVEfmt ", 8);
        put32(16, 16);
        put16(20, 1);
        put16(22, 2);
        put32(24, TrackerRender::kRate);
        put32(28, TrackerRender::kRate * 4);
        put16(32, 4);
        put16(34, 16);
        memcpy(h + 36, "data", 4);
        put32(40, bytes);
        fs_->writeFile(h, 44, out_);
        written_ = 0;
        steps_[workRow_] = 0;
        phase_ = 1;
        return true;
    }
    return false;
}

void ImportPage::finish(Ui& ui, const char* message)
{
    render_.end();
    state_ = kList;
    ui.say(message);
    ui.go = Ui::kGoHome;
}

void ImportPage::update(Ui& ui)
{
    if (state_ != kWork)
        return;
    if (phase_ == 0)
    {
        // Wait for the new project to have emptied the loops.
        if (project_->busy())
            return;
        if (!startRow(ui))
        {
            static char text[64];
            if (loaded_ == 0)
                snprintf(text, sizeof(text), "Nothing could be imported");
            else if (skipped_ != 0)
                snprintf(text,
                         sizeof(text),
                         "Imported %d loop%s. Some things weren't played",
                         loaded_,
                         loaded_ == 1 ? "" : "s");
            else
                snprintf(
                  text, sizeof(text), "Imported %d loop%s", loaded_, loaded_ == 1 ? "" : "s");
            finish(ui, text);
        }
        return;
    }
    if (phase_ == 1)
    {
        // A few blocks a pass, so the screen and the loops already playing keep going.
        for (int n = 0; n < 4; n++)
        {
            uint32_t got = 0;
            const bool more = render_.render(block_, kBlockFrames, got);
            const uint32_t room = render_.totalFrames() - written_;
            got = got > room ? room : got;
            if (got != 0 && fs_->writeFile(block_, got * 4, out_) != (int32_t)(got * 4))
            {
                fs_->closeFile(out_);
                out_ = nullptr;
                finish(ui, "The card is full, or was taken out");
                return;
            }
            written_ += got;
            if (!more)
            {
                fs_->closeFile(out_);
                out_ = nullptr;
                render_.end();
                skipped_ |= render_.skipped();
                phase_ = 2;
                break;
            }
        }
        return;
    }
    if (phase_ == 2)
    {
        // Into the loop. A pattern of whole bars sets the bar (16 steps of it); any other
        // length is a loop of its own length.
        look(ui, pattern_[workRow_]);
        const uint32_t steps = info_.steps;
        const bool bars =
          steps >= 16 && steps % 16 == 0 && (skipped_ & TrackerRender::kSkipTempo) == 0;
        const uint32_t bar = bars ? written_ / (steps / 16) : 0;
        if (project_->importSample(wav_, workRow_, bars, bar))
            loaded_++;
        phase_ = 0;
    }
}

// -- Drawing -----------------------------------------------------------------------------------
void ImportPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    char text[96];
    if (state_ == kList)
    {
        g.colour(colour::kText);
        g.text(kFontRegular14, 24, kBodyTop + 8, "Tracker projects on the card");
        const int rows = 11, first = chosen_ >= rows ? chosen_ - rows + 1 : 0;
        for (int n = first; n < count_ && n < first + rows; n++)
        {
            g.colour(n == chosen_ ? colour::kWhite : colour::kText);
            g.text(kFontLight17, 34, kBodyTop + 40 + (n - first) * 30, names_ + n * kName);
        }
        if (count_ > 0)
        {
            g.colour(colour::kWhite);
            g.outline(24, kBodyTop + 36 + (chosen_ - first) * 30, 420, 29);
        }
        g.colour(colour::kMid);
        g.text(kFontRegular14, 480, kBodyTop + 44, "Open one, then give each loop a");
        g.text(kFontRegular14, 480, kBodyTop + 66, "pattern and one of its sample tracks.");
        g.text(kFontRegular14, 480, kBodyTop + 100, "Import starts a new project here at");
        g.text(kFontRegular14, 480, kBodyTop + 122, "the tracker project's tempo.");
        return;
    }
    snprintf(text,
             sizeof(text),
             "%s   %d.%d bpm",
             names_ + chosen_ * kName,
             (int)render_.tempo(),
             (int)(render_.tempo() * 10.0f) % 10);
    g.colour(colour::kText);
    g.text(kFontRegular14, 24, kBodyTop + 8, text);
    // A row a loop: the pattern and the track that go to it.
    for (int t = 0; t < kTracks; t++)
    {
        const int y = kBodyTop + 40 + t * 50;
        const bool here = t == row_ && state_ == kRoute;
        g.colour(here ? colour::kFaint : colour::kPanel);
        g.rect(24, y, 752, 42);
        snprintf(text, sizeof(text), "Loop %d", t + 1);
        g.colour(colour::kWhite);
        g.text(kFontBold17, 38, y + 11, text);
        snprintf(text, sizeof(text), "Pattern %02d", pattern_[t]);
        g.colour(track_[t] != 0 ? colour::kText : colour::kMid);
        g.text(kFontLight17, 170, y + 11, text);
        if (track_[t] != 0)
            snprintf(text, sizeof(text), "Track %d", track_[t]);
        else
            snprintf(text, sizeof(text), "Off");
        g.text(kFontLight17, 340, y + 11, text);
        if (here)
        {
            g.colour(colour::kFrame);
            g.outline(field_ == 0 ? 160 : 330, y + 5, field_ == 0 ? 150 : 110, 32);
        }
        if (state_ == kWork)
        {
            const char* what =
              track_[t] == 0
                ? ""
                : (t < workRow_
                     ? "done"
                     : (t == workRow_ ? (phase_ == 1 ? "rendering" : "loading") : "waiting"));
            g.colour(t == workRow_ ? colour::kAmber : colour::kMid);
            g.text(kFontRegular14, 480, y + 13, what);
            if (t == workRow_ && phase_ == 1 && render_.totalFrames() != 0)
            {
                g.colour(colour::kDim);
                g.rect(580, y + 17, 180, 8);
                g.colour(colour::kAmber);
                g.rect(
                  580, y + 17, (int)((uint64_t)render_.done() * 180 / render_.totalFrames()), 8);
            }
        }
    }
    if (state_ != kRoute)
        return;
    // The pattern under the cursor: its eight sample tracks and how many notes each has.
    const int y = kBodyTop + 40 + kTracks * 50 + 14;
    snprintf(text, sizeof(text), "Pattern %02d: %d steps", pattern_[row_], info_.steps);
    g.colour(colour::kText);
    g.text(kFontRegular14, 24, y, text);
    for (int n = 0; n < TrackerRender::kTracks; n++)
    {
        const int x = 24 + n * 94;
        const bool playable = info_.notes[n] != 0, picked = track_[row_] == n + 1;
        g.colour(picked ? colour::kFaint : colour::kPanel);
        g.rect(x, y + 24, 88, 58);
        snprintf(text, sizeof(text), "%d", n + 1);
        g.colour(playable ? colour::kWhite : colour::kMid);
        g.text(kFontBold17, x + 10, y + 32, text);
        if (playable)
            snprintf(text, sizeof(text), "%d notes", info_.notes[n]);
        else
            snprintf(text, sizeof(text), "%s", info_.others[n] != 0 ? "MIDI" : "empty");
        g.colour(playable ? colour::kText : colour::kMid);
        g.text(kFontRegular12, x + 10, y + 58, text);
        if (picked)
        {
            g.colour(colour::kWhite);
            g.outline(x, y + 24, 88, 58);
        }
        // Taken by another loop already: marked, though nothing stops it being used twice.
        for (int t = 0; t < kTracks; t++)
        {
            if (t != row_ && track_[t] == n + 1 && pattern_[t] == pattern_[row_])
            {
                snprintf(text, sizeof(text), "L%d", t + 1);
                g.colour(colour::kAmber);
                g.text(kFontRegular12, x + 62, y + 32, text);
            }
        }
    }
}

void ImportPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    if (state_ == kWork)
        return;
    if (state_ == kList)
    {
        copyLabel(text[0], "Open");
        copyLabel(text[7], "Projects");
        return;
    }
    copyLabel(text[0], "Pattern");
    copyLabel(text[1], "Track");
    lit[0] = field_ == 0;
    lit[1] = field_ == 1;
    copyLabel(text[2], "Next loop");
    copyLabel(text[3], "Off");
    copyLabel(text[4], "Auto");
    copyLabel(text[6], "Back");
    const bool live = armed_ && ui.nowMs - armedMs_ < 2500;
    copyLabel(text[7], live ? "Sure?" : "Import");
    lit[7] = live;
}

void ImportPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

} // namespace looper
