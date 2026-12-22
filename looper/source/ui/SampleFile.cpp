#include "SampleFile.h"

#include "AudioDataUtilities.h"

#include <cstring>

namespace looper
{
namespace
{
uint32_t get32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
uint16_t get16(const uint8_t* p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}
constexpr uint16_t kExtensible = 0xFFFE; // the real format is further into the chunk

// The curve through x1 and x2 that leaves each at the slope its neighbours give it
// (Catmull-Rom). The tracker's import uses a looser cubic; on a 48 kHz file this one is
// about ten times closer to the sound.
inline int16_t between(int16_t x0, int16_t x1, int16_t x2, int16_t x3, float t)
{
    const float c1 = 0.5f * (float)(x2 - x0);
    const float c2 = (float)x0 - 2.5f * (float)x1 + 2.0f * (float)x2 - 0.5f * (float)x3;
    const float c3 = 0.5f * (float)(x3 - x0) + 1.5f * (float)(x1 - x2);
    const float v = (float)x1 + t * (c1 + t * (c2 + t * c3));
    return v > 32767.0f
             ? (int16_t)32767
             : (v < -32768.0f ? (int16_t)-32768 : (int16_t)(v + (v < 0.0f ? -0.5f : 0.5f)));
}
} // namespace

void SampleFile::init(SampleSource* source, uint8_t* work)
{
    source_ = source;
    raw_ = work;
    left_ = reinterpret_cast<int16_t*>(work + kBlockFrames * 8);
    right_ = left_ + kBlockFrames;
    open_ = false;
}

// Walks the chunks to "fmt " and then "data", and leaves the source at the first frame.
bool SampleFile::readHeader()
{
    uint8_t h[40];
    if (source_->read(h, 12) != 12 || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0)
        return false;
    strWavFileHeader head{};
    head.waveId = WAVEID;
    bool format = false;
    for (int chunk = 0; chunk < 32; chunk++)
    {
        if (source_->read(h, 8) != 8)
            return false;
        const uint32_t size = get32(h + 4);
        const bool isFormat = memcmp(h, "fmt ", 4) == 0;
        if (memcmp(h, "data", 4) == 0)
        {
            if (!format || !checkSampleValid(head))
                return false;
            frameBytes_ = (uint32_t)(head.bitsPerSample / 8) * head.numChannels;
            if (frameBytes_ == 0 || head.blockAlign != frameBytes_)
                return false;
            fileFrames_ = size / frameBytes_;
            info_.rate = head.sampleRate;
            info_.channels = head.numChannels;
            info_.bits = head.bitsPerSample;
            info_.isFloat = head.AudioFormat == wavFormatFloat;
            const uint64_t frames = (uint64_t)fileFrames_ * kRate / head.sampleRate;
            info_.frames = frames > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)frames;
            return fileFrames_ > 0;
        }
        if (isFormat && size >= 16)
        {
            const uint32_t take = size < sizeof(h) ? size : (uint32_t)sizeof(h);
            if (source_->read(h, take) != (int32_t)take)
                return false;
            head.AudioFormat = get16(h);
            head.numChannels = get16(h + 2);
            head.sampleRate = get32(h + 4);
            head.blockAlign = get16(h + 12);
            head.bitsPerSample = get16(h + 14);
            // What DAWs write for 24 and 32 bit files: the format is the first two bytes of
            // the sub-format, 24 bytes in.
            if (head.AudioFormat == kExtensible && take >= 26)
                head.AudioFormat = get16(h + 24);
            format = true;
            const uint32_t rest = size - take + (size & 1);
            if (rest != 0 && !source_->skip(rest))
                return false;
        }
        else if (!source_->skip(size + (size & 1)))
        {
            return false;
        }
    }
    return false;
}

bool SampleFile::open(const char* path)
{
    close();
    info_ = Info{};
    if (source_ == nullptr || !source_->open(path))
        return false;
    if (!readHeader())
    {
        source_->close();
        return false;
    }
    open_ = true;
    fileRead_ = 0;
    blockAt_ = blockCount_ = 0;
    produced_ = 0;
    plain_ = info_.rate == kRate && info_.channels == 2 && info_.bits == 16 && !info_.isFloat;
    step_ = ((uint64_t)info_.rate << 32) / kRate;
    phase_ = 0;
    if (!plain_)
    {
        // The read position starts on the file's first frame. There's no frame before it to
        // curve from, so one is made by carrying the first step backwards: a file that
        // starts mid-wave keeps its slope instead of getting a kink.
        memset(near_, 0, sizeof(near_));
        next();
        next();
        next();
        for (int c = 0; c < 2; c++)
        {
            const int before = 2 * near_[1][c] - near_[2][c];
            near_[0][c] = (int16_t)(before > 32767 ? 32767 : (before < -32768 ? -32768 : before));
        }
    }
    return true;
}

void SampleFile::close()
{
    if (open_)
        source_->close();
    open_ = false;
}

// The next slice of the file, as two channels of 16 bit. The tracker firmware's converter
// does the decoding; asked for no change of rate, that is all it does.
bool SampleFile::refill()
{
    blockAt_ = blockCount_ = 0;
    uint32_t frames = fileFrames_ - fileRead_;
    if (frames > kBlockFrames)
        frames = kBlockFrames;
    if (frames == 0)
        return false;
    const int32_t got = source_->read(raw_, frames * frameBytes_);
    if (got < (int32_t)frameBytes_)
    {
        fileRead_ = fileFrames_; // a file cut short: what's missing is silence
        return false;
    }
    frames = (uint32_t)got / frameBytes_;
    fileRead_ += frames;

    ConversionConfig config{};
    config.inputData = raw_;
    config.inputSize = frames * frameBytes_;
    config.outPtrL = left_;
    config.outPtrR = info_.channels == 2 ? right_ : nullptr;
    config.sourceChannelCount = info_.channels;
    config.sourceBitsPerSample = info_.bits;
    config.sourceSampleRate = kRate;
    config.destSampleRate = kRate;
    config.sourceFormat = info_.isFloat ? wavFormatFloat : wavFormatPCM;
    blockCount_ = convertAudioData(config);
    return blockCount_ != 0;
}

// Moves the four frames along by one; past the end of the file the last frame repeats.
void SampleFile::next()
{
    memmove(near_[0], near_[1], sizeof(near_[0]) * 3);
    if (blockAt_ >= blockCount_ && !refill())
        return;
    near_[3][0] = left_[blockAt_];
    near_[3][1] = info_.channels == 2 ? right_[blockAt_] : left_[blockAt_];
    blockAt_++;
}

uint32_t SampleFile::read(int16_t* out, uint32_t frames)
{
    if (!open_)
        return 0;
    if (frames > info_.frames - produced_)
        frames = info_.frames - produced_;
    if (plain_)
    {
        const int32_t got = source_->read(out, frames * 4);
        const uint32_t have = got > 0 ? (uint32_t)got / 4 : 0;
        // A file shorter than its header says: the rest is silence, not an early end.
        memset(out + 2 * have, 0, (frames - have) * 4);
        produced_ += frames;
        return frames;
    }
    if (step_ == (1ull << 32))
    {
        for (uint32_t i = 0; i < frames; i++)
        {
            out[2 * i] = near_[1][0];
            out[2 * i + 1] = near_[1][1];
            next();
        }
        produced_ += frames;
        return frames;
    }
    for (uint32_t i = 0; i < frames; i++)
    {
        const float t = (float)(uint32_t)phase_ * (1.0f / 4294967296.0f);
        out[2 * i] = between(near_[0][0], near_[1][0], near_[2][0], near_[3][0], t);
        out[2 * i + 1] = between(near_[0][1], near_[1][1], near_[2][1], near_[3][1], t);
        phase_ += step_;
        while (phase_ >> 32)
        {
            phase_ -= 1ull << 32;
            next();
        }
    }
    produced_ += frames;
    return frames;
}

} // namespace looper
