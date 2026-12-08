// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the factory preset table (R45)
// ============================================================================
// PROVENANCE: our own design. ONE table, TWO consumers:
//
//   * octavox_preset_pack.cpp -- the .vstpreset factory pack writer (the
//     bundle's Contents/Resources/Presets + the zip's PresetPack folder);
//   * octavox_minimal_view.cpp -- the editor's PRESET strip (R45: the
//     user's "Preset kezelést sehol nem látom" -- preset handling VISIBLE
//     in the plugin's own UI: prev/next buttons + the live name display).
//
// The table is PARAMETER-SPACE (id + plain), the exact quantized grid of
// octavox_params.h -- both consumers land on the same values the host
// surface defines (the pack through the Surface fields, the UI through
// normalizedFromPlain/performEdit). The 32 rows are the R42 base pack +
// the R43 dynamic-layer programs + the R44 choir programs + the R48
// morph programs + the R49 wander programs, VERBATIM.
// ---------------------------------------------------------------------------
#ifndef OCTAVOX_PRESETS_H
#define OCTAVOX_PRESETS_H

#include "octavox_params.h"

#include <cstdint>

namespace octavox {
namespace vst3wrap {

/// One preset edit: set parameter `id` to `plain` (over the factory
/// default surface; every parameter the preset does not list keeps its
/// default -- the pack's documented semantics).
struct PresetParam {
    uint32_t id;
    double plain;
};

/// One factory program: a display name + its edits.
struct FactoryPreset {
    const char* name;
    const PresetParam* edits;
    int nEdits;
};

constexpr double kPresetPlain = 0.0;  // (documentation marker only)

// -- the 28 factory programs (the R42/R43/R44 packs, verbatim) -------------
namespace preset_edits {

constexpr PresetParam kPowerchordWall[] = {
    {kChordMode, 1.0}, {kWetDry, 0.90}, {kFeedback, 0.0}, {kStereoWidth, 1.0}};
constexpr PresetParam kCathedrals[] = {
    {kChordMode, 2.0}, {kPitch, -12.0}, {kWetDry, 0.85},
    {kFeedback, 0.20}, {kStereoWidth, 0.90}};
constexpr PresetParam kSuspended[] = {
    {kChordMode, 3.0}, {kWetDry, 0.90}, {kStereoWidth, 1.0}};
constexpr PresetParam kMaj9[] = {
    {kChordMode, 4.0}, {kWetDry, 0.85}, {kStereoWidth, 0.95}};
constexpr PresetParam kQuartal[] = {
    {kChordMode, 5.0}, {kWetDry, 0.85}, {kStereoWidth, 0.95}};
constexpr PresetParam kPolychord[] = {
    {kChordMode, 6.0}, {kWetDry, 0.85}, {kStereoWidth, 1.0}};
constexpr PresetParam kAltered[] = {
    {kChordMode, 7.0}, {kWetDry, 0.80}, {kStereoWidth, 0.95}};
constexpr PresetParam kCluster[] = {
    {kChordMode, 8.0}, {kWetDry, 0.75}, {kFeedback, 0.10}};
constexpr PresetParam kHarmonicSeries[] = {
    {kChordMode, 9.0}, {kWetDry, 0.85}, {kStereoWidth, 1.0}};
constexpr PresetParam kSubharmonic[] = {
    {kChordMode, 10.0}, {kPitch, -12.0}, {kWetDry, 0.90}};
constexpr PresetParam kBellCloud[] = {
    {kChordMode, 11.0}, {kPitch, 12.0}, {kWetDry, 0.80}, {kFeedback, 0.30}};
constexpr PresetParam kChordCloud[] = {
    {kChordMode, 12.0}, {kWetDry, 0.85}, {kStereoWidth, 1.0}};
constexpr PresetParam kNaturalHarmonic[] = {
    {kChordMode, 13.0}, {kWetDry, 0.90}};
constexpr PresetParam kRandomCloud[] = {
    {kChordMode, 14.0}, {kChordSeed, 1977.0}, {kWetDry, 0.85}};
constexpr PresetParam kDeepPowerchord[] = {
    {kChordMode, 1.0}, {kWetDry, 0.90}, {kSubEnable, 1.0}, {kSubLevel, 6.0},
    {kSubOctaves, 1.0}, {kLowDuck, 0.30}};
constexpr PresetParam kWideCathedrals[] = {
    {kChordMode, 2.0}, {kPitch, -12.0}, {kWetDry, 0.85},
    {kStereoWidth, 0.70}, {kFeedback, 0.30}};
constexpr PresetParam kSubharmonicBassStack[] = {
    {kChordMode, 10.0}, {kPitch, -12.0}, {kWetDry, 0.95},
    {kSubEnable, 1.0}, {kSubLevel, 3.0}, {kSubOctaves, 2.0},
    {kHarmEnable, 1.0}, {kHarmLevel, 0.0}, {kHarmShape, 0.0}};
constexpr PresetParam kBellShimmer[] = {
    {kChordMode, 11.0}, {kPitch, 7.0}, {kWetDry, 0.80},
    {kFeedback, 0.35}, {kStereoWidth, 0.85}};
// R43: the dynamic-layer programs
constexpr PresetParam kRissetRise[] = {
    {kChordMode, 1.0}, {kChordMotion, 0.35}, {kWetDry, 0.90}};
constexpr PresetParam kFallingCathedral[] = {
    {kChordMode, 2.0}, {kChordMotion, -0.30}, {kPitch, -12.0},
    {kWetDry, 0.85}, {kFeedback, 0.20}};
constexpr PresetParam kEverRisingCloud[] = {
    {kChordMode, 12.0}, {kChordMotion, 0.28}, {kChordDrift, 0.35},
    {kChordSeed, 4242.0}, {kWetDry, 0.85}};
constexpr PresetParam kDriftingCluster[] = {
    {kChordMode, 8.0}, {kChordDrift, 0.60}, {kChordSeed, 77.0},
    {kWetDry, 0.75}, {kFeedback, 0.10}};
constexpr PresetParam kPanoramicWall[] = {
    {kChordMode, 1.0}, {kChordPan, 1.0}, {kWetDry, 0.90}};
constexpr PresetParam kShepardBells[] = {
    {kChordMode, 11.0}, {kChordMotion, 0.22}, {kChordDrift, 0.25},
    {kChordSeed, 991.0}, {kChordPan, 0.6}, {kPitch, 7.0},
    {kWetDry, 0.80}, {kFeedback, 0.30}};
// R44: the choir programs
constexpr PresetParam kSundayChoir[] = {
    {kChordMode, 4.0}, {kChordPan, 0.65}, {kChordDrift, 0.18},
    {kWetDry, 0.85}, {kStereoWidth, 1.0}};
constexpr PresetParam kChamberChoir[] = {
    {kChordMode, 3.0}, {kChordPan, 0.40}, {kWetDry, 0.75},
    {kFeedback, 0.08}};
constexpr PresetParam kAntiphonalChoir[] = {
    {kChordMode, 6.0}, {kChordPan, 1.0}, {kWetDry, 0.85}};
constexpr PresetParam kCathedralChoir[] = {
    {kChordMode, 2.0}, {kChordPan, 0.85}, {kChordDrift, 0.25},
    {kWetDry, 0.85}, {kFeedback, 0.22}, {kStereoWidth, 1.0}};
// R48 (the Morphing Layer): the first two morph programs -- the recipe
// crossfade as a STORED gesture (the Morph parameter automated by the
// program itself; the user grabs the knob from here and rides it live).
constexpr PresetParam kChoirMorph[] = {
    {kChordMode, 4.0}, {kMorphMode, 2.0}, {kMorphAmount, 0.5},
    {kChordPan, 0.7}, {kWetDry, 0.85}, {kStereoWidth, 1.0}};
constexpr PresetParam kSpectralMorph[] = {
    {kChordMode, 9.0}, {kMorphMode, 13.0}, {kMorphAmount, 0.5},
    {kChordPan, 0.8}, {kWetDry, 0.9}, {kStereoWidth, 1.0}};
// R49 (the Section-Wandering Stage): the first two wander programs --
// the standing picture as a STORED gesture (the Chord Wander parameter
// automated by the program itself; the user grabs the knob from here
// and rides it live). Wandering Choir: the Maj9 choir rearranging
// itself on the stage. Processional Morph: the deeper morph-preset
// exploration (the recorded decision point) -- the choir RESHAPES
// (Cathedrals -> Maj9 at 0.45) while the stage BREATHES: the two
// recipe-space transforms composed, the R49 law's own showcase.
constexpr PresetParam kWanderingChoir[] = {
    {kChordMode, 4.0}, {kChordPan, 0.65}, {kChordDrift, 0.18},
    {kChordWander, 0.55}, {kWetDry, 0.85}, {kStereoWidth, 1.0}};
constexpr PresetParam kProcessionalMorph[] = {
    {kChordMode, 2.0}, {kMorphMode, 4.0}, {kMorphAmount, 0.45},
    {kChordWander, 0.50}, {kChordPan, 0.80}, {kWetDry, 0.85},
    {kFeedback, 0.22}, {kStereoWidth, 1.0}};

}  // namespace preset_edits

/// The factory program list, in pack order (the .vstpreset file names and
/// the UI's prev/next cycle both follow this order).
constexpr FactoryPreset kFactoryPresets[] = {
    {"Powerchord Wall", preset_edits::kPowerchordWall, 4},
    {"Cathedrals", preset_edits::kCathedrals, 5},
    {"Suspended", preset_edits::kSuspended, 3},
    {"Maj9", preset_edits::kMaj9, 3},
    {"Quartal Stack", preset_edits::kQuartal, 3},
    {"Polychord", preset_edits::kPolychord, 3},
    {"Altered", preset_edits::kAltered, 3},
    {"Cluster", preset_edits::kCluster, 3},
    {"Harmonic Series", preset_edits::kHarmonicSeries, 3},
    {"Subharmonic", preset_edits::kSubharmonic, 3},
    {"Bell Cloud", preset_edits::kBellCloud, 4},
    {"Chord Cloud", preset_edits::kChordCloud, 3},
    {"Natural Harmonic", preset_edits::kNaturalHarmonic, 2},
    {"Random Cloud", preset_edits::kRandomCloud, 3},
    {"Deep Powerchord", preset_edits::kDeepPowerchord, 6},
    {"Wide Cathedrals", preset_edits::kWideCathedrals, 5},
    {"Subharmonic Bass Stack", preset_edits::kSubharmonicBassStack, 9},
    {"Bell Shimmer", preset_edits::kBellShimmer, 5},
    {"Risset Rise", preset_edits::kRissetRise, 3},
    {"Falling Cathedral", preset_edits::kFallingCathedral, 5},
    {"Ever-Rising Cloud", preset_edits::kEverRisingCloud, 5},
    {"Drifting Cluster", preset_edits::kDriftingCluster, 5},
    {"Panoramic Wall", preset_edits::kPanoramicWall, 3},
    {"Shepard Bells", preset_edits::kShepardBells, 8},
    {"Sunday Choir", preset_edits::kSundayChoir, 5},
    {"Chamber Choir", preset_edits::kChamberChoir, 4},
    {"Antiphonal Choir", preset_edits::kAntiphonalChoir, 3},
    {"Cathedral Choir", preset_edits::kCathedralChoir, 6},
    {"Choir Morph", preset_edits::kChoirMorph, 6},
    {"Spectral Morph", preset_edits::kSpectralMorph, 6},
    {"Wandering Choir", preset_edits::kWanderingChoir, 6},
    {"Processional Morph", preset_edits::kProcessionalMorph, 8},
};
constexpr int kFactoryPresetCount =
    static_cast<int>(sizeof(kFactoryPresets) / sizeof(kFactoryPresets[0]));

/// Read the Surface field parameter `id` addresses (the pack + the UI's
/// preset matcher both use this single mapping). Parameters the presets
/// never touch are still readable (the full id space) -- the matcher
/// compares EVERY parameter against the default surface.
double surfaceFieldPlain(const Surface& s, uint32_t id);

/// Write one preset parameter into the Surface (the inverse mapping).
void setSurfaceFieldPlain(Surface& s, uint32_t id, double plain);

/// Apply a factory preset over the DEFAULT surface (the pack's law: an
/// unlisted parameter keeps its default).
void applyFactoryPreset(Surface& s, const FactoryPreset& p);

}  // namespace vst3wrap
}  // namespace octavox

#endif  // OCTAVOX_PRESETS_H
