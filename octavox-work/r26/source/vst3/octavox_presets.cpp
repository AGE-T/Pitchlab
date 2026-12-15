// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the factory preset table: implementation (R45)
// ============================================================================
// The single id <-> Surface-field mapping (both directions) + the preset
// application over the default surface. The 67-parameter mapping is
// COMPLETE (every id): the UI's preset matcher compares the whole live
// surface against each factory program, so a preset shows its name only
// while the surface REALLY equals it (any hand edit -> "Custom").
//
// R49'S OWN FINDING (the preset decode audit): the R48 morph programs
// (Choir Morph, Spectral Morph) shipped with their morph edits SILENTLY
// DROPPED -- setSurfaceFieldPlain was never extended for ids 63..65 (only
// the getter was; the decoded shipped blobs carried morphMode 0 /
// morphAmount 0, so "Choir Morph" sounded as plain Maj9). The setter now
// covers every id the getter does (morph AND wander), and the R49 pack
// regeneration carries the fix -- the R48 preset files are superseded by
// the R49 pack (the shipped-artifact law: the current delivery is the
// authority).
// ---------------------------------------------------------------------------
#include "octavox_presets.h"

namespace octavox {
namespace vst3wrap {

double surfaceFieldPlain(const Surface& s, uint32_t id) {
    if (id >= kVoiceOffsetBase && id < kVoiceOffsetBase + 4u * kMaxVoices) {
        const uint32_t rel = id - kVoiceOffsetBase;
        const int v = static_cast<int>(rel / 4u);
        switch (rel % 4u) {
        case 0: return s.offset[v];
        case 1: return s.gain[v];
        case 2: return s.mute[v];
        default: return s.baseMs[v];
        }
    }
    // R47: the per-voice stage positions (ids 55..62)
    if (id >= kVoicePanBase && id < kVoicePanBase + kMaxVoices)
        return s.pan[id - kVoicePanBase];
    switch (id) {
    case kBypass: return s.bypass;
    case kPitch: return s.pitchSemi;
    case kVoices: return s.voices;
    case kSpread: return s.spread;
    case kFeedback: return s.feedback;
    case kWetDry: return s.wetDry;
    case kStereoWidth: return s.stereoWidth;
    case kSubEnable: return s.subEnable;
    case kSubLevel: return s.subLevelDb;
    case kSubOctaves: return s.subOctaves;
    case kSubRangeLo: return s.subRangeLoHz;
    case kSubRangeHi: return s.subRangeHiHz;
    case kHarmEnable: return s.harmEnable;
    case kHarmLevel: return s.harmLevelDb;
    case kHarmShape: return s.harmShape;
    case kLowDuck: return s.lowDuck;
    case kLowXover: return s.lowXoverHz;
    case kLowSolo: return s.lowSolo;
    case kChordMode: return s.chordMode;
    case kChordSeed: return s.chordSeed;
    case kChordMotion: return s.chordMotion;
    case kChordDrift: return s.chordDrift;
    case kChordPan: return s.chordPan;
    case kMorphMode: return s.morphMode;      // R48 (the morph programs)
    case kMorphSeed: return s.morphSeed;
    case kMorphAmount: return s.morphAmount;
    case kChordWander: return s.chordWander;  // R49 (the wander programs)
    default: break;
    }
    // R52: the bank schema (ids 67..79) -- the surface's own bank slots.
    // [The R52 UI fix: these arms were MISSING in the first delivery push
    // -- surfaceFieldPlain fell to `default: return 0.0`, so the preset
    // matcher compared every program's bank-mix slot against 0 while the
    // surface (and every preset) carries the default 1 -- NO program could
    // ever match again: the preset strip stuck at Custom and the golden
    // render's hash shifted. The arms restore the R49 match law verbatim.]
    if (id == kBankMaster) return s.bankMaster;
    if (id >= kBankEnableBase && id <= kBankMixBase + 3u * (kBankCount - 1)) {
        const uint32_t rel = id - kBankEnableBase;
        const uint32_t b = rel / 3u;
        switch (rel % 3u) {
        case 0: return s.bankEnable[b];
        case 1: return s.bankEngine[b];
        default: return s.bankMix[b];
        }
    }
    return 0.0;
}

void setSurfaceFieldPlain(Surface& s, uint32_t id, double plain) {
    if (id >= kVoiceOffsetBase && id < kVoiceOffsetBase + 4u * kMaxVoices) {
        const uint32_t rel = id - kVoiceOffsetBase;
        const int v = static_cast<int>(rel / 4u);
        switch (rel % 4u) {
        case 0: s.offset[v] = plain; break;
        case 1: s.gain[v] = plain; break;
        case 2: s.mute[v] = plain; break;
        default: s.baseMs[v] = plain; break;
        }
        return;
    }
    // R47: the per-voice stage positions (ids 55..62)
    if (id >= kVoicePanBase && id < kVoicePanBase + kMaxVoices) {
        s.pan[id - kVoicePanBase] = plain;
        return;
    }
    switch (id) {
    case kBypass: s.bypass = plain; break;
    case kPitch: s.pitchSemi = plain; break;
    case kVoices: s.voices = plain; break;
    case kSpread: s.spread = plain; break;
    case kFeedback: s.feedback = plain; break;
    case kWetDry: s.wetDry = plain; break;
    case kStereoWidth: s.stereoWidth = plain; break;
    case kSubEnable: s.subEnable = plain; break;
    case kSubLevel: s.subLevelDb = plain; break;
    case kSubOctaves: s.subOctaves = plain; break;
    case kSubRangeLo: s.subRangeLoHz = plain; break;
    case kSubRangeHi: s.subRangeHiHz = plain; break;
    case kHarmEnable: s.harmEnable = plain; break;
    case kHarmLevel: s.harmLevelDb = plain; break;
    case kHarmShape: s.harmShape = plain; break;
    case kLowDuck: s.lowDuck = plain; break;
    case kLowXover: s.lowXoverHz = plain; break;
    case kLowSolo: s.lowSolo = plain; break;
    case kChordMode: s.chordMode = plain; break;
    case kChordSeed: s.chordSeed = plain; break;
    case kChordMotion: s.chordMotion = plain; break;
    case kChordDrift: s.chordDrift = plain; break;
    case kChordPan: s.chordPan = plain; break;
    // R49's own fix (the R48 regression): the morph edits now LAND -- the
    // R48 pack's morph programs shipped with these dropped (the setter
    // lacked the cases; see the header note).
    case kMorphMode: s.morphMode = plain; break;      // R48
    case kMorphSeed: s.morphSeed = plain; break;
    case kMorphAmount: s.morphAmount = plain; break;
    case kChordWander: s.chordWander = plain; break;  // R49
    default: break;
    }
    // R52: the bank schema (ids 67..79) -- settable for the future bank
    // programs (the R52 factory table carries none; the arms keep the
    // getter/setter pair symmetric).
    if (id == kBankMaster) { s.bankMaster = plain; return; }
    if (id >= kBankEnableBase && id <= kBankMixBase + 3u * (kBankCount - 1)) {
        const uint32_t rel = id - kBankEnableBase;
        const uint32_t b = rel / 3u;
        switch (rel % 3u) {
        case 0: s.bankEnable[b] = plain; break;
        case 1: s.bankEngine[b] = plain; break;
        default: s.bankMix[b] = plain; break;
        }
    }
}

void applyFactoryPreset(Surface& s, const FactoryPreset& p) {
    s = defaultSurface();
    for (int i = 0; i < p.nEdits; ++i)
        setSurfaceFieldPlain(s, p.edits[i].id, p.edits[i].plain);
}

void applyFactoryPresetFull(Surface& s, double bag[kBankCount][bag::kSlotCount],
                            const FactoryPreset& p) {
    // R56: the pack's law on BOTH spaces -- the surface over the defaults
    // (the R45 law verbatim) AND the bag rows over the canonical defaults
    // (the default-neutrality law's own preset-side statement: an unlisted
    // bag slot keeps the canonical default == the R55 preset-baked
    // constant). The bag edits ride through the descriptor table's own
    // sanitisation law (octavox_bank_bag.h: clamp/quantise or the nearest
    // choice -- ONE law for every consumer: the pack writer, the editor's
    // strip, the matcher).
    applyFactoryPreset(s, p);
    for (int b = 0; b < kBankCount; ++b)
        for (int k = 0; k < bag::kSlotCount; ++k)
            bag[b][k] = bag::kCanonicalDefaults[k];
    for (int i = 0; i < p.nBagEdits; ++i) {
        const PresetBagEdit& e = p.bagEdits[i];
        if (e.bank < 0 || e.bank >= kBankCount) continue;
        if (e.key < 0 || e.key >= bag::kSlotCount) continue;
        bag[e.bank][e.key] = bag::sanitizeSlot(e.key, e.value);
    }
}

}  // namespace vst3wrap
}  // namespace octavox
