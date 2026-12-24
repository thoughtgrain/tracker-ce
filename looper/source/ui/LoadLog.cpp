#include "LoadLog.h"

#include "Platform.h"
#include "engine/Pager.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr char kColumns[] =
  "ms,load_us,peak_us,over,blocks,free_frames,heap,ram_gap,ram_untouched,screen_words,"
  "drop_cmd,drop_frame,card_ms,card_gaps,card_errors,mod_type,grain_ceiling,ring_bands,lean,marks,"
  "page";
constexpr char kTrackColumns[] =
  ",t%d_state,t%d_chain,t%d_frames,t%d_grain,t%d_mod,t%d_space,t%d_punch,t%d_away";

// One letter for what a track is doing.
char stateLetter(const TrackView& view)
{
    if (view.live.load())
        return 'V';
    switch (view.state.load())
    {
        case TrackState::kEmpty: return 'E';
        case TrackState::kCountIn: return 'C';
        case TrackState::kRecording: return 'R';
        case TrackState::kPlaying: return view.muted.load() ? 'M' : 'P';
        case TrackState::kOverdubbing: return 'O';
        case TrackState::kStopped: return 'S';
        case TrackState::kLoading: return 'L';
    }
    return '?';
}
} // namespace

bool LoadLog::start(Ui& ui)
{
    FileSystem* fs = ui.platform->getFileSystem();
    if (!fs->isSdCardInserted())
    {
        ui.say("No SD card to log to");
        return false;
    }
    fs->mkdir(0, "/Loopsie");
    fs->mkdir(0, "/Loopsie/Logs");
    // The first number not on the card: a log never writes over an older one.
    int number = 1;
    for (; number < 1000; number++)
    {
        snprintf(name_, sizeof(name_), "/Loopsie/Logs/log%03d.csv", number);
        if (!fs->exists(name_))
            break;
    }
    if (number == 1000)
    {
        ui.say("/Loopsie/Logs is full: delete some logs");
        return false;
    }

    const uint32_t blockUs = (uint32_t)((float)kBlock * 1000000.0f / kSampleRate);
    Ui::Ram ram;
    const bool known = ui.ram != nullptr && ui.ram(ram);
    int n = snprintf(
      buffer_,
      sizeof(buffer_),
      "# %s load log\n"
      "# block_us=%u sample_rate=%u loop_memory_frames=%u ram_total=%u ram_known=%d\n"
      "# One row a second. load_us is the average time an audio block took and peak_us the\n"
      "# longest in that second, both against block_us. over counts blocks that took longer\n"
      "# than block_us; blocks is how many ran (about %u when none were missed).\n"
      "# heap, ram_gap (between the heap and the stack right now) and ram_untouched (never\n"
      "# written by either since start-up) are bytes of the processor's own RAM.\n"
      "# state: - off (Loops setting), E empty, V live, C count-in, R recording, P playing, M "
      "muted, O overdubbing,\n"
      "# S stopped, L loading. chain: T tape, G grain, F filter, C color, E echo, M motion,\n"
      "# a dash where the device is at rest. punch is the Perform effects held, as bits.\n"
      "# away is 16,384-frame pieces of the loop that are on the card, not in memory.\n"
      "%s",
      version_,
      (unsigned)blockUs,
      (unsigned)kSampleRate,
      (unsigned)loopFrames_,
      known ? (unsigned)ram.total : 0u,
      known ? 1 : 0,
      (unsigned)(1000000u / blockUs),
      kColumns);
    for (int t = 1; t <= kTracks; t++)
        n +=
          snprintf(buffer_ + n, sizeof(buffer_) - (size_t)n, kTrackColumns, t, t, t, t, t, t, t, t);
    n += snprintf(buffer_ + n, sizeof(buffer_) - (size_t)n, "\n");
    used_ = (uint32_t)n;

    auto [ok, file] = fs->openFile(name_, FileSystem::kWriteCreateNew);
    if (!ok)
    {
        ui.say("Can't write the log to the card");
        return false;
    }
    const bool written = fs->writeFile(buffer_, used_, file) == (int32_t)used_;
    fs->closeFile(file);
    used_ = 0;
    if (!written)
    {
        ui.say("Can't write the log to the card");
        return false;
    }

    on_ = true;
    rows_ = waiting_ = marks_ = cardMs_ = 0;
    startMs_ = ui.nowMs;
    nextMs_ = ui.nowMs + 1000;
    lastOver_ = ui.audioOver.load(std::memory_order_relaxed);
    lastBlocks_ = ui.audioBlocks.load(std::memory_order_relaxed);
    ui.audioLogPeakUs.store(0, std::memory_order_relaxed);
    char text[48];
    snprintf(text, sizeof(text), "Logging to %s", name_ + 1);
    ui.say(text);
    return true;
}

void LoadLog::stop(Ui& ui)
{
    if (!on_)
        return;
    const bool ok = write(ui);
    on_ = false;
    char text[56];
    if (ok)
        snprintf(text, sizeof(text), "%s: %u seconds logged", name(), (unsigned)rows_);
    else
        snprintf(text, sizeof(text), "The log stopped: the card didn't take it");
    ui.say(text);
}

// Appends what's waiting. Opened and closed every time, so a log survives the power going
// off or the firmware stopping, which is when it's wanted most.
bool LoadLog::write(Ui& ui)
{
    if (used_ == 0)
        return true;
    FileSystem* fs = ui.platform->getFileSystem();
    Timer* timer = ui.platform->getTimer();
    const uint32_t before = timer->millis();
    bool ok = false;
    if (fs->isSdCardInserted())
    {
        auto [opened, file] = fs->openFile(name_, FileSystem::kWriteAppend);
        if (opened)
        {
            ok = fs->writeFile(buffer_, used_, file) == (int32_t)used_;
            fs->closeFile(file);
        }
    }
    cardMs_ = timer->millis() - before;
    used_ = 0;
    waiting_ = 0;
    return ok;
}

void LoadLog::update(Ui& ui, const Pager* pager, const char* page)
{
    if (!on_ || (int32_t)(ui.nowMs - nextMs_) < 0)
        return;
    nextMs_ += 1000;
    if ((int32_t)(ui.nowMs - nextMs_) > 0) // the main loop was held up for more than a second
        nextMs_ = ui.nowMs + 1000;
    row(ui, pager, page);
    if (waiting_ >= kRowsPerWrite || used_ + 512 > sizeof(buffer_))
    {
        if (!write(ui))
        {
            on_ = false;
            ui.say("The log stopped: the card didn't take it");
        }
    }
}

void LoadLog::row(Ui& ui, const Pager* pager, const char* page)
{
    const EngineView& view = ui.engine->view();
    const uint32_t over = ui.audioOver.load(std::memory_order_relaxed);
    const uint32_t blocks = ui.audioBlocks.load(std::memory_order_relaxed);
    Ui::Ram ram;
    if (ui.ram == nullptr || !ui.ram(ram))
        ram = Ui::Ram{};
    uint32_t gaps = 0;
    for (int t = 0; t < kTracks; t++)
        gaps += ui.engine->track(t).underruns.load();

    char* out = buffer_ + used_;
    const size_t room = sizeof(buffer_) - used_;
    int n = snprintf(out,
                     room,
                     "%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%d,%d,%d,%d,%u,%s",
                     (unsigned)(ui.nowMs - startMs_),
                     (unsigned)ui.audioUs.load(std::memory_order_relaxed),
                     (unsigned)ui.audioLogPeakUs.exchange(0, std::memory_order_relaxed),
                     (unsigned)(over - lastOver_),
                     (unsigned)(blocks - lastBlocks_),
                     (unsigned)view.freeFrames.load(),
                     (unsigned)ram.heap,
                     (unsigned)ram.gap,
                     (unsigned)ram.untouched,
                     (unsigned)ui.gfx->lastWords(),
                     (unsigned)view.dropped.load(),
                     (unsigned)ui.gfx->overflows(),
                     (unsigned)cardMs_,
                     (unsigned)gaps,
                     (unsigned)(pager != nullptr ? pager->failures() : 0),
                     (int)ui.globals[kModType],
                     ui.engine->grainCeiling(),
                     ui.engine->ringBands(),
                     ui.engine->lean(),
                     (unsigned)marks_,
                     page);
    lastOver_ = over;
    lastBlocks_ = blocks;
    for (int t = 0; t < kTracks && n < (int)room; t++)
    {
        const TrackView& track = ui.engine->track(t);
        const uint8_t* p = ui.params[t];
        bool active[6];
        chainActivity(p, active);
        active[5] = ui.modLinks(t) != 0;
        char chain[7] = "TGFCEM";
        for (int d = 0; d < 6; d++)
            if (!active[d])
                chain[d] = '-';
        n += snprintf(out + n,
                      room - (size_t)n,
                      ",%c,%s,%u,%u,%u,%u,%x,%u",
                      t < ui.trackCount() ? stateLetter(track) : '-',
                      chain,
                      (unsigned)track.length.load(),
                      (unsigned)p[kGrainMix],
                      (unsigned)p[kModSend],
                      (unsigned)p[kSpaceSend],
                      (unsigned)track.punch.load(),
                      (unsigned)(pager != nullptr ? pager->away(t) : 0));
    }
    if (n + 1 >= (int)room) // can't happen with 512 bytes kept free, but never write a torn row
        return;
    out[n++] = '\n';
    used_ += (uint32_t)n;
    rows_++;
    waiting_++;
}

} // namespace looper
