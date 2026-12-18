// platforms/imx/source/platform_math.cpp calls CMSIS arm_sin_q15, which comes from a prebuilt
// Cortex-M7 library. Its only user is the flanger (core/effector/mtEffectFlanger.cpp), an
// offline effect, so a float version is close enough here. It is NOT bit-exact with CMSIS's
// table interpolation: a host test that hashes flanger output would need the real routine.
#include <cmath>
#include <cstdint>

int16_t sin_q15(int16_t value)
{
    // Q15 input covers one period over [0, 1): negative values wrap like CMSIS.
    const float phase = (float)(uint16_t)value / 32768.0f;
    float s = sinf(phase * 6.28318530718f) * 32768.0f;
    if (s > 32767.0f)
        s = 32767.0f;
    if (s < -32768.0f)
        s = -32768.0f;
    return (int16_t)lrintf(s);
}
