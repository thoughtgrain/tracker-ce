#include "CardReels.h"

#include "Platform.h"

#include <cstdio>

namespace looper
{
namespace
{
void path(char* out, int size, int track)
{
    snprintf(out, size, "/Loopsie/live/track%d.raw", track + 1);
}
} // namespace

bool CardReels::init(FileSystem* fs)
{
    fs_ = fs;
    if (!fs->isSdCardInserted())
        return false;
    fs->mkdir(0, "/Loopsie");
    fs->mkdir(0, "/Loopsie/live");
    for (int t = 0; t < kTracks; t++)
        discard(t);
    return true;
}

void* CardReels::open(int track)
{
    if (file_[track] == nullptr && fs_->isSdCardInserted())
    {
        char name[40];
        path(name, sizeof(name), track);
        auto [ok, handle] = fs_->openFile(name, FileSystem::kWriteOpen);
        if (ok)
            file_[track] = handle;
    }
    return file_[track];
}

bool CardReels::read(int track, uint32_t offset, void* dest, uint32_t bytes)
{
    void* file = open(track);
    return file != nullptr && fs_->seekFile(offset, file) && fs_->readFile(dest, bytes, file) == (int32_t)bytes;
}

bool CardReels::write(int track, uint32_t offset, const void* source, uint32_t bytes)
{
    void* file = open(track);
    return file != nullptr && fs_->seekFile(offset, file) &&
           fs_->writeFile(source, bytes, file) == (int32_t)bytes;
}

void CardReels::discard(int track)
{
    if (file_[track] != nullptr)
    {
        fs_->closeFile(file_[track]);
        file_[track] = nullptr;
    }
    if (!fs_->isSdCardInserted())
        return;
    char name[40];
    path(name, sizeof(name), track);
    if (fs_->exists(name))
        fs_->remove(name);
}

} // namespace looper
