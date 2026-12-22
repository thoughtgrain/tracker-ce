// Starting points for each of a loop's effects: eight a kind, on the eight pads of a loop's
// row while the Effect column of an FX page is chosen.
#pragma once

#include "../engine/Params.h"

namespace looper
{
struct FxPreset
{
    const char* name; // nine letters at most: eight of them share a line of the page
    // The knobs the preset moves; every other knob of the effect goes to where it starts.
    struct
    {
        uint8_t param, value;
    } set[6];
};
constexpr int kFxPresets = 8;
constexpr uint8_t kEnd = 0xFF;

// (Pitch knobs: 24 is no shift, 12 an octave down, 36 an octave up. Filter Mode: 0 low-pass,
// 1 band-pass, 2 high-pass. Resonator Scale: 0 harmonics, 1 fifths, 2 major, 3 minor,
// 4 pentatonic, 5 whole tone. Tremolo Shape: 0 sine, 1 gate, 2 pluck, 3 swell.)
constexpr FxPreset kFxPresetTable[kFxKindCount][kFxPresets] = {
    // Off
    {},
    // Filter
    { { "Open", { { kEnd, 0 } } },
      { "Warm", { { kFilterCutoff, 62 }, { kFilterReso, 10 }, { kEnd, 0 } } },
      { "Dark", { { kFilterCutoff, 40 }, { kFilterReso, 25 }, { kEnd, 0 } } },
      { "Sub", { { kFilterCutoff, 22 }, { kEnd, 0 } } },
      { "Phone", { { kFilterMode, 1 }, { kFilterCutoff, 62 }, { kFilterReso, 35 }, { kEnd, 0 } } },
      { "Thin", { { kFilterMode, 2 }, { kFilterCutoff, 55 }, { kFilterReso, 10 }, { kEnd, 0 } } },
      { "Air", { { kFilterMode, 2 }, { kFilterCutoff, 75 }, { kFilterReso, 20 }, { kEnd, 0 } } },
      { "Peak", { { kFilterCutoff, 55 }, { kFilterReso, 80 }, { kEnd, 0 } } } },
    // Grain
    { { "Dry", { { kEnd, 0 } } },
      { "Thicken",
        { { kGrainMix, 40 },
          { kGrainSize, 30 },
          { kGrainDensity, 60 },
          { kGrainSpread, 10 },
          { kGrainDetune, 25 },
          { kEnd, 0 } } },
      { "Cloud",
        { { kGrainMix, 80 },
          { kGrainSize, 70 },
          { kGrainDensity, 80 },
          { kGrainSpread, 60 },
          { kGrainCount, 24 },
          { kGrainDetune, 30 } } },
      { "Shimmer",
        { { kGrainMix, 60 },
          { kGrainSize, 50 },
          { kGrainDensity, 70 },
          { kGrainSpread, 30 },
          { kGrainPitch, 36 },
          { kGrainContour, 60 } } },
      { "Octave",
        { { kGrainMix, 50 },
          { kGrainSize, 60 },
          { kGrainDensity, 60 },
          { kGrainPitch, 12 },
          { kEnd, 0 } } },
      { "Stutter",
        { { kGrainMix, 100 },
          { kGrainSize, 5 },
          { kGrainDensity, 40 },
          { kGrainSpread, 0 },
          { kGrainContour, 80 },
          { kEnd, 0 } } },
      { "Scatter",
        { { kGrainMix, 100 },
          { kGrainSize, 20 },
          { kGrainDensity, 50 },
          { kGrainSpread, 100 },
          { kGrainWarp, 60 },
          { kEnd, 0 } } },
      { "Arp",
        { { kGrainMix, 80 },
          { kGrainSize, 25 },
          { kGrainDensity, 55 },
          { kGrainSpread, 20 },
          { kGrainPattern, 70 },
          { kEnd, 0 } } } },
    // Drive
    { { "Clean", { { kEnd, 0 } } },
      { "Warm", { { kColorDrive, 25 }, { kColorTilt, 42 }, { kEnd, 0 } } },
      { "Push", { { kColorDrive, 50 }, { kColorCompress, 30 }, { kEnd, 0 } } },
      { "Glue", { { kColorCompress, 60 }, { kEnd, 0 } } },
      { "Bright", { { kColorDrive, 15 }, { kColorTilt, 68 }, { kEnd, 0 } } },
      { "Tape", { { kColorDrive, 35 }, { kColorTilt, 30 }, { kColorCompress, 20 }, { kEnd, 0 } } },
      { "Crunch", { { kColorDrive, 75 }, { kEnd, 0 } } },
      { "Smash", { { kColorDrive, 60 }, { kColorCompress, 90 }, { kEnd, 0 } } } },
    // Resonator
    { { "Off", { { kEnd, 0 } } },
      { "Major", { { kFilterRing, 50 }, { kFilterDecay, 55 }, { kFilterScale, 2 }, { kEnd, 0 } } },
      { "Minor", { { kFilterRing, 60 }, { kFilterDecay, 55 }, { kFilterScale, 3 }, { kEnd, 0 } } },
      { "Drone", { { kFilterRing, 80 }, { kFilterDecay, 85 }, { kFilterScale, 1 }, { kEnd, 0 } } },
      { "Bells",
        { { kFilterRing, 70 },
          { kFilterDecay, 70 },
          { kFilterPitch, 36 },
          { kFilterTilt, 65 },
          { kEnd, 0 } } },
      { "Hum",
        { { kFilterRing, 60 },
          { kFilterDecay, 80 },
          { kFilterPitch, 12 },
          { kFilterTilt, 30 },
          { kEnd, 0 } } },
      { "Shifting",
        { { kFilterRing, 70 },
          { kFilterDecay, 60 },
          { kFilterScale, 4 },
          { kFilterWaves, 60 },
          { kFilterRate, 40 },
          { kEnd, 0 } } },
      { "Ghost",
        { { kFilterRing, 100 },
          { kFilterDecay, 90 },
          { kFilterScale, 5 },
          { kFilterNoise, 50 },
          { kEnd, 0 } } } },
    // Lo-fi
    { { "Clean", { { kEnd, 0 } } },
      { "12 bit", { { kColorCrush, 25 }, { kEnd, 0 } } },
      { "Dusty", { { kColorCrush, 15 }, { kColorNoise, 20 }, { kEnd, 0 } } },
      { "Vinyl",
        { { kColorNoise, 35 }, { kColorNoiseDecay, 70 }, { kColorNoiseTone, 60 }, { kEnd, 0 } } },
      { "Hiss",
        { { kColorNoise, 25 }, { kColorNoiseDecay, 90 }, { kColorNoiseTone, 80 }, { kEnd, 0 } } },
      { "8 bit", { { kColorCrush, 60 }, { kEnd, 0 } } },
      { "Broken", { { kColorCrush, 85 }, { kColorNoise, 30 }, { kEnd, 0 } } },
      { "Radio",
        { { kColorCrush, 40 }, { kColorNoise, 45 }, { kColorNoiseTone, 35 }, { kEnd, 0 } } } },
    // Tremolo
    { { "Off", { { kEnd, 0 } } },
      { "Pulse", { { kTremDepth, 60 }, { kTremRate, 3 }, { kEnd, 0 } } },
      { "Gate", { { kTremDepth, 100 }, { kTremRate, 4 }, { kTremShape, 1 }, { kEnd, 0 } } },
      { "Pluck", { { kTremDepth, 100 }, { kTremRate, 2 }, { kTremShape, 2 }, { kEnd, 0 } } },
      { "Swell", { { kTremDepth, 100 }, { kTremRate, 0 }, { kTremShape, 3 }, { kEnd, 0 } } },
      { "Pan", { { kTremDepth, 70 }, { kTremRate, 1 }, { kTremWidth, 100 }, { kEnd, 0 } } },
      { "Chop", { { kTremDepth, 100 }, { kTremRate, 5 }, { kTremShape, 1 }, { kEnd, 0 } } },
      { "Wide", { { kTremDepth, 60 }, { kTremRate, 3 }, { kTremWidth, 50 }, { kEnd, 0 } } } },
};
} // namespace looper
