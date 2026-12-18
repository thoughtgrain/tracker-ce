// SamplePtr for the host: strInstrument::sample.address in 4 bytes, on a 64-bit machine.
//
// The firmware writes strInstrument to files as raw bytes, so its layout (372 bytes, with a
// 4-byte pointer) is a file format. On the host the pointer is stored as a signed 32-bit offset
// from an anchor inside the program's own static data. Sample memory and every other buffer the
// firmware points instruments at are static arrays, so they're well within ±2 GB of it.
// Encoding a pointer that isn't stops the simulator with a message, rather than silently
// truncating it.
#ifndef HOST_SAMPLE_PTR_H_
#define HOST_SAMPLE_PTR_H_

#include <cstddef>
#include <cstdint>

extern "C" char hostPointerAnchor[16];
void hostSamplePtrOutOfRange(const void* p);

class SamplePtr
{
  public:
    SamplePtr() = default;
    SamplePtr(std::nullptr_t) {}
    SamplePtr(int16_t* p) : off_(encode(p)) {}
    SamplePtr& operator=(int16_t* p)
    {
        off_ = encode(p);
        return *this;
    }
    SamplePtr& operator=(std::nullptr_t)
    {
        off_ = 0;
        return *this;
    }
    operator int16_t*() const { return decode(off_); }
    // The firmware also C-casts the address to byte pointers: (uint8_t*)instrument.sample.address.
    template <typename T> explicit operator T*() const { return reinterpret_cast<T*>(decode(off_)); }

  private:
    static uint32_t encode(int16_t* p)
    {
        if (p == nullptr)
            return 0;
        const intptr_t d = reinterpret_cast<intptr_t>(p) - reinterpret_cast<intptr_t>(hostPointerAnchor);
        if (d <= INT32_MIN || d > INT32_MAX || d == 0)
            hostSamplePtrOutOfRange(p);
        return static_cast<uint32_t>(static_cast<int32_t>(d));
    }
    static int16_t* decode(uint32_t off)
    {
        if (off == 0)
            return nullptr;
        return reinterpret_cast<int16_t*>(hostPointerAnchor + static_cast<int32_t>(off));
    }

    uint32_t off_ = 0;
};
static_assert(sizeof(SamplePtr) == 4, "SamplePtr must match the device's pointer size");

#endif
