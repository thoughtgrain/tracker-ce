// The sample browser: the card's folders, and a WAV from any of them into a loop.
//
// It's the Tracker's Sample Loader in the looper's terms. The list is what the encoder turns;
// Left and Right go up and down the folder tree; a file can be heard before it's loaded, and
// loading it replaces one loop while the others keep playing.
#ifndef LOOPER_BROWSER_PAGE_H_
#define LOOPER_BROWSER_PAGE_H_

#include "Project.h"
#include "SampleFile.h"
#include "Ui.h"

namespace looper
{
class BrowserPage final : public Page
{
  public:
    static constexpr int kMaxEntries = 240;
    static constexpr int kNameBytes = 59;
    static constexpr uint32_t kSliceFrames = 1024;
    static constexpr uint32_t kMemoryBytes = kMaxEntries * 64 + kSliceFrames * 4;

    // `memory` is kMemoryBytes, 4-byte aligned, and stays valid: the list and the slice of
    // audio a preview moves at a time.
    void init(Project* project, SampleFile* sample, uint8_t* memory);
    // Main loop, every pass: keeps a preview fed, and reads the file under the cursor once
    // the cursor has rested on it.
    void update(Ui&);

    const char* title() const override { return "Samples"; }
    void enter(Ui&) override;
    void leave(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    bool values(Ui&, char value[8][14]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    struct Entry
    {
        char name[kNameBytes];
        uint8_t folder;
        uint32_t bytes;
    };
    static_assert(sizeof(Entry) == 64, "the list is sized by this");

    void list(Ui&, const char* select);
    void move(Ui&, int delta);
    void open(Ui&);   // into a folder, or the file into the loop
    void parent(Ui&); // up one folder
    bool fullPath(char* out, int size, const char* name) const;
    const Entry* current() const { return count_ > 0 ? &entries_[order_[cursor_]] : nullptr; }
    void inspect(Ui&);
    void startPreview(Ui&);
    void stopPreview(Ui&);

    Project* project_ = nullptr;
    SampleFile* sample_ = nullptr;
    Entry* entries_ = nullptr;
    int16_t* slice_ = nullptr;
    uint8_t order_[kMaxEntries];
    int count_ = 0, cursor_ = 0, top_ = 0;
    int skipped_ = 0; // names too long to keep, or entries past the list's end
    char path_[200] = "";
    bool listed_ = false;

    // What's known about the file under the cursor: 0 not looked at, 1 a WAV, 2 not one.
    uint8_t known_ = 0;
    SampleFile::Info info_;
    uint32_t restedMs_ = 0;
    bool previewing_ = false;
    bool autoPreview_ = false;
    bool wholeBars_ = true;
    bool armed_ = false; // asked once to replace a loop
    uint32_t armedMs_ = 0;
};

} // namespace looper

#endif
