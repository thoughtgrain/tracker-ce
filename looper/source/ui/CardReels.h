// The pager's store on the SD card: one raw file per track in /Loopsie/live, opened once and
// kept open. They're working files, not projects: wiped at start-up and when a track clears.
#ifndef LOOPER_CARD_REELS_H_
#define LOOPER_CARD_REELS_H_

#include "engine/Pager.h"

class FileSystem;

namespace looper
{
class CardReels final : public ReelStore
{
  public:
    // False if there's no card to work on.
    bool init(FileSystem* fs);
    bool read(int track, uint32_t offset, void* dest, uint32_t bytes) override;
    bool write(int track, uint32_t offset, const void* source, uint32_t bytes) override;
    void discard(int track) override;

  private:
    void* open(int track);
    FileSystem* fs_ = nullptr;
    void* file_[kTracks] = {};
};

} // namespace looper

#endif
