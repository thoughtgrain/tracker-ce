// The headless runner's script: one command per line (or several separated by ';'), timed in
// simulated milliseconds, so a run is the same every time.
//
//   wait 3000              let 3 s of simulated time pass
//   press play             down, 50 ms, up
//   hold shift             down until a release
//   release shift
//   turn -3                the encoder, in detents
//   screenshot boot.png    the screen as it is now (PNG; needs the renderer)
//   dumplist boot.dl       the display list on screen, one word per line
//   record 4000 take.wav   4 s of the audio output
//   input 220 0.5        a 220 Hz tone on the line input at half scale (input 0: silence)
//   card out | card in     pull the SD card or put it back
//   echo some text         print to stdout
//   # comment
//
// Relative file names land in --out.
#ifndef HOST_SCRIPT_H_
#define HOST_SCRIPT_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class Script
{
  public:
    // False (and a message on stderr) if the file can't be read or has an unknown command.
    bool load(const std::string& path, const std::string& outDir);
    // Runs every command that's due at `nowMs`. Returns false once the script is finished.
    bool step(uint64_t nowMs);
    bool failed() const { return failed_; }

    // Set by the renderer: write the current screen to a PNG.
    static std::function<bool(const std::string& path)> screenshot;

  private:
    struct Command
    {
        std::string verb;
        std::string arg;
        std::string arg2;
        int line = 0;
    };
    std::vector<Command> commands_;
    size_t next_ = 0;
    uint64_t resumeAtMs_ = 0;
    int pendingRelease_ = -1; // button or pad to let go of after a press
    bool pendingIsPad_ = false;
    std::string recordPath_;
    std::string outDir_;
    bool failed_ = false;

    std::string outPath(const std::string& name) const;
    bool run(const Command& c, uint64_t nowMs); // false = stop (failure)
};

#endif
