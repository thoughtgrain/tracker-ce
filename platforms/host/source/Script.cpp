#include "Script.h"
#include "Ft812Model.h"
#include "HostAudio.h"
#include "HostDisk.h"
#include "HostInput.h"
#include "HostPlatform.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

std::function<bool(const std::string& path)> Script::screenshot;

namespace
{
constexpr uint64_t kPressMs = 50;

std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos)
        return "";
    const size_t b = s.find_last_not_of(" \t\r");
    return s.substr(a, b - a + 1);
}

bool knownVerb(const std::string& v)
{
    static const char* kVerbs[] = { "wait",     "press",  "hold", "release", "turn", "screenshot",
                                    "dumplist", "record", "card", "echo",    "input" };
    for (const char* k : kVerbs)
        if (v == k)
            return true;
    return false;
}
} // namespace

bool Script::load(const std::string& path, const std::string& outDir)
{
    outDir_ = outDir;
    std::ifstream in(path);
    if (!in)
    {
        fprintf(stderr, "tracker-sim: can't read script %s\n", path.c_str());
        return false;
    }
    std::string line;
    int number = 0;
    while (std::getline(in, line))
    {
        number++;
        const size_t hash = line.find('#');
        if (hash != std::string::npos)
            line = line.substr(0, hash);
        std::stringstream parts(line);
        std::string part;
        while (std::getline(parts, part, ';'))
        {
            part = trim(part);
            if (part.empty())
                continue;
            Command c;
            c.line = number;
            std::stringstream words(part);
            words >> c.verb;
            if (c.verb == "echo")
            {
                c.arg = trim(part.substr(4));
            }
            else
            {
                words >> c.arg >> c.arg2;
            }
            if (!knownVerb(c.verb))
            {
                fprintf(stderr, "%s:%d: unknown command '%s'\n", path.c_str(), number, c.verb.c_str());
                return false;
            }
            commands_.push_back(c);
        }
    }
    return true;
}

std::string Script::outPath(const std::string& name) const
{
    if (name.empty() || name[0] == '/' || outDir_.empty())
        return name;
    return outDir_ + "/" + name;
}

bool Script::step(uint64_t nowMs)
{
    if (nowMs < resumeAtMs_)
        return true;

    if (pendingRelease_ >= 0)
    {
        if (pendingIsPad_)
            hostPlatform().pads().release(pendingRelease_);
        else
            hostPlatform().buttons().release(pendingRelease_);
        pendingRelease_ = -1;
    }
    if (!recordPath_.empty())
    {
        if (!hostAudio::stopRecording(recordPath_))
        {
            fprintf(stderr, "tracker-sim: can't write %s\n", recordPath_.c_str());
            failed_ = true;
            return false;
        }
        printf("[%7llu ms] recorded %s\n", (unsigned long long)nowMs, recordPath_.c_str());
        recordPath_.clear();
    }

    while (next_ < commands_.size() && nowMs >= resumeAtMs_)
    {
        const Command& c = commands_[next_++];
        if (!run(c, nowMs))
        {
            failed_ = true;
            return false;
        }
        if (resumeAtMs_ > nowMs)
            return true;
    }
    return next_ < commands_.size() || nowMs < resumeAtMs_;
}

bool Script::run(const Command& c, uint64_t nowMs)
{
    auto control = [&](hostInput::Control& out) {
        out = hostInput::find(c.arg);
        if (out.kind == hostInput::Control::kButton || out.kind == hostInput::Control::kPad)
            return true;
        fprintf(stderr, "script line %d: no button or pad called '%s'\n", c.line, c.arg.c_str());
        return false;
    };
    hostInput::Control ctl;

    if (c.verb == "wait")
    {
        resumeAtMs_ = nowMs + strtoull(c.arg.c_str(), nullptr, 10);
    }
    else if (c.verb == "press" || c.verb == "hold" || c.verb == "release")
    {
        if (!control(ctl))
            return false;
        HostSwitchGroup& group =
          ctl.kind == hostInput::Control::kPad ? hostPlatform().pads() : hostPlatform().buttons();
        if (c.verb == "release")
        {
            group.release(ctl.index);
        }
        else
        {
            group.press(ctl.index);
            if (c.verb == "press")
            {
                pendingRelease_ = ctl.index;
                pendingIsPad_ = ctl.kind == hostInput::Control::kPad;
                resumeAtMs_ = nowMs + kPressMs;
            }
        }
    }
    else if (c.verb == "turn")
    {
        hostPlatform().turnEncoder((int16_t)strtol(c.arg.c_str(), nullptr, 10));
    }
    else if (c.verb == "screenshot")
    {
        if (!screenshot)
        {
            fprintf(stderr, "script line %d: this build has no renderer for screenshots\n", c.line);
            return false;
        }
        const std::string path = outPath(c.arg);
        if (!screenshot(path))
        {
            fprintf(stderr, "tracker-sim: can't write %s\n", path.c_str());
            return false;
        }
        printf("[%7llu ms] screenshot %s\n", (unsigned long long)nowMs, path.c_str());
    }
    else if (c.verb == "dumplist")
    {
        const std::string path = outPath(c.arg);
        FILE* f = fopen(path.c_str(), "w");
        if (f == nullptr)
        {
            fprintf(stderr, "tracker-sim: can't write %s\n", path.c_str());
            return false;
        }
        const uint32_t* list = ft812().frontList();
        for (uint32_t i = 0; i < Ft812Model::kDlWords; i++)
        {
            fprintf(f, "%08X\n", list[i]);
            if (list[i] == 0) // DISPLAY ends the list
                break;
        }
        fclose(f);
        printf("[%7llu ms] display list %s\n", (unsigned long long)nowMs, path.c_str());
    }
    else if (c.verb == "record")
    {
        hostAudio::startRecording();
        recordPath_ = outPath(c.arg2);
        resumeAtMs_ = nowMs + strtoull(c.arg.c_str(), nullptr, 10);
    }
    else if (c.verb == "input")
    {
        const float level = c.arg2.empty() ? 0.5f : strtof(c.arg2.c_str(), nullptr);
        if (c.arg == "beat" || c.arg == "pluck")
            hostAudio::setInputPattern(c.arg.c_str(), level);
        else
            hostAudio::setInputTone(strtof(c.arg.c_str(), nullptr), level);
    }
    else if (c.verb == "card")
    {
        hostDisk::setInserted(c.arg != "out");
    }
    else if (c.verb == "echo")
    {
        printf("[%7llu ms] %s\n", (unsigned long long)nowMs, c.arg.c_str());
    }
    fflush(stdout);
    return true;
}
