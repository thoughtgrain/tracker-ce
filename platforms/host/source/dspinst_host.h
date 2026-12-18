// Host versions of core/libs/Audio/utility/dspinst.h: the Cortex-M4/M7 DSP instructions the
// audio library uses, written in plain C so they compile anywhere. Each one matches the ARM
// instruction bit for bit, including saturation, rounding and the halving instructions'
// arithmetic shift, so the host renders the same samples as the device wherever the
// surrounding code is integer maths.
//
// dspinst.h includes this file instead of its own body when TRACKER_HOST is defined.
#ifndef DSPINST_HOST_H_
#define DSPINST_HOST_H_

#include <stdint.h>

namespace dspinst_host
{
inline int32_t sat(int64_t v, int bits)
{
    const int64_t hi = (int64_t(1) << (bits - 1)) - 1;
    const int64_t lo = -(int64_t(1) << (bits - 1));
    return (int32_t)(v > hi ? hi : (v < lo ? lo : v));
}
inline int32_t lo16(uint32_t v) { return (int16_t)(v & 0xFFFF); }
inline int32_t hi16(uint32_t v) { return (int16_t)(v >> 16); }
inline uint32_t join(int32_t top, int32_t bottom)
{
    return ((uint32_t)(uint16_t)top << 16) | (uint16_t)bottom;
}
} // namespace dspinst_host

// SSAT #bits, val, ASR #rshift
static inline int32_t signed_saturate_rshift(int32_t val, int bits, int rshift)
{
    return dspinst_host::sat((int64_t)(val >> rshift), bits);
}

// SSAT #16
static inline int16_t saturate16(int32_t val)
{
    return (int16_t)dspinst_host::sat(val, 16);
}

// SMULWB: (a * b[15:0]) >> 16
static inline int32_t signed_multiply_32x16b(int32_t a, uint32_t b)
{
    return (int32_t)(((int64_t)a * dspinst_host::lo16(b)) >> 16);
}

// SMULWT: (a * b[31:16]) >> 16
static inline int32_t signed_multiply_32x16t(int32_t a, uint32_t b)
{
    return (int32_t)(((int64_t)a * dspinst_host::hi16(b)) >> 16);
}

// SMMUL: the top 32 bits of a * b
static inline int32_t multiply_32x32_rshift32(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b) >> 32);
}

// SMMULR: the same, rounded
static inline int32_t multiply_32x32_rshift32_rounded(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b + 0x80000000LL) >> 32);
}

// SMMLAR: sum + rounded top of a * b
static inline int32_t multiply_accumulate_32x32_rshift32_rounded(int32_t sum, int32_t a, int32_t b)
{
    return (int32_t)((((int64_t)sum << 32) + (int64_t)a * b + 0x80000000LL) >> 32);
}

// SMMLSR: sum - rounded top of a * b
static inline int32_t multiply_subtract_32x32_rshift32_rounded(int32_t sum, int32_t a, int32_t b)
{
    return (int32_t)((((int64_t)sum << 32) - (int64_t)a * b + 0x80000000LL) >> 32);
}

// PKHTB a, b, ASR #16: a[31:16] in the top, b[31:16] in the bottom
static inline uint32_t pack_16t_16t(int32_t a, int32_t b)
{
    return ((uint32_t)a & 0xFFFF0000u) | ((uint32_t)b >> 16);
}

// PKHTB a, b: a[31:16] in the top, b[15:0] in the bottom
static inline uint32_t pack_16t_16b(int32_t a, int32_t b)
{
    return ((uint32_t)a & 0xFFFF0000u) | ((uint32_t)b & 0xFFFFu);
}

// PKHBT b, a, LSL #16: a[15:0] in the top, b[15:0] in the bottom
static inline uint32_t pack_16b_16b(int32_t a, int32_t b)
{
    return ((uint32_t)a << 16) | ((uint32_t)b & 0xFFFFu);
}

static inline uint32_t pack_16x16(int32_t a, int32_t b)
{
    return pack_16b_16b(a, b);
}

// QADD16 / QSUB16: per half, saturated
static inline uint32_t signed_add_16_and_16(uint32_t a, uint32_t b)
{
    using namespace dspinst_host;
    return join(sat(hi16(a) + hi16(b), 16), sat(lo16(a) + lo16(b), 16));
}
static inline int32_t signed_subtract_16_and_16(int32_t a, int32_t b)
{
    using namespace dspinst_host;
    return (int32_t)join(sat(hi16(a) - hi16(b), 16), sat(lo16(a) - lo16(b), 16));
}

// SHADD16 / SHSUB16: per half, the 17-bit result shifted right by one (no saturation needed)
static inline int32_t signed_halving_add_16_and_16(int32_t a, int32_t b)
{
    using namespace dspinst_host;
    return (int32_t)join((hi16(a) + hi16(b)) >> 1, (lo16(a) + lo16(b)) >> 1);
}
static inline int32_t signed_halving_subtract_16_and_16(int32_t a, int32_t b)
{
    using namespace dspinst_host;
    return (int32_t)join((hi16(a) - hi16(b)) >> 1, (lo16(a) - lo16(b)) >> 1);
}

// SMLAWB / SMLAWT: sum + ((a * b half) >> 16), wrapping like the instruction
static inline int32_t signed_multiply_accumulate_32x16b(int32_t sum, int32_t a, uint32_t b)
{
    return (int32_t)((uint32_t)sum + (uint32_t)signed_multiply_32x16b(a, b));
}
static inline int32_t signed_multiply_accumulate_32x16t(int32_t sum, int32_t a, uint32_t b)
{
    return (int32_t)((uint32_t)sum + (uint32_t)signed_multiply_32x16t(a, b));
}

static inline uint32_t logical_and(uint32_t a, uint32_t b)
{
    return a & b;
}

// SMUAD / SMUADX (the sum wraps at 32 bits, as the instruction's result does)
static inline int32_t multiply_16tx16t_add_16bx16b(uint32_t a, uint32_t b)
{
    using namespace dspinst_host;
    return (int32_t)((uint32_t)(lo16(a) * lo16(b)) + (uint32_t)(hi16(a) * hi16(b)));
}
static inline int32_t multiply_16tx16b_add_16bx16t(uint32_t a, uint32_t b)
{
    using namespace dspinst_host;
    return (int32_t)((uint32_t)(lo16(a) * hi16(b)) + (uint32_t)(hi16(a) * lo16(b)));
}

// SMLALD / SMLALDX: 64-bit accumulate
static inline int64_t multiply_accumulate_16tx16t_add_16bx16b(int64_t sum, uint32_t a, uint32_t b)
{
    using namespace dspinst_host;
    return sum + (int64_t)lo16(a) * lo16(b) + (int64_t)hi16(a) * hi16(b);
}
static inline int64_t multiply_accumulate_16tx16b_add_16bx16t(int64_t sum, uint32_t a, uint32_t b)
{
    using namespace dspinst_host;
    return sum + (int64_t)lo16(a) * hi16(b) + (int64_t)hi16(a) * lo16(b);
}

// SMULBB / SMULBT / SMULTB / SMULTT
static inline int32_t multiply_16bx16b(uint32_t a, uint32_t b)
{
    return dspinst_host::lo16(a) * dspinst_host::lo16(b);
}
static inline int32_t multiply_16bx16t(uint32_t a, uint32_t b)
{
    return dspinst_host::lo16(a) * dspinst_host::hi16(b);
}
static inline int32_t multiply_16tx16b(uint32_t a, uint32_t b)
{
    return dspinst_host::hi16(a) * dspinst_host::lo16(b);
}
static inline int32_t multiply_16tx16t(uint32_t a, uint32_t b)
{
    return dspinst_host::hi16(a) * dspinst_host::hi16(b);
}

// QSUB: a - b saturated to 32 bits (the operands are signed in the instruction)
static inline int32_t substract_32_saturate(uint32_t a, uint32_t b)
{
    return dspinst_host::sat((int64_t)(int32_t)a - (int64_t)(int32_t)b, 32);
}

// The Q flag: nothing on the host sets it, so it always reads clear.
static inline uint32_t get_q_psr(void)
{
    return 0;
}
static inline void clr_q_psr(void) {}

// SMULL then the shift the asm does: the 32 bits starting at bit 31 - z of the 64-bit product.
static inline int32_t multiply_32x32_rshift(int32_t x, int32_t y, int z)
{
    return (int32_t)(((int64_t)x * y) >> (31 - z));
}

#endif
