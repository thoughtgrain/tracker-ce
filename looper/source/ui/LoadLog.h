// A log of what the looper was doing and what it cost, written to the card while it's on.
//
// The System page's numbers are a glance. This is the record: once a second, the audio load,
// the memory, and what every loop was using at that moment, so a reading can be traced back to
// what caused it. It's a plain CSV in /Loopsie/Logs, made to be read by whoever is tuning the
// firmware, on a computer, afterwards.
#ifndef LOOPER_LOAD_LOG_H_
#define LOOPER_LOAD_LOG_H_

#include "Ui.h"

namespace looper
{
class Pager;

class LoadLog
{
  public:
    void init(const char* version, uint32_t loopFrames)
    {
        version_ = version;
        loopFrames_ = loopFrames;
    }
    bool on() const { return on_; }
    const char* name() const { return name_ + kFolderLength; } // "log003.csv"
    uint32_t rows() const { return rows_; }

    bool start(Ui&);
    void stop(Ui&);
    // A line in the log for "something happened here": a click, a dropout, a thing to look at.
    void mark() { marks_++; }
    // Main loop, every pass. `page` is the title of the page on screen.
    void update(Ui&, const Pager* pager, const char* page);

  private:
    static constexpr int kFolderLength = 13; // "/Loopsie/Logs/"
    // Rows wait here and go to the card ten at a time: one short write every ten seconds, so
    // the log itself stays out of the measurements. `cardMs` in each row says what the last
    // write cost, for when a long loop is streaming from the same card.
    static constexpr uint32_t kRowsPerWrite = 10;
    alignas(4) char buffer_[4096];
    uint32_t used_ = 0;

    bool write(Ui&);
    void row(Ui&, const Pager* pager, const char* page);

    const char* version_ = "";
    uint32_t loopFrames_ = 0;
    char name_[32] = "";
    bool on_ = false;
    uint32_t startMs_ = 0, nextMs_ = 0;
    uint32_t rows_ = 0, waiting_ = 0;
    uint32_t marks_ = 0, lastOver_ = 0, lastBlocks_ = 0, cardMs_ = 0;
};

} // namespace looper

#endif
