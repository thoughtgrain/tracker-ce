// Import: a tracker project's patterns, a sample track each, rendered into the loops.
#pragma once

#include "Ui.h"
#include "import/TrackerRender.h"

class FileSystem;

namespace looper
{
class Project;

// The card as the renderer wants it: read from anywhere in a file.
class ImportFiles final : public ImportCard
{
  public:
    void init(FileSystem* fs) { fs_ = fs; }
    bool exists(const char* path) override;
    bool open(const char* path) override;
    uint32_t size() override { return size_; }
    int32_t readAt(uint32_t at, void* dest, uint32_t bytes) override;
    void close() override;
    bool findNumbered(const char* dir, int number, char* out, int size) override;

  private:
    FileSystem* fs_ = nullptr;
    void* file_ = nullptr;
    uint32_t size_ = 0, at_ = 0;
};

// Pick a project, say which pattern and which of its sample tracks goes to each loop, and
// Import: the looper starts a new project at the tracker project's tempo, renders each track
// to a WAV in /Loopsie/Import and loads it as a loop. Nothing of the tracker project is kept in
// memory afterwards; the loops are ordinary loops.
class ImportPage final : public Page
{
  public:
    static constexpr int kNames = 48, kName = 40;
    static constexpr uint32_t kBlockFrames = 1024;
    static constexpr uint32_t kWorkBytes =
      TrackerRender::kWorkBytes + kNames * kName + kBlockFrames * 4;

    void init(Project* project, FileSystem* fs, uint8_t* work);
    void update(Ui&); // every pass of the main loop: the render and the loads

    const char* title() const override { return "Import"; }
    void enter(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
    bool busy() const { return state_ == kWork; }

  private:
    enum State : uint8_t
    {
        kList,
        kRoute,
        kWork
    };
    void list(Ui&);
    void openProject(Ui&);
    void look(Ui&, int pattern);
    void stepPattern(Ui&, int delta);
    void autoFill();
    void start(Ui&);
    bool startRow(Ui&);
    void finish(Ui&, const char* message);

    Project* project_ = nullptr;
    FileSystem* fs_ = nullptr;
    ImportFiles files_;
    TrackerRender render_;
    char* names_ = nullptr;
    int16_t* block_ = nullptr;
    State state_ = kList;
    int count_ = 0, chosen_ = 0;
    char folder_[TrackerRender::kPath] = {};
    // The routing: for each loop a pattern (1..255) and a track (0 = not imported, 1..8).
    uint8_t pattern_[kTracks] = {}, track_[kTracks] = {};
    int row_ = 0, field_ = 0;
    TrackerRender::PatternInfo info_;
    int infoOf_ = 0;
    bool armed_ = false;
    uint32_t armedMs_ = 0;
    // The work
    int workRow_ = 0, phase_ = 0, loaded_ = 0;
    void* out_ = nullptr;
    uint32_t written_ = 0, skipped_ = 0;
    char wav_[64] = {};
    uint8_t steps_[kTracks] = {};
};
} // namespace looper
