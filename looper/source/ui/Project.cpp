#include "Project.h"

#include "Platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace looper
{
namespace
{
constexpr char kRoot[] = "/Loopsie";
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

void Project::init(Ui* ui, FileSystem* fs, Pager* pager, SampleFile* sample, char* text)
{
    text_ = text;
    ui_ = ui;
    fs_ = fs;
    pager_ = pager;
    sample_ = sample;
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
        names_[s][0] = 0;
        if (!fs_->exists(name))
            continue;
        used_ |= 1u << s;
        // The name is the file's second line, "n Name", so the first few bytes are enough.
        auto [ok, file] = fs_->openFile(name, FileSystem::kRead);
        if (!ok)
            continue;
        alignas(4) char head[64];
        const int32_t got = fs_->readFile(head, sizeof(head) - 1, file);
        fs_->closeFile(file);
        if (got <= 0)
            continue;
        head[got] = 0;
        const char* line = strchr(head, '\n');
        if (line != nullptr && line[1] == 'n' && line[2] == ' ')
        {
            int n = 0;
            for (const char* c = line + 3; *c >= ' ' && n < Ui::kProjectName; c++)
                names_[s][n++] = *c;
            names_[s][n] = 0;
        }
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

void Project::closeSource()
{
    if (file_ != nullptr)
        fs_->closeFile(file_);
    file_ = nullptr;
    if (importing_)
        sample_->close();
}

void Project::skipTrack(const char* why)
{
    closeSource();
    if (importing_)
    {
        finish(why);
        return;
    }
    skipped_++;
    nextLoadTrack();
}

void Project::finish(const char* message)
{
    closeSource();
    importing_ = false;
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
// Plain text, one line a thing:
//   looper 1            format version
//   bar <frames>        the bar length the loops were recorded to
//   g <global> <value>
//   p <track> <param> <value>
//   s <track> <step> <lane> <word>      a step lock (only the ones that are set)
//   c <scene> <flags> x4                a stored scene: each track's play and mute bits
//   d <scene> <track> <value> ...       its knobs, in Param order
//   e <scene> <track> <word> ...        its step locks, step by step, three lanes each
//   h <scene> <track> <value> ...       its Perform punches, in PunchKind order, 0 = off
//   k <column> <choice> <loops>         a Perform column: its effect and the loops it's on
// Parameters, globals and step effects go by their number in Params.h, which is why those
// enums only ever grow at the end. A line a build doesn't know is skipped, and a list that is
// shorter than this build expects leaves the rest at their defaults, so files load both ways.
bool Project::writeSettings(int slot)
{
    char* text = text_;
    const int room = kTextBytes - 16;
    int n = 0;
    // Never past the buffer: a line that wouldn't fit is left out.
    auto add = [&](const char* format, int a = 0, int b = 0, int c = 0, int d = 0, int e = 0)
    {
        if (n < room - 48)
            n += snprintf(text + n, (size_t)(room - n), format, a, b, c, d, e);
    };
    n += snprintf(text,
                  (size_t)room,
                  "looper 1\nn %s\nbar %u\n",
                  ui_->projectName,
                  (unsigned)ui_->engine->view().barFrames.load());
    for (int r = 0; r < Ui::kSongRows && ui_->song[r] != 0; r++)
        add("o %d %d %d\n", r, ui_->song[r], ui_->songBars[r]);
    for (int t = 0; t < kTracks; t++)
    {
        if (ui_->loopName[t][0] != 0 && n < room - 48)
            n += snprintf(text + n, (size_t)(room - n), "l %d %s\n", t, ui_->loopName[t]);
    }
    for (int g = 0; g < kGlobalCount; g++)
        add("g %d %d\n", g, ui_->globals[g]);
    for (int t = 0; t < kTracks; t++)
    {
        for (int p = 0; p < kParamCount; p++)
            add("p %d %d %d\n", t, p, ui_->params[t][p]);
        // The modulators' links, only the ones that are set: loop, modulator, knob, depth.
        for (int m = 0; m < kModSlots; m++)
        {
            for (int p = 0; p < kParamCount; p++)
            {
                if (ui_->mods[t][m][p] != 0)
                    add("m %d %d %d %d\n", t, m, p, ui_->mods[t][m][p]);
            }
        }
    }
    for (int t = 0; t < kTracks; t++)
    {
        for (int i = 0; i < kSteps * kLanes; i++)
        {
            if (ui_->steps[t][i / kLanes][i % kLanes] != 0)
                add("s %d %d %d %d\n",
                    t,
                    i / kLanes,
                    i % kLanes,
                    ui_->steps[t][i / kLanes][i % kLanes]);
        }
        // The loop's other patterns ("q"), and which one it plays ("r"). The "s" lines above
        // are the playing one, where a build from before patterns looks for the locks.
        const int playing = ui_->engine->track(t).pattern.load();
        if (playing != 0)
            add("r %d %d\n", t, playing);
        for (int k = 0; k < kPatterns; k++)
        {
            for (int i = 0; i < kSteps * kLanes && k != playing; i++)
            {
                const int word = ui_->engine->bankStep(t, k, i / kLanes, i % kLanes);
                if (word != 0)
                    add("q %d %d %d %d\n", t, k, i, word);
            }
        }
    }
    if (ui_->performChoice != nullptr)
        for (int c = 0; c < Ui::kPerformColumns; c++)
            add("k %d %d %d\n", c, ui_->performChoice[c], ui_->performLoops[c]);
    for (int k = 0; k < kScenes; k++)
    {
        const Scene& scene = ui_->engine->scene(k);
        if (scene.used.load() == 0)
            continue;
        add("c %d %d %d %d %d\n",
            k,
            scene.flags[0].load(),
            scene.flags[1].load(),
            scene.flags[2].load(),
            scene.flags[3].load());
        add("f %d %d %d %d %d\n",
            k,
            scene.pattern[0].load(),
            scene.pattern[1].load(),
            scene.pattern[2].load(),
            scene.pattern[3].load());
        for (int t = 0; t < kTracks; t++)
        {
            add("d %d %d", k, t);
            for (int p = 0; p < kParamCount; p++)
                add(" %d", scene.params[t][p].load());
            add("\ne %d %d", k, t);
            for (int i = 0; i < kSteps * kLanes; i++)
                add(" %d", scene.steps[t][i / kLanes][i % kLanes].load());
            add("\n");
            if (scene.punched.load() != 0)
            {
                add("h %d %d", k, t);
                for (int p = 0; p < kPunchKindCount; p++)
                    add(" %d", scene.punch[t][p].load());
                add("\n");
            }
        }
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

// Reads the file into the loaded* copies and, for scenes, straight into the engine: scenes
// are only read by the audio side when one is launched, and the panel is locked meanwhile.
bool Project::readSettings(int slot)
{
    char name[40];
    path(name, sizeof(name), slot, kSettingsFile);
    auto [ok, file] = fs_->openFile(name, FileSystem::kRead);
    if (!ok)
        return false;
    char* text = text_;
    const int32_t got = fs_->readFile(text, kTextBytes - 1, file);
    fs_->closeFile(file);
    if (got <= 0)
        return false;
    text[got] = 0;
    if (strncmp(text, "looper ", 7) != 0)
        return false;

    loadedBar_ = 0;
    ui_->projectName[0] = 0;
    memset(ui_->song, 0, sizeof(ui_->song));
    memset(ui_->songBars, 0, sizeof(ui_->songBars));
    for (int t = 0; t < kTracks; t++)
    {
        ui_->loopName[t][0] = 0;
        for (int p = 0; p < kParamCount; p++)
            loadedParams_[t][p] = kParams[p].def;
    }
    // The Tracker's own settings (the input, the radio, latency, MIDI) aren't a project's to
    // change: they stay as they are through a load.
    for (int g = 0; g < kGlobalCount; g++)
        loadedGlobals_[g] = isMachineGlobal((Global)g) ? ui_->globals[g] : kGlobals[g].def;
    memset(loadedSteps_, 0, sizeof(loadedSteps_));
    memset(loadedBank_, 0, sizeof(loadedBank_));
    memset(loadedPattern_, 0, sizeof(loadedPattern_));
    bool scenePatterns[kScenes] = {}; // the file says which patterns the scene plays
    // A file from before the Perform columns were kept has none: they go back to how they start.
    ui_->resetPerformLayout();
    memset(loadedMods_, 0, sizeof(loadedMods_));
    bool sharedEcho = false; // the file has the shared echo's settings
    Engine& engine = *ui_->engine;
    for (int k = 0; k < kScenes; k++)
    {
        Scene& scene = engine.scene(k);
        scene.used.store(0);
        scene.punched.store(0);
        for (int t = 0; t < kTracks; t++)
        {
            scene.flags[t].store(0);
            scene.pattern[t].store(0);
            for (int p = 0; p < kPunchKindCount; p++)
                scene.punch[t][p].store(0);
            for (int p = 0; p < kParamCount; p++)
                scene.params[t][p].store(kParams[p].def);
            for (int i = 0; i < kSteps * kLanes; i++)
                scene.steps[t][i / kLanes][i % kLanes].store(0);
        }
    }

    for (char* line = text; line != nullptr && *line != 0;)
    {
        char* end = strchr(line, '\n');
        if (end != nullptr)
            *end = 0;
        if (line[0] == 'n' && line[1] == ' ')
        {
            snprintf(ui_->projectName, sizeof(ui_->projectName), "%s", line + 2);
            line = end != nullptr ? end + 1 : nullptr;
            continue;
        }
        if (line[0] == 'l' && line[1] == ' ' && line[2] >= '0' && line[2] < '0' + kTracks &&
            line[3] == ' ')
        {
            snprintf(ui_->loopName[line[2] - '0'], sizeof(ui_->loopName[0]), "%s", line + 4);
            line = end != nullptr ? end + 1 : nullptr;
            continue;
        }
        char* at = line + 1;
        const long a = strtol(at, &at, 10);
        const long b = strtol(at, &at, 10);
        char* rest = at; // where a list starts, for the lines that carry one
        const long c = strtol(at, &at, 10);
        const long d = strtol(at, &at, 10);
        const long e = strtol(at, &at, 10);
        const bool scene = a >= 0 && a < kScenes;
        if (strncmp(line, "bar ", 4) == 0)
            loadedBar_ = (uint32_t)strtoul(line + 4, nullptr, 10);
        else if (line[0] == 'o' && a >= 0 && a < Ui::kSongRows && b >= 1 && b <= kScenes &&
                 c >= 1 && c <= 32)
        {
            ui_->song[a] = (uint8_t)b;
            ui_->songBars[a] = (uint8_t)c;
        }
        else if (line[0] == 'g' && a >= 0 && a < kGlobalCount && !isMachineGlobal((Global)a) &&
                 b >= kGlobals[a].min && b <= kGlobals[a].max)
        {
            loadedGlobals_[a] = (int16_t)b;
            sharedEcho = sharedEcho || a == kSharedEchoTime;
        }
        else if (line[0] == 'p' && a >= 0 && a < kTracks && b >= 0 && b < kParamCount && c >= 0 &&
                 c <= kParams[b].max)
            loadedParams_[a][b] = (uint8_t)c;
        else if (line[0] == 'm' && a >= 0 && a < kTracks && b >= 0 && b < kModSlots && c >= 0 &&
                 c < kParamCount && d >= -100 && d <= 100 && modulatable((Param)c))
            loadedMods_[a][b][c] = (int8_t)d;
        else if (line[0] == 's' && a >= 0 && a < kTracks && b >= 0 && b < kSteps && c >= 0 &&
                 c < kLanes && d > 0 && d <= 0xFFFF)
            loadedSteps_[a][b][c] = (uint16_t)d;
        else if (line[0] == 'r' && a >= 0 && a < kTracks && b >= 0 && b < kPatterns)
            loadedPattern_[a] = (uint8_t)b;
        else if (line[0] == 'q' && a >= 0 && a < kTracks && b >= 0 && b < kPatterns && c >= 0 &&
                 c < kSteps * kLanes && d > 0 && d <= 0xFFFF)
            loadedBank_[a][b][c / kLanes][c % kLanes] = (uint16_t)d;
        else if (line[0] == 'f' && scene)
        {
            const long patterns[kTracks] = { b, c, d, e };
            for (int t = 0; t < kTracks; t++)
                engine.scene((int)a).pattern[t].store((uint8_t)(patterns[t] & (kPatterns - 1)));
            scenePatterns[a] = true;
        }
        else if (line[0] == 'c' && scene)
        {
            const long flags[kTracks] = { b, c, d, e };
            for (int t = 0; t < kTracks; t++)
                engine.scene((int)a).flags[t].store((uint8_t)(flags[t] & 3));
            engine.scene((int)a).used.store(1);
        }
        else if (line[0] == 'h' && scene && b >= 0 && b < kTracks)
        {
            // Having the line at all says the scene kept its punches, even if none was on.
            engine.scene((int)a).punched.store(1);
            for (int i = 0; i < kPunchKindCount; i++)
            {
                char* next = rest;
                const long v = strtol(rest, &next, 10);
                if (next == rest)
                    break;
                rest = next;
                if (v >= 0 && v <= kPunchValues)
                    engine.scene((int)a).punch[b][i].store((uint8_t)v);
            }
        }
        else if (line[0] == 'k' && a >= 0 && a < Ui::kPerformColumns && b >= 0 &&
                 b < kPunchKindCount * 2 && c >= 0 && c <= 0xF && ui_->performChoice != nullptr)
        {
            ui_->performChoice[a] = (uint8_t)b;
            ui_->performLoops[a] = (uint8_t)c;
        }
        else if ((line[0] == 'd' || line[0] == 'e') && scene && b >= 0 && b < kTracks)
        {
            const int count = line[0] == 'd' ? kParamCount : kSteps * kLanes;
            for (int i = 0; i < count; i++)
            {
                char* next = rest;
                const long v = strtol(rest, &next, 10);
                if (next == rest)
                    break; // a shorter list from an older build: the rest keep their defaults
                rest = next;
                if (line[0] == 'd' && v >= 0 && v <= kParams[i].max)
                    engine.scene((int)a).params[b][i].store((uint8_t)v);
                else if (line[0] == 'e' && v >= 0 && v <= 0xFFFF)
                    engine.scene((int)a).steps[b][i / kLanes][i % kLanes].store((uint16_t)v);
            }
        }
        line = end != nullptr ? end + 1 : nullptr;
    }
    // The "s" lines are the pattern each loop plays.
    for (int t = 0; t < kTracks; t++)
        memcpy(loadedBank_[t][loadedPattern_[t]], loadedSteps_[t], sizeof(loadedSteps_[t]));
    // A project from before patterns: each scene carried its own locks. They become patterns.
    // A scene whose locks are the same as a pattern the loop already has plays that one; one
    // that differs gets the first empty pattern. With all eight taken it plays the first.
    for (int k = 0; k < kScenes; k++)
    {
        Scene& old = engine.scene(k);
        if (old.used.load() == 0 || scenePatterns[k])
            continue;
        for (int t = 0; t < kTracks; t++)
        {
            uint16_t locks[kSteps][kLanes];
            for (int i = 0; i < kSteps * kLanes; i++)
                locks[i / kLanes][i % kLanes] = old.steps[t][i / kLanes][i % kLanes].load();
            int use = -1, empty = -1;
            for (int p = 0; p < kPatterns && use < 0; p++)
            {
                if (memcmp(loadedBank_[t][p], locks, sizeof(locks)) == 0)
                    use = p;
                else if (empty < 0 && p != loadedPattern_[t])
                {
                    bool none = true;
                    for (int i = 0; i < kSteps * kLanes; i++)
                        none = none && loadedBank_[t][p][i / kLanes][i % kLanes] == 0;
                    if (none)
                        empty = p;
                }
            }
            if (use < 0 && empty >= 0)
            {
                memcpy(loadedBank_[t][empty], locks, sizeof(locks));
                use = empty;
            }
            old.pattern[t].store((uint8_t)(use < 0 ? 0 : use));
        }
    }
    // A project from before the echo was shared: each loop had its own Time, Feedback and
    // Tone. The shared echo takes them from the first loop that was using its echo; every
    // loop's Mix is its send now, which is the same knob.
    if (!sharedEcho)
    {
        for (int t = 0; t < kTracks; t++)
        {
            if (loadedParams_[t][kEchoMix] == 0)
                continue;
            loadedGlobals_[kSharedEchoTime] = loadedParams_[t][kEchoTime];
            loadedGlobals_[kSharedEchoFeedback] = loadedParams_[t][kEchoFeedback];
            loadedGlobals_[kSharedEchoTone] = loadedParams_[t][kEchoTone];
            break;
        }
    }
    // A project from before the four modulators: its one Motion had a Depth and two targets
    // from a list. That's the first modulator with the same depth on each of them.
    for (int t = 0; t < kTracks; t++)
    {
        const int depth = loadedParams_[t][kMotionDepth];
        for (const Param from : { kMotionTarget, kMotionTarget2 })
        {
            const int target = loadedParams_[t][from];
            if (depth != 0 && target > 0 && target < kMotionTargetCount)
                loadedMods_[t][0][kMotionTargets[target]] = (int8_t)depth;
            loadedParams_[t][from] = 0;
        }
        loadedParams_[t][kMotionDepth] = 0;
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
        snprintf(status_, sizeof(status_), "Saving loop %d", track_ + 1);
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
        snprintf(status_, sizeof(status_), "Loading loop %d", track_ + 1);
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
        ui_->say("No loop here to copy");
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
        ui_->say("No empty loop to copy into");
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
    snprintf(status_, sizeof(status_), "Copying to loop %d", to + 1);
    memcpy(ui_->loopName[to], ui_->loopName[from], sizeof(ui_->loopName[0]));
    return true;
}

// -- a sample into a loop ----------------------------------------------------------------------
uint32_t Project::importLength(uint32_t frames, int track, bool wholeBars) const
{
    const Engine& engine = *ui_->engine;
    const uint32_t bar = engine.view().barFrames.load();
    bool others = false;
    for (int t = 0; t < kTracks; t++)
        others = others || (t != track && engine.track(t).length.load() > 0);
    // With nothing else running the sample is the bar, as a first take would be.
    if (wholeBars && others && bar >= kMinTakeFrames)
    {
        uint32_t bars = (uint32_t)(((uint64_t)frames + bar / 2) / bar);
        const uint32_t most = kMaxFrames / bar;
        bars = bars < 1 ? 1 : (bars > most ? most : bars);
        if (bars >= 1)
            return bars * bar;
    }
    return frames > kMaxFrames ? kMaxFrames : frames;
}

bool Project::importSample(const char* path, int track, bool wholeBars, uint32_t bar)
{
    if (busy() || !cardPresent() || track < 0 || track >= kTracks)
        return false;
    if (!tracksQuiet())
    {
        ui_->say("Finish the take first");
        return false;
    }
    if (!sample_->open(path))
    {
        ui_->say("Not a WAV the looper can read");
        return false;
    }
    if (sample_->info().frames < kMinTakeFrames)
    {
        sample_->close();
        ui_->say("Too short to be a loop");
        return false;
    }
    Engine& engine = *ui_->engine;
    // The loop takes the file's name, as far as a loop's name goes: it's what you'd have
    // typed. (Rename it on the Edit page.)
    {
        const char* stem = strrchr(path, '/');
        stem = stem != nullptr ? stem + 1 : path;
        char* name = ui_->loopName[track];
        int n = 0;
        for (; n < Ui::kLoopName && stem[n] != 0 && stem[n] != '.'; n++)
            name[n] = stem[n];
        while (n > 0 && name[n - 1] == ' ')
            n--;
        name[n] = 0;
    }
    importing_ = true;
    track_ = track;
    total_ = importLength(sample_->info().frames, track, wholeBars);
    cursor_ = 0;
    doneFrames_ = 0;
    allFrames_ = total_;
    loadedBar_ = bar;
    pending_ = kNoChunk;
    if (engine.track(track).state.load() == TrackState::kEmpty)
    {
        engine.post(Engine::kAdopt, (uint8_t)track);
        phase_ = kLoadWaitReserve;
        retryAtMs_ = ui_->nowMs + 250;
        waitUntilMs_ = ui_->nowMs + 4000;
    }
    else
    {
        engine.post(Engine::kClear, (uint8_t)track);
        phase_ = kImportWaitEmpty;
        waitUntilMs_ = ui_->nowMs + 3000;
    }
    snprintf(status_, sizeof(status_), "Loading into loop %d", track + 1);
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
                finish("Couldn't clear the loops to load");
            break;
        }
        case kLoadSettings: {
            // A few a pass: the engine's queue holds 64 and empties once per audio block.
            const int knobs = kTracks * kParamCount + kGlobalCount;
            const int kBank = kPatterns * kSteps * kLanes;
            const int locks = knobs + kTracks * (kBank + 1);
            const int count = locks + kTracks * kModSlots * kParamCount;
            for (int n = 0; n < 8 && settingsIndex_ < count && engine.queueRoom() > 16; n++)
            {
                const int i = settingsIndex_;
                if (i >= locks)
                {
                    // The modulators' links: only the ones that differ from what's there.
                    const int k = i - locks, t = k / (kModSlots * kParamCount),
                              m = k / kParamCount % kModSlots, p = k % kParamCount;
                    const int8_t depth = loadedMods_[t][m][p];
                    if (depth != ui_->mods[t][m][p])
                    {
                        if (!engine.post(Engine::kSetMod, (uint8_t)t, m * kParamCount + p, depth))
                            break;
                        ui_->mods[t][m][p] = depth;
                    }
                    else
                    {
                        n--; // nothing sent: doesn't count against this pass
                    }
                }
                else if (i >= knobs)
                {
                    // The tracks were just cleared, so only the locks that are set need sending.
                    // Every pattern's locks, then which pattern the loop plays.
                    const int k = i - knobs, t = k / (kBank + 1), cell = k % (kBank + 1);
                    if (cell == kBank)
                    {
                        if (!engine.post(Engine::kSetPattern, (uint8_t)t, loadedPattern_[t], 1))
                            break;
                        memcpy(ui_->steps[t], loadedSteps_[t], sizeof(loadedSteps_[t]));
                    }
                    else
                    {
                        const int at = cell % (kSteps * kLanes);
                        const uint16_t word =
                          loadedBank_[t][cell / (kSteps * kLanes)][at / kLanes][at % kLanes];
                        if (word != 0 && !engine.post(Engine::kSetBankStep, (uint8_t)t, cell, word))
                            break;
                        if (word == 0)
                            n--; // nothing sent: doesn't count against this pass
                    }
                }
                else if (i < kTracks * kParamCount)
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
                skipTrack("The loop wouldn't take the sample");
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
                        engine.post(Engine::kLoaded, (uint8_t)track_, 0, 0); // too short: clears it
                        skipTrack("Not enough memory or card room for that sample");
                    }
                    break;
                }
                const uint32_t n = total_ - cursor_ < kChunkFrames ? total_ - cursor_ : kChunkFrames;
                int16_t* memory = engine.chunkMemory(chunk);
                // A sample comes through the converter, and past its end is silence.
                const int32_t got = importing_ ? (int32_t)sample_->read(memory, n) * 4
                                               : fs_->readFile(memory, n * 4, file_);
                const uint32_t have = got > 0 ? (uint32_t)got : 0;
                memset((uint8_t*)memory + have, 0, kChunkBytes - have);
                // A sample is cut wherever its file was cut, and a loop that jumps from its
                // last frame to its first clicks every time round. So its edges are eased:
                // 32 frames in (under a millisecond, which leaves a kick its attack) and 96
                // out, at the end of the audio or of the loop, whichever comes first.
                if (importing_)
                {
                    const uint32_t frames = have / 4;
                    if (cursor_ == 0)
                    {
                        for (uint32_t f = 0; f < 32 && f < frames; f++)
                        {
                            memory[2 * f] = (int16_t)(memory[2 * f] * (int32_t)f / 32);
                            memory[2 * f + 1] = (int16_t)(memory[2 * f + 1] * (int32_t)f / 32);
                        }
                    }
                    if (frames < n || cursor_ + n >= total_)
                    {
                        const uint32_t ease = frames < 96 ? frames : 96;
                        for (uint32_t f = 0; f < ease; f++)
                        {
                            int16_t* at = memory + 2 * (frames - 1 - f);
                            at[0] = (int16_t)(at[0] * (int32_t)f / (int32_t)ease);
                            at[1] = (int16_t)(at[1] * (int32_t)f / (int32_t)ease);
                        }
                    }
                }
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
                closeSource();
                phase_ = kLoadFinish;
            }
            break;
        }
        case kLoadFinish:
            if (engine.queueRoom() > 8 && engine.post(Engine::kLoaded, (uint8_t)track_, (int32_t)total_, (int32_t)loadedBar_))
            {
                if (importing_)
                {
                    phase_ = kImportStart;
                    waitUntilMs_ = now + 2000;
                    break;
                }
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
                    snprintf(text,
                             sizeof(text),
                             "Loaded, but %d loop%s didn't fit in memory",
                             skipped_,
                             skipped_ == 1 ? "" : "s");
                else
                    snprintf(text, sizeof(text), "Loaded slot %d", slot_ + 1);
                finish(text);
            }
            break;
        }

        case kImportWaitEmpty:
            if (engine.track(track_).state.load() == TrackState::kEmpty)
            {
                engine.post(Engine::kAdopt, (uint8_t)track_);
                phase_ = kLoadWaitReserve;
                retryAtMs_ = now + 250;
                waitUntilMs_ = now + 4000;
            }
            else if (now > waitUntilMs_)
            {
                finish("The loop wouldn't clear");
            }
            break;

        case kImportStart:
            // In step with the bar clock already (kLoaded does that); it only has to play.
            if (engine.track(track_).state.load() == TrackState::kStopped || now > waitUntilMs_)
            {
                engine.post(Engine::kPlayStop, (uint8_t)track_);
                char text[64];
                snprintf(text, sizeof(text), "Sample loaded into loop %d", track_ + 1);
                finish(text);
            }
            break;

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
            while (settingsIndex_ < kParamCount + kSteps * kLanes)
            {
                if (engine.queueRoom() < 8)
                    return true;
                if (settingsIndex_ < kParamCount)
                {
                    const int p = settingsIndex_;
                    if (!engine.post(
                          Engine::kSetParam, (uint8_t)track_, p, ui_->params[source_][p]))
                        return true;
                    ui_->params[track_][p] = ui_->params[source_][p];
                }
                else
                {
                    const int cell = settingsIndex_ - kParamCount;
                    ui_->setStep(track_,
                                 cell / kLanes,
                                 cell % kLanes,
                                 ui_->steps[source_][cell / kLanes][cell % kLanes]);
                }
                settingsIndex_++;
            }
            if (engine.track(source_).state.load() == TrackState::kPlaying)
                engine.post(Engine::kPlayStop, (uint8_t)track_);
            ui_->track = track_;
            {
                char text[32];
                snprintf(text, sizeof(text), "Copied to loop %d", track_ + 1);
                finish(text);
            }
            break;
    }
    return phase_ != kIdle;
}

} // namespace looper
