// Projects on the SD card, and anything else that moves a whole loop around.
//
// A project is a folder, /Loopsie/NN/, with one stereo 16-bit WAV per track that has a loop
// and a small text file for the settings. The WAVs are ordinary files: they open in a DAW
// and load as samples in the tracker firmware.
//
// Nothing here blocks. Saving and loading a few minutes of audio takes seconds on this card
// interface, so every job is cut into slices and update() does one slice per main-loop pass
// while the loops keep playing. The panel is locked while a job runs (App does that): the
// engine only promises a loop's memory stays put while nobody records or undoes on it.
#ifndef LOOPER_PROJECT_H_
#define LOOPER_PROJECT_H_

#include "SampleFile.h"
#include "Ui.h"
#include "engine/Pager.h"

class FileSystem;

namespace looper
{
class Project
{
  public:
    static constexpr int kSlots = 32;

    static constexpr int kTextBytes = 16 * 1024;
    // `text`: kTextBytes of working room for a project's settings file, 4-byte aligned.
    void init(Ui* ui, FileSystem* fs, Pager* pager, SampleFile* sample, char* text);

    // Each starts a job and returns false, with a hint on screen, if it can't.
    bool save(int slot);
    bool load(int slot);
    bool copyTrack(int from); // into the next empty track
    // A WAV from anywhere on the card becomes the loop on `track`, replacing what's there.
    // With `wholeBars` and other loops running, it's cut or padded with silence to the
    // nearest whole number of bars; without, it keeps its own length and runs free.
    // `bar` is the bar the file was made to, in frames, when the caller knows it (a pattern
    // rendered from a tracker project does); 0 leaves it to the engine to work out.
    bool importSample(const char* path, int track, bool wholeBars, uint32_t bar = 0);
    // How long a sample of `frames` would come out as a loop on `track`, by the same rules.
    uint32_t importLength(uint32_t frames, int track, bool wholeBars) const;
    // Immediate.
    bool remove(int slot);

    // Main loop, every pass. True while a job is running.
    bool update();
    bool busy() const { return phase_ != kIdle; }
    const char* status() const { return status_; }
    int percent() const;

    bool cardPresent() const;
    // Which slots hold a project; rescan() reads the card (call on entering the File page).
    void rescan();
    bool used(int slot) const { return (used_ >> slot) & 1u; }
    int current() const { return current_; } // the slot last saved or loaded, or -1
    // What the project in a slot is called ("" if it has no name), as of the last rescan().
    const char* name(int slot) const { return names_[slot]; }

  private:
    enum Phase : uint8_t
    {
        kIdle,
        kSaveTrack,
        kSaveData,
        kLoadWaitEmpty,
        kLoadSettings,
        kLoadTrack,
        kLoadWaitReserve,
        kLoadData,
        kLoadFinish,
        kLoadWaitStopped,
        kLoadStart,
        kCopyWaitReserve,
        kCopyData,
        kCopySettings,
        kImportWaitEmpty,
        kImportStart,
    };

    void path(char* out, int size, int slot, const char* file) const;
    bool tracksQuiet() const;
    void finish(const char* message);
    bool writeSettings(int slot);
    bool readSettings(int slot);
    bool openWav(int slot, int track, uint32_t& frames);
    void nextSaveTrack();
    void nextLoadTrack();
    void closeSource();
    // A track of a load couldn't be filled: the next one, or for a sample, the end.
    void skipTrack(const char* why);

    Ui* ui_ = nullptr;
    FileSystem* fs_ = nullptr;
    Pager* pager_ = nullptr;
    SampleFile* sample_ = nullptr;
    bool importing_ = false;
    uint16_t pending_ = kNoChunk; // a filled chunk the engine's queue had no room for yet
    Phase phase_ = kIdle;
    char status_[32] = "";
    uint32_t used_ = 0;
    char names_[kSlots][Ui::kProjectName + 1] = {};
    int current_ = -1;

    int slot_ = 0;
    int track_ = 0, source_ = 0;
    uint32_t cursor_ = 0, total_ = 0;
    uint32_t doneFrames_ = 0, allFrames_ = 0; // for the progress bar
    uint32_t waitUntilMs_ = 0, retryAtMs_ = 0;
    void* file_ = nullptr;
    int settingsIndex_ = 0;
    uint32_t loadedBar_ = 0;
    uint8_t loadedParams_[kTracks][kParamCount];
    int8_t loadedMods_[kTracks][kModSlots][kParamCount];
    uint16_t loadedSteps_[kTracks][kSteps][kLanes];
    uint16_t loadedBank_[kTracks][kPatterns][kSteps][kLanes];
    uint8_t loadedPattern_[kTracks];
    int16_t loadedGlobals_[kGlobalCount];
    bool loadedTrack_[kTracks] = {};
    int skipped_ = 0;

    // One slice of audio: 2,048 frames. 4-byte aligned, which the card driver needs to
    // write more than a sector at a time.
    static constexpr uint32_t kSliceFrames = 2048;
    alignas(4) int16_t io_[kSliceFrames * 2];
    // The settings file, whole. Eight full scenes come to about 9 KB.
    char* text_ = nullptr; // kTextBytes of the loop memory: only the main loop uses it
};

} // namespace looper

#endif
