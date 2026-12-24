#include "Recorder.h"

#include "Platform.h"

#include <cstdio>
#include <cstring>

namespace looper
{
namespace
{
constexpr const char* kFolder = "/Loopsie/Recordings";
// A WAV file's size is 32 bits. This is about six hours, and stops short of the edge.
constexpr uint32_t kMostFrames = 0x3F000000u;
void put32(uint8_t* at, uint32_t value)
{
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8);
    at[2] = (uint8_t)(value >> 16);
    at[3] = (uint8_t)(value >> 24);
}
} // namespace

void Recorder::init(Ui* ui, FileSystem* fs, int16_t* work)
{
    ui_ = ui;
    fs_ = fs;
    work_ = work;
}

bool Recorder::header(uint32_t frames)
{
    uint8_t* h = reinterpret_cast<uint8_t*>(work_);
    const uint32_t bytes = frames * 4;
    memcpy(h, "RIFF", 4);
    put32(h + 4, 36 + bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16);
    put32(h + 20, 1 | (2u << 16)); // PCM, two channels
    put32(h + 24, 44100);
    put32(h + 28, 44100 * 4);
    put32(h + 32, 4 | (16u << 16)); // bytes a frame, bits a sample
    memcpy(h + 36, "data", 4);
    put32(h + 40, bytes);
    return fs_->writeFile(h, 44, file_) == 44;
}

void Recorder::toggle()
{
    if (on())
    {
        stop();
        return;
    }
    if (fs_ == nullptr || !fs_->isSdCardInserted())
    {
        ui_->say("No SD card to record to");
        return;
    }
    fs_->mkdir(0, "/Loopsie");
    fs_->mkdir(0, kFolder);
    // Named after the project when it has a name, and numbered: the first number free.
    char path[64];
    const char* stem = ui_->projectName[0] != 0 ? ui_->projectName : "Take";
    int n = next_;
    for (; n < 100; n++)
    {
        snprintf(name_, sizeof(name_), "%.14s %02u.wav", stem, (unsigned)(n % 100));
        snprintf(path, sizeof(path), "%s/%s", kFolder, name_);
        if (!fs_->exists(path))
            break;
    }
    if (n >= 100)
    {
        ui_->say("99 recordings with this name: move some off the card");
        return;
    }
    auto [ok, handle] = fs_->openFile(path, FileSystem::kWriteCreateNew);
    if (!ok)
    {
        ui_->say("Can't write to the card");
        return;
    }
    file_ = handle;
    frames_ = 0;
    next_ = n + 1;
    if (!header(0))
    {
        fs_->closeFile(file_);
        file_ = nullptr;
        ui_->say("Can't write to the card");
        return;
    }
    ui_->engine->captureStart();
    char text[64];
    snprintf(text, sizeof(text), "Recording the output: %s", name_);
    ui_->say(text);
}

void Recorder::update()
{
    if (!on())
        return;
    // Two slices a pass at most: the display and the pads get their turn between.
    for (int pass = 0; pass < 2; pass++)
    {
        const uint32_t got = ui_->engine->captureTake(work_, kWorkFrames);
        if (got == 0)
            break;
        if (fs_->writeFile(work_, got * 4, file_) != (int32_t)(got * 4))
        {
            stop();
            ui_->say("The card stopped taking the recording");
            return;
        }
        frames_ += got;
        if (got < kWorkFrames)
            break;
    }
    if (frames_ >= kMostFrames)
        stop();
}

void Recorder::stop()
{
    if (!on())
        return;
    ui_->engine->captureStop();
    // What the interrupt had already handed over.
    for (;;)
    {
        const uint32_t got = ui_->engine->captureTake(work_, kWorkFrames);
        if (got == 0 || fs_->writeFile(work_, got * 4, file_) != (int32_t)(got * 4))
            break;
        frames_ += got;
    }
    // The header was written with no length, which is what it would say if the power went.
    const bool ok = fs_->seekFile(0, file_) && header(frames_);
    fs_->closeFile(file_);
    file_ = nullptr;
    const uint32_t lost = ui_->engine->captureLost();
    char text[96];
    if (!ok)
        snprintf(text, sizeof(text), "Recording stopped, but the card refused the last write");
    else if (lost != 0)
        snprintf(
          text, sizeof(text), "Saved %s (the card fell behind: %u gaps)", name_, (unsigned)lost);
    else
        snprintf(text, sizeof(text), "Saved Recordings/%s", name_);
    ui_->say(text);
}
} // namespace looper
