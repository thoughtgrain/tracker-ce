#ifndef LOOPER_MIDI_LINK_H
#define LOOPER_MIDI_LINK_H

// MIDI, both ways, on the jack and on USB.
//
// Out: clock (24 a beat, so 96 a bar), Start when the transport starts and Stop when it
// stops, so other gear follows the looper. The clock is taken from the bar the loops are
// cut to, not from a tempo number, so it can't drift from the audio.
//
// In: Start, Continue and Stop run the transport. Notes work the loops the way the left four
// pads of each row do, so a foot controller or a pad controller can run a set. Program
// changes launch scenes.
//
// What it doesn't do is follow a clock coming in. A loop is recorded audio of a fixed
// length; following another machine's tempo would mean stretching it.

#include "Ui.h"

class Midi;

namespace looper
{

// The notes that work the loops: sixteen from C2 (36), four a loop, in the pads' order.
constexpr int kMidiFirstNote = 36;

class MidiLink
{
  public:
    void init(Ui* ui);
    // Main loop: read what came in. The actions it leads to post commands, which only the
    // main loop may do.
    void update();
    // Audio interrupt, once a block, before the engine renders it.
    void block();

  private:
    static void clockOut();
    static void started();
    static void stopped();
    static void usbRealTime(uint8_t type);
    static void noteOn(uint8_t channel, uint8_t note, uint8_t velocity);
    static void noteOff(uint8_t, uint8_t, uint8_t) {}
    static void program(uint8_t channel, uint8_t number);
    static void ignoreClock() {}
    static void ignorePosition(unsigned) {}
    static void ignoreUsbPosition(uint16_t) {}
    static void control(uint8_t channel, uint8_t number, uint8_t value);
    static void act(Ui&, uint8_t track, int job);
    uint8_t pedal_ = 0; // the footswitch controller's last value, to act on the press only
    void transport(bool run);
    bool wanted(uint8_t channel) const;
    void send(uint8_t type);

    Ui* ui_ = nullptr;
    uint32_t free_ = 0; // the bar position kept here while the transport is stopped
    bool wasRunning_ = false;
    bool sentStart_ = false;
};

} // namespace looper

#endif
