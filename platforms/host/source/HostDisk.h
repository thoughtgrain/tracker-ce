// The SD card: a FAT image file on the computer.
//
// The IMX build's FatFs, SdFile and FileSystemImpl (platforms/imx) run unchanged on top of this,
// so file names, directory order, fast seek and the raw sector reads that stream samples all
// behave as they do on a real card. The only thing the host replaces is the card itself.
#ifndef HOST_DISK_H_
#define HOST_DISK_H_

#include <cstdint>
#include <string>

namespace hostDisk
{
// Opens an existing image for the simulator. False if it can't be opened. With `scratch` the
// image is loaded into memory and nothing the firmware writes reaches the file.
bool open(const std::string& imagePath, bool scratch = false);
void close();
bool isOpen();
// Pulls the card out or puts it back (FileSystemImpl notices on its next update()).
void setInserted(bool inserted);

// How fast the card is, for headless runs. Without this a read or write takes no simulated
// time at all, which no card manages: the firmware's streaming and saving then look better
// than they are. Speeds are KB/s (0 = instant, the default), `commandUs` is the fixed cost of
// each read or write command, and `stallMs` is a pause after every `stallEveryKb` written,
// the way a card stops to tidy itself. Audio blocks fall due during the wait, as they do on
// the device, where the audio interrupt runs over the main loop's card access.
void setSpeed(uint32_t readKbs,
              uint32_t writeKbs,
              uint32_t commandUs = 0,
              uint32_t stallMs = 0,
              uint32_t stallEveryKb = 2048);

// Makes a new FAT image of `sizeMb` and copies a folder into it (the folder's contents become
// the card's root). Used for --make-card. Prints what it does; false on any failure.
bool makeImage(const std::string& imagePath, uint32_t sizeMb, const std::string& fromFolder);
// Copies everything on an image out to a folder (--extract-card).
bool extractImage(const std::string& imagePath, const std::string& toFolder);
} // namespace hostDisk

#endif
