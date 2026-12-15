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

#include "octavox_params.h"  // kBankCount + the Surface (the bag rides the state)

#include <cstdint>
#include "octavox_bank_bag.h"  // R56: the bag descriptor table (the canonical space)

namespace octavox {
namespace vst3wrap {

/// One preset edit: set parameter `id` to `plain` (over the factory
/// default surface; every parameter the preset does not list keeps its
/// default -- the pack's documented semantics).
struct PresetParam {
    uint32_t id;
    double plain;
};

/// One preset BAG edit (R56): set bag slot `key` (bag::BagKey) of bank
/// `bank` (0..3) to `value` (over the canonical default row; every slot
/// the preset does not list keeps its canonical default -- the pack's
/// documented semantics on BOTH spaces: parameters AND bag).
struct PresetBagEdit {
    int bank;
    int key;
    double value;
};

/// One factory program: a display name + its edits (the parameter
/// space AND -- R56 -- the bank-bag space).
struct FactoryPreset {
    const char* name;
    const PresetParam* edits;
    int nEdits;
    const PresetBagEdit* bagEdits;  ///< R56: the bank-bag recipes (may be null)
    int nBagEdits;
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

// R56: THE CURATED BANK RECIPES (the surface closure's preset pack, 32 ->
// 37). Five new programs, each driving bank 0 with the master on (the
// frozen core sings underneath, the external engine's wet blended on
// top -- the choir philosophy), each carrying ONE bag edit on bank 0 (the
// recipe's own axis) over the canonical default row. The surfaces are
// the delivered pack's own blobs (verbatim, decoded from the shipped
// .vstpreset files -- the R56 ground truth).
namespace preset_bag_edits {

constexpr PresetBagEdit kWorldBankHarvest[] = {
    {0, bag::kWorldF0, 1.0}};   // F0 = Harvest (the accurate axis)
constexpr PresetBagEdit kWorldFormantWarp[] = {
    {0, bag::kWorldFormant, 1.3}};  // the FD warp's sibling
constexpr PresetBagEdit kCharacterFDChoir[] = {
    {0, bag::kTimepitchMode, 3.0}};  // mode = pitch_formant (the FD axis)
constexpr PresetBagEdit kTimePitchFixed[] = {
    {0, bag::kTimepitchMode, 0.0}};  // mode = fixed (the OLA wet-grid axis)
constexpr PresetBagEdit kTightVarispeed[] = {
    {0, bag::kEnvelope, 12.0}};  // envelope 12 st (Lambda 3.0 s -> 0.2 s:
                                 // the reach-for-latency trade, the R53 note's
                                 // own axis)

constexpr PresetParam kWorldBankHarvestP[] = {
    {kWetDry, 0.85}, {kChordMode, 4.0}, {kBankMaster, 1.0},
    {bankEnableId(0), 1.0}, {bankEngineId(0), 6.0}, {bankMixId(0), 0.45}};
constexpr PresetParam kWorldFormantWarpP[] = {
    {kWetDry, 0.85}, {kChordMode, 9.0}, {kBankMaster, 1.0},
    {bankEnableId(0), 1.0}, {bankEngineId(0), 6.0}, {bankMixId(0), 0.5}};
constexpr PresetParam kCharacterFDChoirP[] = {
    {kWetDry, 0.85}, {kChordMode, 4.0}, {kBankMaster, 1.0},
    {bankEnableId(0), 1.0}, {bankEngineId(0), 4.0}, {bankMixId(0), 0.5}};
constexpr PresetParam kTimePitchFixedP[] = {
    {kWetDry, 0.85}, {kChordMode, 3.0}, {kBankMaster, 1.0},
    {bankEnableId(0), 1.0}, {bankEngineId(0), 4.0}, {bankMixId(0), 0.4}};
constexpr PresetParam kTightVarispeedP[] = {
    {kWetDry, 0.85}, {kChordMode, 11.0}, {kBankMaster, 1.0},
    {bankEnableId(0), 1.0}, {bankEngineId(0), 3.0}, {bankMixId(0), 0.5}};

}  // namespace preset_bag_edits

}  // namespace preset_edits

/// The factory program list, in pack order (the .vstpreset file names and
/// the UI's prev/next cycle both follow this order).
constexpr FactoryPreset kFactoryPresets[] = {
    {"Powerchord Wall", preset_edits::kPowerchordWall, 4, nullptr, 0},
    {"Cathedrals", preset_edits::kCathedrals, 5, nullptr, 0},
    {"Suspended", preset_edits::kSuspended, 3, nullptr, 0},
    {"Maj9", preset_edits::kMaj9, 3, nullptr, 0},
    {"Quartal Stack", preset_edits::kQuartal, 3, nullptr, 0},
    {"Polychord", preset_edits::kPolychord, 3, nullptr, 0},
    {"Altered", preset_edits::kAltered, 3, nullptr, 0},
    {"Cluster", preset_edits::kCluster, 3, nullptr, 0},
    {"Harmonic Series", preset_edits::kHarmonicSeries, 3, nullptr, 0},
    {"Subharmonic", preset_edits::kSubharmonic, 3, nullptr, 0},
    {"Bell Cloud", preset_edits::kBellCloud, 4, nullptr, 0},
    {"Chord Cloud", preset_edits::kChordCloud, 3, nullptr, 0},
    {"Natural Harmonic", preset_edits::kNaturalHarmonic, 2, nullptr, 0},
    {"Random Cloud", preset_edits::kRandomCloud, 3, nullptr, 0},
    {"Deep Powerchord", preset_edits::kDeepPowerchord, 6, nullptr, 0},
    {"Wide Cathedrals", preset_edits::kWideCathedrals, 5, nullptr, 0},
    {"Subharmonic Bass Stack", preset_edits::kSubharmonicBassStack, 9, nullptr, 0},
    {"Bell Shimmer", preset_edits::kBellShimmer, 5, nullptr, 0},
    {"Risset Rise", preset_edits::kRissetRise, 3, nullptr, 0},
    {"Falling Cathedral", preset_edits::kFallingCathedral, 5, nullptr, 0},
    {"Ever-Rising Cloud", preset_edits::kEverRisingCloud, 5, nullptr, 0},
    {"Drifting Cluster", preset_edits::kDriftingCluster, 5, nullptr, 0},
    {"Panoramic Wall", preset_edits::kPanoramicWall, 3, nullptr, 0},
    {"Shepard Bells", preset_edits::kShepardBells, 8, nullptr, 0},
    {"Sunday Choir", preset_edits::kSundayChoir, 5, nullptr, 0},
    {"Chamber Choir", preset_edits::kChamberChoir, 4, nullptr, 0},
    {"Antiphonal Choir", preset_edits::kAntiphonalChoir, 3, nullptr, 0},
    {"Cathedral Choir", preset_edits::kCathedralChoir, 6, nullptr, 0},
    {"Choir Morph", preset_edits::kChoirMorph, 6, nullptr, 0},
    {"Spectral Morph", preset_edits::kSpectralMorph, 6, nullptr, 0},
    {"Wandering Choir", preset_edits::kWanderingChoir, 6, nullptr, 0},
    {"Processional Morph", preset_edits::kProcessionalMorph, 8, nullptr, 0},
    // R56: the five curated bank recipes (the pack 32 -> 37).
    {"World Bank Harvest", preset_edits::preset_bag_edits::kWorldBankHarvestP, 6,
     preset_edits::preset_bag_edits::kWorldBankHarvest, 1},
    {"World Formant Warp", preset_edits::preset_bag_edits::kWorldFormantWarpP, 6,
     preset_edits::preset_bag_edits::kWorldFormantWarp, 1},
    {"Character FD Choir", preset_edits::preset_bag_edits::kCharacterFDChoirP, 6,
     preset_edits::preset_bag_edits::kCharacterFDChoir, 1},
    {"TimePitch Fixed", preset_edits::preset_bag_edits::kTimePitchFixedP, 6,
     preset_edits::preset_bag_edits::kTimePitchFixed, 1},
    {"Tight Varispeed", preset_edits::preset_bag_edits::kTightVarispeedP, 6,
     preset_edits::preset_bag_edits::kTightVarispeed, 1},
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

/// R56: apply a factory preset over BOTH spaces -- the default surface
/// AND the canonical default bag rows (the pack's law on both: an
/// unlisted parameter keeps its default, an unlisted bag slot its
/// canonical default). The bag edits ride through the descriptor
/// table's sanitisation law (one law for every consumer).
void applyFactoryPresetFull(Surface& s, double bag[kBankCount][bag::kSlotCount],
                           const FactoryPreset& p);

}  // namespace vst3wrap
}  // namespace octavox

#endif  // OCTAVOX_PRESETS_H
