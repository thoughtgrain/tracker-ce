#include "HostPlatform.h"
#include "Ft812Model.h"
#include "SpiBus.h"
#include "HostRuntime.h"
#include "TimeControl.h"

#include <cstdio>

// The firmware's input handlers (core/source/mtActions.cpp).
void onPotChange(uint8_t n, int16_t value);
void onButtonPush(uint8_t n);
void onButtonRelease(uint8_t n);
void onButtonHold(uint8_t n);
void onPadPush(uint8_t n);
void onPadRelease(uint8_t n);
void onPadHold(uint8_t n);

// -- switches ---------------------------------------------------------------------------------------
void HostSwitchGroup::setActionCallback(ActionType action, void (*callback)(uint8_t))
{
    switch (action)
    {
        case kPress: onPress_ = callback; break;
        case kRelease: onRelease_ = callback; break;
        case kHold: onHold_ = callback; break;
    }
}

void HostSwitchGroup::press(int idx)
{
    if (idx < 0 || idx >= count_ || down_[idx])
        return;
    down_[idx] = true;
    held_[idx] = false;
    downAt_[idx] = hostPlatform().getTimer()->millis();
    if (onPress_)
        onPress_((uint8_t)idx);
}

void HostSwitchGroup::release(int idx)
{
    if (idx < 0 || idx >= count_ || !down_[idx])
        return;
    down_[idx] = false;
    if (onRelease_)
        onRelease_((uint8_t)idx);
}

void HostSwitchGroup::update(uint32_t nowMs)
{
    for (int i = 0; i < count_; i++)
    {
        if (down_[i] && !held_[i] && nowMs - downAt_[i] >= (uint32_t)holdMs_)
        {
            held_[i] = true;
            if (onHold_)
                onHold_((uint8_t)i);
        }
    }
}

void HostLeds::setLed(int idx, bool enabled, int brightness)
{
    if (idx >= 0 && idx < kCount)
        level_[idx] = enabled ? (brightness > 0 ? brightness : 1) : 0;
}

// -- time -------------------------------------------------------------------------------------------
uint32_t HostTimer::millis()
{
    return (uint32_t)(hostRuntime::micros() / 1000);
}
uint32_t HostTimer::micros()
{
    return (uint32_t)hostRuntime::micros();
}
void HostTimer::delay(int ms)
{
    hostRuntime::delayMicros((uint64_t)ms * 1000);
}
void HostTimer::scheduleMidiClockUs(uint32_t delayUs, void (*callback)())
{
    hostRuntime::scheduleTimer(delayUs, callback);
}
void HostTimer::cancelMidiClock()
{
    hostRuntime::cancelTimer();
}

// platforms/imx/source/TimeControl.h, which FileSystemImpl uses.
TimeControl timeControl;
void TimeControl::init()
{
    cpuCyclesInOneUs = 600;
    cpuCyclesInOneMs = 600000;
}
uint32_t TimeControl::micros()
{
    return (uint32_t)hostRuntime::micros();
}
uint32_t TimeControl::millis()
{
    return (uint32_t)(hostRuntime::micros() / 1000);
}
void TimeControl::delayMicroseconds(uint32_t usec)
{
    hostRuntime::delayMicros(usec);
}
void TimeControl::delay(uint32_t ms)
{
    hostRuntime::delayMicros((uint64_t)ms * 1000);
}
uint32_t TimeControl::clockCycles()
{
    return micros() * 600u;
}
uint32_t millis()
{
    return timeControl.millis();
}
uint32_t micros()
{
    return timeControl.micros();
}
void delay(uint32_t ms)
{
    timeControl.delay(ms);
}
void delayMicroseconds(uint32_t us)
{
    timeControl.delayMicroseconds(us);
}

// -- the platform -----------------------------------------------------------------------------------
HostPlatform& hostPlatform()
{
    static HostPlatform platform;
    return platform;
}

HostPlatform::HostPlatform()
{
    systemInfo_.buildId = "host-sim";
}

void HostPlatform::initHardware(void (*startDisplayFunc)(Platform*))
{
    display_.init(&spiBus4);
    if (startDisplayFunc != nullptr)
        startDisplayFunc(this);

    buttons_.setActionCallback(SwitchGroup::kPress, onButtonPush);
    buttons_.setActionCallback(SwitchGroup::kRelease, onButtonRelease);
    buttons_.setActionCallback(SwitchGroup::kHold, onButtonHold);
    pads_.setActionCallback(SwitchGroup::kPress, onPadPush);
    pads_.setActionCallback(SwitchGroup::kRelease, onPadRelease);
    pads_.setActionCallback(SwitchGroup::kHold, onPadHold);
}

void HostPlatform::init()
{
    fileSystem_.init();
    config_.init(&fileSystem_);
}

void HostPlatform::update()
{
    fileSystem_.update();
    ft812().tick(hostRuntime::micros());
    const uint32_t now = timer_.millis();
    buttons_.update(now);
    pads_.update(now);
}

void HostPlatform::turnEncoder(int16_t steps)
{
    if (steps != 0)
        onPotChange(0, steps);
}

void HostPlatform::pressPower(bool down)
{
    if (powerCallback_)
        powerCallback_(down ? 1 : 0);
}

void HostPlatform::setPowerMode(bool mode)
{
    if (!mode)
        powerOff_ = true;
}

void HostPlatform::resetMCU()
{
    reset_ = true;
}

void HostPlatform::runBootloader(char* fileName)
{
    fprintf(stderr, "tracker-sim: the firmware asked to flash %s; the simulator doesn't do updates\n", fileName);
    reset_ = true;
}

// -- odds and ends platforms/imx provides -------------------------------------------------------------
static bool gOutputMuted = false;
void muteAudioOutByKey()
{
    gOutputMuted = true;
}
void unmuteAudioOutByKey()
{
    gOutputMuted = false;
}
uint8_t isAudioOutMuted()
{
    return gOutputMuted;
}
