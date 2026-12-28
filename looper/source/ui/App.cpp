#include "App.h"

#include "Platform.h"

#include <cstdio>
#include <cstring>

#ifndef LOOPER_VERSION
#define LOOPER_VERSION "0.1-dev"
#endif

namespace looper
{
namespace
{
constexpr Global kInputSettings[] = { kInputSource, kRadioFreq,  kInputGain, kMonitor,
                                      kMetronome,   kClickLevel, kTempo,     kLatency };

// The radio's driver reports a finished seek through a plain function.
std::atomic<bool> gSeekDone{ false };
void seekDone()
{
    gSeekDone.store(true, std::memory_order_relaxed);
}
constexpr Global kSyncSettings[] = { kMidiClockOut, kMidiTransportIn, kMidiNotesIn, kMidiChannel,
                                     kRecThreshold, kRadioRegion,     kPedalCc };
constexpr int kTopBar = 28;
// The power button changing, for the main loop: 1 went down, 2 came up, 0 nothing new.
std::atomic<int> gPower{ 0 };
constexpr int kLabelTop = 444;
constexpr uint8_t kNoLed = 0xFF;
} // namespace

App::App()
  : input_("Input", kInputSettings, sizeof(kInputSettings) / sizeof(kInputSettings[0]))
  , sync_("Settings", kSyncSettings, sizeof(kSyncSettings) / sizeof(kSyncSettings[0]))
{
    for (auto& e : events_)
        e.store(0);
    memset(ledShadow_, kNoLed, sizeof(ledShadow_));
}

void App::init(Platform* platform, uint8_t* memory, uint32_t bytes)
{
    // The first slice of the loop memory is working room for the screen: decompressing the
    // fonts once, then one lane's waveform picture.
    uint8_t* scratch = memory;
    static_assert(Gfx::kScratchBytes >= HomePage::kScratchBytes + SystemPage::kTestBlock, "scratch too small");
    // Then the sample browser's: one slice of a file being decoded, and the folder list.
    uint8_t* browse = memory + ((Gfx::kScratchBytes + 3) & ~3u);
    // Then the room a project's settings file is read and written in. (It was 16 KB of the
    // Tracker's own memory, which is the scarce kind.)
    uint8_t* projectText =
      browse + ((SampleFile::kWorkBytes + BrowserPage::kMemoryBytes + 3) & ~3u);
    const uint32_t scratchBytes = ((Gfx::kScratchBytes + 3) & ~3u) +
                                  ((SampleFile::kWorkBytes + BrowserPage::kMemoryBytes + 3) & ~3u) +
                                  Project::kTextBytes + Recorder::kWorkBytes +
                                  ((ImportPage::kWorkBytes + 3) & ~3u);
    engine_.init(memory + scratchBytes, bytes - scratchBytes);
    // And the tracker import's: its instruments, a window on a sample, a block of output.
    import_.init(&project_,
                 platform->getFileSystem(),
                 projectText + Project::kTextBytes + Recorder::kWorkBytes);
    recorder_.init(&ui_,
                   platform->getFileSystem(),
                   reinterpret_cast<int16_t*>(projectText + Project::kTextBytes));

    gfx_.init(platform->getDisplayDriver(), platform->getTimer(), scratch);
    home_.init(scratch);
    chain_.attach(&home_);
    steps_.init(&home_);
    focus_.init(&home_);
    edit_.init(&home_);

    ui_.engine = &engine_;
    ui_.gfx = &gfx_;
    ui_.platform = platform;
    midi_.init(&ui_);
    // The platform calls this whenever the power button changes, and calls it without
    // checking that there is one. With none set, the first press of the button jumped to
    // nothing: the Tracker locked up and could not be switched off.
    platform->setPowerButtonCallback(powerButton);
    ui_.reset();
    // The card folder was /Looper before the firmware was called Loopsie. Move it once, before
    // anything opens a file in it, so projects, recordings and presets come along. If both
    // exist, someone put them there: leave both alone.
    if (FileSystem* fs = platform->getFileSystem())
        if (fs->exists("/Looper") && !fs->exists("/Loopsie"))
            fs->rename("/Looper", "/Loopsie");
    pager_.init(&engine_, reels_.init(platform->getFileSystem()) ? &reels_ : nullptr);
    sampleCard_.init(platform->getFileSystem());
    sample_.init(&sampleCard_, browse);
    browser_.init(&project_, &sample_, browse + SampleFile::kWorkBytes);
    project_.init(
      &ui_, platform->getFileSystem(), &pager_, &sample_, reinterpret_cast<char*>(projectText));
    userPresets_.init(platform->getFileSystem());
    userPresets_.load();
    machine_.init(platform->getFileSystem());
    machine_.load(ui_);
    ui_.userPresets = &userPresets_;
    perform_.share(ui_);
    system_.setPager(&pager_);
    log_.init("Loopsie " LOOPER_VERSION,
              (bytes - scratchBytes - Engine::reservedBytes()) / 4);
    system_.setLog(&log_);
    file_.init(&project_);
    system_.init("Loopsie " LOOPER_VERSION, bytes - scratchBytes, scratch + ((HomePage::kScratchBytes + 3) & ~3u));

    Sgtl5000* codec = platform->getCodecAudio();
    codec->setInputType(Sgtl5000::kLineIn);
    // The jack, said out loud: the board's input switch is shared with the radio, and the
    // looper shouldn't depend on where start-up happened to leave it.
    if (Radio* radio = platform->getRadio())
        radio->enableLineInput(false);
    codec->setLineInLevel(0);
    // The codec's output routing, set the way the tracker firmware sets it: what the looper
    // plays goes through the codec's processor to the converter. Selecting the headphone
    // source on its own (what was here before) points the converter at that processor
    // without switching it on, and the outputs carry nothing but their own noise.
    codec->setMasterVolume(0.8f);
    codec->enableHardwareProcessor(true);
    codec->setHeadphoneMuted(false);

    show(&home_);
}

void App::event(EventKind kind, uint8_t index)
{
    const uint32_t w = eventWrite_.load(std::memory_order_relaxed);
    events_[w % kEvents].store((uint16_t)(0x8000 | (kind << 8) | index), std::memory_order_relaxed);
    eventWrite_.store(w + 1, std::memory_order_release);
}

namespace
{
constexpr uint32_t kBlockUs = (uint32_t)((float)kBlock * 1000000.0f / kSampleRate);
}

void App::render(const int16_t* input, int16_t* left, int16_t* right)
{
    Timer* timer = ui_.platform != nullptr ? ui_.platform->getTimer() : nullptr;
    const uint32_t before = timer != nullptr ? timer->micros() : 0;
    midi_.block();
    engine_.render(input, left, right);
    if (timer != nullptr)
    {
        const uint32_t took = timer->micros() - before;
        audioSum_ += took - (audioSum_ >> 6); // a running average over 64 blocks, times 64
        ui_.audioUs.store(audioSum_ >> 6, std::memory_order_relaxed);
        if (took > ui_.audioPeakUs.load(std::memory_order_relaxed))
            ui_.audioPeakUs.store(took, std::memory_order_relaxed);
        if (took > ui_.audioLogPeakUs.load(std::memory_order_relaxed))
            ui_.audioLogPeakUs.store(took, std::memory_order_relaxed);
        // Only this interrupt writes these two, so a plain load and store is enough.
        ui_.audioBlocks.store(ui_.audioBlocks.load(std::memory_order_relaxed) + 1,
                              std::memory_order_relaxed);
        // The load guard. Two costs can be shed a little at a time, so when a block runs
        // close to its time the engine is allowed less of them, and more again once there's
        // room: the sound thins instead of breaking up. Grains go first, four at a time: a
        // cloud with fewer grains is still the same cloud. If that isn't enough (few grains
        // are left, or none were sounding) the Ring's resonators lose their top one, no
        // faster than every eighth tight block, down to four of the eight. They come back
        // first and slowly, one every 64 easy blocks, so the guard doesn't flutter.
        const int sounding = engine_.view().grains.load(std::memory_order_relaxed);
        const int bands = engine_.ringBands();
        if (took > kBlockUs * 85 / 100)
        {
            // The finer tape read is worth up to a tenth of a block with every loop off its
            // speed. It goes before anything that can be heard going.
            engine_.setFineRead(false);
            engine_.setGrainCeiling(sounding > 8 ? sounding - 4 : 4);
            easeHold_ = 0;
            if (sounding <= 16 && ++shedHold_ >= 8)
            {
                // With the bank at its fewest and blocks actually running over, whole
                // devices go: Ring a loop at a time from loop 4, then Grain the same way.
                if (bands > Ring::kFewest)
                    engine_.setRingBands(bands - 1);
                else if (took > kBlockUs)
                    engine_.setLean(engine_.lean() + 1);
                shedHold_ = 0;
            }
        }
        else if (took < kBlockUs * 65 / 100)
        {
            shedHold_ = 0;
            if (!engine_.fineRead() && engine_.lean() == 0 && bands == Ring::kBands)
            {
                // Last to come back, once everything else has: it costs the most to hold.
                if (++easeHold_ >= 64)
                {
                    engine_.setFineRead(true);
                    easeHold_ = 0;
                }
                engine_.setGrainCeiling(engine_.grainCeiling() + 1);
            }
            else if (engine_.lean() > 0 || bands < Ring::kBands)
            {
                // Devices come back before resonators do, both of them slowly. Going takes
                // a block over its time and coming back takes one well under it, so a
                // device that only just doesn't fit stays off and doesn't come and go.
                if (++easeHold_ >= 64)
                {
                    if (engine_.lean() > 0)
                        engine_.setLean(engine_.lean() - 1);
                    else
                        engine_.setRingBands(bands + 1);
                    easeHold_ = 0;
                }
            }
            else
            {
                engine_.setGrainCeiling(engine_.grainCeiling() + 1);
            }
        }
        if (took > kBlockUs)
            ui_.audioOver.store(ui_.audioOver.load(std::memory_order_relaxed) + 1,
                                std::memory_order_relaxed);
    }
}

// The input switch and the radio follow two settings. Tuning waits for the knob to rest, so
// turning through the band doesn't send the radio a command for every station on the way.
void App::updateInput()
{
    // The top half of the Input knob is the codec's own input gain, in its sixteen steps of
    // 1.5 dB (up to +22.5 dB), set here because it's a slow I2C write. The radio comes in
    // far below line level, and gain before the converter is cleaner than gain after it.
    const int knob = ui_.globals[kInputGain];
    const int level = knob > 50 ? (knob - 50) * 15 / 50 : 0;
    if (level != codecLevel_)
    {
        codecLevel_ = level;
        ui_.platform->getCodecAudio()->setLineInLevel(level);
    }
    Radio* radio = ui_.platform->getRadio();
    if (radio == nullptr)
        return;
    const bool wantRadio = ui_.globals[kInputSource] != 0;
    if (wantRadio != radioOn_)
    {
        radioOn_ = wantRadio;
        if (wantRadio)
        {
            radio->enable(true);
            // The driver has no band or channel spacing until it's given a region, and without
            // them it refuses every tune and reads every station back as 0.
            region_ = ui_.globals[kRadioRegion];
            radio->setRegion((Radio::Region)region_);
            radio->setSeekCallback(seekDone);
            radio->enableLineInput(true);
            tuned_ = -1;
            tuneTries_ = 0;
        }
        else
        {
            radio->setSeekCallback(nullptr);
            radio->enableLineInput(false);
            radio->enable(false);
        }
    }
    if (!radioOn_)
        return;
    if (region_ != ui_.globals[kRadioRegion])
    {
        // A new region is a new band and spacing: the station has to be tuned again in it.
        region_ = ui_.globals[kRadioRegion];
        radio->setRegion((Radio::Region)region_);
        tuned_ = -1;
        tuneTries_ = 0;
    }
    radio->updateSeek();
    if (gSeekDone.exchange(false, std::memory_order_relaxed))
    {
        // The radio stopped on a station: that's the setting now.
        // (A read that failed comes back as 0: keep the station there was.)
        const int found = (int)(radio->getFrequency() * 100.0f + 0.5f);
        if (found > 0)
        {
            ui_.setGlobal(kRadioFreq, found);
            tuned_ = ui_.globals[kRadioFreq];
        }
    }
    const int want = ui_.globals[kRadioFreq];
    if (want != wanted_)
    {
        wanted_ = want;
        wantedMs_ = ui_.nowMs;
        tuneTries_ = 0;
    }
    if (want != tuned_ && tuneTries_ < 3 && ui_.nowMs - wantedMs_ >= (tuneTries_ ? 500u : 150u))
    {
        // A tune can fail (the chip didn't answer, or didn't settle in time). Try a few times,
        // half a second apart, and then say so instead of showing a station it isn't on.
        if (radio->setFrequency((float)want * 0.01f))
        {
            // The tuner rounds to its own channels (200 kHz apart in two regions, and the band
            // has edges): show the station it's really on.
            const int on = (int)(radio->getFrequency() * 100.0f + 0.5f);
            if (on > 0)
                ui_.setGlobal(kRadioFreq, on);
            tuned_ = wanted_ = ui_.globals[kRadioFreq];
        }
        else if (++tuneTries_ < 3)
            wantedMs_ = ui_.nowMs;
        else
            ui_.say("The radio isn't answering");
    }
}

void App::show(Page* page)
{
    if (page_ != page)
    {
        if (page_ != nullptr)
            page_->leave(ui_);
        page_ = page;
        page_->enter(ui_);
    }
}

// USB storage: the SD card appears on a computer as a drive, for samples and firmware. It is
// the platform's own mass-storage mode, the one the tracker firmware uses. A card can only
// have one owner, so first everything here lets go of it: the working files of long loops
// are closed, and that is only possible when no loop has audio that lives on the card alone.
void App::usbStart()
{
    FileSystem* fs = ui_.platform->getFileSystem();
    Usb* usb = ui_.platform->getUsb();
    if (usb == nullptr || !fs->isSdCardInserted())
    {
        ui_.say("No SD card");
        return;
    }
    if (project_.busy() || log_.on())
    {
        ui_.say(log_.on() ? "Stop the load log first" : "Wait for the save or load to finish");
        return;
    }
    for (int t = 0; t < kTracks; t++)
    {
        const TrackState state = engine_.track(t).state.load();
        if (pager_.away(t) != 0 || state == TrackState::kRecording || state == TrackState::kLoading)
        {
            ui_.say(pager_.away(t) != 0 ? "A long loop is partly on the card: clear it first"
                                        : "Finish recording first");
            return;
        }
    }
    recorder_.stop();
    pager_.setStore(nullptr);
    pager_.forgetCard();
    for (int t = 0; t < kTracks; t++)
        reels_.discard(t);
    usb->setClassState(Usb::ClassType::kStorage, true);
    usb->reset();
    usbOn_ = true;
    show(&usb_);
}

void App::usbEnd()
{
    if (!usbOn_)
        return;
    Usb* usb = ui_.platform->getUsb();
    usb->setClassState(Usb::ClassType::kStorage, false);
    usb->reset();
    // The computer may have changed anything: mount the card afresh before using it.
    FileSystem* fs = ui_.platform->getFileSystem();
    const bool mounted = fs->remount();
    pager_.setStore(mounted && reels_.init(fs) ? &reels_ : nullptr);
    usbOn_ = false;
    ui_.say(mounted ? "The card is back" : "No SD card");
    show(&file_);
}

void App::powerButton(int down)
{
    gPower.store(down ? 1 : 2);
}

void App::update()
{
    ui_.nowMs = ui_.platform->getTimer()->millis();
    engine_.service();
    // Before anything edits them this pass: a scene launch or a cleared track changed the
    // knobs and locks on the audio side.
    const uint32_t serial = engine_.view().settingsSerial.load();
    if (serial != ui_.settingsSerial)
    {
        ui_.settingsSerial = serial;
        ui_.pull();
    }
    midi_.update();
    song_.run(ui_);
    // Power: hold the button. A press that is let go again does nothing but say so, since
    // loops that are not saved are gone once it is off.
    const int power = gPower.exchange(0);
    if (power == 1)
    {
        powerHeldMs_ = ui_.nowMs != 0 ? ui_.nowMs : 1;
        ui_.say("Keep holding to switch off. Unsaved loops are lost");
    }
    else if (power == 2)
    {
        powerHeldMs_ = 0;
    }
    if (powerHeldMs_ != 0 && ui_.nowMs - powerHeldMs_ >= 1500)
    {
        powerHeldMs_ = 0;
        recorder_.stop(); // the file is closed with its length in it
        // The pads first. The platform's power-off only sends the light driver the levels
        // it already holds, so pads that were lit stayed lit with the Tracker off. Put them
        // all out here and give the driver a moment to send that before the power goes.
        Leds* leds = ui_.platform->getLeds();
        for (int i = 0; i < kPads; i++)
            leds->setLed(i, false, 0);
        memset(ledShadow_, 0, sizeof(ledShadow_));
        powerOffMs_ = ui_.nowMs != 0 ? ui_.nowMs : 1;
    }
    if (powerOffMs_ != 0 && ui_.nowMs - powerOffMs_ >= 250)
        ui_.platform->setPowerMode(false);
    pager_.update(ui_.nowMs);
    recorder_.update();
    if (ui_.go == Ui::kGoUsb || ui_.go == Ui::kGoUsbEnd)
    {
        if (ui_.go == Ui::kGoUsb)
            usbStart();
        else
            usbEnd();
        ui_.go = Ui::kGoNowhere;
    }
    if (ui_.go != Ui::kGoNowhere)
    {
        Page* to = &browser_;
        if (ui_.go == Ui::kGoMidi)
            to = &sync_;
        else if (ui_.go == Ui::kGoInput)
            to = &input_;
        else if (ui_.go == Ui::kGoTemplates)
            to = &templates_;
        else if (ui_.go == Ui::kGoFile)
            to = &file_;
        else if (ui_.go == Ui::kGoScenes)
            to = &scenes_;
        else if (ui_.go == Ui::kGoName)
        {
            nameFrom_ = page_;
            name_.begin(ui_.nameTitle, ui_.nameTarget, ui_.nameMost);
            to = &name_;
        }
        else if (ui_.go == Ui::kGoHome)
            to = &home_;
        else if (ui_.go == Ui::kGoBack)
            to = nameFrom_ != nullptr ? nameFrom_ : static_cast<Page*>(&home_);
        show(to);
        ui_.go = Ui::kGoNowhere;
    }
    // While a computer has the card, nothing that reads or writes it runs.
    const bool busy = usbOn_ ? false : project_.update();
    if (page_ == &browser_ && !busy && !usbOn_)
        browser_.update(ui_);
    if (!usbOn_)
        import_.update(ui_);
    updateInput();
    machine_.update(ui_, !usbOn_ && !busy && !import_.busy());
    if (!usbOn_)
        log_.update(ui_, &pager_, page_->title());

    // While a save, load or copy runs the panel is locked: the engine only promises a loop
    // stays where it is in memory while nobody records or undoes on it.
    const uint32_t write = eventWrite_.load(std::memory_order_acquire);
    if (write - eventRead_ > kEvents)
        eventRead_ = write - kEvents;
    while (eventRead_ != write)
    {
        const uint16_t e = events_[eventRead_ % kEvents].load(std::memory_order_relaxed);
        eventRead_++;
        const EventKind kind = (EventKind)((e >> 8) & 3);
        const uint8_t index = (uint8_t)e;
        const bool down = kind == kButtonDown || kind == kPadDown;
        if (kind == kButtonDown || kind == kButtonUp)
        {
            if (index == kBtnShift)
            {
                ui_.shift = down;
                ui_.shiftMs = ui_.nowMs;
                legendOff_ = false;
            }
            else if (busy)
                ;
            else if (index < kButtonCount)
            {
                // Shift with a key or a button is that combination, not a question about
                // the pads: the page stays on show for the rest of the hold.
                if (down && ui_.shift)
                    legendOff_ = true;
                handleButton((Button)index, down);
            }
        }
        else if (!busy && index < kPads)
        {
            handlePad(index, down);
        }
    }
    const int turned = encoder_.exchange(0, std::memory_order_relaxed);
    if (turned != 0 && ui_.shift)
        legendOff_ = true; // Shift + the encoder needs the page it is turning
    if (turned != 0 && !busy && !page_->encoder(ui_, turned))
        ui_.say("The knob has nothing to turn here");

    if (ui_.nowMs - ledsAtMs_ >= 20)
    {
        ledsAtMs_ = ui_.nowMs;
        updateLeds();
    }
    if (ui_.nowMs - frameAtMs_ >= 33 && gfx_.ready())
    {
        frameAtMs_ = ui_.nowMs;
        drawFrame();
    }
}

// -- the panel ---------------------------------------------------------------------------------
void App::handleButton(Button button, bool down)
{
    // While a computer has the card only this page's End key and the loops' own keys work:
    // every other page reads the card or leads to one that does.
    if (usbOn_ && button > kKey8 && button != kBtnRec && button != kBtnPlay && button != kBtnUp &&
        button != kBtnDown && button != kBtnShift)
    {
        if (down)
            ui_.say("Press End to take the card back first");
        return;
    }
    if (button <= kKey8)
    {
        if (!page_->key(ui_, button, down) && down)
            ui_.say("That key has no job on this page");
        return;
    }
    if (button == kBtnPattern)
    {
        // Held, it turns the pads into the loops' patterns, so it acts as a page key when
        // it's let go and only if no pad was pressed meanwhile.
        if (down)
        {
            patternHeld_ = true;
            patternUsed_ = false;
            patternMs_ = ui_.nowMs;
            memset(patternPads_, 0, sizeof(patternPads_));
            return;
        }
        const bool tapped = patternHeld_ && !patternUsed_;
        patternHeld_ = false;
        // Pattern is the loops; pressed again it's the selected loop on its own, and back.
        if (tapped)
            show(page_ == &home_ ? static_cast<Page*>(&focus_) : &home_);
        return;
    }
    // The arrows belong to the page first; what it leaves is track up/down.
    if (button == kBtnUp || button == kBtnDown || button == kBtnLeft || button == kBtnRight)
    {
        if (page_->button(ui_, button, down))
            return;
        if (!down)
            return;
        const int count = ui_.trackCount();
        if (button == kBtnUp)
            ui_.track = (ui_.track + count - 1) % count;
        else if (button == kBtnDown)
            ui_.track = (ui_.track + 1) % count;
        else
        {
            // A page with nothing of its own for Left and Right: they step into the chain,
            // from its last device or its first, the way they step along it once there.
            chain_.show(button == kBtnLeft ? kDevMix : kDevTape);
            show(&chain_);
        }
        return;
    }
    // Delete is the page's first too: on a page with a cursor it deletes what's under it.
    if ((button == kBtnDelete || button == kBtnCopy || button == kBtnInsert || button == kBtnRec) &&
        page_->button(ui_, button, down))
        return;
    if (!down)
        return;

    switch (button)
    {
        // S.Edit is the loop editor: the loop points.
        case kBtnSampleEdit: show(&edit_); break;
        // Instrument parameters: the loop's modulators, a page of their own, with what each
        // one moves edited right there.
        case kBtnParams:
            chain_.show(kDevMotion);
            show(&chain_);
            break;
        // The three keys a tracker writes a row with write on the loop's steps here.
        // Note is the loop's steps: notes first, and pressed again the two lanes of step
        // effects.
        case kBtnNote:
            if (ui_.shift)
            {
                // Shift: the same steps as lanes along the loops, or as a pattern.
                steps_.togglePattern();
                show(&steps_);
                break;
            }
            steps_.show(page_ == &steps_ ? (Lane)((steps_.lane() + 1) % kLanes) : kLaneNote);
            show(&steps_);
            break;
        // Instrument: the loop's strip, as the Tracker's instrument has its volume, panning
        // and sends: level, pan and what it sends to the shared echo, reverb and Mod. Next to
        // Note and before FX1 and FX2, because that's where it comes when a loop is built.
        case kBtnInstr:
            chain_.show(kDevMix);
            show(&chain_);
            break;
        // The loop's two effects, in the order it runs through them.
        case kBtnFx1:
        case kBtnFx2:
            if (ui_.shift)
            {
                // Shift: the loop's two effects change places, knobs and all.
                const int first = ui_.params[ui_.track][kFx1Type];
                const int second = ui_.params[ui_.track][kFx2Type];
                ui_.setParam(ui_.track, kFx1Type, kFxOff);
                ui_.setParam(ui_.track, kFx2Type, first);
                ui_.setParam(ui_.track, kFx1Type, second);
                char text[48];
                snprintf(text,
                         sizeof(text),
                         "Now %s, then %s",
                         kFxNames[second % kFxKindCount],
                         kFxNames[first % kFxKindCount]);
                ui_.say(text);
            }
            chain_.showFx(ui_, button == kBtnFx1 ? 0 : 1, page_ == &chain_ && !ui_.shift);
            show(&chain_);
            break;
        case kBtnSong:
            // Scenes, and pressed again the song that chains them.
            show(page_ == &scenes_ ? static_cast<Page*>(&song_) : static_cast<Page*>(&scenes_));
            break;
        case kBtnMaster:
            // Master is what all four loops share: the echo, the reverb, and the Mod send's
            // effect, with the master level on the last key of each. Pressed again it walks
            // them. (A loop's own level and sends are on Instr.)
            if (page_ == &master_)
                master_.next(ui_);
            else
                master_.show(MasterPage::kEcho);
            show(&master_);
            break;
        // S.Rec is the input; pressed again, what goes in and out over MIDI.
        case kBtnSampleRec: show(page_ == &input_ ? &sync_ : &input_); break;
        // File is the projects; pressed again, importing a tracker project.
        case kBtnFile: show(page_ == &file_ ? static_cast<Page*>(&import_) : &file_); break;
        case kBtnConfig: show(&system_); break;

        case kBtnRec:
            // Shift + Rec records what comes out, to the card.
            if (ui_.shift)
                recorder_.toggle();
            else
                home_.recordPressed(ui_, ui_.track);
            break;
        case kBtnPlay:
            if (ui_.shift)
                ui_.setGlobal(kMetronome, ui_.globals[kMetronome] ? 0 : 1);
            else
                engine_.post(Engine::kTransport);
            break;
        case kBtnDelete: home_.clearPressed(ui_, ui_.track, ui_.shift); break;
        case kBtnCopy: project_.copyTrack(ui_.track); break;

        // Insert: what Rec puts into the selected loop. The input, the other loops as they
        // sound (bouncing them down into this one), or both.
        case kBtnInsert:
        {
            const int next = (ui_.params[ui_.track][kRecordFrom] + 1) % kRecordFromCount;
            ui_.setParam(ui_.track, kRecordFrom, next);
            static const char* const kFrom[] = { "the input",
                                                 "the other loops",
                                                 "the input and the loops" };
            char text[56];
            snprintf(text, sizeof(text), "Loop %d records %s", ui_.track + 1, kFrom[next]);
            ui_.say(text);
            break;
        }
        case kBtnPerform: show(&perform_); break;
        case kBtnSampleLoad: show(&browser_); break;
        // S.Play: the selected loop on its own; again, everything back.
        // S.Play is how the loop plays, as it is how a sample plays in the tracker firmware:
        // speed, slices, wow, direction. With Shift it solos the loop.
        case kBtnSamplePlay:
            if (ui_.shift)
            {
                ui_.solo();
                break;
            }
            chain_.show(kDevTape);
            show(&chain_);
            break;
        default: break;
    }
}

// A loop's pattern from the pads, with Pattern held. The pad of the pattern the loop is on
// (or is going to) takes it back to the one before: in and out of a variation, or of a
// pattern whose steps overdub, on one pad.
void App::pickPattern(int track, int pattern)
{
    const TrackView& view = engine_.track(track);
    char text[56];
    if (view.length.load() == 0)
    {
        ui_.say("Nothing recorded on this loop yet");
        return;
    }
    const int next = view.patternNext.load();
    const int now = next != 0xFF ? next : view.pattern.load();
    const int to = pattern == now ? patternBack_[track] : pattern;
    if (to != now)
        patternBack_[track] = (uint8_t)now;
    engine_.post(Engine::kSetPattern, (uint8_t)track, to);
    const bool waits = engine_.view().running.load() && engine_.view().barFrames.load() != 0;
    if (to == now)
        snprintf(text, sizeof(text), "Loop %d stays on pattern %d", track + 1, to + 1);
    else
        snprintf(text,
                 sizeof(text),
                 waits ? "Loop %d: pattern %d on the next bar" : "Loop %d: pattern %d",
                 track + 1,
                 to + 1);
    ui_.say(text);
}

// Layering in one press. What it saves: choosing Rec from, starting the take on the bar,
// counting the bars and closing it. The take is as long as the longest loop playing, so
// everything in it has come round once.
void App::bounce(int track)
{
    const EngineView& all = engine_.view();
    const uint32_t bar = all.barFrames.load();
    uint32_t longest = 0;
    for (int t = 0; t < ui_.trackCount(); t++)
    {
        const TrackView& other = engine_.track(t);
        const TrackState state = other.state.load();
        if (t != track && (state == TrackState::kPlaying || state == TrackState::kOverdubbing) &&
            other.length.load() > longest)
            longest = other.length.load();
    }
    if (engine_.track(track).state.load() != TrackState::kEmpty)
        ui_.say("Bounce needs an empty loop: Shift + its Rec pad");
    else if (longest == 0 || bar == 0 || !all.running.load())
        ui_.say("Nothing is playing to bounce");
    else if (all.freeFrames.load() < longest)
        ui_.say("Not enough loop memory for that bounce");
    else
    {
        const int bars = (int)((longest + bar - 1) / bar);
        bounceFrom_[track] = (uint8_t)(ui_.params[track][kRecordFrom] + 1);
        ui_.setParam(track, kRecordFrom, kFromLoops);
        engine_.post(Engine::kBounce, (uint8_t)track, bars);
        char text[56];
        snprintf(text,
                 sizeof(text),
                 "Loop %d: bouncing the others, %d bar%s",
                 track + 1,
                 bars,
                 bars == 1 ? "" : "s");
        ui_.say(text);
    }
}

void App::handlePad(int pad, bool down)
{
    const int track = pad / kPadColumns, column = pad % kPadColumns;
    if (patternHeld_)
    {
        if (column < 4 || track >= ui_.trackCount())
        {
            patternUsed_ = patternUsed_ || down;
            return;
        }
        const uint8_t bit = (uint8_t)(1 << (column - 4));
        const uint8_t others = (uint8_t)(patternPads_[track] & ~bit);
        patternPads_[track] =
          (uint8_t)(down ? patternPads_[track] | bit : patternPads_[track] & ~bit);
        if (!down)
            return;
        patternUsed_ = true;
        if (others != 0 && engine_.track(track).length.load() != 0)
        {
            // Two pads are a span here as everywhere: the loop steps through the patterns
            // from one to the other, a pattern each time it comes round.
            int held = 0;
            while ((others & (1 << held)) == 0)
                held++;
            const int at = column - 4;
            const int low = held < at ? held : at, high = held < at ? at : held;
            engine_.post(Engine::kSetChain, (uint8_t)track, low, high);
            char text[56];
            snprintf(text,
                     sizeof(text),
                     "Loop %d: patterns %d to %d, one a pass",
                     track + 1,
                     low + 1,
                     high + 1);
            ui_.say(text);
            return;
        }
        pickPattern(track, column - 4);
        return;
    }
    if (page_->pad(ui_, track, column, down))
        return;
    if (track >= ui_.trackCount())
    {
        if (down)
        {
            char text[48];
            snprintf(text, sizeof(text), "Loop %d is off: System, Loops", track + 1);
            ui_.say(text);
        }
        return;
    }
    if (down)
        ui_.track = track;
    if (column >= 4)
    {
        // A page with no use of its own for the strips leaves them as the loop's eighths.
        if (!page_->strip(ui_, track, column - 4, down))
            home_.strip(ui_, track, column - 4, down);
        return;
    }
    if (page_->ownsLeft(ui_))
    {
        // Mute is the one of the four that's wanted in the middle of an edit.
        if (ui_.shift && column == 0)
        {
            if (down)
                engine_.post(Engine::kMute, (uint8_t)track);
            return;
        }
        if (!page_->left(ui_, track, column, down) && down)
            ui_.say("That pad has no use here");
        return;
    }
    if (!down)
        return;
    const TrackView& view = engine_.track(track);
    switch (column)
    {
        case 0:
            if (ui_.shift)
                bounce(track);
            else
                home_.recordPressed(ui_, track);
            break;
        case 1:
            if (view.length.load() == 0)
                ui_.say("Nothing recorded on this loop yet");
            else
                engine_.post(Engine::kPlayStop, (uint8_t)track);
            break;
        case 2: engine_.post(Engine::kMute, (uint8_t)track); break;
        case 3:
            if (view.undo.load() == 0)
                ui_.say("Nothing to undo yet");
            else
                engine_.post(Engine::kUndo, (uint8_t)track);
            break;
    }
}

// The left four pads of a row, the same on every page. Off: nothing there. Dim: there, idle.
// Lit: on. Bright: happening now. Blinking: waiting for the bar.
void App::updateLeds()
{
    for (int t = 0; t < kTracks; t++)
    {
        const TrackState state = engine_.track(t).state.load();
        if (bounceFrom_[t] != 0 && state != TrackState::kRecording && state != TrackState::kEmpty)
        {
            ui_.setParam(t, kRecordFrom, bounceFrom_[t] - 1);
            bounceFrom_[t] = 0;
        }
    }
    if (powerOffMs_ != 0)
        return; // switching off: the pads stay dark
    uint8_t want[kPads];
    memset(want, led::kOff, sizeof(want));
    uint8_t strips[kTracks][8];
    memset(strips, led::kOff, sizeof(strips));
    page_->leds(ui_, strips);
    uint8_t grid[kTracks][12];
    memset(grid, led::kOff, sizeof(grid));
    const bool whole = page_->padLeds(ui_, grid);
    const bool own = page_->ownsLeft(ui_);
    uint8_t lefts[kTracks][4];
    memset(lefts, led::kOff, sizeof(lefts));
    if (own)
        page_->leftLeds(ui_, lefts);

    for (int t = 0; t < kTracks; t++)
    {
        const TrackView& view = engine_.track(t);
        const TrackState state = view.state.load();
        uint8_t* row = want + t * kPadColumns;
        const bool loop = view.length.load() > 0 && state != TrackState::kRecording;

        if (state == TrackState::kRecording || state == TrackState::kOverdubbing)
            row[0] = view.closing.load() && ui_.blink(160) ? led::kLit : led::kBright;
        else if (state == TrackState::kCountIn)
            row[0] = ui_.blink(160) ? led::kBright : led::kOff;
        else
            row[0] = led::kDim;
        if (loop)
        {
            row[1] = state == TrackState::kStopped ? led::kDim : led::kLit;
            row[2] = view.muted.load() ? led::kLit : led::kDim;
        }
        const uint8_t undo = view.undo.load();
        row[3] = undo == 2 ? led::kLit : (undo == 1 ? led::kDim : led::kOff);
        memcpy(row + 4, strips[t], 8);
        if (own)
            memcpy(row, lefts[t], 4);
        if (whole)
            memcpy(row, grid[t], 12);
        if (patternHeld_)
        {
            // The pattern the loop is on, and blinking, the one it's going to.
            memset(row, led::kOff, 12);
            const uint8_t next = view.patternNext.load();
            const uint8_t from = view.chainFrom.load(), to = view.chainTo.load();
            for (int p = 0; p < kPatterns && loop; p++)
            {
                row[4 + p] = to != 0xFF && p >= from && p <= to ? led::kLit : led::kDim;
                if (p == next && ui_.blink(160))
                    row[4 + p] = led::kLit;
                if (p == view.pattern.load())
                    row[4 + p] = led::kBright;
            }
        }
    }

    Leds* leds = ui_.platform->getLeds();
    for (int i = 0; i < kPads; i++)
    {
        if (want[i] != ledShadow_[i])
        {
            ledShadow_[i] = want[i];
            leds->setLed(i, want[i] != led::kOff, want[i]);
        }
    }
}

// -- the screen --------------------------------------------------------------------------------
void App::drawTopBar()
{
    const EngineView& view = engine_.view();
    char text[32];
    gfx_.colour(colour::kWhite);
    gfx_.text(kFontBold17, 16, 3, page_->title());
    if (page_ == &edit_)
    {
        // Which loop the editor is on, by number and by name.
        snprintf(text, sizeof(text), "Loop %d  %s", ui_.track + 1, ui_.loopName[ui_.track]);
        gfx_.colour(colour::kMid);
        gfx_.text(kFontRegular14, 90, 6, text);
    }
    if (page_ == &home_ && ui_.projectName[0] != 0)
    {
        gfx_.colour(colour::kMid);
        gfx_.text(kFontRegular14, 90, 6, ui_.projectName);
    }

    if (ui_.nowMs < ui_.hintUntilMs && ui_.hint[0] != 0)
    {
        // What a key just did, or why it did nothing. It takes the bar for a moment.
        gfx_.colour(colour::kAmber);
        gfx_.text(kFontRegular14, Gfx::kWidth - 16, 6, ui_.hint, kRight);
    }
    else
    {
        // The bar, a beat at a time.
        const uint32_t bar = view.barFrames.load();
        const bool running = view.running.load();
        if (bar > 0)
        {
            const uint32_t beat = (uint32_t)((uint64_t)view.barPosition.load() * 4 / bar);
            for (uint32_t b = 0; b < 4; b++)
            {
                gfx_.colour(running && b == beat ? colour::kWhite : colour::kDim);
                gfx_.rect(360 + (int)b * 22, 9, 14, 10);
            }
        }
        if (recorder_.on())
        {
            // The output is going to the card: a red mark and how long for.
            const uint32_t seconds = recorder_.seconds();
            snprintf(text,
                     sizeof(text),
                     "REC %u:%02u",
                     (unsigned)(seconds / 60),
                     (unsigned)(seconds % 60));
            gfx_.colour(colour::kRed);
            gfx_.rect(256, 9, 10, 10);
            gfx_.text(kFontRegular14, 272, 6, text);
        }
        if (!running)
        {
            gfx_.colour(colour::kAmber);
            gfx_.text(kFontRegular14, 470, 6, "Stopped");
        }
        const unsigned tempo = view.tempoTenths.load();
        snprintf(text, sizeof(text), "%u.%u", tempo / 10, tempo % 10);
        gfx_.colour(colour::kText);
        gfx_.text(kFontRegular14, 640, 6, text, kRight);
        const uint32_t seconds = view.freeFrames.load() / 44100;
        // With a card behind it memory isn't the limit, so it isn't shown as one.
        snprintf(text, sizeof(text), pager_.enabled() ? "%u:%02u mem" : "%u:%02u left", (unsigned)(seconds / 60),
                 (unsigned)(seconds % 60));
        gfx_.colour(seconds < 10 && !pager_.enabled() ? colour::kRed : colour::kMid);
        gfx_.text(kFontRegular14, Gfx::kWidth - 16, 6, text, kRight);
    }
    gfx_.colour(colour::kDim);
    gfx_.rect(0, kTopBar - 1, Gfx::kWidth, 1);
}

// The pad grid drawn over the page, four rows of twelve as it is under the hands, with a
// word on each pad for what it does here and, smaller, what it does with Shift. A label is
// where its pad is, so nothing has to say which pad it means.
void App::drawPadLegend()
{
    uint8_t whole[kTracks][12];
    if (!patternHeld_ && page_->padLeds(ui_, whole))
        return; // a page that takes the whole grid draws its own pads (Perform)
    uint8_t level[kTracks][8];
    memset(level, 0, sizeof(level));
    if (!patternHeld_)
        page_->leds(ui_, level);
    constexpr int kCell = 64, kTall = 76, kLeft = 19, kTop = 84;
    gfx_.colour(colour::kBlack);
    gfx_.rect(0, kTopBar, Gfx::kWidth, Gfx::kHeight - kTopBar);
    static const char* const kFixed[4] = { "Rec", "Play", "Mute", "Undo" };
    char said[2][48];
    memset(said, 0, sizeof(said));
    uint8_t leftLevel[kTracks][4];
    memset(leftLevel, 0, sizeof(leftLevel));
    page_->leftLeds(ui_, leftLevel);
    const char* pair = page_->pairHelp(ui_);
    for (int row = 0; row < kTracks; row++)
    {
        char what[2][48], names[2][8][12];
        memset(what, 0, sizeof(what));
        memset(names, 0, sizeof(names));
        bool has[2];
        for (int shifted = 0; shifted < 2; shifted++)
            has[shifted] = !patternHeld_ &&
                           page_->padHelp(ui_, row, shifted != 0, what[shifted], names[shifted]);
        if (patternHeld_)
        {
            has[0] = true;
            snprintf(what[0], sizeof(what[0]), "Which pattern the loop plays");
            const TrackView& view = engine_.track(row);
            for (int n = 0; n < 8 && n < kPatterns && view.length.load() != 0; n++)
            {
                snprintf(names[0][n], sizeof(names[0][n]), "Pat %d", n + 1);
                if (n == view.pattern.load())
                    level[row][n] = led::kBright;
                if (view.chainTo.load() != 0xFF && n >= view.chainFrom.load() &&
                    n <= view.chainTo.load())
                    snprintf(names[1][n], sizeof(names[1][n]), "run");
                if (n == view.patternNext.load())
                    snprintf(names[1][n], sizeof(names[1][n]), "next");
            }
            has[1] = true;
            pair = "Same pad: back to the one before. Two pads: a run, one a pass";
        }
        if (!has[0])
        {
            snprintf(what[0], sizeof(what[0]), "Jump to that eighth of the loop");
            for (int n = 0; n < 8; n++)
                snprintf(names[0][n], sizeof(names[0][n]), "%d/8", n + 1);
            pair = "Two pads in a row: play just that span. With Shift it stays";
        }
        char lefts[4][12];
        memset(lefts, 0, sizeof(lefts));
        const bool own = patternHeld_ || page_->ownsLeft(ui_);
        if (own && !patternHeld_)
            page_->leftHelp(ui_, row, lefts);
        if (row == 0)
            memcpy(said, what, sizeof(said));
        const int y = kTop + row * (kTall + 8);
        for (int c = 0; c < 12; c++)
        {
            const int x = kLeft + c * kCell;
            const char* word = c < 4 ? (own ? lefts[c] : kFixed[c]) : names[0][c - 4];
            // (Under a row's first pad: what Shift makes of it. Mute on a page that has the
            // left four for itself, a bounce where it's Rec on an empty loop.)
            const bool empty = engine_.track(row).state.load() == TrackState::kEmpty;
            const char* first = patternHeld_ ? "" : (own ? "Mute" : (empty ? "Bounce" : ""));
            const char* more = c < 4 ? (c == 0 ? first : "") : (has[1] ? names[1][c - 4] : "");
            const bool lit =
              c >= 4 ? level[row][c - 4] == led::kBright : own && leftLevel[row][c] == led::kBright;
            const bool blank = word[0] == 0 && more[0] == 0;
            gfx_.colour(lit ? colour::kWhite : colour::kPanel);
            gfx_.rect(x, y, kCell - 6, kTall);
            if (!lit)
            {
                gfx_.colour(blank ? colour::kPanel : (c < 4 ? colour::kDim : colour::kMid));
                gfx_.outline(x, y, kCell - 6, kTall);
            }
            gfx_.colour(lit ? colour::kBlack : (c < 4 ? colour::kText : colour::kWhite));
            gfx_.text(kFontRegular12, x + (kCell - 6) / 2, y + 18, word, kCentre);
            gfx_.colour(lit ? colour::kDim : colour::kAmber);
            gfx_.text(kFontRegular12, x + (kCell - 6) / 2, y + 48, more, kCentre);
        }
    }
    // What the right-hand eight are, and in amber what they are with Shift.
    gfx_.colour(colour::kLabel);
    gfx_.text(kFontRegular12,
              kLeft,
              kTop - 22,
              patternHeld_ ? ""
                           : (page_->ownsLeft(ui_) ? "This page's own" : "The loop on that row"));
    if (pair != nullptr)
        gfx_.text(kFontRegular12, kLeft + 4 * kCell, kTop - 46, pair);
    gfx_.colour(colour::kWhite);
    gfx_.text(kFontRegular14, kLeft + 4 * kCell, kTop - 24, said[0]);
    if (said[1][0] != 0)
    {
        gfx_.colour(colour::kAmber);
        gfx_.text(kFontRegular14, Gfx::kWidth - kLeft - 6, kTop - 24, said[1], kRight);
    }
}

void App::drawLabels()
{
    char text[8][14], value[8][14];
    bool lit[8] = {};
    memset(text, 0, sizeof(text));
    memset(value, 0, sizeof(value));
    page_->labels(ui_, text, lit);
    // With values the footer is the Tracker's: taller, each key's name in grey over what it's
    // set to in white.
    const bool tall = page_->values(ui_, value);
    const int top = tall ? kLabelTop - 16 : kLabelTop;

    gfx_.colour(colour::kDim);
    gfx_.rect(0, top - 1, Gfx::kWidth, 1);
    gfx_.colour(colour::kDivider);
    for (int k = 1; k < 8; k++)
        gfx_.rect(k * 100 - 1, top + 9, 2, Gfx::kHeight - top - 14);
    for (int k = 0; k < 8; k++)
    {
        if (text[k][0] == 0)
            continue;
        const int x = k * 100;
        if (tall && value[k][0] != 0)
        {
            gfx_.colour(colour::kLabel);
            gfx_.text(kFontRegular14, x + 50, top + 5, text[k], kCentre);
            gfx_.colour(colour::kWhite);
            gfx_.text(kFontLight17, x + 50, top + 24, value[k], kCentre);
            continue;
        }
        if (lit[k])
        {
            gfx_.colour(colour::kWhite);
            gfx_.rect(x + 4, kLabelTop + 3, 92, 30);
            gfx_.colour(colour::kBlack);
        }
        else
        {
            gfx_.colour(colour::kText);
        }
        gfx_.text(kFontRegular14, x + 50, tall ? top + 17 : kLabelTop + 9, text[k], kCentre);
    }
}

void App::drawFrame()
{
    gfx_.begin();
    drawTopBar();
    if (project_.busy())
    {
        gfx_.colour(colour::kWhite);
        gfx_.text(kFontBold17, 400, 190, project_.status(), kCentre);
        gfx_.colour(colour::kDim);
        gfx_.rect(200, 236, 400, 8);
        gfx_.colour(colour::kWhite);
        gfx_.rect(200, 236, project_.percent() * 4, 8);
        gfx_.colour(colour::kMid);
        gfx_.text(kFontRegular14, 400, 262, "The loops keep playing", kCentre);
    }
    else
    {
        // Shift held a moment: the pad legend, in place of the page. (A quick Shift +
        // something never shows it.) Perform has its pads on screen already.
        uint8_t whole[kTracks][12];
        if (patternHeld_ && (patternUsed_ || ui_.nowMs - patternMs_ > 350))
        {
            drawPadLegend();
        }
        else if (ui_.shift && !legendOff_ && ui_.nowMs - ui_.shiftMs > 350 &&
                 !page_->padLeds(ui_, whole))
        {
            drawPadLegend();
        }
        else
        {
            page_->draw(ui_);
            drawLabels();
        }
    }
    gfx_.end();
}

} // namespace looper
