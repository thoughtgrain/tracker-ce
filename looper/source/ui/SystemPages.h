// The two pages that aren't about sound: projects on the card, and the machine itself.
#ifndef LOOPER_SYSTEM_PAGES_H_
#define LOOPER_SYSTEM_PAGES_H_

#include "LoadLog.h"
#include "Project.h"

namespace looper
{
// Thirty-two project slots, drawn as the grid they are.
class FilePage final : public Page
{
  public:
    void init(Project* project) { project_ = project; }
    // A clean project: what the New key does once it has been confirmed.
    static void newProject(Ui&);
    const char* title() const override { return "Projects"; }
    void enter(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool strip(Ui&, int track, int step, bool down) override;
    bool padHelp(Ui&, int row, bool shifted, char what[48], char names[8][12]) override;

    bool button(Ui&, Button, bool down) override;
    bool encoder(Ui&, int delta) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    Project* project_ = nullptr;
    int slot_ = 0;
    int armed_ = 0; // 1 save over, 2 load over unsaved loops, 3 delete
    uint32_t armedMs_ = 0;
    bool confirm(Ui&, int what, const char* ask);
};

// While the SD card is handed to a computer over USB. The looper keeps its hands off the
// card until this page is left with End.
class UsbPage final : public Page
{
  public:
    const char* title() const override { return "USB"; }
    bool key(Ui&, int index, bool down) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;
};

// What the machine is doing, and the way back to the tracker firmware.
class SystemPage final : public Page
{
  public:
    // `buffer` is working room for the card test: 4-byte aligned, kTestBlock bytes.
    static constexpr uint32_t kTestBlock = 16 * 1024;
    void init(const char* version, uint32_t loopBytes, uint8_t* buffer)
    {
        version_ = version;
        loopBytes_ = loopBytes;
        buffer_ = buffer;
    }
    void setPager(Pager* pager) { pager_ = pager; }
    void setLog(LoadLog* log) { log_ = log; }
    const char* title() const override { return "System"; }
    void enter(Ui&) override;
    bool key(Ui&, int index, bool down) override;
    bool encoder(Ui&, int delta) override;
    void draw(Ui&) override;
    void labels(Ui&, char text[8][14], bool lit[8]) override;
    void leds(Ui&, uint8_t level[kTracks][8]) override;

  private:
    static constexpr int kMaxFirmware = 8;
    uint32_t loadMs_ = 0, loadPeak_ = 0;
    const char* version_ = "";
    uint32_t loopBytes_ = 0;
    char firmware_[kMaxFirmware][48];
    int count_ = 0, selected_ = 0;
    bool armed_ = false;
    uint32_t armedMs_ = 0;

    void testCard(Ui&);
    Pager* pager_ = nullptr;
    LoadLog* log_ = nullptr;
    Ui::Ram ram_;
    uint32_t ramMs_ = 0;
    bool ramKnown_ = false;
    uint8_t* buffer_ = nullptr;
    uint32_t writeKbs_ = 0, readKbs_ = 0; // 0 until the test has run
    bool testFailed_ = false;
};

} // namespace looper

#endif
