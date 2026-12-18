#include "Project.h"

#include "Platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace looper
{
namespace
{
constexpr char kRoot[] = "/Looper";
constexpr char kSettingsFile[] = "project.txt";

void put32(uint8_t* at, uint32_t v)
{
    at[0] = (uint8_t)v;
    at[1] = (uint8_t)(v >> 8);
    at[2] = (uint8_t)(v >> 16);
    at[3] = (uint8_t)(v >> 24);
}
uint32_t get32(const uint8_t* at)
{
    return (uint32_t)at[0] | ((uint32_t)at[1] << 8) | ((uint32_t)at[2] << 16) | ((uint32_t)at[3] << 24);
}
} // namespace

void Project::init(Ui* ui, FileSystem* fs, Pager* pager)
{
    ui_ = ui;
    fs_ = fs;
    pager_ = pager;
}

bool Project::cardPresent() const
{
    return fs_ != nullptr && fs_->isSdCardInserted();
}

void Project::path(char* out, int size, int slot, const char* file) const
{
    if (file != nullptr)
        snprintf(out, size, "%s/%02d/%s", kRoot, slot + 1, file);
    else
        snprintf(out, size, "%s/%02d", kRoot, slot + 1);
}

void Project::rescan()
{
    used_ = 0;
    if (!cardPresent())
        return;
    char name[40];
    for (int s = 0; s < kSlots; s++)
    {
        path(name, sizeof(name), s, kSettingsFile);
        if (fs_->exists(name))
            used_ |= 1u << s;
    }
}

bool Project::tracksQuiet() const
{
    for (int t = 0; t < kTracks; t++)
    {
        const TrackState state = ui_->engine->track(t).state.load();
        if (state == TrackState::kRecording || state == TrackState::kOverdubbing ||
            state == TrackState::kCountIn || state == TrackState::kLoading)
            return false;
    }
    return true;
}

void Project::finish(const char* message)
{
    if (file_ != nullptr)
    {
        fs_->closeFile(file_);
        file_ = nullptr;
    }
    phase_ = kIdle;
    status_[0] = 0;
    ui_->say(message);
}

int Project::percent() const
{
    if (allFrames_ == 0)
        return 0;
    const uint64_t p = (uint64_t)doneFrames_ * 100 / allFrames_;
    return p > 100 ? 100 : (int)p;
}

// -- settings file -----------------------------------------------------------------------------
// Plain text, one value a line:
//   looper 1            format version
//   bar <frames>        the bar length the loops were recorded to
//   g <global> <value>
//   p <track> <param> <value>
// Parameters and globals go by their number in Params.h, which is why those enums only ever
// grow at the end. A line a build doesn't know is skipped, so newer files still load.
bool Project::writeSettings(int slot)
{
    char* text = (char*)io_;
    const int room = (int)sizeof(io_);
    int n = snprintf(text, room, "looper 1\nbar %u\n", (unsigned)ui_->engine->view().barFrames.load());
    for (int g = 0; g < kGlobalCount; g++)
        n += snprintf(text + n, room - n, "g %d %d\n", g, ui_->globals[g]);
    for (int t = 0; t < kTracks; t++)
    {
        for (int p = 0; p < kParamCount; p++)
            n += snprintf(text + n, room - n, "p %d %d %d\n", t, p, ui_->params[t][p]);
    }

    char name[40];
    path(name, sizeof(name), slot, kSettingsFile);
    if (fs_->exists(name))
        fs_->remove(name);
    auto [ok, file] = fs_->openFile(name, FileSystem::kWriteCreateNew);
    if (!ok)
        return false;
    const bool written = fs_->writeFile(text, (size_t)n, file) == n;
    fs_->closeFile(file);
    return written;
}

bool Project::readSettings(int slot)
{
    char name[40];
    path(name, sizeof(name), slot, kSettingsFile);
    auto [ok, file] = fs_->openFile(name, FileSystem::kRead);
    if (!ok)
        return false;
    char* text = (char*)io_;
    const int32_t got = fs_->readFile(text, sizeof(io_) - 1, file);
    fs_->closeFile(file);
    if (got <= 0)
        return false;
    text[got] = 0;
    if (strncmp(text, "looper ", 7) != 0)
        return false;

    loadedBar_ = 0;
    for (int t = 0; t < kTracks; t++)
    {
        for (int p = 0; p < kParamCount; p++)
            loadedParams_[t][p] = kParams[p].def;
    }
    for (int g = 0; g < kGlobalCount; g++)
        loadedGlobals_[g] = kGlobals[g].def;

    for (char* line = text; line != nullptr && *line != 0;)
    {
        char* end = strchr(line, '\n');
        if (end != nullptr)
            *end = 0;
        char* at = line + 1;
        const long a = strtol(at, &at, 10);
        const long b = strtol(at, &at, 10);
        const long c = strtol(at, &at, 10);
        if (strncmp(line, "bar ", 4) == 0)
            loadedBar_ = (uint32_t)strtoul(line + 4, nullptr, 10);
        else if (line[0] == 'g' && a >= 0 && a < kGlobalCount && b >= kGlobals[a].min && b <= kGlobals[a].max)
            loadedGlobals_[a] = (int16_t)b;
        else if (line[0] == 'p' && a >= 0 && a < kTracks && b >= 0 && b < kParamCount && c >= 0 &&
                 c <= kParams[b].max)
            loadedParams_[a][b] = (uint8_t)c;
        line = end != nullptr ? end + 1 : nullptr;
    }
    return true;
}

// -- save --------------------------------------------------------------------------------------
bool Project::save(int slot)
{
    if (busy())
        return false;
    if (!cardPresent())
    {
        ui_->say("No SD card");
        return false;
    }
    if (!tracksQuiet())
    {
        ui_->say("Finish the take first");
        return false;
    }
    allFrames_ = 0;
    for (int t = 0; t < kTracks; t++)
        allFrames_ += ui_->engine->track(t).length.load();
    if (allFrames_ == 0)
    {
        ui_->say("Nothing to save yet");
        return false;
    }
    char name[40];
    fs_->mkdir(0, kRoot);
    path(name, sizeof(name), slot, nullptr);
    fs_->mkdir(0, name);
    if (!writeSettings(slot))
    {
        ui_->say("Can't write to the card");
        return false;
    }
    slot_ = slot;
    track_ = -1;
    doneFrames_ = 0;
    nextSaveTrack();
    return true;
}

void Project::nextSaveTrack()
{
    char name[48], file[24];
    for (;;)
    {
        track_++;
        if (track_ >= kTracks)
        {
            current_ = slot_;
            used_ |= 1u << slot_;
            snprintf(name, sizeof(name), "Saved to slot %d", slot_ + 1);
            finish(name);
            return;
        }
        snprintf(file, sizeof(file), "track%d.wav", track_ + 1);
        path(name, sizeof(name), slot_, file);
        if (fs_->exists(name))
            fs_->remove(name);
        total_ = ui_->engine->track(track_).length.load();
        if (total_ == 0)
            continue;

        auto [ok, handle] = fs_->openFile(name, FileSystem::kWriteCreateNew);
        if (!ok)
        {
            finish("Can't write to the card");
            return;
        }
        file_ = handle;
        uint8_t* h = (uint8_t*)io_;
        const uint32_t bytes = total_ * 4;
        memcpy(h, "RIFF", 4);
        put32(h + 4, 36 + bytes);
        memcpy(h + 8, "WAVEfmt ", 8);
        put32(h + 16, 16);
        put32(h + 20, 1 | (2u << 16)); // PCM, two channels
        put32(h + 24, 44100);
        put32(h + 28, 44100 * 4);
        put32(h + 32, 4 | (16u << 16)); // bytes a frame, bits a sample
        memcpy(h + 36, "data", 4);
        put32(h + 40, bytes);
        if (fs_->writeFile(h, 44, file_) != 44)
        {
            finish("Can't write to the card");
            return;
        }
        cursor_ = 0;
        phase_ = kSaveData;
        snprintf(status_, sizeof(status_), "Saving track %d", track_ + 1);
        return;
    }
}

// -- load --------------------------------------------------------------------------------------
bool Project::load(int slot)
{
    if (busy())
        return false;
    if (!cardPresent())
    {
        ui_->say("No SD card");
        return false;
    }
    if (!tracksQuiet())
    {
        ui_->say("Finish the take first");
        return false;
    }
    if (!readSettings(slot))
    {
        ui_->say("No project in that slot");
        return false;
    }
    slot_ = slot;
    skipped_ = 0;
    doneFrames_ = 0;
    allFrames_ = 0;
    char name[48], file[24];
    for (int t = 0; t < kTracks; t++)
    {
        loadedTrack_[t] = false;
        snprintf(file, sizeof(file), "track%d.wav", t + 1);
        path(name, sizeof(name), slot, file);
        if (fs_->exists(name))
            allFrames_ += (uint32_t)fs_->getFileSize(name) / 4;
    }
    ui_->engine->post(Engine::kClearAll);
    phase_ = kLoadWaitEmpty;
    waitUntilMs_ = ui_->nowMs + 3000;
    snprintf(status_, sizeof(status_), "Loading slot %d", slot + 1);
    return true;
}

// Leaves the file open at the first frame of audio. Only what the looper writes itself and
// its plain relatives are taken: PCM, stereo, 16 bit.
bool Project::openWav(int slot, int track, uint32_t& frames)
{
    char name[48], fileName[24];
    snprintf(fileName, sizeof(fileName), "track%d.wav", track + 1);
    path(name, sizeof(name), slot, fileName);
    if (!fs_->exists(name))
        return false;
    auto [ok, handle] = fs_->openFile(name, FileSystem::kRead);
    if (!ok)
        return false;
    uint8_t* h = (uint8_t*)io_;
    bool format = false;
    if (fs_->readFile(h, 12, handle) == 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0)
    {
        for (int chunk = 0; chunk < 16; chunk++)
        {
            if (fs_->readFile(h, 8, handle) != 8)
                break;
            const uint32_t size = get32(h + 4);
            if (memcmp(h, "data", 4) == 0)
            {
                if (!format)
                    break;
                frames = size / 4;
                file_ = handle;
                return true;
            }
            if (memcmp(h, "fmt ", 4) == 0 && size >= 16 && size <= 64)
            {
                if (fs_->readFile(h, size, handle) != (int32_t)size)
                    break;
                format = get32(h) == (1 | (2u << 16)) && (get32(h + 12) >> 16) == 16;
                if (size & 1)
                    fs_->seekFileCur(1, handle);
            }
            else if (!fs_->seekFileCur((int)(size + (size & 1)), handle))
            {
                break;
            }
        }
    }
    fs_->closeFile(handle);
    return false;
}

void Project::nextLoadTrack()
{
    for (;;)
    {
        track_++;
        if (track_ >= kTracks)
        {
            phase_ = kLoadWaitStopped;
            waitUntilMs_ = ui_->nowMs + 2000;
            return;
        }
        uint32_t frames = 0;
        if (!openWav(slot_, track_, frames))
            continue;
        if (frames > kMaxFrames)
            frames = kMaxFrames;
        if (frames < kMinTakeFrames)
        {
            fs_->closeFile(file_);
            file_ = nullptr;
            continue;
        }
        total_ = frames;
        cursor_ = 0;
        // The track takes no memory up front: its audio is handed over a chunk at a time,
        // and the pager moves what doesn't fit to the card as it arrives.
        ui_->engine->post(Engine::kAdopt, (uint8_t)track_);
        phase_ = kLoadWaitReserve;
        retryAtMs_ = ui_->nowMs + 250;
        waitUntilMs_ = ui_->nowMs + 4000;
        snprintf(status_, sizeof(status_), "Loading track %d", track_ + 1);
        return;
    }
}

// -- copy --------------------------------------------------------------------------------------
bool Project::copyTrack(int from)
{
    if (busy())
        return false;
    Engine& engine = *ui_->engine;
    total_ = engine.track(from).length.load();
    if (total_ == 0)
    {
        ui_->say("No loop on this track to copy");
        return false;
    }
    if (!tracksQuiet())
    {
        ui_->say("Finish the take first");
        return false;
    }
    int to = -1;
    for (int n = 1; n < kTracks && to < 0; n++)
    {
        if (engine.track((from + n) % kTracks).state.load() == TrackState::kEmpty)
            to = (from + n) % kTracks;
    }
    if (to < 0)
    {
        ui_->say("No empty track to copy into");
        return false;
    }
    source_ = from;
    track_ = to;
    cursor_ = 0;
    doneFrames_ = 0;
    allFrames_ = total_;
    engine.post(Engine::kReserve, (uint8_t)to, (int32_t)total_);
    phase_ = kCopyWaitReserve;
    waitUntilMs_ = ui_->nowMs + 1500;
    snprintf(status_, sizeof(status_), "Copying to track %d", to + 1);
    return true;
}

bool Project::remove(int slot)
{
    if (busy() || !cardPresent())
        return false;
    char name[40];
    path(name, sizeof(name), slot, nullptr);
    fs_->removeDirWithFiles(name);
    used_ &= ~(1u << slot);
    if (current_ == slot)
        current_ = -1;
    return true;
}

// -- one slice a pass --------------------------------------------------------------------------
bool Project::update()
{
    Engine& engine = *ui_->engine;
    const uint32_t now = ui_->nowMs;
    switch (phase_)
    {
        case kIdle: return false;

        case kSaveData: {
            const uint32_t n = total_ - cursor_ < kSliceFrames ? total_ - cursor_ : kSliceFrames;
            pager_->copyOut(track_, cursor_, io_, n);
            if (fs_->writeFile(io_, n * 4, file_) != (int32_t)(n * 4))
            {
                finish("Card full or unreadable: not saved");
                break;
            }
            cursor_ += n;
            doneFrames_ += n;
            if (cursor_ >= total_)
            {
                fs_->closeFile(file_);
                file_ = nullptr;
                nextSaveTrack();
            }
            break;
        }
        case kSaveTrack: nextSaveTrack(); break;

        case kLoadWaitEmpty: {
            bool empty = true;
            for (int t = 0; t < kTracks; t++)
                empty = empty && engine.track(t).state.load() == TrackState::kEmpty;
            if (empty)
            {
                settingsIndex_ = 0;
                phase_ = kLoadSettings;
            }
            else if (now > waitUntilMs_)
                finish("Couldn't clear the tracks to load");
            break;
        }
        case kLoadSettings: {
            // A few a pass: the engine's queue holds 64 and empties once per audio block.
            const int count = kTracks * kParamCount + kGlobalCount;
            for (int n = 0; n < 8 && settingsIndex_ < count && engine.queueRoom() > 16; n++)
            {
                const int i = settingsIndex_;
                if (i < kTracks * kParamCount)
                {
                    const int t = i / kParamCount, p = i % kParamCount;
                    if (!engine.post(Engine::kSetParam, (uint8_t)t, p, loadedParams_[t][p]))
                        break;
                    ui_->params[t][p] = loadedParams_[t][p];
                }
                else
                {
                    const int g = i - kTracks * kParamCount;
                    if (!engine.post(Engine::kSetGlobal, 0, g, loadedGlobals_[g]))
                        break;
                    ui_->globals[g] = loadedGlobals_[g];
                }
                settingsIndex_++;
            }
            if (settingsIndex_ >= count)
            {
                track_ = -1;
                nextLoadTrack();
            }
            break;
        }
        case kLoadTrack: nextLoadTrack(); break;

        case kLoadWaitReserve:
            if (engine.track(track_).state.load() == TrackState::kLoading)
            {
                phase_ = kLoadData;
                waitUntilMs_ = now + 6000;
            }
            else if (now > waitUntilMs_)
            {
                fs_->closeFile(file_);
                file_ = nullptr;
                skipped_++;
                nextLoadTrack();
            }
            else if (now > retryAtMs_)
            {
                engine.post(Engine::kAdopt, (uint8_t)track_);
                retryAtMs_ = now + 250;
            }
            break;

        case kLoadData: {
            const uint32_t c = cursor_ >> kChunkShift;
            if (pending_ == kNoChunk)
            {
                uint16_t chunk;
                if (!pager_->borrow(chunk, now))
                {
                    // Memory comes back as the pager moves earlier chunks to the card. If
                    // none has for this long, there's no card room or no card.
                    if (now > waitUntilMs_)
                    {
                        fs_->closeFile(file_);
                        file_ = nullptr;
                        engine.post(Engine::kLoaded, (uint8_t)track_, 0, 0); // too short: clears it
                        skipped_++;
                        nextLoadTrack();
                    }
                    break;
                }
                const uint32_t n = total_ - cursor_ < kChunkFrames ? total_ - cursor_ : kChunkFrames;
                int16_t* memory = engine.chunkMemory(chunk);
                const int32_t got = fs_->readFile(memory, n * 4, file_);
                const uint32_t have = got > 0 ? (uint32_t)got : 0;
                memset((uint8_t*)memory + have, 0, kChunkBytes - have);
                // The lane's picture, drawn from the audio while it's here.
                for (uint32_t cell = 0; cell < kChunkFrames >> Engine::kPeakShift; cell++)
                {
                    int peak = 0;
                    const int16_t* at = memory + 2 * (cell << Engine::kPeakShift);
                    for (uint32_t f = 0; f < Engine::kPeakFrames; f += 4)
                    {
                        const int l = at[2 * f] < 0 ? -at[2 * f] : at[2 * f];
                        const int r = at[2 * f + 1] < 0 ? -at[2 * f + 1] : at[2 * f + 1];
                        peak = l > peak ? l : peak;
                        peak = r > peak ? r : peak;
                    }
                    engine.setPeak(track_, (cursor_ >> Engine::kPeakShift) + cell, (uint8_t)(peak >> 7));
                }
                engine.markDirty(track_, c); // not on the card yet
                pending_ = chunk;
                cursor_ += n;
                doneFrames_ += n;
                waitUntilMs_ = now + 6000;
            }
            // cursor_ has moved on: the chunk waiting is the one before it.
            if (engine.queueRoom() < 8 ||
                !engine.post(Engine::kInstall, (uint8_t)track_, (int32_t)((cursor_ - 1) >> kChunkShift), pending_))
                break;
            pending_ = kNoChunk;
            if (cursor_ >= total_)
            {
                fs_->closeFile(file_);
                file_ = nullptr;
                phase_ = kLoadFinish;
            }
            break;
        }
        case kLoadFinish:
            if (engine.queueRoom() > 8 && engine.post(Engine::kLoaded, (uint8_t)track_, (int32_t)total_, (int32_t)loadedBar_))
            {
                loadedTrack_[track_] = true;
                nextLoadTrack();
            }
            break;

        case kLoadWaitStopped: {
            bool ready = true;
            for (int t = 0; t < kTracks; t++)
                ready = ready && (!loadedTrack_[t] || engine.track(t).state.load() == TrackState::kStopped);
            if (ready || now > waitUntilMs_)
            {
                // Everything starts together from bar 1: stop the transport, set the loaded
                // tracks to play, start it again.
                if (engine.view().running.load())
                    engine.post(Engine::kTransport);
                phase_ = kLoadStart;
                waitUntilMs_ = now + 4000;
            }
            break;
        }
        case kLoadStart: {
            // Stopped, every loop sits at bar 1; wait for the start of each long one to be
            // in memory so they all come in together.
            bool ready = !engine.view().running.load();
            for (int t = 0; t < kTracks; t++)
                ready = ready && (!loadedTrack_[t] || pager_->headReady(t));
            if (ready || now > waitUntilMs_)
            {
                for (int t = 0; t < kTracks; t++)
                {
                    if (loadedTrack_[t])
                        engine.post(Engine::kPlayStop, (uint8_t)t);
                }
                engine.post(Engine::kTransport);
                current_ = slot_;
                char text[64];
                if (skipped_ > 0)
                    snprintf(text, sizeof(text), "Loaded, but %d track%s didn't fit in memory", skipped_,
                             skipped_ == 1 ? "" : "s");
                else
                    snprintf(text, sizeof(text), "Loaded slot %d", slot_ + 1);
                finish(text);
            }
            break;
        }

        case kCopyWaitReserve:
            if (engine.track(track_).state.load() == TrackState::kLoading)
                phase_ = kCopyData;
            else if (now > waitUntilMs_)
                finish("Not enough memory to copy");
            break;

        case kCopyData: {
            const uint32_t n = total_ - cursor_ < kSliceFrames ? total_ - cursor_ : kSliceFrames;
            pager_->copyOut(source_, cursor_, io_, n);
            engine.loadWrite(track_, cursor_, io_, n);
            cursor_ += n;
            doneFrames_ += n;
            if (cursor_ >= total_)
            {
                engine.post(Engine::kLoaded, (uint8_t)track_, (int32_t)total_, 0);
                settingsIndex_ = 0;
                phase_ = kCopySettings;
                waitUntilMs_ = now + 1000;
            }
            break;
        }
        case kCopySettings:
            if (engine.track(track_).state.load() != TrackState::kStopped && now <= waitUntilMs_)
                break;
            // The copy sounds like its source: same chain, same mix.
            while (settingsIndex_ < kParamCount)
            {
                const int p = settingsIndex_;
                if (engine.queueRoom() < 8)
                    return true;
                if (!engine.post(Engine::kSetParam, (uint8_t)track_, p, ui_->params[source_][p]))
                    return true;
                ui_->params[track_][p] = ui_->params[source_][p];
                settingsIndex_++;
            }
            if (engine.track(source_).state.load() == TrackState::kPlaying)
                engine.post(Engine::kPlayStop, (uint8_t)track_);
            ui_->track = track_;
            {
                char text[32];
                snprintf(text, sizeof(text), "Copied to track %d", track_ + 1);
                finish(text);
            }
            break;
    }
    return phase_ != kIdle;
}

} // namespace looper
