// tracker-sim: the Tracker+ / Tracker Mini firmware running on a computer.
//
// The boot order is platforms/imx/source/PlatformTrackerIMX.cpp main(): get the Tracker, bring
// up the hardware (display first, so the start screen shows), init the platform (card, config),
// init the Tracker, then loop. The audio "interrupt" comes from hostRuntime: in simulated time
// for the headless runner, from the audio device for the window.
#include "Ft812Model.h"
#include "Ft812Renderer.h"
#include "HostAudio.h"
#include "HostDisk.h"
#include "HostPlatform.h"
#include "HostRuntime.h"
#include "Script.h"
#include "TimeControl.h"
#include "Tracker.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#ifdef HOST_WINDOW
int runWindow(Tracker* tracker, double seconds, Script* script); // Window.cpp
#endif

namespace
{
// How far simulated time moves per main-loop pass in headless mode. The device's loop takes
// anywhere from tens of microseconds to milliseconds; this keeps the loop busy enough for the
// UI's own timing (holds, refreshes) without spinning through millions of empty passes.
constexpr uint64_t kLoopStepUs = 100;

void usage()
{
    printf("usage:\n"
           "  tracker-sim --card <image> [--scratch] [--headless] [--script <file>] [--out <dir>] "
           "[--seconds <n>]\n"
           "  tracker-sim --make-card <image> --from <folder> [--size <MB>]\n"
           "  tracker-sim --extract-card <image> --to <folder>\n"
           "\n"
           "  --card       a FAT image to use as the SD card (make one with --make-card)\n"
           "  --scratch    keep the firmware's writes in memory; the image file isn't changed\n"
           "  --card-speed <read>[,<write>[,<us>[,<stall>]]]  headless: how fast the card is, in "
           "KB/s, with an\n"
           "               optional cost per command in microseconds and a pause in ms after every "
           "2 MB written\n"
           "               (default: instant)\n"
           "  --headless   no window: simulated time, deterministic, driven by --script\n"
           "  --script     commands to run (see platforms/host/README.md)\n"
           "  --out        where the script's screenshots and recordings go (default: .)\n"
           "  --seconds    how long to run: headless without a script (default 5), or the window "
           "(default: until closed)\n");
}

int runHeadless(Tracker* tracker, Script* script, double seconds)
{
    const uint64_t endUs = (uint64_t)(seconds * 1e6);
    uint64_t passes = 0;
    for (;;)
    {
        passes++;
        hostPlatform().update();
        tracker->update();
        hostRuntime::advance(kLoopStepUs);

        if (hostPlatform().powerOffRequested())
        {
            printf("tracker-sim: the firmware powered off\n");
            break;
        }
        if (hostPlatform().resetRequested())
        {
            printf("tracker-sim: the firmware asked for a reset; stopping\n");
            break;
        }
        const uint64_t now = hostRuntime::micros();
        if (script != nullptr)
        {
            if (!script->step(now / 1000))
                break;
        }
        else if (now >= endUs)
        {
            break;
        }
    }
    printf("tracker-sim: stopped at %.3f s simulated: %llu main-loop passes, %llu audio blocks, "
           "%u display frames%s\n",
           hostRuntime::micros() / 1e6, (unsigned long long)passes,
           (unsigned long long)hostRuntime::blocksRendered(), ft812().frames(),
           hostRuntime::disableDepth() > 0 ? " (interrupts left disabled!)" : "");
    return script != nullptr && script->failed() ? 1 : 0;
}
} // namespace

int main(int argc, char** argv)
{
    std::string card, makeCard, extractCard, from, to, scriptPath, outDir = ".";
    uint32_t sizeMb = 1024;
    double seconds = -1.0; // headless default 5 s; the window runs until closed
    bool headless = false;
    bool scratch = false;
#ifndef HOST_WINDOW
    headless = true;
#endif

    for (int i = 1; i < argc; i++)
    {
        const std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc)
            {
                fprintf(stderr, "tracker-sim: %s needs a value\n", a.c_str());
                exit(2);
            }
            return argv[++i];
        };
        if (a == "--card")
            card = value();
        else if (a == "--make-card")
            makeCard = value();
        else if (a == "--extract-card")
            extractCard = value();
        else if (a == "--from")
            from = value();
        else if (a == "--to")
            to = value();
        else if (a == "--size")
            sizeMb = (uint32_t)strtoul(value().c_str(), nullptr, 10);
        else if (a == "--script")
            scriptPath = value();
        else if (a == "--out")
            outDir = value();
        else if (a == "--seconds")
            seconds = strtod(value().c_str(), nullptr);
        else if (a == "--headless")
            headless = true;
        else if (a == "--scratch")
            scratch = true;
        else if (a == "--card-speed")
        {
            // read[,write[,command-us[,stall-ms]]]
            unsigned read = 0, write = 0, command = 0, stall = 0;
            const int n = sscanf(value().c_str(), "%u,%u,%u,%u", &read, &write, &command, &stall);
            if (n < 1 || read == 0)
            {
                fprintf(stderr,
                        "tracker-sim: --card-speed wants <read KB/s>[,<write KB/s>[,<us per "
                        "command>[,<stall ms>]]]\n");
                return 2;
            }
            hostDisk::setSpeed(read, n >= 2 ? write : read, command, stall);
        }
        else if (a == "--help" || a == "-h")
        {
            usage();
            return 0;
        }
        else
        {
            fprintf(stderr, "tracker-sim: unknown option %s\n", a.c_str());
            usage();
            return 2;
        }
    }

    if (!makeCard.empty())
        return hostDisk::makeImage(makeCard, sizeMb, from) ? 0 : 1;
    if (!extractCard.empty())
        return hostDisk::extractImage(extractCard, to) ? 0 : 1;

    if (card.empty())
    {
        fprintf(stderr, "tracker-sim: no --card given; booting with the card slot empty\n");
    }
    else if (!hostDisk::open(card, scratch))
    {
        fprintf(stderr, "tracker-sim: can't open card image %s\n", card.c_str());
        return 1;
    }

    Script script;
    if (!scriptPath.empty())
    {
        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        if (!script.load(scriptPath, outDir))
            return 2;
    }

#ifndef HOST_WINDOW
    if (!headless)
    {
        fprintf(stderr, "tracker-sim: built without a window (WINDOW=0); running headless\n");
        headless = true;
    }
#endif

    hostRuntime::init(headless ? hostRuntime::Mode::kSimulated : hostRuntime::Mode::kRealTime);
    timeControl.init();

    ft812Renderer::install(ft812());

    Tracker* tracker = Tracker::getInstance();
    hostAudio::init(tracker);
    hostRuntime::setAudioBlock(hostAudio::renderBlock);

    hostPlatform().initHardware(tracker->getStartDisplayFunc());
    hostPlatform().init();
    tracker->init(&hostPlatform());

    if (headless)
        return runHeadless(tracker, scriptPath.empty() ? nullptr : &script, seconds < 0 ? 5.0 : seconds);
#ifdef HOST_WINDOW
    return runWindow(tracker, seconds < 0 ? 0.0 : seconds, scriptPath.empty() ? nullptr : &script);
#else
    return 0;
#endif
}
