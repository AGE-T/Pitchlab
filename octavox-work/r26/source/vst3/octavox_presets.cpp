// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the factory preset table: implementation (R45)
// ============================================================================
// The single id <-> Surface-field mapping (both directions) + the preset
// application over the default surface. The 63-parameter mapping is
// COMPLETE (every id): the UI's preset matcher compares the whole live
// surface against each factory program, so a preset shows its name only
// while the surface REALLY equals it (any hand edit -> "Custom").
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
    default: return 0.0;
    }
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
    default: break;  // unreachable ids: no-op (defensive)
    }
}

void applyFactoryPreset(Surface& s, const FactoryPreset& p) {
    s = defaultSurface();
    for (int i = 0; i < p.nEdits; ++i)
        setSurfaceFieldPlain(s, p.edits[i].id, p.edits[i].plain);
}

}  // namespace vst3wrap
}  // namespace octavox
