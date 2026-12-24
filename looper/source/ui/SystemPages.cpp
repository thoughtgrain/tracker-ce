#include "SystemPages.h"

#include "Pages.h"
#include "Platform.h"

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

// -- Projects ----------------------------------------------------------------------------------
void FilePage::enter(Ui&)
{
    armed_ = 0;
    project_->rescan();
    if (project_->current() >= 0)
        slot_ = project_->current();
}

// Anything that throws work away is asked for twice.
bool FilePage::confirm(Ui& ui, int what, const char* ask)
{
    if (armed_ == what && ui.nowMs - armedMs_ < 2500)
    {
        armed_ = 0;
        return true;
    }
    armed_ = what;
    armedMs_ = ui.nowMs;
    ui.say(ask);
    return false;
}

// New is a new project, not only empty loops.
void FilePage::newProject(Ui& ui)
{
    // New is a new project, not only empty loops: the effects, modulators, step
    // locks, scenes and song of the last one go too. (They used to stay, so the next
    // thing recorded came out through the old project's chain.) One command, because
    // a knob at a time would be several hundred of them through a queue of 64.
    ui.engine->post(Engine::kNewProject);
    // The song's shared settings go back to how they start as well. What belongs to
    // the machine and the room stays: the input, monitoring, latency, MIDI, how
    // loops are drawn and how many there are.
    static const Global kSongGlobals[] = { kTempo,          kSpaceSize,          kSpaceDamp,
                                           kSpaceReturn,    kMasterLevel,        kModType,
                                           kModRate,        kModDepth,           kModReturn,
                                           kSharedEchoTime, kSharedEchoFeedback, kSharedEchoTone,
                                           kEchoWash,       kSpaceShimmer,       kSceneMorph,
                                           kCloudPosition,  kCloudSize,          kCloudPitch,
                                           kCloudDensity,   kCloudTexture,       kCloudFeedback,
                                           kCloudReverb,    kCloudSpread,        kCloudFreeze,
                                           kModShape,       kModColor,           kModStereo };
    for (Global id : kSongGlobals)
        ui.setGlobal(id, kGlobals[id].def);
    ui.projectName[0] = 0;
    for (int t = 0; t < kTracks; t++)
        ui.loopName[t][0] = 0;
    memset(ui.song, 0, sizeof(ui.song));
    memset(ui.songBars, 0, sizeof(ui.songBars));
}

bool FilePage::key(Ui& ui, int index, bool down)
{
    if (!down)
        return true;
    if (index == 3)
    {
        // A clean start: every loop cleared. What's saved on the card stays there.
        if (confirm(ui, 4, "Press again: New clears every loop"))
        {
            newProject(ui);
            ui.say("New project: everything cleared, the card untouched");
        }
        return true;
    }
    if (index == 4)
    {
        ui.go = Ui::kGoSamples;
        return true;
    }
    if (index == 5)
    {
        ui.go = Ui::kGoUsb;
        return true;
    }
    if (index == 6)
    {
        ui.go = Ui::kGoTemplates;
        return true;
    }
    if (index == 7)
    {
        // The name of what's loaded now. It's written with the next Save.
        ui.askName("Project name", ui.projectName, Ui::kProjectName);
        return true;
    }
    if (!project_->cardPresent())
    {
        ui.say("No SD card");
        return true;
    }
    switch (index)
    {
        case 0:
            if (!project_->used(slot_) || slot_ == project_->current() ||
                confirm(ui, 1, "Press again to save over this slot"))
                project_->save(slot_);
            return true;
        case 1: {
            if (!project_->used(slot_))
            {
                ui.say("That slot is empty");
                return true;
            }
            bool loops = false;
            for (int t = 0; t < kTracks; t++)
                loops = loops || ui.engine->track(t).length.load() > 0;
            if (!loops || confirm(ui, 2, "Press again: loading replaces the loops"))
                project_->load(slot_);
            return true;
        }
        case 2:
            if (!project_->used(slot_))
                ui.say("That slot is empty");
            else if (confirm(ui, 3, "Press again to delete this project"))
            {
                project_->remove(slot_);
                ui.say("Project deleted");
            }
            return true;
    }
    return false;
}

bool FilePage::button(Ui&, Button button, bool down)
{
    int step = 0;
    switch (button)
    {
        case kBtnLeft: step = -1; break;
        case kBtnRight: step = 1; break;
        case kBtnUp: step = -8; break;
        case kBtnDown: step = 8; break;
        default: return false;
    }
    if (down)
    {
        slot_ = (slot_ + step + Project::kSlots) % Project::kSlots;
        armed_ = 0;
    }
    return true;
}

bool FilePage::encoder(Ui&, int delta)
{
    slot_ += delta;
    slot_ = slot_ < 0 ? 0 : (slot_ >= Project::kSlots ? Project::kSlots - 1 : slot_);
    armed_ = 0;
    return true;
}

void FilePage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    if (!project_->cardPresent())
    {
        g.colour(colour::kText);
        g.text(kFontLight17, 400, 200, "No SD card", kCentre);
        g.colour(colour::kMid);
        g.text(kFontRegular14, 400, 236, "Projects live in /Looper on the card", kCentre);
        return;
    }
    for (int s = 0; s < Project::kSlots; s++)
    {
        const int x = (s % 8) * 100 + 4, y = kBodyTop + 8 + (s / 8) * 98;
        const bool selected = s == slot_;
        const bool used = project_->used(s);
        g.colour(selected ? colour::kWhite : (used ? colour::kDim : colour::kPanel));
        g.rect(x, y, 92, 86);
        if (selected)
        {
            g.colour(used ? colour::kDim : colour::kBlack);
            g.rect(x + 2, y + 2, 88, 82);
        }
        char text[8];
        snprintf(text, sizeof(text), "%02d", s + 1);
        g.colour(used ? colour::kWhite : colour::kMid);
        g.text(kFontBold17, x + 10, y + 10, text);
        // Its name, if it has one: the open project's is the one in hand, saved or not yet.
        const char* name =
          s == project_->current() && ui.projectName[0] != 0 ? ui.projectName : project_->name(s);
        if (used && name[0] != 0)
        {
            g.colour(colour::kWhite);
            g.text(kFontRegular12, x + 10, y + 36, name);
        }
        g.colour(s == project_->current() ? colour::kAmber : colour::kMid);
        g.text(kFontRegular12, x + 10, y + 58, s == project_->current() ? "open" : (used ? "saved" : "empty"));
    }
}

void FilePage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    const bool live = ui.nowMs - armedMs_ < 2500;
    copyLabel(text[0], armed_ == 1 && live ? "Sure?" : "Save");
    copyLabel(text[1], armed_ == 2 && live ? "Sure?" : "Load");
    copyLabel(text[2], armed_ == 3 && live ? "Sure?" : "Delete");
    lit[0] = armed_ == 1 && live;
    lit[1] = armed_ == 2 && live;
    lit[2] = armed_ == 3 && live;
    copyLabel(text[3], armed_ == 4 && live ? "Sure?" : "New");
    lit[3] = armed_ == 4 && live;
    copyLabel(text[4], "Samples");
    copyLabel(text[5], "USB");
    copyLabel(text[6], "Templates");
    copyLabel(text[7], "Name");
}

// The 32 slots are drawn eight to a row, four rows: the same shape as pads 5-12 of the grid.
bool FilePage::strip(Ui&, int track, int step, bool down)
{
    if (down)
    {
        slot_ = track * 8 + step;
        armed_ = 0;
    }
    return true;
}
bool FilePage::padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12])
{
    if (shifted)
        return false;
    snprintf(what, 48, "The 32 slots, eight to a row");
    for (int n = 0; n < 8; n++)
        snprintf(names[n], 12, "%02d", row * 8 + n + 1);
    return true;
}
void FilePage::leds(Ui&, uint8_t level[kTracks][8])
{
    for (int t = 0; t < kTracks; t++)
    {
        for (int s = 0; s < 8; s++)
        {
            const int slot = t * 8 + s;
            level[t][s] = slot == slot_ ? led::kBright
                                        : (slot == project_->current()
                                             ? led::kLit
                                             : (project_->used(slot) ? led::kDim : led::kOff));
        }
    }
}

// -- USB ---------------------------------------------------------------------------------------
bool UsbPage::key(Ui& ui, int index, bool down)
{
    if (down && index == 7)
        ui.go = Ui::kGoUsbEnd;
    return index == 7;
}

void UsbPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    g.colour(colour::kWhite);
    g.text(kFontLight17, 400, 150, "The SD card is on your computer", kCentre);
    g.colour(colour::kText);
    g.text(kFontRegular14,
           400,
           196,
           "Samples go anywhere on the card. Firmware goes in /Firmware.",
           kCentre);
    g.text(
      kFontRegular14, 400, 222, "Loops in memory keep playing. Saving and loading wait.", kCentre);
    g.colour(colour::kMid);
    g.text(
      kFontRegular14, 400, 270, "Eject the card on the computer first, then press End.", kCentre);
}

void UsbPage::labels(Ui&, char text[8][14], bool lit[8])
{
    copyLabel(text[7], "End");
    lit[7] = true;
}

void UsbPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

// -- System ------------------------------------------------------------------------------------
void SystemPage::enter(Ui& ui)
{
    armed_ = false;
    count_ = 0;
    selected_ = 0;
    FileSystem* fs = ui.platform->getFileSystem();
    if (!fs->isSdCardInserted() || !fs->nesDir_open("/Firmware"))
        return;
    // Long enough for any name FatFs can hand back.
    static char name[260];
    uint8_t isDir = 0, isHidden = 0;
    uint32_t size = 0;
    for (int guard = 0; guard < 200 && count_ < kMaxFirmware; guard++)
    {
        if (!fs->nesDir_readItem(name, &isDir, &isHidden, &size))
            break;
        const size_t length = strlen(name);
        if (isDir || isHidden || length < 5 || length >= sizeof(firmware_[0]))
            continue;
        const char* ext = name + length - 4;
        if (ext[0] != '.' || (ext[1] | 0x20) != 'p' || (ext[2] | 0x20) != 't' || (ext[3] | 0x20) != 'f')
            continue;
        strcpy(firmware_[count_++], name);
    }
    fs->nesDir_close();
}

bool SystemPage::key(Ui& ui, int index, bool down)
{
    if (down && (index == 5 || index == 6))
    {
        ui.go = index == 5 ? Ui::kGoMidi : Ui::kGoInput;
        return true;
    }
    if (!down)
        return true;
    if (index == 0)
    {
        testCard(ui);
        return true;
    }
    if (index == 1)
    {
        ui.setGlobal(kLaneStyle, (ui.globals[kLaneStyle] + 1) % 3);
        return true;
    }
    if (index == 2)
    {
        if (log_->on())
            log_->stop(ui);
        else
            log_->start(ui);
        return true;
    }
    if (index == 4)
    {
        // Fewer loops in use leaves more of the processor for each. A loop that holds
        // something has to be cleared first: nothing is thrown away by a setting.
        const int count = ui.trackCount();
        const int next = count > 1 ? count - 1 : kTracks;
        for (int t = next; t < count; t++)
        {
            const TrackView& view = ui.engine->track(t);
            if (view.state.load() != TrackState::kEmpty || view.length.load() != 0)
            {
                char text[48];
                snprintf(text, sizeof(text), "Clear loop %d first", t + 1);
                ui.say(text);
                return true;
            }
        }
        ui.setGlobal(kTrackCount, next);
        if (ui.track >= next)
            ui.track = next - 1;
        return true;
    }
    if (index == 3 && log_->on())
    {
        log_->mark();
        ui.say("Marked in the log");
        return true;
    }
    if (index != 7)
        return false;
    if (count_ == 0)
    {
        ui.say("No .ptf files in /Firmware on the card");
        return true;
    }
    // The bootloader reads the name into 32 bytes. A longer one it can't find, and it then
    // flashes some other firmware from the card: that happened on the first hardware test.
    if (strlen(firmware_[selected_]) > 31)
    {
        ui.say("That file's name is over 31 characters: shorten it first");
        return true;
    }
    if (armed_ && ui.nowMs - armedMs_ < 3000)
    {
        // The Tracker's own bootloader does the flashing; this only names the file for it.
        ui.platform->runBootloader(firmware_[selected_]);
        ui.say("The bootloader didn't start");
        armed_ = false;
        return true;
    }
    armed_ = true;
    armedMs_ = ui.nowMs;
    ui.say("Press again to flash it. Unsaved loops are lost");
    return true;
}

// How fast this card moves audio, measured the way the looper uses it: one file, big aligned
// blocks. Stereo 16-bit audio is 172 KB a second per track, so this is the number that says
// how many tracks could play from the card instead of from memory. It blocks the panel for a
// few seconds; the loops keep playing, which is the load the number should be measured under.
void SystemPage::testCard(Ui& ui)
{
    constexpr char kFile[] = "/Looper/cardtest.tmp";
    constexpr uint32_t kBlocks = 128; // 2 MB
    FileSystem* fs = ui.platform->getFileSystem();
    Timer* timer = ui.platform->getTimer();
    writeKbs_ = readKbs_ = 0;
    testFailed_ = true;
    if (!fs->isSdCardInserted())
    {
        ui.say("No SD card");
        return;
    }
    fs->mkdir(0, "/Looper");
    if (fs->exists(kFile))
        fs->remove(kFile);
    for (uint32_t i = 0; i < kTestBlock; i++)
        buffer_[i] = (uint8_t)(i * 31 + 7);

    auto [okWrite, out] = fs->openFile(kFile, FileSystem::kWriteCreateNew);
    if (!okWrite)
    {
        ui.say("Can't write to the card");
        return;
    }
    uint32_t started = timer->millis();
    bool ok = true;
    for (uint32_t b = 0; b < kBlocks && ok; b++)
        ok = fs->writeFile(buffer_, kTestBlock, out) == (int32_t)kTestBlock;
    fs->closeFile(out);
    uint32_t took = timer->millis() - started;
    if (ok)
        writeKbs_ = kBlocks * (kTestBlock / 1024) * 1000 / (took ? took : 1);

    auto [okRead, in] = fs->openFile(kFile, FileSystem::kRead);
    if (ok && okRead)
    {
        started = timer->millis();
        for (uint32_t b = 0; b < kBlocks && ok; b++)
            ok = fs->readFile(buffer_, kTestBlock, in) == (int32_t)kTestBlock;
        took = timer->millis() - started;
        fs->closeFile(in);
        if (ok)
            readKbs_ = kBlocks * (kTestBlock / 1024) * 1000 / (took ? took : 1);
    }
    fs->remove(kFile);
    testFailed_ = !ok;
    ui.say(ok ? "Card test done" : "The card test failed");
}

bool SystemPage::encoder(Ui&, int delta)
{
    if (count_ == 0)
        return false;
    selected_ += delta;
    selected_ = selected_ < 0 ? 0 : (selected_ >= count_ ? count_ - 1 : selected_);
    armed_ = false;
    return true;
}

void SystemPage::draw(Ui& ui)
{
    Gfx& g = *ui.gfx;
    const EngineView& view = ui.engine->view();
    char text[64];
    int y = kBodyTop + 16;
    auto row = [&](const char* name, const char* value) {
        g.colour(colour::kMid);
        g.text(kFontRegular14, 16, y, name);
        g.colour(colour::kText);
        g.text(kFontRegular14, 150, y, value);
        y += 26;
    };
    row("Firmware", version_);
    const uint32_t total = (loopBytes_ - Engine::reservedBytes()) / 4 / 44100;
    const uint32_t left = view.freeFrames.load() / 44100;
    snprintf(text, sizeof(text), "%u:%02u of %u:%02u free", (unsigned)(left / 60), (unsigned)(left % 60),
             (unsigned)(total / 60), (unsigned)(total % 60));
    row("Loop memory", text);
    {
        // A block is 128 frames: 2.9 ms. The worst block is kept for a couple of seconds.
        const uint32_t blockUs = (uint32_t)(128.0f * 1000000.0f / kSampleRate);
        if (ui.nowMs - loadMs_ > 2000)
        {
            loadMs_ = ui.nowMs;
            loadPeak_ = ui.audioPeakUs.exchange(0);
        }
        const uint32_t peak = loadPeak_ > ui.audioPeakUs.load() ? loadPeak_ : ui.audioPeakUs.load();
        snprintf(text,
                 sizeof(text),
                 "%u%%, worst %u%% of a block",
                 (unsigned)(ui.audioUs.load() * 100 / blockUs),
                 (unsigned)(peak * 100 / blockUs));
        row("Audio load", text);
        // What the load guard is holding back right now, if anything.
        const int ceiling = ui.engine->grainCeiling(), bands = ui.engine->ringBands();
        const int lean = ui.engine->lean();
        if (lean > 0)
        {
            // Ring off on the last `lean` loops; past four, Grain off on the rest of the count.
            if (lean <= kTracks)
                snprintf(text, sizeof(text), "Ring off on %d loop%s", lean, lean == 1 ? "" : "s");
            else
                snprintf(text, sizeof(text), "Ring off, Grain off on %d", lean - kTracks);
            row("Eased to", text);
        }
        else if (ceiling < kGrainPool || bands < Ring::kBands)
        {
            snprintf(text, sizeof(text), "%d grains, %d resonators", ceiling, bands);
            row("Eased to", text);
        }
    }
    // Measuring walks the free RAM, so it's done every couple of seconds, not every frame.
    if (ui.ram != nullptr && (ramMs_ == 0 || ui.nowMs - ramMs_ > 2000))
    {
        ramMs_ = ui.nowMs | 1;
        ramKnown_ = ui.ram(ram_);
    }
    const Ui::Ram& ram = ram_;
    if (ramKnown_)
    {
        snprintf(text,
                 sizeof(text),
                 "%u KB never used, of %u",
                 (unsigned)(ram.untouched / 1024),
                 (unsigned)(ram.total / 1024));
        row("RAM", text);
    }
    if (log_->on())
        snprintf(text, sizeof(text), "%s, %u s", log_->name(), (unsigned)log_->rows());
    else
        snprintf(text, sizeof(text), "Off");
    row("Log", text);
    row("SD card", ui.platform->getFileSystem()->isSdCardInserted() ? "In" : "None");
    snprintf(text, sizeof(text), "%u of 2040 words", (unsigned)g.lastWords());
    row("Screen", text);
    if (writeKbs_ > 0 || readKbs_ > 0)
    {
        // 172 KB/s is one stereo track.
        snprintf(text, sizeof(text), "write %u, read %u KB/s", (unsigned)writeKbs_, (unsigned)readKbs_);
        row("Card speed", text);
        snprintf(text, sizeof(text), "%u loops' worth of reading", (unsigned)(readKbs_ / 172));
        row("", text);
    }
    else
    {
        row("Card speed", testFailed_ ? "Test failed" : "Not tested yet");
    }
    if (pager_ != nullptr)
    {
        // Long loops: how much of them is on the card, and whether the card keeps up.
        uint32_t away = 0, gaps = 0;
        for (int t = 0; t < kTracks; t++)
        {
            away += pager_->away(t);
            gaps += ui.engine->track(t).underruns.load();
        }
        if (!pager_->enabled())
            snprintf(text, sizeof(text), "Off: no card at start-up");
        else
            snprintf(text, sizeof(text), "%u s on card, %u gaps", (unsigned)(away * kChunkFrames / 44100), (unsigned)gaps);
        row("Long loops", text);
        if (pager_->failures() > 0)
        {
            snprintf(text, sizeof(text), "%u card errors", (unsigned)pager_->failures());
            row("", text);
        }
    }
    if (view.dropped.load() > 0 || g.overflows() > 0)
    {
        snprintf(text, sizeof(text), "%u commands, %u frames", (unsigned)view.dropped.load(), (unsigned)g.overflows());
        row("Dropped", text);
    }

    g.colour(colour::kMid);
    g.text(kFontRegular14, 420, kBodyTop + 16, "Flash another firmware");
    if (count_ == 0)
    {
        g.colour(colour::kDim);
        g.text(kFontRegular14, 420, kBodyTop + 48, "Put a .ptf in /Firmware");
        return;
    }
    for (int i = 0; i < count_; i++)
    {
        const int rowY = kBodyTop + 44 + i * 28;
        if (i == selected_)
        {
            g.colour(colour::kDim);
            g.rect(412, rowY - 4, 380, 26);
        }
        g.colour(i == selected_ ? colour::kWhite : colour::kText);
        g.text(kFontRegular14, 420, rowY, firmware_[i]);
    }
}

void SystemPage::labels(Ui& ui, char text[8][14], bool lit[8])
{
    const bool live = armed_ && ui.nowMs - armedMs_ < 3000;
    copyLabel(text[0], "Card test");
    copyLabel(text[1],
              ui.globals[kLaneStyle] == 2 ? "Loop: line"
                                          : (ui.globals[kLaneStyle] ? "Loop: wave" : "Loop: bars"));
    copyLabel(text[2], log_->on() ? "Stop log" : "Log");
    lit[2] = log_->on();
    if (log_->on())
        copyLabel(text[3], "Mark");
    snprintf(text[4], 14, "Loops: %d", ui.trackCount());
    copyLabel(text[5], "Settings");
    copyLabel(text[6], "Input");
    copyLabel(text[7], live ? "Sure?" : "Flash");
    lit[7] = live;
}

void SystemPage::leds(Ui& ui, uint8_t level[kTracks][8])
{
    loopLeds(ui, level);
}

} // namespace looper
