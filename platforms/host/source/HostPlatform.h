// Platform for the host: the same interface the IMX build implements, with a computer behind it.
//
// The card (FileSystemImpl), the config file (ConfigManagerImpl) and the CRC stub come straight
// from platforms/imx. Everything else is small: input arrives from the window or a script, LEDs
// are remembered for the window to draw, and the parts a computer doesn't have (radio, battery,
// USB) answer the way a Tracker+ with nothing plugged in would.
#ifndef HOST_PLATFORM_H_
#define HOST_PLATFORM_H_

#include "ConfigManagerImpl.h"
#include "CrcCalculatorImpl.h"
#include "FileSystemImpl.h"
#include "DisplayDriverImpl.h"
#include "Platform.h"

#include <array>
#include <atomic>

// Buttons or pads. Presses come in from HostInput on the main loop, the same thread the IMX
// I2C keypad driver calls back on.
class HostSwitchGroup final : public SwitchGroup
{
  public:
    explicit HostSwitchGroup(int count) : count_(count) {}

    void setHoldTime(int timeMs) override { holdMs_ = timeMs; }
    bool isButtonPressed(int idx) override { return idx >= 0 && idx < count_ && down_[idx]; }
    void setActionCallback(ActionType action, void (*callback)(uint8_t)) override;

    void press(int idx);
    void release(int idx);
    void update(uint32_t nowMs); // fires holds
    int count() const { return count_; }

  private:
    static constexpr int kMax = 64;
    int count_;
    int holdMs_ = 1000;
    std::array<bool, kMax> down_{};
    std::array<bool, kMax> held_{};
    std::array<uint32_t, kMax> downAt_{};
    void (*onPress_)(uint8_t) = nullptr;
    void (*onRelease_)(uint8_t) = nullptr;
    void (*onHold_)(uint8_t) = nullptr;
};

class HostLeds final : public Leds
{
  public:
    static constexpr int kCount = 64;
    void setLed(int idx, bool enabled, int brightness) override;
    // 0 = off, else brightness (the window draws pads with it)
    int brightness(int idx) const { return idx >= 0 && idx < kCount ? level_[idx].load() : 0; }

  private:
    std::array<std::atomic<int>, kCount> level_{};
};

class HostEncoder final : public Encoder
{
  public:
    void setAcceleration(int a) override { acceleration_ = a; }
    void setResolution(int r) override { resolution_ = r; }

  private:
    int acceleration_ = 0;
    int resolution_ = 1;
};

class HostTimer final : public Timer
{
  public:
    uint32_t millis() override;
    uint32_t micros() override;
    void delay(int ms) override;
    // A nominal 600 MHz core, like the Tracker+ (the plugin time budget is in cycles).
    uint32_t clockCycles() override { return micros() * 600u; }
    uint32_t clockCyclesPerUs() override { return 600u; }
    void scheduleMidiClockUs(uint32_t delayUs, void (*callback)()) override;
    void cancelMidiClock() override;
};

class HostCodec final : public Sgtl5000
{
  public:
    void init() override {}
    void setInputType(InputType) override {}
    void setHeadphoneSource(HeadphoneSource) override {}
    void setLineInLevel(int) override {}
    void setMicGain(int) override {}
    void setHeadphoneMuted(bool m) override { muted_ = m; }
    void setMasterVolume(float v) override { volume_ = v; }
    void setAutoVolumeEnabled(bool) override {}
    void configureAutoVolume(AutoVolumeParams*) override {}
    void setEnhanceBassEnabled(bool) override {}
    void configureEnhanceBass(EnhanceBassParams*) override {}
    void setEqualizerType(EqualizerType) override {}
    void configureFiveBandEqualizer(float*) override {}
    void enableSurroundSound(bool) override {}
    void configureSurroundSound(SurroundSoundParams*) override {}
    void enableHardwareProcessor(bool) override {}

    // The codec's headphone volume, which the window's audio output applies.
    float volume() const { return muted_ ? 0.0f : volume_.load(); }

  private:
    std::atomic<float> volume_{ 0.5f };
    std::atomic<bool> muted_{ false };
};

// No FM radio in the simulator: it reports itself as not initialized, which the firmware
// already handles (a Tracker+ whose radio chip didn't answer).
class HostRadio final : public Radio
{
  public:
    void enableLineInput(bool) override {}
    void enable(bool) override {}
    bool setFrequency(float) override { return false; }
    void setSeekCallback(void (*)(void)) override {}
    void seek(SeekDirection) override {}
    void updateSeek() override {}
    bool updateRDS() override { return false; }
    float getFrequency() override { return 87.5f; }
    float getBaseFrequency() override { return 87.5f; }
    float getSpacing() override { return 0.1f; }
    bool isinitialized() override { return false; }
    void clearRDS() override {}
    void setRegion(Region) override {}
    bool isRegionChanged() override { return false; }
    char* getStationName() override { return name_; }

  private:
    char name_[9] = "";
};

class HostBattery final : public Battery
{
  public:
    void enableMonitoring() override {}
    int getLevel() override { return 100; }
    float getVoltage() override { return 4.2f; }
    bool getCharging() override { return false; }
    int getTimeTo() override { return 0; }
    bool getState() override { return true; }
    bool isEmpty() override { return false; }
};

class HostUsbAudio final : public UsbAudio
{
  public:
    void beginFillData() override {}
    void fillChannelData(void*, int, int) override {}
    void finishFillData() override {}
};

class HostUsbMidi final : public UsbMidi
{
  public:
    bool isReadAvailable() override { return false; }
    void read() override {}
    void sendRealTime(MessageType) override {}
    void sendControlChange(uint8_t, uint8_t, uint8_t) override {}
    void sendProgramChange(uint8_t, uint8_t) override {}
    void sendAfterTouch(uint8_t, uint8_t) override {}
    void sendPolyPressure(uint8_t, uint8_t, uint8_t) override {}
    void sendPitchBend(int, uint8_t) override {}
    void sendNoteOn(uint8_t, uint8_t, uint8_t) override {}
    void sendNoteOff(uint8_t, uint8_t, uint8_t) override {}
    void setReceiveActions(MidiReceiveActions* a) override { actions_ = a; }

  private:
    MidiReceiveActions* actions_ = nullptr;
};

class HostUartMidi final : public UartMidi
{
  public:
    void init() override {}
    bool isReadAvailable() override { return false; }
    void read() override {}
    void sendRealTime(MessageType) override {}
    void sendControlChange(uint8_t, uint8_t, uint8_t) override {}
    void sendProgramChange(uint8_t, uint8_t) override {}
    void sendAfterTouch(uint8_t, uint8_t) override {}
    void sendPolyPressure(uint8_t, uint8_t, uint8_t) override {}
    void sendPitchBend(int, uint8_t) override {}
    void sendNoteOn(uint8_t, uint8_t, uint8_t) override {}
    void sendNoteOff(uint8_t, uint8_t, uint8_t) override {}
    void setReceiveActions(MidiReceiveActions* a) override { actions_ = a; }
    void setReceiveNoteOnAction(void (*)(uint8_t, uint8_t, uint8_t)) override {}

  private:
    MidiReceiveActions* actions_ = nullptr;
};

// Not plugged into a computer: no USB classes come up.
class HostUsb final : public Usb
{
  public:
    void init() override {}
    void reset() override {}
    void update() override {}
    void setClassState(ClassType, bool) override {}
    bool getClassState(ClassType) override { return false; }
    bool isAttached() override { return false; }
};

class HostPlatform final : public Platform
{
  public:
    HostPlatform();

    // platforms/imx/source/hardware.cpp initHardware: the display first (the start screen
    // shows while the rest comes up), then the input callbacks.
    void initHardware(void (*startDisplayFunc)(Platform*));
    // PlatformImpl::init and ::update
    void init();
    void update();

    void setPowerMode(bool mode) override;
    void resetMCU() override;
    void runBootloader(char* fileName) override;
    void setPowerButtonCallback(PowerButtonCallback cb) override { powerCallback_ = cb; }
    bool getPowerButtonState() override { return false; }
    // The Mini only stays on if it was started by its power button or a forced start-up
    // (Tracker.cpp startDisplay). Launching the simulator is that start.
    bool readForceStartUp() override { return true; }

    Sgtl5000* getCodecAudio() override { return &codec_; }
    Radio* getRadio() override { return &radio_; }
    SwitchGroup* getButtons() override { return &buttons_; }
    SwitchGroup* getPads() override { return &pads_; }
    Leds* getLeds() override { return &leds_; }
    Battery* getBattery() override { return &battery_; }
    Timer* getTimer() override { return &timer_; }
    Encoder* getEncoder() override { return &encoder_; }
    DisplayDriver* getDisplayDriver() override { return &display_; }
    UsbAudio* getUsbAudio() override { return &usbAudio_; }
    UartMidi* getUartMidi() override { return &uartMidi_; }
    UsbMidi* getUsbMidi() override { return &usbMidi_; }
    ConfigManager* getConfigManager() override { return &config_; }
    FileSystem* getFileSystem() override { return &fileSystem_; }
    CrcCalculator* getCrcCalculator() override { return &crc_; }
    SystemInfo* getSystemInfo() override { return &systemInfo_; }
    Usb* getUsb() override { return &usb_; }

    HostSwitchGroup& buttons() { return buttons_; }
    HostSwitchGroup& pads() { return pads_; }
    HostLeds& leds() { return leds_; }
    HostCodec& codec() { return codec_; }
    DisplayDriverImpl& display() { return display_; }
    void turnEncoder(int16_t steps); // calls the firmware's onPotChange, like the IMX encoder
    void pressPower(bool down);

    // Set when the firmware asks to power off or reset; main.cpp stops (or restarts) the run.
    bool powerOffRequested() const { return powerOff_; }
    bool resetRequested() const { return reset_; }

  private:
    HostSwitchGroup buttons_{ 44 };
    HostSwitchGroup pads_{ 48 };
    HostLeds leds_;
    HostEncoder encoder_;
    HostTimer timer_;
    HostCodec codec_;
    HostRadio radio_;
    HostBattery battery_;
    HostUsbAudio usbAudio_;
    HostUsbMidi usbMidi_;
    HostUartMidi uartMidi_;
    HostUsb usb_;
    DisplayDriverImpl display_;
    FileSystemImpl fileSystem_;
    ConfigManagerImpl config_;
    CrcCalculatorImpl crc_;
    SystemInfo systemInfo_;
    PowerButtonCallback powerCallback_ = nullptr;
    bool powerOff_ = false;
    bool reset_ = false;
};

HostPlatform& hostPlatform();

#endif
