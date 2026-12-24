#include "MachineSettings.h"

#include "Platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace looper
{
namespace
{
constexpr char kFolder[] = "/Loopsie";
constexpr char kFile[] = "/Loopsie/settings.txt";
// A line is "g <setting> <value>", the same as in a project file, and the numbers are the
// Global enum's, which only ever grows. Aligned: the card driver is much faster for it.
alignas(4) char gText[512];
} // namespace

void MachineSettings::load(Ui& ui)
{
    for (int n = 0; n < kMachineGlobalCount; n++)
        saved_[n] = ui.globals[kMachineGlobals[n]];
    if (fs_ == nullptr || !fs_->exists(kFile))
        return;
    auto [ok, file] = fs_->openFile(kFile, FileSystem::kRead);
    if (!ok)
        return;
    const int32_t got = fs_->readFile(gText, sizeof(gText) - 1, file);
    fs_->closeFile(file);
    if (got <= 0)
        return;
    gText[got] = 0;
    for (char* at = gText; *at != 0;)
    {
        if (at[0] == 'g' && at[1] == ' ')
        {
            char* end = at + 1;
            const long id = strtol(end, &end, 10);
            const long value = strtol(end, &end, 10);
            // Only the settings this file is for, and only values they can hold: the file
            // can be edited on a computer.
            if (id >= 0 && id < kGlobalCount && isMachineGlobal((Global)id) &&
                value >= kGlobals[id].min && value <= kGlobals[id].max)
                ui.setGlobal((Global)id, (int)value);
        }
        while (*at != 0 && *at != '\n')
            at++;
        if (*at == '\n')
            at++;
    }
    for (int n = 0; n < kMachineGlobalCount; n++)
        saved_[n] = ui.globals[kMachineGlobals[n]];
}

bool MachineSettings::save(const Ui& ui)
{
    if (fs_ == nullptr)
        return false;
    int n = snprintf(gText, sizeof(gText), "# Loopsie: this Tracker's settings\n");
    for (int g = 0; g < kMachineGlobalCount; g++)
        n += snprintf(gText + n,
                      sizeof(gText) - (size_t)n,
                      "g %d %d\n",
                      (int)kMachineGlobals[g],
                      (int)ui.globals[kMachineGlobals[g]]);
    fs_->mkdir(0, kFolder);
    if (fs_->exists(kFile))
        fs_->remove(kFile);
    auto [ok, file] = fs_->openFile(kFile, FileSystem::kWriteCreateNew);
    if (!ok)
        return false;
    const bool good = fs_->writeFile(gText, (size_t)n, file) == n;
    fs_->closeFile(file);
    return good;
}

void MachineSettings::update(Ui& ui, bool cardFree)
{
    bool differs = false;
    for (int n = 0; n < kMachineGlobalCount; n++)
        differs = differs || saved_[n] != ui.globals[kMachineGlobals[n]];
    if (!differs)
    {
        waiting_ = false;
        failed_ = false;
        return;
    }
    // Restart the wait while a knob is still moving, so a sweep is one write.
    bool moved = !waiting_;
    for (int n = 0; n < kMachineGlobalCount; n++)
    {
        moved = moved || last_[n] != ui.globals[kMachineGlobals[n]];
        last_[n] = ui.globals[kMachineGlobals[n]];
    }
    if (moved)
    {
        waiting_ = true;
        failed_ = false;
        changedMs_ = ui.nowMs;
        return;
    }
    if (failed_ || !cardFree || ui.nowMs - changedMs_ < 2000)
        return;
    if (save(ui))
    {
        for (int n = 0; n < kMachineGlobalCount; n++)
            saved_[n] = ui.globals[kMachineGlobals[n]];
        waiting_ = false;
    }
    else
        failed_ = true;
}
} // namespace looper
