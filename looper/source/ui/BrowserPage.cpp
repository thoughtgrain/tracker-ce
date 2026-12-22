#include "BrowserPage.h"

#include "Pages.h"
#include "Platform.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr int kTop = 34;     // the path line
constexpr int kListTop = 62; // first row
constexpr int kRowHeight = 27;
constexpr int kRows = 13;
constexpr int kListWidth = 498; // five key columns
constexpr int kInfoLeft = 516;
constexpr uint32_t kRestMs = 180; // the cursor has stopped: worth going to the card for

void copyLabel(char dest[14], const char* text)
{
    strncpy(dest, text, 13);
    dest[13] = 0;
}

char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

int compare(const char* a, const char* b)
{
    for (; *a != 0 && lower(*a) == lower(*b); a++, b++)
    {
    }
    return (int)(uint8_t)lower(*a) - (int)(uint8_t)lower(*b);
}

bool isWav(const char* name)
{
    const size_t length = strlen(name);
    if (length < 5)
        return false;
    const char* e = name + length - 4;
    return e[0] == '.' && lower(e[1]) == 'w' && lower(e[2]) == 'a' && lower(e[3]) == 'v';
}

// The text, cut with ".." so it fits in `width` pixels.
void fitText(Gfx& g, Font font, const char* text, int width, char* out, int size)
{
    snprintf(out, (size_t)size, "%s", text);
    int length = (int)strlen(out);
    while (length > 3 && g.textWidth(font, out) > width)
    {
        length--;
        out[length] = 0;
        out[length - 1] = out[length - 2] = '.';
    }
}
} // namespace

void BrowserPage::init(Project* project, SampleFile* sample, uint8_t* memory)
{
    project_ = project;
    sample_ = sample;
    entries_ = reinterpret_cast<Entry*>(memory);
    slice_ = reinterpret_cast<int16_t*>(memory + kMaxEntries * sizeof(Entry));
    count_ = 0;
    listed_ = false;
}

bool BrowserPage::fullPath(char* out, int size, const char* name) const
{
    const bool root = path_[1] == 0;
    const int n = snprintf(out, (size_t)size, "%s/%s", root ? "" : path_, name);
    return n > 0 && n < size;
}

// Reads the folder in path_: folders first, then WAVs, each in alphabetical order. `select`
// names the entry to put the cursor on (the folder just left, on the way back up).
void BrowserPage::list(Ui& ui, const char* select)
{
    stopPreview(ui);
    count_ = cursor_ = top_ = skipped_ = 0;
    known_ = 0;
    armed_ = false;
    listed_ = false;
    FileSystem* fs = ui.platform->getFileSystem();
    if (!fs->isSdCardInserted() || !fs->nesDir_open(path_))
        return;
    listed_ = true;
    static char name[260]; // long enough for any name FatFs can hand back
    uint8_t isDir = 0, isHidden = 0;
    uint32_t size = 0;
    for (int guard = 0; guard < 2000; guard++)
    {
        if (!fs->nesDir_readItem(name, &isDir, &isHidden, &size))
            break;
        if (isHidden || name[0] == '.' || name[0] == 0 || (!isDir && !isWav(name)))
            continue;
        if (count_ >= kMaxEntries || strlen(name) >= (size_t)kNameBytes)
        {
            skipped_++;
            continue;
        }
        Entry& e = entries_[count_];
        strcpy(e.name, name);
        e.folder = isDir ? 1 : 0;
        e.bytes = size;
        // Kept in order as it goes in: an insertion sort over the index, not the entries.
        int at = count_;
        while (at > 0)
        {
            const Entry& before = entries_[order_[at - 1]];
            if (before.folder > e.folder ||
                (before.folder == e.folder && compare(before.name, e.name) <= 0))
                break;
            order_[at] = order_[at - 1];
            at--;
        }
        order_[at] = (uint8_t)count_;
        count_++;
    }
    fs->nesDir_close();
    if (select != nullptr)
    {
        for (int i = 0; i < count_; i++)
        {
            if (strcmp(entries_[order_[i]].name, select) == 0)
                cursor_ = i;
        }
    }
    move(ui, 0);
}

void BrowserPage::enter(Ui& ui)
{
    FileSystem* fs = ui.platform->getFileSystem();
    char keep[kNameBytes] = "";
    if (const Entry* e = current())
        strcpy(keep, e->name);
    // The Tracker keeps its samples in /Samples; start there if the card has it.
    if (path_[0] == 0 || !fs->isSdCardInserted() || !fs->exists(path_))
    {
        strcpy(path_, fs->isSdCardInserted() && fs->exists("/Samples") ? "/Samples" : "/");
        keep[0] = 0;
    }
    list(ui, keep[0] != 0 ? keep : nullptr);
}

void BrowserPage::leave(Ui& ui)
{
    stopPreview(ui);
}

void BrowserPage::move(Ui& ui, int delta)
{
    if (count_ == 0)
        return;
    int to = cursor_ + delta;
    to = to < 0 ? 0 : (to >= count_ ? count_ - 1 : to);
    if (to != cursor_ || delta == 0)
    {
        stopPreview(ui);
        known_ = 0;
        restedMs_ = ui.nowMs;
        armed_ = false;
    }
    cursor_ = to;
    if (cursor_ < top_)
        top_ = cursor_;
    if (cursor_ >= top_ + kRows)
        top_ = cursor_ - kRows + 1;
}

void BrowserPage::parent(Ui& ui)
{
    if (path_[1] == 0)
    {
        ui.say("This is the top of the card");
        return;
    }
    char* slash = strrchr(path_, '/');
    char came[kNameBytes];
    snprintf(came, sizeof(came), "%s", slash + 1);
    if (slash == path_)
        slash[1] = 0;
    else
        slash[0] = 0;
    list(ui, came);
}

void BrowserPage::open(Ui& ui)
{
    const Entry* e = current();
    if (e == nullptr)
    {
        ui.say("Nothing here to open");
        return;
    }
    char path[260];
    if (!fullPath(path, e->folder ? (int)sizeof(path_) : (int)sizeof(path), e->name))
    {
        ui.say("That folder is too deep to open");
        return;
    }
    if (e->folder)
    {
        strcpy(path_, path);
        list(ui, nullptr);
        return;
    }
    // Loading over a loop throws it away, so that is asked for twice.
    const bool hasLoop = ui.engine->track(ui.track).length.load() > 0;
    if (hasLoop && !(armed_ && ui.nowMs - armedMs_ < 2500))
    {
        armed_ = true;
        armedMs_ = ui.nowMs;
        char text[64];
        snprintf(text, sizeof(text), "Press again: this replaces loop %d", ui.track + 1);
        ui.say(text);
        return;
    }
    armed_ = false;
    stopPreview(ui);
    project_->importSample(path, ui.track, wholeBars_);
}

// Opens the file under the cursor for long enough to read what it is.
void BrowserPage::inspect(Ui&)
{
    const Entry* e = current();
    known_ = 2;
    char path[260];
    if (e == nullptr || e->folder || !fullPath(path, sizeof(path), e->name))
        return;
    if (sample_->open(path))
    {
        info_ = sample_->info();
        known_ = 1;
        sample_->close();
    }
}

void BrowserPage::startPreview(Ui& ui)
{
    const Entry* e = current();
    char path[260];
    stopPreview(ui);
    if (e == nullptr || e->folder || !fullPath(path, sizeof(path), e->name) || !sample_->open(path))
    {
        ui.say(e != nullptr && e->folder ? "Folders make no sound"
                                         : "Not a WAV the looper can read");
        return;
    }
    info_ = sample_->info();
    known_ = 1;
    previewing_ = true;
}

void BrowserPage::stopPreview(Ui& ui)
{
    if (previewing_)
        sample_->close();
    previewing_ = false;
    if (ui.engine->previewPlaying())
        ui.engine->previewStop();
}

void BrowserPage::update(Ui& ui)
{
    if (previewing_)
    {
        // A few slices a pass: enough to stay ahead of the output without holding the main
        // loop on the card.
        for (int n = 0; n < 4 && ui.engine->previewRoom() >= kSliceFrames; n++)
        {
            const uint32_t got = sample_->read(slice_, kSliceFrames);
            if (got != 0 && ui.engine->previewWrite(slice_, got) != got)
                break; // a stop is still on its way through: try again next pass
            if (got < kSliceFrames)
            {
                sample_->close();
                previewing_ = false; // what's queued plays out
                break;
            }
        }
        return;
    }
    if (known_ == 0 && count_ > 0 && ui.nowMs - restedMs_ >= kRestMs)
    {
        inspect(ui);
        if (autoPreview_ && known_ == 1)
            startPreview(ui);
    }
}

bool BrowserPage::key(Ui& ui, int index, bool down)
{
    if (index > 4 && index != 7)
        return false;
    if (!down)
        return true;
    if (!ui.platform->getFileSystem()->isSdCardInserted())
    {
        ui.say("No SD card");
        return true;
    }
    switch (index)
    {
        case 0: open(ui); break;
        case 1:
            if (previewing_ || ui.engine->previewPlaying())
                stopPreview(ui);
            else
                startPreview(ui);
            break;
        case 2:
            autoPreview_ = !autoPreview_;
            if (!autoPreview_)
                stopPreview(ui);
            break;
        case 3: wholeBars_ = !wholeBars_; break;
        case 4:
            ui.track = (ui.track + 1) % ui.trackCount();
            armed_ = false;
            break;
        case 7: parent(ui); break;
    }
    return true;
}

bool BrowserPage::button(Ui& ui, Button button, bool down)
{
    if (button != kBtnUp && button != kBtnDown && button != kBtnLeft && button != kBtnRight)
        return false;
    if (!down)
        return true;
    switch (button)
    {
        case kBtnUp: move(ui, -1); break;
        case kBtnDown: move(ui, 1); break;
        case kBtnLeft: parent(ui); break;
        default:
        {
            // Right goes into a folder; on a file it's the quick way to hear it.
            const Entry* e = current();
            if (e != nullptr && e->folder)
                open(ui);
            else if (e != nullptr)
                startPreview(ui);
            break;
        }
    }
    return true;
}

bool BrowserPage::encoder(Ui& ui, int delta)
{
    move(ui, delta);
    return true;
}

void BrowserPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    if (!ui.platform->getFileSystem()->isSdCardInserted())
    {
        g.colour(colour::kText);
        g.text(kFontLight17, 400, 200, "No SD card", kCentre);
        g.colour(colour::kMid);
        g.text(kFontRegular14, 400, 236, "Samples are read from the card", kCentre);
        return;
    }
    char text[80], line[80];

    // -- the list: what the encoder turns, so it carries the frame ---------------------------
    g.colour(colour::kPanel);
    g.rect(0, kTop, kListWidth, 424 - kTop);
    fitText(g, kFontRegular14, path_, kListWidth - 24, text, sizeof(text));
    g.colour(colour::kLabel);
    g.text(kFontRegular14, 12, kTop + 6, text);
    g.colour(colour::kDim);
    g.rect(8, kListTop - 4, kListWidth - 16, 1);

    if (count_ == 0)
    {
        g.colour(colour::kMid);
        g.text(kFontRegular14,
               kListWidth / 2,
               200,
               listed_ ? "No folders or WAV files here" : "This folder can't be read",
               kCentre);
    }
    for (int row = 0; row < kRows && top_ + row < count_; row++)
    {
        const int index = top_ + row;
        const Entry& e = entries_[order_[index]];
        const int y = kListTop + row * kRowHeight;
        const bool on = index == cursor_;
        if (on)
        {
            g.colour(colour::kWhite);
            g.outline(8, y, kListWidth - 16, kRowHeight - 2);
        }
        // A folder is marked the way a path is written.
        snprintf(line, sizeof(line), e.folder ? "%s/" : "%s", e.name);
        fitText(g, kFontRegular14, line, kListWidth - 130, text, sizeof(text));
        g.colour(on ? colour::kWhite : (e.folder ? colour::kText : colour::kMid));
        g.text(kFontRegular14, 18, y + 4, text);
        if (!e.folder)
        {
            if (e.bytes >= 1024 * 1024)
                snprintf(text,
                         sizeof(text),
                         "%u.%u MB",
                         (unsigned)(e.bytes >> 20),
                         (unsigned)(((e.bytes >> 10) & 1023) * 10 / 1024));
            else
                snprintf(text, sizeof(text), "%u KB", (unsigned)((e.bytes + 1023) >> 10));
            g.colour(on ? colour::kText : colour::kLabel);
            g.text(kFontRegular12, kListWidth - 18, y + 6, text, kRight);
        }
    }
    // More above or below than the rows show.
    g.colour(colour::kMid);
    if (top_ > 0)
        g.rect(kListWidth / 2 - 10, kListTop - 2, 20, 2);
    if (top_ + kRows < count_)
        g.rect(kListWidth / 2 - 10, kListTop + kRows * kRowHeight + 1, 20, 2);
    g.colour(colour::kFrame);
    g.outline(0, kTop, kListWidth, 424 - kTop);

    // -- what's under the cursor --------------------------------------------------------------
    const Entry* e = current();
    const int right = Gfx::kWidth - 12;
    int y = kTop + 6;
    g.colour(colour::kLabel);
    g.text(kFontRegular14,
           kInfoLeft,
           y,
           e == nullptr ? "Nothing selected" : (e->folder ? "Folder" : "Sample"));
    y += 24;
    if (e != nullptr)
    {
        fitText(g, kFontLight17, e->name, right - kInfoLeft, text, sizeof(text));
        g.colour(colour::kWhite);
        g.text(kFontLight17, kInfoLeft, y, text);
    }
    y += 40;
    auto row = [&](const char* name, const char* value)
    {
        g.colour(colour::kLabel);
        g.text(kFontRegular14, kInfoLeft, y, name);
        g.colour(colour::kText);
        g.text(kFontRegular14, kInfoLeft + 88, y, value);
        y += 26;
    };
    if (e != nullptr && !e->folder && known_ == 1)
    {
        const uint32_t tenths = (uint32_t)((uint64_t)info_.frames * 10 / SampleFile::kRate);
        snprintf(text,
                 sizeof(text),
                 "%u:%02u.%u",
                 (unsigned)(tenths / 600),
                 (unsigned)(tenths / 10 % 60),
                 (unsigned)(tenths % 10));
        row("Length", text);
        snprintf(text,
                 sizeof(text),
                 "%u.%u kHz %u bit%s",
                 (unsigned)(info_.rate / 1000),
                 (unsigned)(info_.rate % 1000 / 100),
                 (unsigned)info_.bits,
                 info_.isFloat ? " float" : "");
        row("Format", text);
        row("Channels", info_.channels == 2 ? "Stereo" : "Mono");
        // What loading it would make, by the rule the Fit key shows.
        const uint32_t bar = ui.engine->view().barFrames.load();
        const uint32_t length = project_->importLength(info_.frames, ui.track, wholeBars_);
        if (info_.frames < kMinTakeFrames)
            snprintf(text, sizeof(text), "Too short");
        else if (length != info_.frames && bar != 0 && length % bar == 0)
            snprintf(text,
                     sizeof(text),
                     "%u bar%s",
                     (unsigned)(length / bar),
                     length / bar == 1 ? "" : "s");
        else if (length < info_.frames)
            snprintf(text,
                     sizeof(text),
                     "First %u:%02u",
                     (unsigned)(length / SampleFile::kRate / 60),
                     (unsigned)(length / SampleFile::kRate % 60));
        else
            snprintf(text, sizeof(text), "Its own length");
        row("As a loop", text);
    }
    else if (e != nullptr && !e->folder && known_ == 2)
    {
        g.colour(colour::kMid);
        g.text(kFontRegular14, kInfoLeft, y, "Not a WAV the looper can read");
    }

    // Where it would go.
    y = 300;
    g.colour(colour::kDim);
    g.rect(kInfoLeft, y - 10, right - kInfoLeft, 1);
    const uint32_t loopFrames = ui.engine->track(ui.track).length.load();
    snprintf(text, sizeof(text), "Loop %d", ui.track + 1);
    row("Into", text);
    row("", loopFrames > 0 ? "Has a loop: replaced" : "Empty");

    // A preview's progress.
    if (previewing_ || ui.engine->previewPlaying())
    {
        const int width = right - kInfoLeft;
        const uint32_t done = previewing_ ? sample_->position() : info_.frames;
        g.colour(colour::kDim);
        g.rect(kInfoLeft, 392, width, 6);
        g.colour(colour::kWhite);
        g.rect(kInfoLeft,
               392,
               info_.frames > 0 ? (int)((uint64_t)done * (uint32_t)width / info_.frames) : 0,
               6);
        g.colour(colour::kLabel);
        g.text(kFontRegular12, kInfoLeft, 374, "Playing");
    }
    else if (skipped_ > 0)
    {
        snprintf(text, sizeof(text), "%d more not shown", skipped_);
        g.colour(colour::kLabel);
        g.text(kFontRegular12, kInfoLeft, 392, text);
    }
}

void BrowserPage::labels(Ui& ui, char text[8][14], bool[8])
{
    const Entry* e = current();
    const bool asking = armed_ && ui.nowMs - armedMs_ < 2500;
    copyLabel(text[0], e != nullptr && e->folder ? "Open" : (asking ? "Sure?" : "Load"));
    copyLabel(text[1], "Preview");
    copyLabel(text[2], "Auto play");
    copyLabel(text[3], "Fit");
    copyLabel(text[4], "Into");
    copyLabel(text[7], "Back");
}

bool BrowserPage::values(Ui& ui, char value[8][14])
{
    copyLabel(value[1], previewing_ || ui.engine->previewPlaying() ? "Stop" : "Play");
    copyLabel(value[2], autoPreview_ ? "On" : "Off");
    copyLabel(value[3], wholeBars_ ? "Bars" : "Free");
    snprintf(value[4], 14, "Loop %d", (ui.track & 3) + 1);
    return true;
}

void BrowserPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

} // namespace looper
