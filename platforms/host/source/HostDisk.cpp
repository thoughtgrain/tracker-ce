#include "HostDisk.h"
#include "HostRuntime.h"

extern "C"
{
#include "ff.h"
#include "diskio.h"
}
#include "fsl_sd.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace
{
constexpr uint32_t kSectorSize = 512;

FILE* gImage = nullptr;
uint64_t gSectors = 0;
bool gInserted = true;
// Scratch mode: the whole image is read into memory and the firmware's writes stay there, so
// a test run starts from the same card every time and leaves the file as it was.
std::vector<uint8_t> gScratch;

uint32_t gReadKbs = 0, gWriteKbs = 0, gCommandUs = 0, gStallMs = 0, gStallEveryKb = 2048;
uint64_t gWrittenSinceStall = 0;

// Lets the simulated clock run for as long as the card would have taken.
void spend(uint32_t count, bool writing)
{
    const uint32_t kbs = writing ? gWriteKbs : gReadKbs;
    if (kbs == 0 || hostRuntime::mode() != hostRuntime::Mode::kSimulated)
        return;
    const uint64_t bytes = (uint64_t)count * kSectorSize;
    uint64_t us = gCommandUs + bytes * 1000000ull / ((uint64_t)kbs * 1024);
    if (writing && gStallMs > 0)
    {
        gWrittenSinceStall += bytes;
        if (gWrittenSinceStall >= (uint64_t)gStallEveryKb * 1024)
        {
            gWrittenSinceStall = 0;
            us += (uint64_t)gStallMs * 1000;
        }
    }
    hostRuntime::advance(us);
}

bool readSectors(uint8_t* buffer, uint64_t sector, uint32_t count)
{
    if (!gImage || sector + count > gSectors)
        return false;
    spend(count, false);
    if (!gScratch.empty())
    {
        memcpy(buffer, &gScratch[sector * kSectorSize], (size_t)count * kSectorSize);
        return true;
    }
    if (fseeko(gImage, (off_t)(sector * kSectorSize), SEEK_SET) != 0)
        return false;
    return fread(buffer, kSectorSize, count, gImage) == count;
}

bool writeSectors(const uint8_t* buffer, uint64_t sector, uint32_t count)
{
    if (!gImage || sector + count > gSectors)
        return false;
    spend(count, true);
    if (!gScratch.empty())
    {
        memcpy(&gScratch[sector * kSectorSize], buffer, (size_t)count * kSectorSize);
        return true;
    }
    if (fseeko(gImage, (off_t)(sector * kSectorSize), SEEK_SET) != 0)
        return false;
    return fwrite(buffer, kSectorSize, count, gImage) == count;
}

bool openFile(const std::string& path, const char* mode)
{
    gImage = fopen(path.c_str(), mode);
    if (!gImage)
        return false;
    fseeko(gImage, 0, SEEK_END);
    gSectors = (uint64_t)ftello(gImage) / kSectorSize;
    return true;
}

// The firmware mounts the card as drive 2 (SDDISK in diskio.h).
const char kDrive[] = "2:";
} // namespace

// -- the NXP SD driver calls FileSystemImpl makes -------------------------------------------------
sd_card_t g_sd;

status_t SD_HostInit(sd_card_t*)
{
    return gImage ? kStatus_Success : kStatus_Fail;
}
void SD_HostDeinit(sd_card_t*) {}
bool SD_IsCardPresent(sd_card_t*)
{
    return gImage != nullptr && gInserted;
}
// Sample streaming reads raw sectors in the background on the device. Here the read happens at
// once, so it's always finished by the time the firmware polls.
status_t SD_ReadBlocksAsync(sd_card_t*, uint8_t* buffer, uint32_t startBlock, uint32_t blockCount)
{
    return readSectors(buffer, startBlock, blockCount) ? kStatus_Success : kStatus_Fail;
}
bool SD_PollAsyncRead(sd_card_t*, bool* isSuccess)
{
    if (isSuccess)
        *isSuccess = true;
    return true;
}
status_t SD_WaitAsyncRead(sd_card_t*)
{
    return kStatus_Success;
}
bool SD_IsAsyncBusy(sd_card_t*)
{
    return false;
}

// -- FatFs disk I/O ---------------------------------------------------------------------------------
extern "C" DSTATUS disk_initialize(BYTE)
{
    return gImage ? 0 : STA_NOINIT;
}

extern "C" DSTATUS disk_status(BYTE)
{
    if (!gImage)
        return STA_NOINIT;
    return gInserted ? 0 : STA_NODISK;
}

extern "C" DRESULT disk_read(BYTE, BYTE* buff, LBA_t sector, UINT count)
{
    return readSectors(buff, sector, count) ? RES_OK : RES_ERROR;
}

extern "C" DRESULT disk_write(BYTE, const BYTE* buff, LBA_t sector, UINT count)
{
    return writeSectors(buff, sector, count) ? RES_OK : RES_ERROR;
}

extern "C" DRESULT disk_ioctl(BYTE, BYTE cmd, void* buff)
{
    switch (cmd)
    {
        case CTRL_SYNC:
            if (gImage)
                fflush(gImage);
            return RES_OK;
        case GET_SECTOR_COUNT: *(LBA_t*)buff = (LBA_t)gSectors; return RES_OK;
        case GET_SECTOR_SIZE: *(WORD*)buff = kSectorSize; return RES_OK;
        case GET_BLOCK_SIZE: *(DWORD*)buff = 1; return RES_OK;
        default: return RES_PARERR;
    }
}

namespace hostDisk
{
void setSpeed(uint32_t readKbs,
              uint32_t writeKbs,
              uint32_t commandUs,
              uint32_t stallMs,
              uint32_t stallEveryKb)
{
    gReadKbs = readKbs;
    gWriteKbs = writeKbs;
    gCommandUs = commandUs;
    gStallMs = stallMs;
    gStallEveryKb = stallEveryKb ? stallEveryKb : 2048;
    gWrittenSinceStall = 0;
}

bool open(const std::string& imagePath, bool scratch)
{
    close();
    if (!openFile(imagePath, scratch ? "rb" : "r+b"))
        return false;
    if (scratch)
    {
        gScratch.resize(gSectors * kSectorSize);
        if (fseeko(gImage, 0, SEEK_SET) != 0 || fread(gScratch.data(), 1, gScratch.size(), gImage) != gScratch.size())
        {
            close();
            return false;
        }
    }
    return true;
}

void close()
{
    if (gImage)
        fclose(gImage);
    gImage = nullptr;
    gSectors = 0;
    gScratch.clear();
    gScratch.shrink_to_fit();
}

bool isOpen()
{
    return gImage != nullptr;
}

void setInserted(bool inserted)
{
    gInserted = inserted;
}

// -- making and unpacking images --------------------------------------------------------------------
namespace
{
bool copyIn(const fs::path& from, const std::string& to)
{
    for (const auto& entry : fs::directory_iterator(from))
    {
        const std::string name = entry.path().filename().string();
        if (name == ".DS_Store" || name.rfind("._", 0) == 0)
            continue;
        const std::string target = to + "/" + name;
        if (entry.is_directory())
        {
            FRESULT r = f_mkdir(target.c_str());
            if (r != FR_OK && r != FR_EXIST)
            {
                fprintf(stderr, "  can't make %s (FatFs error %d)\n", target.c_str(), r);
                return false;
            }
            if (!copyIn(entry.path(), target))
                return false;
            continue;
        }
        FILE* in = fopen(entry.path().string().c_str(), "rb");
        FIL out;
        if (!in || f_open(&out, target.c_str(), FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        {
            fprintf(stderr, "  can't copy %s\n", entry.path().string().c_str());
            if (in)
                fclose(in);
            return false;
        }
        std::vector<uint8_t> buf(64 * 1024);
        size_t n;
        bool ok = true;
        while (ok && (n = fread(buf.data(), 1, buf.size(), in)) > 0)
        {
            UINT written = 0;
            ok = f_write(&out, buf.data(), (UINT)n, &written) == FR_OK && written == n;
        }
        fclose(in);
        f_close(&out);
        if (!ok)
        {
            fprintf(stderr, "  card full while copying %s\n", entry.path().string().c_str());
            return false;
        }
    }
    return true;
}

bool copyOut(const std::string& from, const fs::path& to)
{
    DIR dir;
    FILINFO info;
    if (f_opendir(&dir, from.c_str()) != FR_OK)
        return false;
    fs::create_directories(to);
    bool ok = true;
    while (ok && f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0)
    {
        const std::string source = from + "/" + info.fname;
        if (info.fattrib & AM_DIR)
        {
            ok = copyOut(source, to / info.fname);
            continue;
        }
        FIL in;
        FILE* out = fopen((to / info.fname).string().c_str(), "wb");
        if (!out || f_open(&in, source.c_str(), FA_READ) != FR_OK)
        {
            if (out)
                fclose(out);
            ok = false;
            break;
        }
        std::vector<uint8_t> buf(64 * 1024);
        UINT got = 0;
        while (f_read(&in, buf.data(), (UINT)buf.size(), &got) == FR_OK && got > 0)
            fwrite(buf.data(), 1, got, out);
        f_close(&in);
        fclose(out);
    }
    f_closedir(&dir);
    return ok;
}
} // namespace

bool makeImage(const std::string& imagePath, uint32_t sizeMb, const std::string& fromFolder)
{
    close();
    FILE* f = fopen(imagePath.c_str(), "wb");
    if (!f)
    {
        fprintf(stderr, "tracker-sim: can't create %s\n", imagePath.c_str());
        return false;
    }
    // A sparse file: only the sectors FatFs writes take up room on the computer's disk.
    const uint64_t bytes = (uint64_t)sizeMb * 1024 * 1024;
    fseeko(f, (off_t)(bytes - 1), SEEK_SET);
    fputc(0, f);
    fclose(f);
    if (!openFile(imagePath, "r+b"))
        return false;

    // FAT32, like a card formatted on a computer (exFAT above 32 GB isn't needed here).
    MKFS_PARM opt = { FM_FAT32, 0, 0, 0, 0 };
    std::vector<uint8_t> work(FF_MAX_SS * 64);
    FRESULT r = f_mkfs(kDrive, &opt, work.data(), (UINT)work.size());
    if (r != FR_OK)
    {
        fprintf(stderr, "tracker-sim: formatting failed (FatFs error %d)\n", r);
        close();
        return false;
    }
    FATFS volume;
    if (f_mount(&volume, kDrive, 1) != FR_OK)
    {
        close();
        return false;
    }
    bool ok = true;
    if (!fromFolder.empty())
    {
        printf("Copying %s onto the card...\n", fromFolder.c_str());
        ok = copyIn(fromFolder, kDrive);
    }
    f_mount(nullptr, kDrive, 0);
    close();
    if (ok)
        printf("Made %s (%u MB, FAT32).\n", imagePath.c_str(), sizeMb);
    return ok;
}

bool extractImage(const std::string& imagePath, const std::string& toFolder)
{
    if (!open(imagePath))
    {
        fprintf(stderr, "tracker-sim: can't open %s\n", imagePath.c_str());
        return false;
    }
    FATFS volume;
    bool ok = f_mount(&volume, kDrive, 1) == FR_OK && copyOut(kDrive, toFolder);
    f_mount(nullptr, kDrive, 0);
    close();
    if (ok)
        printf("Copied the card to %s.\n", toFolder.c_str());
    return ok;
}
} // namespace hostDisk
