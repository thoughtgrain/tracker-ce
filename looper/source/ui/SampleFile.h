// A WAV on the card, read as what a loop is made of: stereo, 16 bit, at the looper's rate.
//
// The decoding is the tracker firmware's own (core/FileManager/AudioDataUtilities): the same
// formats load here as load there, which is 8, 16, 24 and 32 bit PCM and 32 bit float, mono
// or stereo, at any rate. What's different is how the file is walked. The tracker converts
// a whole sample into memory; a loop can be minutes long, so this hands the audio over a
// slice at a time and does the change of rate itself, carrying the resampler's position from
// one slice to the next, which is what keeps a 48 kHz file from clicking at every slice edge.
//
// Main loop only: read() goes to the card.
#ifndef LOOPER_SAMPLE_FILE_H_
#define LOOPER_SAMPLE_FILE_H_

#include <cstdint>

namespace looper
{
// Where the bytes come from. The card on the device and in the simulator, memory in the tests.
class SampleSource
{
  public:
    virtual ~SampleSource() = default;
    virtual bool open(const char* path) = 0;
    virtual int32_t read(void* dest, uint32_t bytes) = 0; // bytes read, less at the end
    virtual bool skip(uint32_t bytes) = 0;
    virtual void close() = 0;
};

class SampleFile
{
  public:
    // Frames decoded at a time. A frame of the widest format is 8 bytes.
    static constexpr uint32_t kBlockFrames = 1024;
    static constexpr uint32_t kWorkBytes = kBlockFrames * 8 + kBlockFrames * 4;
    // A 44.1 kHz file plays as it is: the Tracker's own rate is 44,117.6 Hz, and the tracker
    // firmware treats the two as the same.
    static constexpr uint32_t kRate = 44100;

    struct Info
    {
        uint32_t rate = 0;
        uint16_t channels = 0, bits = 0;
        bool isFloat = false;
        uint32_t frames = 0; // as a loop: after the change of rate
    };

    // `work` is kWorkBytes, 4-byte aligned, and stays valid.
    void init(SampleSource* source, uint8_t* work);
    // False if it isn't a WAV, or is one in a format the tracker firmware wouldn't load either.
    bool open(const char* path);
    bool isOpen() const { return open_; }
    const Info& info() const { return info_; }
    // Interleaved stereo. Fewer frames than asked for only when the file has ended.
    uint32_t read(int16_t* out, uint32_t frames);
    uint32_t position() const { return produced_; }
    void close();

  private:
    bool readHeader();
    bool refill();
    void next();

    SampleSource* source_ = nullptr;
    uint8_t* raw_ = nullptr;
    int16_t* left_ = nullptr;
    int16_t* right_ = nullptr;
    Info info_;
    bool open_ = false;
    bool plain_ = false;      // 16 bit stereo at the looper's rate: read straight through
    uint32_t frameBytes_ = 0; // one frame in the file
    uint32_t fileFrames_ = 0, fileRead_ = 0;
    uint32_t blockAt_ = 0, blockCount_ = 0;
    uint32_t produced_ = 0;
    // The resampler: four file frames around the read position, and how far past the second
    // of them it is, in 1/2^32 of a frame.
    int16_t near_[4][2] = {};
    uint64_t phase_ = 0, step_ = 0;
};

} // namespace looper

#endif
