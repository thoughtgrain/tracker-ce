#include "TrackerRender.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace looper
{
namespace
{
// Where things are in the tracker's files. The structs are written as raw bytes
// (core/source/mtStructs.h, mtSequencer.h); these are their offsets, little-endian.
constexpr uint32_t kProjectTempo = 448, kProjectInterpolate = 1273, kProjectName = 2064;
constexpr uint32_t kPatternTracks = 28;
constexpr uint32_t kInstrumentAt = 16; // the instrument struct, after a 16-byte header
constexpr int kFadeFrames = 44;        // 1 ms: what a cut or a retrigger ends in

// Step effects that are played (mtSequencer.h, strFxConsts).
enum : uint8_t
{
    kFxOff = 1,
    kFxMicro = 2,
    kFxRoll = 3,
    kFxChance = 4,
    kFxBreak = 13,
    kFxTempo = 15,
    kFxSwing = 17,
    kFxVolume = 18,
    kFxGlide = 19,
    kFxGate = 20,
    kFxPosition = 22,
    kFxSlice = 25,
    kFxReverse = 26,
    kFxLowPass = 27,
    kFxHighPass = 28,
    kFxBandPass = 29,
    kFxPan = 31,
    kFxFineTune = 34,
    kFxOverdrive = 38,
    kFxBitDepth = 39,
    kFxTune = 40,
    kFxSlideUp = 41,
    kFxSlideDown = 42,
};

uint16_t u16(const uint8_t* p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}
uint32_t u32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
float f32(const uint8_t* p)
{
    float v;
    const uint32_t bits = u32(p);
    memcpy(&v, &bits, 4);
    return v;
}
float clampf(float v, float low, float high)
{
    return v < low ? low : (v > high ? high : v);
}
// The tracker's volume: 50 is as recorded, each step 0.48 dB, 0 is silence
// (core/AudioEngine/ConstantValues/ampLogarythmicValues.h).
float volumeGain(int v)
{
    if (v <= 0)
        return 0.0f;
    return powf(10.0f, (float)((v > 100 ? 100 : v) - 50) * 0.024f);
}
} // namespace

void TrackerRender::init(ImportCard* card, uint8_t* work)
{
    card_ = card;
    instruments_ = reinterpret_cast<Instrument*>(work);
    work += (kInstruments * sizeof(Instrument) + 3) & ~3u;
    cache_ = reinterpret_cast<int16_t*>(work);
    work += kCacheFrames * 2 * sizeof(int16_t);
    steps_ = work;
    work += kSteps * 8;
    bounds_ = reinterpret_cast<uint32_t*>(work);
}

bool TrackerRender::openProject(const char* folder)
{
    if (strlen(folder) + 40 >= sizeof(folder_))
        return false;
    strcpy(folder_, folder);
    char path[kPath + 32];
    snprintf(path, sizeof(path), "%s/project.mt", folder_);
    if (!card_->open(path))
        return false;
    uint8_t head[16], four[4];
    bool ok = card_->readAt(0, head, 16) == 16 && head[0] == 'M' && head[1] == 'T';
    tempo_ = 130.0f;
    interpolate_ = true;
    if (ok && card_->readAt(kProjectTempo, four, 4) == 4)
    {
        const float t = f32(four);
        if (t >= 10.0f && t <= 999.0f)
            tempo_ = t;
    }
    if (ok && card_->readAt(kProjectInterpolate, four, 1) == 1)
        interpolate_ = four[0] != 0;
    name_[0] = 0;
    if (ok && card_->readAt(kProjectName, name_, 33) == 33)
        name_[33] = 0;
    for (char* c = name_; *c != 0; c++)
    {
        if (*c < 32 || *c > 126)
        {
            *c = 0;
            break;
        }
    }
    card_->close();
    for (int i = 0; i < kInstruments; i++)
        instruments_[i].state = 0;
    cached_ = -1;
    return ok;
}

bool TrackerRender::patternPath(int number, char* out) const
{
    if (number < 1 || number > kPatterns)
        return false;
    snprintf(out, kPath + 32, "%s/patterns/pattern_%02d.mtp", folder_, number);
    return true;
}

bool TrackerRender::patternExists(int number)
{
    char path[kPath + 32];
    return patternPath(number, path) && card_->exists(path);
}

// One track's steps into `steps`, always as 128 steps of 8 bytes, and the pattern's last step.
// A pattern is as long as its first track says (mtSequencer.cpp), whichever track is read.
bool TrackerRender::readTrack(int number, int track, uint8_t* steps, uint8_t& last)
{
    char path[kPath + 32];
    if (!patternPath(number, path) || !card_->open(path))
        return false;
    // Version 6 has 8 bytes a step, 5 and older have 6; 8, 12 or 16 tracks; the checksum at
    // the end isn't always there. The file's size says which.
    const uint32_t size = card_->size();
    int perTrack = 0;
    for (int bytes : { 1025, 769 })
    {
        if (size < kPatternTracks + (uint32_t)bytes * 8)
            continue;
        const uint32_t body = size - kPatternTracks;
        const uint32_t n = body / (uint32_t)bytes, rest = body % (uint32_t)bytes;
        if ((n == 8 || n == 12 || n == 16) && (rest == 0 || rest == 4))
        {
            perTrack = bytes;
            tracksInFile_ = (int)n;
            break;
        }
    }
    bool ok = perTrack != 0 && track < kTracks;
    uint8_t length = 0;
    ok = ok && card_->readAt(kPatternTracks, &length, 1) == 1;
    last = length > 127 ? 127 : length;
    if (ok)
    {
        const uint32_t at = kPatternTracks + (uint32_t)track * (uint32_t)perTrack + 1;
        if (perTrack == 1025)
        {
            ok = card_->readAt(at, steps, kSteps * 8) == kSteps * 8;
        }
        else
        {
            // Six bytes a step: no volume or micro-move column yet.
            for (int s = 0; s < kSteps && ok; s += 16)
            {
                uint8_t raw[16 * 6];
                ok = card_->readAt(at + (uint32_t)s * 6, raw, sizeof(raw)) == (int32_t)sizeof(raw);
                for (int k = 0; k < 16; k++)
                {
                    memcpy(steps + (s + k) * 8, raw + k * 6, 6);
                    steps[(s + k) * 8 + 6] = 0xFF;
                    steps[(s + k) * 8 + 7] = 0xFF;
                }
            }
        }
    }
    card_->close();
    return ok;
}

bool TrackerRender::inspect(int number, PatternInfo& info)
{
    info = PatternInfo();
    for (int t = 0; t < kTracks; t++)
    {
        uint8_t last = 0;
        if (!readTrack(number, t, steps_, last))
            return false;
        info.steps = (uint8_t)(last + 1);
        for (int s = 0; s <= last; s++)
        {
            const Step step = stepAt(s);
            if (step.note < 0)
                continue;
            if (step.instrument < kInstruments)
                info.notes[t]++;
            else
                info.others[t]++;
        }
    }
    info.found = true;
    return true;
}

TrackerRender::Step TrackerRender::stepAt(int index) const
{
    const uint8_t* p = steps_ + index * 8;
    Step s;
    s.note = (int8_t)p[0];
    s.instrument = p[1];
    s.fx[0] = { p[2], p[3] };
    s.fx[1] = { p[4], p[5] };
    s.volume = (int8_t)p[6];
    s.micro = (int8_t)p[7];
    return s;
}

// When each step starts. Tempo, swing and break are the whole pattern's, whichever track
// they're written on, so every track is read for them.
bool TrackerRender::timeline(int number)
{
    uint8_t tempoFx[kSteps] = {}, swingFx[kSteps] = {};
    int breakAt = kSteps;
    uint8_t last = 0;
    for (int t = 0; t < kTracks; t++)
    {
        if (!readTrack(number, t, steps_, last))
            return false;
        for (int s = 0; s <= last; s++)
        {
            const Step step = stepAt(s);
            for (const Fx& fx : step.fx)
            {
                if (fx.type == kFxTempo)
                    tempoFx[s] = fx.value;
                else if (fx.type == kFxSwing)
                    swingFx[s] = fx.value;
                else if (fx.type == kFxBreak && s < breakAt)
                    breakAt = s;
            }
        }
    }
    last_ = breakAt < last ? breakAt : last;
    float bpm = tempo_, swing = 50.0f, at = 0.0f;
    for (int s = 0; s <= last_; s++)
    {
        if (tempoFx[s] > 4)
        {
            bpm = (float)tempoFx[s] * 2.0f;
            skipped_ |= kSkipTempo;
        }
        if (swingFx[s] != 0)
            swing = clampf((float)swingFx[s], 25.0f, 75.0f);
        bounds_[s] = (uint32_t)(at + 0.5f);
        // A step is a sixteenth: 15 s / BPM. Swing makes pairs of them long then short.
        const float share = (s & 1) == 0 ? (swing + 50.0f) * 0.01f : (150.0f - swing) * 0.01f;
        at += (float)kRate * 15.0f / bpm * share;
    }
    bounds_[last_ + 1] = (uint32_t)(at + 0.5f);
    total_ = bounds_[last_ + 1];
    return total_ > 0;
}

// A 16-bit PCM WAV, mono or stereo: where its samples are.
bool TrackerRender::parseWav(Instrument& in)
{
    uint8_t head[12];
    if (card_->readAt(0, head, 12) != 12 || memcmp(head, "RIFF", 4) != 0 ||
        memcmp(head + 8, "WAVE", 4) != 0)
        return false;
    uint32_t at = 12;
    const uint32_t size = card_->size();
    bool format = false;
    while (at + 8 <= size)
    {
        uint8_t chunk[8];
        if (card_->readAt(at, chunk, 8) != 8)
            return false;
        const uint32_t bytes = u32(chunk + 4);
        if (memcmp(chunk, "fmt ", 4) == 0)
        {
            uint8_t fmt[16];
            if (bytes < 16 || card_->readAt(at + 8, fmt, 16) != 16)
                return false;
            const uint16_t kind = u16(fmt), channels = u16(fmt + 2), bits = u16(fmt + 14);
            if ((kind != 1 && kind != 0xFFFE) || channels < 1 || channels > 2 ||
                (bits != 16 && bits != 24 && bits != 32))
                return false;
            in.channels = (uint8_t)channels;
            in.frameBytes = (uint8_t)(bits / 8);
            format = true;
        }
        else if (memcmp(chunk, "data", 4) == 0)
        {
            if (!format)
                return false;
            const uint32_t have = size - (at + 8);
            in.dataAt = at + 8;
            in.frames = (bytes < have ? bytes : have) / ((uint32_t)in.frameBytes * in.channels);
            in.interleaved = 1;
            return in.frames > 1;
        }
        at += 8 + bytes + (bytes & 1);
    }
    return false;
}

bool TrackerRender::loadInstrument(int index)
{
    Instrument& in = instruments_[index];
    if (in.state != 0)
        return in.state == 1;
    in.state = 2;
    char dir[kPath + 32];
    snprintf(dir, sizeof(dir), "%s/instruments", folder_);
    // Today's projects keep an instrument and its audio in one .pti; older ones have an
    // .mti with the audio as a WAV beside it.
    bool pti = card_->findNumbered(dir, index + 1, in.path, kPath);
    char meta[kPath + 64];
    const int wrote = pti ? snprintf(meta, sizeof(meta), "%s", in.path)
                          : snprintf(meta, sizeof(meta), "%s/instrument_%02d.mti", dir, index + 1);
    if (wrote >= (int)sizeof(meta) || !card_->open(meta))
        return false;
    uint8_t raw[16 + 372];
    memset(raw, 0, sizeof(raw));
    const uint32_t fileSize = card_->size();
    const int32_t got = card_->readAt(0, raw, sizeof(raw));
    if (got < 16 + 368 || raw[0] != 'T' || raw[1] != 'I')
    {
        card_->close();
        return false;
    }
    const uint8_t version = raw[8];
    const uint16_t structBytes = u16(raw + 12) == 368 ? 368 : 372;
    const uint8_t* p = raw + kInstrumentAt;
    in.frames = u32(p + 44);
    in.playMode = p[60];
    if (version == 1 && in.playMode > 4)
        in.playMode++;
    in.start = u16(p + 62);
    in.loop1 = u16(p + 64);
    in.loop2 = u16(p + 66);
    in.end = u16(p + 68);
    const uint8_t* env = p + 76; // the amp envelope is the first of the six
    in.envAmount = f32(env);
    in.envDelay = u16(env + 4);
    in.envAttack = u16(env + 6);
    in.envHold = u16(env + 8);
    in.envDecay = u16(env + 10);
    in.envSustain = clampf(f32(env + 12), 0.0f, 1.0f);
    in.envRelease = u16(env + 16);
    in.envLoop = env[18];
    in.envOn = env[19];
    in.cutoff = clampf(f32(p + 244), 0.0f, 1.0f);
    in.resonance = f32(p + 248);
    in.filterType = p[252];
    in.filterOn = p[253];
    in.tune = (int8_t)p[254];
    in.fineTune = (int8_t)p[255];
    in.volume = p[256];
    in.glide = u16(p + 258);
    in.pan = (int16_t)u16(p + 260);
    in.playThru = p[263];
    for (int i = 0; i < 48; i++)
        in.slices[i] = u16(p + 264 + i * 2);
    in.sliceCount = p[360] > 48 ? 48 : p[360];
    in.selectedSlice = p[361];
    in.overdrive = version <= 5 ? 0 : p[369];
    in.bitDepth = version <= 6 ? 16 : p[370];
    in.tuneResample = version <= 7 ? 0 : (int8_t)p[371];
    const bool active = p[0] != 0;
    const uint8_t type = p[4];
    in.channels = 1;
    in.interleaved = 0;
    in.frameBytes = 2;
    bool ok = active && type == 0;
    if (ok && pti)
    {
        // Raw 16-bit audio after the struct and its checksum. Stereo is all of the left,
        // then all of the right (fileManagerInstrument.cpp).
        in.dataAt = kInstrumentAt + structBytes + 4;
        const uint32_t bytes = fileSize > in.dataAt ? fileSize - in.dataAt : 0;
        if (in.frames != 0 && bytes == in.frames * 4)
            in.channels = 2;
        else if (bytes != in.frames * 2)
            in.frames = bytes / 2;
        ok = in.frames > 1;
        card_->close();
    }
    else if (ok)
    {
        card_->close();
        ok = snprintf(in.path, kPath, "%s/samples/instr%02d.wav", folder_, index + 1) < kPath &&
             card_->open(in.path) && parseWav(in);
        card_->close();
    }
    else
    {
        card_->close();
    }
    if (!ok)
        return false;
    if (in.playMode == 6)
        skipped_ |= kSkipWavetable;
    if (in.playMode == 7)
        skipped_ |= kSkipGranular;
    if (in.playMode > 5)
        return false;
    in.state = 1;
    return true;
}

void TrackerRender::fill(uint32_t base)
{
    const Instrument& in = instruments_[cached_];
    cacheBase_ = base;
    cacheCount_ = in.frames - base < kCacheFrames ? in.frames - base : kCacheFrames;
    int16_t* left = cache_;
    int16_t* right = cache_ + kCacheFrames;
    if (!in.interleaved)
    {
        if (card_->readAt(in.dataAt + base * 2, left, cacheCount_ * 2) !=
            (int32_t)(cacheCount_ * 2))
            memset(left, 0, cacheCount_ * 2);
        if (in.channels == 2 &&
            card_->readAt(in.dataAt + (in.frames + base) * 2, right, cacheCount_ * 2) !=
              (int32_t)(cacheCount_ * 2))
            memset(right, 0, cacheCount_ * 2);
        return;
    }
    // A WAV: a few hundred frames at a time through a small buffer, keeping the top 16 bits.
    const uint32_t frameBytes = (uint32_t)in.frameBytes * in.channels;
    alignas(4) uint8_t raw[1024];
    const uint32_t most = sizeof(raw) / frameBytes;
    for (uint32_t done = 0; done < cacheCount_;)
    {
        const uint32_t n = cacheCount_ - done < most ? cacheCount_ - done : most;
        if (card_->readAt(in.dataAt + (base + done) * frameBytes, raw, n * frameBytes) !=
            (int32_t)(n * frameBytes))
            memset(raw, 0, n * frameBytes);
        for (uint32_t i = 0; i < n; i++)
        {
            const uint8_t* f = raw + i * frameBytes + (in.frameBytes - 2);
            left[done + i] = (int16_t)u16(f);
            if (in.channels == 2)
                right[done + i] = (int16_t)u16(f + in.frameBytes);
        }
        done += n;
    }
}

int16_t TrackerRender::sampleAt(uint32_t frame, int channel)
{
    const Instrument& in = instruments_[cached_];
    if (frame >= in.frames)
        return 0;
    if (frame < cacheBase_ || frame >= cacheBase_ + cacheCount_)
    {
        // Going down the sample, the window is put so this frame is near its top.
        uint32_t base = frame;
        if (dir_ < 0)
            base = frame + 2 >= kCacheFrames ? frame + 2 - kCacheFrames : 0;
        fill(base);
    }
    return cache_[(channel != 0 && in.channels == 2 ? kCacheFrames : 0) + (frame - cacheBase_)];
}

// What the effects on the track say a parameter is right now, or -1. Slot 0 wins when both
// slots set the same thing (mtAudioEngine.h).
int TrackerRender::fxValue(uint8_t type) const
{
    for (const Fx& fx : active_)
    {
        if (fx.type == type)
            return fx.value;
    }
    return -1;
}

void TrackerRender::setFilter()
{
    const Instrument& in = instruments_[instrument_];
    float cutoff = in.cutoff;
    filterOn_ = in.filterOn != 0;
    filterType_ = in.filterType;
    static const uint8_t kinds[3] = { kFxLowPass, kFxHighPass, kFxBandPass };
    for (int slot = 1; slot >= 0; slot--)
    {
        for (int k = 0; k < 3; k++)
        {
            if (active_[slot].type == kinds[k])
            {
                filterOn_ = true;
                filterType_ = k;
                cutoff = clampf((float)active_[slot].value * 0.01f, 0.0f, 1.0f);
            }
        }
    }
    // filter_variable: a state-variable filter run twice a sample.
    float hz = 20.0f * powf(2.0f, (float)(int)(cutoff * 477.0f) * (1.0f / 50.0f));
    const float top = (float)kRate / 2.5f;
    hz = hz > top ? top : hz;
    f_ = 2.0f * sinf(3.14159265f * hz / (2.0f * (float)kRate));
    damp_ = 1.0f / clampf(in.resonance + 0.7f, 0.7f, 5.0f);
}

// Everything that can change while a note rings: volume, pan, filter, drive, pitch.
void TrackerRender::applyLive()
{
    if (instrument_ < 0)
        return;
    const Instrument& in = instruments_[instrument_];
    int volume = fxValue(kFxVolume);
    if (volume < 0)
        volume = stepVolume_ >= 0 ? stepVolume_ : in.volume;
    if (rollKind_ == 1 || rollKind_ == 2)
        volume = rollVolume_;
    const int panFx = fxValue(kFxPan);
    const float pan = clampf((float)(panFx >= 0 ? panFx : in.pan), 0.0f, 100.0f);
    const float gain = volumeGain(volume);
    gainL_ = gain * (pan > 50.0f ? (100.0f - pan) * 0.02f : 1.0f);
    gainR_ = gain * (pan < 50.0f ? pan * 0.02f : 1.0f);
    setFilter();
    const int drive = fxValue(kFxOverdrive);
    const int od = drive >= 0 ? drive : in.overdrive;
    drive_ = od > 0 ? (float)(od * 8 + 128) * (1.0f / 256.0f) : 0.0f;
    const int bitsFx = fxValue(kFxBitDepth);
    int bits = bitsFx >= 4 ? bitsFx : in.bitDepth;
    bits = bits < 4 ? 4 : (bits > 16 ? 16 : bits);
    bitMask_ = 0xFFFF & ~((1 << (16 - bits)) - 1);
}

void TrackerRender::trigger(int note, bool rolled)
{
    const Instrument& in = instruments_[instrument_];
    if (cached_ != instrument_)
    {
        card_->close();
        if (!card_->open(in.path))
        {
            skipped_ |= kSkipMissing;
            sounding_ = false;
            return;
        }
        cached_ = instrument_;
        cacheCount_ = 0;
    }
    note_ = note;
    // Pitch (play_memory.cpp): note 60 is the sample as recorded.
    const int tuneFx = fxValue(kFxTune);
    const int tune = (tuneFx >= 0 ? tuneFx - 24 : in.tune) + in.tuneResample;
    int n = (in.playMode == 5 ? 60 : note) + tune;
    n = n < 0 ? 0 : (n > 119 ? 119 : n);
    float ratio = powf(2.0f, (float)(n - 60) * (1.0f / 12.0f));
    const int fineFx = fxValue(kFxFineTune);
    const float fine =
      fineFx >= 0 ? clampf((float)fineFx - 99.0f, -100.0f, 100.0f) : (float)in.fineTune;
    if (fine != 0.0f)
    {
        const float neighbour = ratio * (fine > 0.0f ? 1.0594631f : 0.9438743f);
        ratio += fabsf(fine) * 0.01f * (neighbour - ratio);
    }
    const int glideFx = fxValue(kFxGlide);
    float glideMs = (float)in.glide;
    if (glideFx >= 0)
        glideMs = glideFx <= 50 ? (float)glideFx * 20.0f : 1000.0f + (float)(glideFx - 50) * 280.0f;
    if (glideMs > 0.0f && havePrevious_ && !rolled)
    {
        ratioTarget_ = ratio;
        ratioLeft_ = (uint32_t)(glideMs * 0.001f * (float)kRate) + 1;
        ratioStep_ = (ratioTarget_ - ratio_) / (float)ratioLeft_;
    }
    else
    {
        ratio_ = ratioTarget_ = ratio;
        ratioLeft_ = 0;
    }
    havePrevious_ = true;
    for (uint8_t kind : { (uint8_t)kFxSlideUp, (uint8_t)kFxSlideDown })
    {
        const int slide = fxValue(kind);
        if (slide >= 0 && !rolled && stepLength_ != 0)
        {
            ratioTarget_ =
              ratio_ *
              powf(2.0f, (kind == kFxSlideUp ? 1.0f : -1.0f) * (float)slide * (1.0f / 192.0f));
            ratioLeft_ = stepLength_;
            ratioStep_ = (ratioTarget_ - ratio_) / (float)ratioLeft_;
        }
    }

    // Where it plays (play_memory*.cpp). Points are 0..65535 of the sample's length.
    const auto point = [&in](uint32_t p) { return (uint32_t)((uint64_t)p * in.frames / 65535u); };
    mode_ = in.playMode;
    looping_ = false;
    if (mode_ == 4 || mode_ == 5)
    {
        int slice = in.selectedSlice;
        const int sliceFx = fxValue(kFxSlice);
        if (mode_ == 5)
            slice = note - 24;
        else if (sliceFx >= 0 && in.sliceCount > 0)
            slice = sliceFx % in.sliceCount;
        if (in.sliceCount == 0)
        {
            regionStart_ = 0;
            regionEnd_ = in.frames;
        }
        else
        {
            slice = slice < 0 ? 0 : (slice >= in.sliceCount ? in.sliceCount - 1 : slice);
            regionStart_ = point(in.slices[slice]);
            regionEnd_ =
              slice + 1 < in.sliceCount && !in.playThru ? point(in.slices[slice + 1]) : in.frames;
        }
    }
    else
    {
        uint32_t start = in.start, end = in.end, loop1 = in.loop1, loop2 = in.loop2;
        const int positionFx = fxValue(kFxPosition);
        if (positionFx >= 0)
        {
            // Position moves the start, and the loop with it.
            const uint32_t to = (uint32_t)positionFx * 65535u / 100u;
            const int32_t shift = (int32_t)to - (int32_t)start;
            start = to;
            const auto moved = [shift](uint32_t p)
            {
                const int32_t v = (int32_t)p + shift;
                return (uint32_t)(v < 0 ? 0 : (v > 65535 ? 65535 : v));
            };
            loop1 = moved(loop1);
            loop2 = moved(loop2);
            end = end < start + 1 ? 65535u : end;
        }
        regionStart_ = point(start);
        regionEnd_ = mode_ == 0 ? point(end) : point(loop2);
        loopLow_ = point(loop1);
        loopHigh_ = point(loop2);
        looping_ = mode_ != 0 && loopHigh_ > loopLow_ + 1;
        if (mode_ != 0 && !looping_)
            regionEnd_ = point(end);
    }
    if (regionEnd_ > in.frames)
        regionEnd_ = in.frames;
    if (regionStart_ + 1 >= regionEnd_)
    {
        sounding_ = false;
        return;
    }
    dir_ = 1;
    pos_ = (int64_t)regionStart_ << 32;
    if (fxValue(kFxReverse) > 0)
    {
        // Reverse: from the end, down to the start, once.
        dir_ = -1;
        looping_ = false;
        pos_ = (int64_t)(regionEnd_ - 1) << 32;
    }
    // The amp envelope (effect_envelope.cpp): straight lines, in milliseconds.
    if (in.envOn && !in.envLoop)
    {
        stage_ = 0;
        stageLeft_ = (uint32_t)in.envDelay * kRate / 1000u;
        levelStep_ = 0.0f;
        level_ = rolled ? level_ : 0.0f;
        if (stageLeft_ == 0)
        {
            stage_ = 1;
            stageLeft_ = (uint32_t)in.envAttack * kRate / 1000u + 8;
            levelStep_ = (in.envAmount - level_) / (float)stageLeft_;
        }
    }
    else
    {
        if (in.envOn)
            skipped_ |= kSkipEnvelope; // an LFO on the volume: played flat
        stage_ = 4;
        stageLeft_ = 0;
        level_ = 1.0f;
        levelStep_ = 0.0f;
    }
    low_[0] = low_[1] = band_[0] = band_[1] = 0.0f;
    sounding_ = true;
    fadeLeft_ = 0;
    applyLive();
    gainNowL_ = gainL_;
    gainNowR_ = gainR_;
}

// kind: -2 fade, -3 cut, -4 the instrument's own release.
void TrackerRender::noteOff(int kind)
{
    if (!sounding_ || instrument_ < 0)
        return;
    const Instrument& in = instruments_[instrument_];
    const bool enveloped = in.envOn && !in.envLoop;
    if (kind == -3 || (!enveloped && kind != -2))
    {
        fadeLeft_ = kFadeFrames;
        return;
    }
    const uint32_t ms = kind == -2 ? 300u : in.envRelease;
    stage_ = 5;
    stageLeft_ = ms * kRate / 1000u + 8;
    levelStep_ = -level_ / (float)stageLeft_;
}

void TrackerRender::applyStep(int index)
{
    const Step step = stepAt(index);
    const bool note = step.note >= 0;
    // Chance decides the whole step: fail and nothing on it happens.
    for (const Fx& fx : step.fx)
    {
        if (fx.type != kFxChance || !note)
            continue;
        bool play = true;
        const int v = fx.value;
        if (v <= 100)
        {
            random_ = random_ * 1664525u + 1013904223u;
            play = (int)((random_ >> 16) % 100u) < v;
        }
        else if (v == 101)
            play = lastChance_;
        else if (v == 102)
            play = !lastChance_;
        else if (v <= 174)
        {
            const int i = (v - 103) % 36, first = 1 + i / 6, second = 1 + i % 6;
            const int at = chanceCount_ % (first + second);
            play = v <= 138 ? at < first : at >= first;
            chanceCount_++;
        }
        lastChance_ = play;
        if (!play)
            return;
    }
    // Effects: a note replaces both slots with its own (empty clears). On a step without
    // one, a new effect takes its slot and Off empties it.
    for (int slot = 0; slot < 2; slot++)
    {
        const Fx fx = step.fx[slot];
        switch (fx.type)
        {
            case 5:
            case 6:
            case 7:
            case 16: skipped_ |= kSkipRandom; break;
            case 14:
            case 21: skipped_ |= kSkipChord; break;
            case 23:
            case 24:
            case 33:
            case 35:
            case 36: skipped_ |= kSkipLfo; break;
            case 30:
            case 32: skipped_ |= kSkipSends; break;
            default: break;
        }
        if (note || fx.type == kFxOff)
            active_[slot] = fx.type == kFxOff ? Fx{ 0, 0 } : fx;
        else if (fx.type != 0)
            active_[slot] = fx;
    }
    if (step.volume >= 0)
        stepVolume_ = step.volume;
    else if (step.volume == -2 || note)
        stepVolume_ = -1;

    const uint32_t length = bounds_[index + 1] - bounds_[index];
    if (step.note == -2 || step.note == -3 || step.note == -4)
    {
        rollEvery_ = 0;
        rollKind_ = 0;
        noteOff(step.note);
        return;
    }
    stepLength_ = length;
    if (!note)
    {
        applyLive();
        // Slide: the pitch moves that many 16ths of a semitone over this step.
        for (const Fx& fx : step.fx)
        {
            if ((fx.type == kFxSlideUp || fx.type == kFxSlideDown) && sounding_)
            {
                ratioTarget_ = ratio_ * powf(2.0f,
                                             (fx.type == kFxSlideUp ? 1.0f : -1.0f) *
                                               (float)fx.value * (1.0f / 192.0f));
                ratioLeft_ = length;
                ratioStep_ = (ratioTarget_ - ratio_) / (float)ratioLeft_;
            }
        }
        if (fxValue(kFxReverse) >= 0 && sounding_)
            dir_ = fxValue(kFxReverse) > 0 ? -1 : 1;
        return;
    }
    rollEvery_ = 0;
    rollKind_ = 0;
    if (step.instrument >= kInstruments || !loadInstrument(step.instrument))
    {
        // A MIDI note, or an instrument that can't be played: the sample ringing gets its off.
        if (step.instrument < kInstruments && instruments_[step.instrument].playMode <= 5)
            skipped_ |= kSkipMissing;
        noteOff(-4);
        return;
    }
    // Roll: the note again every so many 48ths of a step, until the next note or off.
    for (const Fx& fx : step.fx)
    {
        if (fx.type == kFxRoll && fx.value % 9 != 0)
        {
            static const uint8_t period[9] = { 0, 48, 24, 16, 12, 8, 6, 4, 3 };
            rollEvery_ = length * period[fx.value % 9] / 48u;
            rollEvery_ = rollEvery_ < 64 ? 64 : rollEvery_;
            rollKind_ = fx.value / 9;
            rollAt_ = now_ + rollEvery_;
            rollNote_ = step.note;
        }
        if (fx.type == kFxGate)
            offAt_ = now_ + length * (uint32_t)(fx.value > 100 ? 100 : fx.value) * 47u / 4800u + 1;
    }
    pendingNote_ = step.note;
    pendingInstrument_ = step.instrument;
    pendingRolled_ = false;
    rollVolume_ = stepVolume_ >= 0 ? stepVolume_ : instruments_[step.instrument].volume;
    // A note over one still sounding: that one fades for a millisecond first, as on the tracker.
    startAt_ = now_;
    if (sounding_)
    {
        if (fadeLeft_ == 0)
            fadeLeft_ = kFadeFrames;
        startAt_ = now_ + fadeLeft_;
    }
}

void TrackerRender::voice(int16_t* out, uint32_t frames)
{
    for (uint32_t i = 0; i < frames; i++, out += 2)
    {
        if (!sounding_)
        {
            out[0] = out[1] = 0;
            continue;
        }
        const Instrument& in = instruments_[instrument_];
        if (ratioLeft_ != 0)
        {
            ratio_ += ratioStep_;
            if (--ratioLeft_ == 0)
                ratio_ = ratioTarget_;
        }
        const uint32_t whole = (uint32_t)(pos_ >> 32);
        float l, r;
        if (interpolate_)
        {
            const float frac = (float)((uint32_t)pos_ >> 8) * (1.0f / 16777216.0f);
            const uint32_t next = whole + 1 < in.frames ? whole + 1 : whole;
            const float a = sampleAt(whole, 0), b = sampleAt(next, 0);
            l = a + (b - a) * frac;
            r = l;
            if (in.channels == 2)
            {
                const float c = sampleAt(whole, 1), d = sampleAt(next, 1);
                r = c + (d - c) * frac;
            }
        }
        else
        {
            l = sampleAt(whole, 0);
            r = in.channels == 2 ? sampleAt(whole, 1) : l;
        }
        // On along the sample, and round its loop.
        pos_ += (int64_t)(ratio_ * 4294967296.0f) * dir_;
        const int64_t high = (int64_t)(looping_ ? loopHigh_ : regionEnd_) << 32;
        const int64_t lowEdge = (int64_t)(looping_ && mode_ != 1 ? loopLow_ : regionStart_) << 32;
        if (dir_ > 0 && pos_ >= high)
        {
            if (!looping_)
                sounding_ = false;
            else if (mode_ == 1)
                pos_ = ((int64_t)loopLow_ << 32) + (pos_ - high);
            else
            {
                dir_ = -1;
                pos_ = high - (1ll << 32);
            }
        }
        else if (dir_ < 0 && pos_ < lowEdge)
        {
            if (!looping_)
                sounding_ = false;
            else if (mode_ == 2)
                pos_ = high - (1ll << 32); // backward: from the top again
            else
            {
                dir_ = 1;
                pos_ = lowEdge;
            }
        }
        // Envelope: delay, attack, hold, decay, sustain; release from wherever it was.
        if (stage_ != 4)
        {
            level_ += levelStep_;
            if (stageLeft_ == 0 || --stageLeft_ == 0)
            {
                if (stage_ == 0)
                {
                    stage_ = 1;
                    stageLeft_ = (uint32_t)in.envAttack * kRate / 1000u + 8;
                    levelStep_ = (in.envAmount - level_) / (float)stageLeft_;
                }
                else if (stage_ == 1)
                {
                    level_ = in.envAmount;
                    stage_ = 2;
                    stageLeft_ = (uint32_t)in.envHold * kRate / 1000u + 1;
                    levelStep_ = 0.0f;
                }
                else if (stage_ == 2)
                {
                    stage_ = 3;
                    stageLeft_ = (uint32_t)in.envDecay * kRate / 1000u + 8;
                    levelStep_ = (in.envSustain * in.envAmount - level_) / (float)stageLeft_;
                }
                else if (stage_ == 3)
                {
                    level_ = in.envSustain * in.envAmount;
                    stage_ = 4;
                    levelStep_ = 0.0f;
                    if (level_ <= 0.0f)
                        sounding_ = false;
                }
                else
                {
                    level_ = 0.0f;
                    sounding_ = false;
                }
            }
        }
        float fade = 1.0f;
        if (fadeLeft_ != 0)
        {
            fade = (float)fadeLeft_ * (1.0f / kFadeFrames);
            if (--fadeLeft_ == 0)
                sounding_ = false;
        }
        float v[2] = { l * level_, r * level_ };
        gainNowL_ += (gainL_ - gainNowL_) * 0.02f;
        gainNowR_ += (gainR_ - gainNowR_) * 0.02f;
        for (int c = 0; c < 2; c++)
        {
            float x = v[c];
            if (bitMask_ != 0xFFFF)
                x = (float)(int16_t)((int)clampf(x, -32768.0f, 32767.0f) & bitMask_);
            if (drive_ > 0.0f)
            {
                // The tracker's soft clip: three times up to a quarter of full scale, a
                // curve to a half, flat above.
                const float a = fabsf(x) * drive_ * (1.0f / 32768.0f);
                const float y =
                  a < 0.25f ? a * 3.0f : (a < 0.5f ? 1.0f - 4.0f * (0.5f - a) * (0.5f - a) : 1.0f);
                x = (x < 0.0f ? -y : y) * 32767.0f;
            }
            if (filterOn_)
            {
                float out2 = 0.0f;
                for (int twice = 0; twice < 2; twice++)
                {
                    low_[c] += f_ * band_[c];
                    const float highPass = x - low_[c] - damp_ * band_[c];
                    band_[c] += f_ * highPass;
                    out2 = filterType_ == 0 ? low_[c] : (filterType_ == 1 ? highPass : band_[c]);
                }
                x = out2;
            }
            x *= (c == 0 ? gainNowL_ : gainNowR_) * fade;
            out[c] = (int16_t)clampf(x, -32768.0f, 32767.0f);
        }
    }
}

uint32_t TrackerRender::nextEvent() const
{
    uint32_t at = !stepApplied_ ? triggerAt_ : bounds_[step_ + 1];
    if (pendingNote_ >= 0 && startAt_ < at)
        at = startAt_;
    if (offAt_ != 0 && offAt_ < at)
        at = offAt_;
    if (rollEvery_ != 0 && rollAt_ < at)
        at = rollAt_;
    return at < now_ ? now_ : at;
}

bool TrackerRender::begin(int pattern, int track)
{
    skipped_ = 0;
    if (track < 0 || track >= kTracks || !timeline(pattern))
        return false;
    uint8_t last = 0;
    if (!readTrack(pattern, track, steps_, last))
        return false;
    pass_ = 0;
    step_ = 0;
    now_ = 0;
    stepApplied_ = stepTimed_ = false;
    offAt_ = 0;
    rollEvery_ = 0;
    rollKind_ = 0;
    pendingNote_ = -1;
    active_[0] = active_[1] = Fx{ 0, 0 };
    stepVolume_ = -1;
    lastChance_ = true;
    chanceCount_ = 0;
    instrument_ = -1;
    sounding_ = false;
    havePrevious_ = false;
    cached_ = -1;
    return true;
}

// The pattern is run twice. The first time nothing is kept: it's there so that what's still
// ringing at the end of the pattern is ringing at the start of the loop, as it is when the
// tracker comes round to the pattern again.
bool TrackerRender::render(int16_t* out, uint32_t frames, uint32_t& got)
{
    got = 0;
    uint32_t work = 0;
    while (work < frames)
    {
        if (step_ > last_)
        {
            if (pass_ == 1)
                return false;
            pass_ = 1;
            step_ = 0;
            stepApplied_ = stepTimed_ = false;
            // What was due after the end is due that long after the start.
            const auto carried = [this](uint32_t at)
            { return at == 0 ? 0u : (at > total_ ? at - total_ : 1u); };
            offAt_ = carried(offAt_);
            rollAt_ = carried(rollAt_);
            startAt_ = carried(startAt_);
            now_ = 0;
        }
        if (!stepTimed_)
        {
            // A new step: when it acts. Micro-move (the column, or the effect) makes it late.
            const Step step = stepAt(step_);
            int micro = step.micro;
            for (const Fx& fx : step.fx)
                micro = fx.type == kFxMicro ? fx.value : micro;
            const uint32_t length = bounds_[step_ + 1] - bounds_[step_];
            triggerAt_ = bounds_[step_];
            if (micro >= 0)
                triggerAt_ +=
                  length * (uint32_t)(1 + (micro > 100 ? 101 : micro + 1) * 47 / 100) / 48u;
            stepTimed_ = true;
        }
        const uint32_t next = nextEvent();
        if (next > now_)
        {
            const uint32_t n = next - now_ < frames - work ? next - now_ : frames - work;
            // The first pass writes over the start of the buffer and none of it is kept.
            voice(out + (pass_ == 1 ? got * 2 : 0), n);
            now_ += n;
            work += n;
            got += pass_ == 1 ? n : 0;
            continue;
        }
        if (pendingNote_ >= 0 && startAt_ <= now_)
        {
            instrument_ = pendingInstrument_;
            const int note = pendingNote_;
            pendingNote_ = -1;
            trigger(note, pendingRolled_);
        }
        else if (offAt_ != 0 && offAt_ <= now_)
        {
            offAt_ = 0;
            rollEvery_ = 0;
            noteOff(-4);
        }
        else if (rollEvery_ != 0 && rollAt_ <= now_)
        {
            rollAt_ = now_ + rollEvery_;
            if (rollKind_ == 1)
                rollVolume_ = rollVolume_ > 6 ? rollVolume_ - 6 : 0;
            else if (rollKind_ == 2)
                rollVolume_ = rollVolume_ < 94 ? rollVolume_ + 6 : 100;
            else if (rollKind_ == 3)
                rollNote_ = rollNote_ > 0 ? rollNote_ - 1 : 0;
            else if (rollKind_ == 4)
                rollNote_ = rollNote_ < 127 ? rollNote_ + 1 : 127;
            else if (rollKind_ == 5)
            {
                random_ = random_ * 1664525u + 1013904223u;
                rollNote_ = rollNote_ + (int)((random_ >> 16) % 25u) - 12;
                rollNote_ = rollNote_ < 0 ? 0 : (rollNote_ > 127 ? 127 : rollNote_);
            }
            if (instrument_ >= 0 && pendingNote_ < 0)
                trigger(rollNote_, true);
        }
        else if (!stepApplied_)
        {
            stepApplied_ = true;
            applyStep(step_);
        }
        else
        {
            step_++;
            stepApplied_ = stepTimed_ = false;
        }
    }
    return true;
}

void TrackerRender::end()
{
    card_->close();
    cached_ = -1;
}

} // namespace looper
