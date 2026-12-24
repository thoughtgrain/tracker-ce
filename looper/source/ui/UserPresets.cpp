#include "UserPresets.h"

#include "Platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace looper
{
namespace
{
constexpr char kFolder[] = "/Loopsie";
constexpr char kFile[] = "/Loopsie/presets.txt";
// One preset at most is 11 lines of under 16 letters; the whole file is written a preset at
// a time through this, so it never needs to be in memory at once. Aligned: the card driver
// is much faster for it.
alignas(4) char gText[512];
} // namespace

void UserPresets::load()
{
    memset(slot_, 0, sizeof(slot_));
    if (fs_ == nullptr || !fs_->exists(kFile))
        return;
    auto [ok, file] = fs_->openFile(kFile, FileSystem::kRead);
    if (!ok)
        return;
    // Read in pieces, a line at a time carried over the joins.
    char line[48];
    int length = 0;
    for (;;)
    {
        const int32_t got = fs_->readFile(gText, sizeof(gText), file);
        if (got <= 0)
            break;
        for (int32_t i = 0; i < got; i++)
        {
            const char c = gText[i];
            if (c != '\n')
            {
                if (length < (int)sizeof(line) - 1 && c != '\r')
                    line[length++] = c;
                continue;
            }
            line[length] = 0;
            length = 0;
            char* at = line + 1;
            const long kind = strtol(at, &at, 10);
            const long slot = strtol(at, &at, 10);
            if (kind <= kFxOff || kind >= kFxKindCount || slot < 0 || slot >= kSlots)
                continue;
            UserPreset& preset = slot_[kind][slot];
            if (line[0] == 'u')
            {
                while (*at == ' ')
                    at++;
                snprintf(preset.name, sizeof(preset.name), "%s", at);
                preset.used = 1;
                preset.count = 0;
            }
            else if (line[0] == 'v' && preset.used && preset.count < UserPreset::kKnobs)
            {
                const long param = strtol(at, &at, 10);
                const long value = strtol(at, &at, 10);
                if (param >= 0 && param < kParamCount && value >= 0 && value <= kParams[param].max)
                {
                    preset.param[preset.count] = (uint8_t)param;
                    preset.value[preset.count] = (uint8_t)value;
                    preset.count++;
                }
            }
        }
        if (got < (int32_t)sizeof(gText))
            break;
    }
    fs_->closeFile(file);
}

bool UserPresets::save()
{
    if (fs_ == nullptr)
        return false;
    fs_->mkdir(0, kFolder);
    if (fs_->exists(kFile))
        fs_->remove(kFile);
    auto [ok, file] = fs_->openFile(kFile, FileSystem::kWriteCreateNew);
    if (!ok)
        return false;
    bool good = true;
    for (int kind = kFxOff + 1; kind < kFxKindCount && good; kind++)
    {
        for (int slot = 0; slot < kSlots && good; slot++)
        {
            const UserPreset& preset = slot_[kind][slot];
            if (!preset.used)
                continue;
            int n = 0;
            n += snprintf(
              gText + n, sizeof(gText) - (size_t)n, "u %d %d %s\n", kind, slot, preset.name);
            for (int k = 0; k < preset.count; k++)
                n += snprintf(gText + n,
                              sizeof(gText) - (size_t)n,
                              "v %d %d %d %d\n",
                              kind,
                              slot,
                              preset.param[k],
                              preset.value[k]);
            good = fs_->writeFile(gText, (size_t)n, file) == n;
        }
    }
    fs_->closeFile(file);
    return good;
}
} // namespace looper
