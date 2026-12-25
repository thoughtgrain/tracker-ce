#include "MidiLink.h"

#include "Platform.h"

namespace looper
{

namespace
{
MidiLink* gLink = nullptr;
// The ports keep a pointer to these, so they can't be locals.
UartMidi::MidiReceiveActions gJack;
UsbMidi::MidiReceiveActions gUsb;
} // namespace

void MidiLink::init(Ui* ui)
{
    ui_ = ui;
    gLink = this;
    gJack.noteOn = noteOn;
    gJack.noteOff = noteOff;
    gJack.clock = ignoreClock;
    gJack.start = started;
    gJack.stop = stopped;
    gJack.songPosition = ignorePosition;
    gJack.continueMessage = started;
    gJack.controlChange = control;
    gJack.programChange = program;
    gUsb.realTime = usbRealTime;
    gUsb.noteOn = noteOn;
    gUsb.noteOff = noteOff;
    gUsb.songPosition = ignoreUsbPosition;
    gUsb.controlChange = control;
    gUsb.programChange = program;
    if (UartMidi* jack = ui_->platform->getUartMidi())
        jack->setReceiveActions(&gJack);
    if (UsbMidi* usb = ui_->platform->getUsbMidi())
        usb->setReceiveActions(&gUsb);
}

void MidiLink::update()
{
    // A bounded number a pass: a flood of clock from another machine mustn't hold the panel.
    if (UartMidi* jack = ui_->platform->getUartMidi())
    {
        for (int i = 0; i < 64 && jack->isReadAvailable(); i++)
            jack->read();
    }
    if (UsbMidi* usb = ui_->platform->getUsbMidi())
    {
        for (int i = 0; i < 64 && usb->isReadAvailable(); i++)
            usb->read();
    }
}

void MidiLink::send(uint8_t type)
{
    if (UartMidi* jack = ui_->platform->getUartMidi())
        jack->sendRealTime((Midi::MessageType)type);
    if (UsbMidi* usb = ui_->platform->getUsbMidi())
        usb->sendRealTime((Midi::MessageType)type);
}

void MidiLink::clockOut()
{
    if (gLink != nullptr)
        gLink->send(Midi::kClock);
}

// Interrupt. Nothing here waits or allocates: a send is a byte into the port's buffer.
void MidiLink::block()
{
    if (ui_ == nullptr)
        return;
    const EngineView& view = ui_->engine->view();
    const bool running = view.running.load(std::memory_order_relaxed);
    const bool out = ui_->globals[kMidiClockOut] != 0;
    if (running != wasRunning_)
    {
        wasRunning_ = running;
        if (out)
            send(running ? Midi::kStart : Midi::kStop);
        free_ = 0;
    }
    if (!out)
        return;
    // The bar the loops are cut to, or before there is one, the bar the tempo makes.
    uint32_t bar = view.barFrames.load(std::memory_order_relaxed);
    const bool cut = bar != 0;
    if (!cut)
    {
        const uint32_t tenths = view.tempoTenths.load(std::memory_order_relaxed);
        bar = tenths != 0 ? (uint32_t)(kSampleRate * 2400.0f / (float)tenths) : 0;
    }
    if (bar < (uint32_t)kBlock * 2)
        return;
    uint32_t pos = free_;
    if (running && cut)
        pos = view.barPosition.load(std::memory_order_relaxed) % bar;
    else
        free_ = (free_ + kBlock) % bar;
    const int offset = clockOffset(pos, bar, kBlock);
    if (offset < 0)
        return;
    // The clock goes out at its own moment inside the block, not at the block's edge: a
    // block is 2.9 ms, which a drum machine following along would hear as swing.
    const uint32_t us = (uint32_t)((float)offset * (1000000.0f / kSampleRate));
    ui_->platform->getTimer()->scheduleMidiClockUs(us, clockOut);
}

void MidiLink::transport(bool run)
{
    if (ui_->globals[kMidiTransportIn] == 0)
        return;
    if (ui_->engine->view().running.load() != run)
        ui_->engine->post(Engine::kTransport);
}

void MidiLink::started()
{
    if (gLink != nullptr)
        gLink->transport(true);
}

void MidiLink::stopped()
{
    if (gLink != nullptr)
        gLink->transport(false);
}

void MidiLink::usbRealTime(uint8_t type)
{
    if (type == Midi::kStart || type == Midi::kContinue)
        started();
    else if (type == Midi::kStop)
        stopped();
}

bool MidiLink::wanted(uint8_t channel) const
{
    const int want = ui_->globals[kMidiChannel];
    return ui_->globals[kMidiNotesIn] != 0 && (want == 0 || want == (int)channel);
}

// Sixteen notes from C2, four a loop: record, play or stop, mute, undo. The same four jobs,
// in the same order, as the left four pads of the loop's row on the Loops page. The four
// notes after those do the same jobs on whichever loop is selected, so one footswitch can
// follow the hands.
void MidiLink::noteOn(uint8_t channel, uint8_t note, uint8_t velocity)
{
    if (gLink == nullptr || velocity == 0 || !gLink->wanted(channel))
        return;
    Ui& ui = *gLink->ui_;
    const int at = (int)note - kMidiFirstNote;
    if (at < 0 || at >= kTracks * 4 + 4)
        return;
    const int track = at >= kTracks * 4 ? ui.track : at / 4;
    if (track < ui.trackCount())
        act(ui, (uint8_t)track, at % 4);
}

void MidiLink::act(Ui& ui, uint8_t track, int job)
{
    const TrackView& view = ui.engine->track(track);
    switch (job)
    {
        case 0: ui.engine->post(Engine::kRecord, track); break;
        case 1:
            if (view.length.load() != 0)
                ui.engine->post(Engine::kPlayStop, track);
            break;
        case 2: ui.engine->post(Engine::kMute, track); break;
        default:
            if (view.undo.load() != 0)
                ui.engine->post(Engine::kUndo, track);
            break;
    }
}

// A footswitch that sends a controller: Settings, Pedal CC says which. Pressing it (the value
// going to the top half) is Rec on the selected loop; letting go is nothing, so a momentary
// switch works the way the Rec button does. It doesn't need Notes in: choosing a controller
// is the switch for it. The channel still has to match.
void MidiLink::control(uint8_t channel, uint8_t number, uint8_t value)
{
    if (gLink == nullptr)
        return;
    Ui& ui = *gLink->ui_;
    const int pedal = ui.globals[kPedalCc], want = ui.globals[kMidiChannel];
    if (pedal == 0 || number != pedal || (want != 0 && want != (int)channel))
        return;
    const bool pressed = value >= 64 && gLink->pedal_ < 64;
    gLink->pedal_ = value;
    if (pressed && ui.track < ui.trackCount())
        act(ui, (uint8_t)ui.track, 0);
}

void MidiLink::program(uint8_t channel, uint8_t number)
{
    if (gLink == nullptr || !gLink->wanted(channel) || number >= kScenes)
        return;
    Ui& ui = *gLink->ui_;
    if (ui.engine->scene(number).used.load() != 0)
    {
        ui.engine->post(Engine::kSceneLaunch, 0, number);
        ui.sceneByHand = true;
    }
}

} // namespace looper
