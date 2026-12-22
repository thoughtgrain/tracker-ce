// A file on the SD card as a SampleSource.
#ifndef LOOPER_CARD_SOURCE_H_
#define LOOPER_CARD_SOURCE_H_

#include "Platform.h"
#include "SampleFile.h"

namespace looper
{
class CardSource final : public SampleSource
{
  public:
    void init(FileSystem* fs) { fs_ = fs; }
    bool open(const char* path) override
    {
        close();
        if (fs_ == nullptr || !fs_->isSdCardInserted() || !fs_->exists(path))
            return false;
        auto [ok, handle] = fs_->openFile(path, FileSystem::kRead);
        file_ = ok ? handle : nullptr;
        return file_ != nullptr;
    }
    int32_t read(void* dest, uint32_t bytes) override
    {
        return file_ != nullptr ? fs_->readFile(dest, bytes, file_) : -1;
    }
    bool skip(uint32_t bytes) override
    {
        return file_ != nullptr && fs_->seekFileCur((int)bytes, file_);
    }
    void close() override
    {
        if (file_ != nullptr)
            fs_->closeFile(file_);
        file_ = nullptr;
    }

  private:
    FileSystem* fs_ = nullptr;
    FileSystem::FileHandle file_ = nullptr;
};

} // namespace looper

#endif
