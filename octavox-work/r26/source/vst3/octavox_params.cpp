// ---------------------------------------------------------------------------
// OCTAVOX native core -- VST3 wrapper: parameter surface implementation
// (R16-P4b)
// ============================================================================
// PROVENANCE: our own independent implementation (see octavox_params.h).
// ---------------------------------------------------------------------------

// must always come first (the setState/getState rename workaround for
// vsteditcontroller.h inside a SingleComponentEffect build)
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"

#include "octavox_params.h"

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace octavox {
namespace vst3wrap {

using Steinberg::int32;
using Steinberg::uint32;
using Steinberg::Vst::ParameterInfo;
using Steinberg::Vst::kRootUnitId;

//--------------------------------------------------------------------------
// Parameter specifications (index == parameter id). Fully static (no dynamic
// strings): the table is consulted from the audio thread via domainOf() and
// must never allocate or need lazy initialization.
//--------------------------------------------------------------------------

namespace {

constexpr ParamDomain kDomSemi{-24.0, 24.0, 0.01};
constexpr ParamDomain kDomBool{0.0, 1.0, 1.0};
constexpr ParamDomain kDomVoices{1.0, 8.0, 1.0};
constexpr ParamDomain kDomFeedback{0.0, 0.9, 0.0};
constexpr ParamDomain kDomWetDry{0.0, 1.0, 0.0};
constexpr ParamDomain kDomGain{0.0, 2.0, 0.0};
constexpr ParamDomain kDomMs{0.0, 200.0, 0.0};
constexpr ParamDomain kDomWidth{0.0, 1.0, 0.0};  // R34: continuous, like Wet/Dry
// R35: the Low End section domains.
constexpr ParamDomain kDomDb{-24.0, 12.0, 0.5};      // section levels
constexpr ParamDomain kDomOctaves{1.0, 2.0, 1.0};    // 1 | 2
constexpr ParamDomain kDomRangeLo{10.0, 40.0, 1.0};  // sub gate lower (Hz)
constexpr ParamDomain kDomRangeHi{30.0, 120.0, 1.0}; // sub gate upper (Hz)
constexpr ParamDomain kDomShape{0.0, 1.0, 0.0};      // harmonic recipe
constexpr ParamDomain kDomDuck{0.0, 1.0, 0.0};       // low-band crossfade
constexpr ParamDomain kDomXover{40.0, 400.0, 5.0};   // crossover (Hz)
constexpr ParamDomain kDomSolo{0.0, 3.0, 1.0};       // R38: solo mode
constexpr ParamDomain kDomChordMode{0.0, 14.0, 1.0}; // R42: Off..Random
constexpr ParamDomain kDomChordSeed{0.0, 4095.0, 1.0}; // R42: the seed grid
constexpr ParamDomain kDomChordMotion{-1.0, 1.0, 0.0}; // R43: the Shepard glide
constexpr ParamDomain kDomChordDrift{0.0, 1.0, 0.0};   // R43: the seeded wander
constexpr ParamDomain kDomChordPan{0.0, 1.0, 0.0};     // R43: the pan spread
/// R47: the per-voice stage position (hard left .. dead center .. hard right)
constexpr ParamDomain kDomVoicePan{-1.0, 1.0, 0.0};
// R48 (the Morphing Layer): the target mirrors the live chord's domains
constexpr ParamDomain kDomMorphMode{0.0, 14.0, 1.0};  // the target mode
constexpr ParamDomain kDomMorphSeed{0.0, 4095.0, 1.0}; // the target seed
constexpr ParamDomain kDomMorphAmount{0.0, 1.0, 0.0}; // the morph amount
/// R49: the section-wandering amount (the stage breath scaler)
constexpr ParamDomain kDomChordWander{0.0, 1.0, 0.0};
/// R53: the bank engine CHOICE domain — the spectral banks (0 = vardelay
/// [R52], 1 = pv.classic, 2 = pv.phaselocked, 3 = varispeed [R53]);
/// R54 appends the character banks: 4 = timepitch (the psync/fd modes, the
/// streaming pYIN tracker), 5 = signalsmith (the float class + the tracked
/// base); R55 appends the deep bank: 6 = world (the WORLD vocoder, the
/// heaviest class under the admission cap) — the append-only choice law:
/// later rounds only APPEND values, the earlier indices never move (a v11
/// blob saved with an index beyond its round's count clamps to the last —
/// the recorded forward-compat).
constexpr ParamDomain kDomBankEngine{0.0, 6.0, 1.0};
constexpr ParamDomain kDomBankMix{0.0, 1.0, 0.0};

// The core's per-voice default base delay (256 + 32*v samples) expressed in
// ms at the 48 kHz nominal rate. At 48000 Hz the ms->samples conversion of
// these defaults reproduces the core's per-voice default table (exactly for
// voices 1,3,5,7; within one double ulp for the others -- measured by the
// wrapper test; see VST3_WRAPPER.md "Base delay parameter semantics").
constexpr double kDefaultBaseMs[kMaxVoices] = {
    (256.0 + 32.0 * 0) / 48.0, (256.0 + 32.0 * 1) / 48.0, (256.0 + 32.0 * 2) / 48.0,
    (256.0 + 32.0 * 3) / 48.0, (256.0 + 32.0 * 4) / 48.0, (256.0 + 32.0 * 5) / 48.0,
    (256.0 + 32.0 * 6) / 48.0, (256.0 + 32.0 * 7) / 48.0};

constexpr int32 kAutomate = ParameterInfo::kCanAutomate;

const ParamSpec kSpecs[kNumParams] = {
    // clang-format off
    // -- global (ids 0..5) -------------------------------------------------
    // R21-P0 (parameter semantics): the host-visible TITLES were corrected
    // to state each control's role in the pitch composition law
    //     ratio_v = global_ratio * voice_ratio_v
    // (see docs/R20_PARAMETER_SEMANTICS.md + the R21 update): "Global Pitch
    // Shift" (id 1) transposes EVERY voice; "Voice N Transpose" (id 6+4v)
    // displaces ONLY voice N (and, when the Harmony Map is on and the
    // offset is 0, the voice instead follows the musical spread table).
    // The former "Spread" title (id 3) was RENAMED to "Harmony Map": it is
    // a musical harmony-map switch (the per-voice spread-table intervals),
    // NOT stereo widening. NOTHING else changed: ids, normalized/plain
    // ranges, step counts, defaults, flags, units, the state-blob layout
    // and the exact DSP semantics are byte-identical (title-only change;
    // automation compatibility and state compatibility are unaffected --
    // VST3 hosts persist parameter IDS, not titles).
    {kBypass,     "Bypass",             "Byp",       "",          kDomBool,    0.0, kAutomate | ParameterInfo::kIsBypass, Steinberg::Vst::kRootUnitId},
    {kPitch,      "Global Pitch Shift", "Glob Pitch", "semitones", kDomSemi,   0.0, kAutomate, kUnitGlobal},
    {kVoices,     "Voices",             "Voices",    "",           kDomVoices,  1.0, kAutomate, kUnitGlobal},
    {kSpread,     "Harmony Map",        "HarmMap",   "",           kDomBool,    1.0, kAutomate, kUnitGlobal},
    {kFeedback,   "Feedback",    "Fdbk",  "",           kDomFeedback,0.0, kAutomate, kUnitGlobal},
    {kWetDry,     "Wet/Dry",     "Wet",   "",           kDomWetDry,  1.0, kAutomate, kUnitGlobal},
    // -- voice 1 (ids 6..9) ------------------------------------------------
    {voiceOffsetId(0), "Voice 1 Transpose", "V1 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 0},
    {voiceGainId(0),   "Voice 1 Gain",         "V1 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 0},
    {voiceMuteId(0),   "Voice 1 Mute",         "V1 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 0},
    {voiceDelayId(0),  "Voice 1 Base Delay",   "V1 Delay",  "ms",        kDomMs,   kDefaultBaseMs[0], kAutomate, kUnitVoiceBase + 0},
    // -- voice 2 -----------------------------------------------------------
    {voiceOffsetId(1), "Voice 2 Transpose", "V2 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 1},
    {voiceGainId(1),   "Voice 2 Gain",         "V2 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 1},
    {voiceMuteId(1),   "Voice 2 Mute",         "V2 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 1},
    {voiceDelayId(1),  "Voice 2 Base Delay",   "V2 Delay",  "ms",        kDomMs,   kDefaultBaseMs[1], kAutomate, kUnitVoiceBase + 1},
    // -- voice 3 -----------------------------------------------------------
    {voiceOffsetId(2), "Voice 3 Transpose", "V3 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 2},
    {voiceGainId(2),   "Voice 3 Gain",         "V3 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 2},
    {voiceMuteId(2),   "Voice 3 Mute",         "V3 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 2},
    {voiceDelayId(2),  "Voice 3 Base Delay",   "V3 Delay",  "ms",        kDomMs,   kDefaultBaseMs[2], kAutomate, kUnitVoiceBase + 2},
    // -- voice 4 -----------------------------------------------------------
    {voiceOffsetId(3), "Voice 4 Transpose", "V4 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 3},
    {voiceGainId(3),   "Voice 4 Gain",         "V4 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 3},
    {voiceMuteId(3),   "Voice 4 Mute",         "V4 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 3},
    {voiceDelayId(3),  "Voice 4 Base Delay",   "V4 Delay",  "ms",        kDomMs,   kDefaultBaseMs[3], kAutomate, kUnitVoiceBase + 3},
    // -- voice 5 -----------------------------------------------------------
    {voiceOffsetId(4), "Voice 5 Transpose", "V5 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 4},
    {voiceGainId(4),   "Voice 5 Gain",         "V5 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 4},
    {voiceMuteId(4),   "Voice 5 Mute",         "V5 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 4},
    {voiceDelayId(4),  "Voice 5 Base Delay",   "V5 Delay",  "ms",        kDomMs,   kDefaultBaseMs[4], kAutomate, kUnitVoiceBase + 4},
    // -- voice 6 -----------------------------------------------------------
    {voiceOffsetId(5), "Voice 6 Transpose", "V6 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 5},
    {voiceGainId(5),   "Voice 6 Gain",         "V6 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 5},
    {voiceMuteId(5),   "Voice 6 Mute",         "V6 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 5},
    {voiceDelayId(5),  "Voice 6 Base Delay",   "V6 Delay",  "ms",        kDomMs,   kDefaultBaseMs[5], kAutomate, kUnitVoiceBase + 5},
    // -- voice 7 -----------------------------------------------------------
    {voiceOffsetId(6), "Voice 7 Transpose", "V7 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 6},
    {voiceGainId(6),   "Voice 7 Gain",         "V7 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 6},
    {voiceMuteId(6),   "Voice 7 Mute",         "V7 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 6},
    {voiceDelayId(6),  "Voice 7 Base Delay",   "V7 Delay",  "ms",        kDomMs,   kDefaultBaseMs[6], kAutomate, kUnitVoiceBase + 6},
    // -- voice 8 -----------------------------------------------------------
    {voiceOffsetId(7), "Voice 8 Transpose", "V8 Transp", "semitones", kDomSemi, 0.0, kAutomate, kUnitVoiceBase + 7},
    {voiceGainId(7),   "Voice 8 Gain",         "V8 Gain",   "",          kDomGain, 1.0, kAutomate, kUnitVoiceBase + 7},
    {voiceMuteId(7),   "Voice 8 Mute",         "V8 Mute",   "",          kDomBool, 0.0, kAutomate, kUnitVoiceBase + 7},
    {voiceDelayId(7),  "Voice 8 Base Delay",   "V8 Delay",  "ms",        kDomMs,   kDefaultBaseMs[7], kAutomate, kUnitVoiceBase + 7},
    // -- R34 (id 38): the chain-end stereo width --------------------------
    {kStereoWidth, "Stereo Width",      "Width",     "",          kDomWidth,  1.0, kAutomate, kUnitGlobal},
    // -- R35 (ids 39..48): the Low End section (the sub + bass-harmonics
    // stage; defaults keep BOTH sections off and the duck at 0 = the stage
    // is BIT-NEUTRAL; see the R35 research record + low_end.hpp)
    {kSubEnable,  "Sub Enable",    "Sub",     "",       kDomBool,    0.0, kAutomate, kUnitLowEnd},
    {kSubLevel,   "Sub Level",     "SubLvl",   "dB",     kDomDb,      0.0, kAutomate, kUnitLowEnd},
    {kSubOctaves, "Sub Octaves",   "SubOct",   "",       kDomOctaves, 1.0, kAutomate, kUnitLowEnd},
    {kSubRangeLo, "Sub Range Low", "SubLo",    "Hz",     kDomRangeLo, 20.0, kAutomate, kUnitLowEnd},
    {kSubRangeHi, "Sub Range High", "SubHi",   "Hz",     kDomRangeHi, 60.0, kAutomate, kUnitLowEnd},
    {kHarmEnable, "Harmonics Enable", "Harm",  "",       kDomBool,    0.0, kAutomate, kUnitLowEnd},
    {kHarmLevel,  "Harmonics Level", "HarmLvl", "dB",   kDomDb,      0.0, kAutomate, kUnitLowEnd},
    {kHarmShape,  "Harmonic Shape", "HarmShape", "",    kDomShape,   0.0, kAutomate, kUnitLowEnd},
    {kLowDuck,    "Low Duck",      "Duck",     "",       kDomDuck,    0.0, kAutomate, kUnitLowEnd},
    {kLowXover,   "Low Crossover", "Xover",    "Hz",     kDomXover,   100.0, kAutomate, kUnitLowEnd},
    // -- R38 (id 49): the Low End solo/audition mode ----------------------
    {kLowSolo,    "Low End Solo",  "Solo",     "",       kDomSolo,    0.0, kAutomate, kUnitLowEnd},
    // -- R42 (ids 50..51): the Chord Architecture static layer -------------
    // (the chord presets address up to 16 engine voices through the direct
    // motor API; mode 0 = Off = the chord layer is INERT, bit-neutral)
    {kChordMode,  "Chord Mode",    "Chord",    "",       kDomChordMode, 0.0, kAutomate, kUnitChord},
    {kChordSeed,  "Chord Seed",    "Seed",     "",       kDomChordSeed, 0.0, kAutomate, kUnitChord},
    // -- R43 (ids 52..54): the Chord Architecture's dynamic layer ------
    // (all three defaults 0 = the dynamic layer is INERT, bit-neutral)
    {kChordMotion,"Chord Motion",  "Motion",   "",       kDomChordMotion, 0.0, kAutomate, kUnitChord},
    {kChordDrift, "Chord Drift",   "Drift",    "",       kDomChordDrift, 0.0, kAutomate, kUnitChord},
    // R47: TITLE-ONLY rename "Chord Pan" -> "Voice Spread" (the control is
    // the stage WIDTH scaler, not a left/right balance -- the user's "Nem
    // teljesen ertem az egy szem PAN kapcsoló szerepét"). Ids, domains,
    // defaults, flags and the state layout are UNCHANGED (hosts persist
    // parameter IDS, not titles -- automation and session compatibility
    // are unaffected).
    {kChordPan,   "Voice Spread",   "Spread",   "",       kDomChordPan, 0.0, kAutomate, kUnitChord},
    // -- R47 (ids 55..62): the per-voice stage positions (default 0 = dead
    // center = bit-neutral; each voice placed/nudged on the stage by the
    // user, scaled by the Voice Spread)
    {voicePanId(0), "Voice 1 Pan", "V1 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 0},
    {voicePanId(1), "Voice 2 Pan", "V2 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 1},
    {voicePanId(2), "Voice 3 Pan", "V3 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 2},
    {voicePanId(3), "Voice 4 Pan", "V4 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 3},
    {voicePanId(4), "Voice 5 Pan", "V5 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 4},
    {voicePanId(5), "Voice 6 Pan", "V6 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 5},
    {voicePanId(6), "Voice 7 Pan", "V7 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 6},
    {voicePanId(7), "Voice 8 Pan", "V8 Pan",  "", kDomVoicePan, 0.0, kAutomate, kUnitVoiceBase + 7},
    // -- R48 (ids 63..65): the Morphing Layer -- the morph TARGET (the B
    // side of the recipe morph; the live chord is the A side) + the
    // continuous Morph amount. All three defaults inert (0/0/0: the layer
    // touches the engine ZERO times -- bit-neutral).
    {kMorphMode,   "Morph Target", "MorphMode", "", kDomMorphMode, 0.0, kAutomate, kUnitChord},
    {kMorphSeed,   "Morph Seed",   "MorphSeed", "", kDomMorphSeed, 0.0, kAutomate, kUnitChord},
    {kMorphAmount, "Morph",        "Morph",     "", kDomMorphAmount, 0.0, kAutomate, kUnitChord},
    // -- R49 (id 66): the Section-Wandering Stage -- the choir's spatial
    // breath on ONE amount parameter (the section block walk + the
    // within-section shuffle + the doubler trail walk). Default inert
    // (0: the layer touches the engine ZERO times -- bit-neutral).
    {kChordWander, "Chord Wander", "Wander",    "", kDomChordWander, 0.0, kAutomate, kUnitChord},
    // -- R52 (ids 67..79): the Bank Kernel — the FULL bank schema in one
    // step (the iron rule 3): the master + 4 banks x [enable, engine,
    // mix]. Defaults: master off + banks off = the banks layer is INERT
    // (the default output bit-identical to the R49 record — the lockstep
    // law). The engine choice is the exteng registry's stable order (R52:
    // 0 = vardelay; R53 appends the spectral engines as new values).
    {kBankMaster,  "Banks Master",  "Banks",     "", kDomBool,       0.0, kAutomate, kUnitBanks},
    {bankEnableId(0), "Bank 1 On",  "Bk1 On",    "", kDomBool,       0.0, kAutomate, kUnitBanks},
    {bankEngineId(0), "Bank 1 Engine", "Bk1 Eng", "", kDomBankEngine, 0.0, kAutomate, kUnitBanks},
    {bankMixId(0), "Bank 1 Mix",    "Bk1 Mix",   "", kDomBankMix,    1.0, kAutomate, kUnitBanks},
    {bankEnableId(1), "Bank 2 On",  "Bk2 On",    "", kDomBool,       0.0, kAutomate, kUnitBanks},
    {bankEngineId(1), "Bank 2 Engine", "Bk2 Eng", "", kDomBankEngine, 0.0, kAutomate, kUnitBanks},
    {bankMixId(1), "Bank 2 Mix",    "Bk2 Mix",   "", kDomBankMix,    1.0, kAutomate, kUnitBanks},
    {bankEnableId(2), "Bank 3 On",  "Bk3 On",    "", kDomBool,       0.0, kAutomate, kUnitBanks},
    {bankEngineId(2), "Bank 3 Engine", "Bk3 Eng", "", kDomBankEngine, 0.0, kAutomate, kUnitBanks},
    {bankMixId(2), "Bank 3 Mix",    "Bk3 Mix",   "", kDomBankMix,    1.0, kAutomate, kUnitBanks},
    {bankEnableId(3), "Bank 4 On",  "Bk4 On",    "", kDomBool,       0.0, kAutomate, kUnitBanks},
    {bankEngineId(3), "Bank 4 Engine", "Bk4 Eng", "", kDomBankEngine, 0.0, kAutomate, kUnitBanks},
    {bankMixId(3), "Bank 4 Mix",    "Bk4 Mix",   "", kDomBankMix,    1.0, kAutomate, kUnitBanks},
    // clang-format on
};

static_assert(voiceOffsetId(7) == 34 && voiceDelayId(7) == 37 &&
                  kStereoWidth == 38 && kSubEnable == 39 && kLowXover == 48 &&
                  kLowSolo == 49 && kChordMode == 50 && kChordSeed == 51 &&
                  kChordMotion == 52 && kChordDrift == 53 && kChordPan == 54 &&
                  kVoicePanBase == 55 && voicePanId(7) == 62 &&
                  kMorphMode == 63 && kMorphSeed == 64 && kMorphAmount == 65 &&
                  kChordWander == 66 && kBankMaster == 67 &&
                  kBankEnableBase == 68 && kBankEngineBase == 69 &&
                  kBankMixBase == 70 && bankEnableId(3) == 77 &&
                  bankEngineId(3) == 78 && bankMixId(3) == 79,
              "param id layout");

//--------------------------------------------------------------------------
// Per-parameter help text (R21-P0: "help text or equivalent metadata").
// One static ASCII line per parameter id, exposed via paramHelp(); consumed
// by the validation kit's parameter dump, the wrapper documentation and
// (in future GUI rounds) a tooltip layer. Static + allocation-free for the
// same reasons as the spec table itself (audio-thread safe domainOf()
// consults the same translation unit).
//--------------------------------------------------------------------------

const char* const kParamHelp[kNumParams] = {
    "Bypass the effect (crossfaded; the dry path is latency-aligned).",
    "Global transposition in semitones applied to EVERY voice. Composition "
    "law: each voice's pitch ratio = global ratio * voice ratio (semitones "
    "add, ratios multiply). Default 0.",
    "Number of active voices (1..8). Voices beyond the first follow their "
    "own Transpose/Base Delay; entering voices fade in and the voice-count "
    "normalisation compensates loudness.",
    "Harmony Map (formerly titled 'Spread'): a MUSICAL harmony-map switch -- "
    "NOT stereo widening. ON: a voice with a zero explicit Transpose follows "
    "the musical spread table (voice 2 = +7 semitones, voice 3 = +12, ...); "
    "a voice with a NONZERO Transpose displaces its spread-table slot while "
    "keeping the global transposition. OFF: every voice uses exactly its own "
    "Transpose value. Stereo output remains strict dual-mono for identical "
    "L/R input either way. Default ON.",
    "Global wet feedback coefficient [0, 0.9] (host-facing subset of the "
    "engine's (-1,1) domain). 0 = off.",
    "Wet/dry mix [0,1]: 1 = fully wet (default), 0 = dry only. Bypass is the "
    "separate parameter 0.",
    // per-voice entries (ids 6..37): four texts per voice
    "Voice 1's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 1 uses its spread-table slot (unison).",
    "Voice 1 output gain, linear [0,2] (1 = unity).",
    "Mute voice 1 (ramped out; DSP state stays warm).",
    "Voice 1 base delay in ms [0,200]; default = (256+32*0)/48 ms. Changes are "
    "crossfaded. Distinct per-voice delays = the inter-voice temporal spacing.",
    "Voice 2's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 2 follows the spread table (+7 semitones).",
    "Voice 2 output gain, linear [0,2] (1 = unity).",
    "Mute voice 2 (ramped out; DSP state stays warm).",
    "Voice 2 base delay in ms [0,200]; default = (256+32*1)/48 ms (0.667 ms "
    "behind voice 1 at 48 kHz). Changes are crossfaded.",
    "Voice 3's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 3 follows the spread table (+12 semitones).",
    "Voice 3 output gain, linear [0,2] (1 = unity).",
    "Mute voice 3 (ramped out; DSP state stays warm).",
    "Voice 3 base delay in ms [0,200]; default = (256+32*2)/48 ms. Changes are "
    "crossfaded.",
    "Voice 4's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 4 follows the spread table.",
    "Voice 4 output gain, linear [0,2] (1 = unity).",
    "Mute voice 4 (ramped out; DSP state stays warm).",
    "Voice 4 base delay in ms [0,200]; default = (256+32*3)/48 ms. Changes are "
    "crossfaded.",
    "Voice 5's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 5 follows the spread table.",
    "Voice 5 output gain, linear [0,2] (1 = unity).",
    "Mute voice 5 (ramped out; DSP state stays warm).",
    "Voice 5 base delay in ms [0,200]; default = (256+32*4)/48 ms. Changes are "
    "crossfaded.",
    "Voice 6's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 6 follows the spread table.",
    "Voice 6 output gain, linear [0,2] (1 = unity).",
    "Mute voice 6 (ramped out; DSP state stays warm).",
    "Voice 6 base delay in ms [0,200]; default = (256+32*5)/48 ms. Changes are "
    "crossfaded.",
    "Voice 7's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 7 follows the spread table.",
    "Voice 7 output gain, linear [0,2] (1 = unity).",
    "Mute voice 7 (ramped out; DSP state stays warm).",
    "Voice 7 base delay in ms [0,200]; default = (256+32*6)/48 ms. Changes are "
    "crossfaded.",
    "Voice 8's own transposition in semitones; composes with the Global Pitch "
    "Shift (ratios multiply, semitones add). Zero + Harmony Map ON: voice 8 follows the spread table.",
    "Voice 8 output gain, linear [0,2] (1 = unity).",
    "Mute voice 8 (ramped out; DSP state stays warm).",
    "Voice 8 base delay in ms [0,200]; default = (256+32*7)/48 ms. Changes are "
    "crossfaded.",
    // R34 (id 38)
    "Stereo image width at the END of the chain [0,1] (R34): 1 = the "
    "original image (bit-neutral), 0 = full mono collapse. The collapse is "
    "energy-preserving: the compensation adapts to the measured L/R "
    "correlation (dual-mono content collapses at exact unity, uncorrelated "
    "content at +3 dB; out-of-phase content is clamped at +6 dB -- it cannot "
    "survive a mono collapse at any finite gain). Bypass disables the stage. "
    "NOT the Harmony Map (id 3): that is the musical per-voice interval "
    "switch, this is the stereo image.",
    // R35 (ids 39..48): the Low End section
    "Sub section enable (R35): a pitch-tracked sub-octave sine generated "
    "from the tracked input bass note, added mono-centered into L/R before "
    "the width stage. Default OFF (the stage is bit-neutral).",
    "Sub level in dB [-24,+12] relative to the key-band envelope (0 dB = the "
    "sub tracks the program's low-band level).",
    "Sub octave depth: 1 = one octave below the tracked f0 (f0/2), 2 = two "
    "octaves (f0/4). Switching mid-note crossfades through a ~10 ms dip.",
    "Sub range gate, lower bound (Hz): the sub generates only while the "
    "generated sub frequency f0/octaves is >= this. Default 20 Hz.",
    "Sub range gate, upper bound (Hz): the sub generates only while the "
    "generated sub frequency is <= this. Default 60 Hz (the musical sub "
    "band). Note: with the engine's default detector domain (f0_min 60 Hz) "
    "the tracked input f0 window that generates at octaves=1 is [60,120] Hz "
    "-> sub 30..60 Hz.",
    "Harmonics section enable (R35): the missing-fundamental bass-harmonic "
    "bank (a pitch-tracked, HARMONIC-ONLY series at the tracked f0, "
    "high-passed above the crossover) -- the psychoacoustic bass that small "
    "speakers can reproduce. Default OFF.",
    "Harmonics level in dB [-24,+12] (the bank is RMS-normalised; 0 dB "
    "rides the key-band envelope).",
    "Harmonic recipe [0,1]: 0 = the 1/n saw-ish series, 1 = equal "
    "brightness. Continuous in between.",
    "Low Duck [0,1]: crossfades the TRUE low band (below the crossover) down "
    "as the harmonic layer comes up -- the 'small speaker' mode. Rides the "
    "harmonics gate (never thins the bass while no layer is generated). "
    "Default 0 = additive-only.",
    "Low End crossover (Hz [40,400]): the key/duck/harmonics band edge. "
    "Default 100 Hz. Also the harmonics range gate (only the "
    "below-crossover note drives the bank), mirroring the referenced "
    "product class.",
    "Low End Solo (0=off, 1=sub only, 2=harmonics only, 3=both layers, "
    "dry muted): the audition mode -- hear each generator as a standalone "
    "effect. The dry fades with the 5 ms gate-slew law; a soloed-out "
    "layer's gate closes. Does not enable a disabled section. Default 0.",
    // R42 (ids 50..51): the Chord Architecture static layer
    "Chord Mode (0=Off, 1..13 the fixed presets, 14=Random): the static "
    "chord layer. In a nonzero mode the chord OWNS the voice layer -- up "
    "to 16 engine voices placed through the direct motor API (preset "
    "semitones may exceed the manual +-24 st surface: the 16th harmonic is "
    "+48 st, the 16th subharmonic is -48 st); the Global Pitch Shift "
    "transposes the whole chord; Feedback/Mix/Width/Low End stay live. "
    "The manual voice parameters (Voices, Transpose, Gain, Mute, Base "
    "Delay, Harmony Map) mirror their values and take effect again the "
    "moment the mode returns to Off. Default 0 = Off: the chord layer is "
    "inert (bit-neutral).",
    "Chord Seed (0..4095; meaningful only in Random mode): the seeded "
    "random recipe's seed. Every seed is a different DETERMINISTIC chord "
    "(the splitmix64 integer decision tree -- voice count, structure "
    "family, scale, octave dispersion, gain family; bit-exact "
    "reproducible, automatable). The editor's R button steps the seed "
    "+1 (and switches the mode to Random): every press is a new random "
    "chord.",
    // R43 (ids 52..54): the Chord Architecture's dynamic layer
    "Chord Motion ([-1,+1], default 0 = off; R43): the Shepard glide. "
    "The sign is the direction (rising/falling), the magnitude the speed "
    "via the quadratic law rate = 48*|m|*m st/s (1: the full 4-octave "
    "window per second; 0.5: 12 st/s; 0.25: 3 st/s). In a chord mode every "
    "recipe voice rides the 4-octave window [0,+48] st with the tent "
    "envelope (silent at the edges, full at the center); a voice crossing "
    "an edge wraps to the other side at ZERO envelope (the inaudible "
    "crossing), so the lattice glides forever while the chord keeps its "
    "intervals mod 4 octaves. The glide rides the engine's own per-voice "
    "ratio glide -- click-free by construction. Inert at chord Off.",
    "Chord Drift ([0,1], default 0 = off; R43): the seeded per-voice slow "
    "detune wander, up to +-50*drift cents per voice. Each voice's "
    "triangle LFO (period 21..34 s) and phase are integer draws from the "
    "CHORD SEED (the splitmix64 family -- the seed that fixes the chord "
    "fixes its drift). Active only in a chord mode; bit-exact "
    "deterministic everywhere.",
    "Chord Pan ([0,1], default 0 = every voice dead center at unity gain "
    "-- bit-neutral; R43, retitled Voice Spread at R47): the stage WIDTH "
    "scaler -- NOT a left/right balance. What it scales (R47): in a chord "
    "mode, the recipe's own stage picture (the choir's standing picture; "
    "the spectral family's CENTERED-FAN grid -- the fundamental dead "
    "center, the partials in symmetric pairs) plus each voice's Pan knob "
    "offset; in manual mode, each voice's Pan knob position. The "
    "equal-power-x2 law gainL^2+gainR^2 = 2 keeps every panned voice's "
    "energy (a hard-panned side carries sqrt(2) vs 0). Works in BOTH "
    "layers (chord AND manual); mono configurations ignore it.",
    // R47 (ids 55..62): the per-voice stage positions
    "Voice 1 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 1 stands on the stage. Manual mode: the voice's own "
    "position, scaled by Voice Spread (-1 hard left, +1 hard right; a "
    "single voice stays dead center until placed -- the R47 fix). Chord "
    "mode: the knob OFFSETS the recipe slot's stage position (clamped), "
    "so any preset voice can be nudged without leaving the preset.",
    "Voice 2 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 2 stands on the stage (manual: own position x Voice "
    "Spread; chord: the offset on the recipe slot's position).",
    "Voice 3 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 3 stands on the stage (manual: own position x Voice "
    "Spread; chord: the offset on the recipe slot's position).",
    "Voice 4 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 4 stands on the stage (manual: own position x Voice "
    "Spread; chord: the offset on the recipe slot's position).",
    "Voice 5 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 5 stands on the stage (manual: own position x Voice "
    "Spread; chord: the offset on the recipe slot's position).",
    "Voice 6 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 6 stands on the stage (manual: own position x Voice "
    "Spread; chord: the offset on the recipe slot's position).",
    "Voice 7 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 7 stands on the stage (manual: own position x Voice "
    "Spread; chord: the offset on the recipe slot's position).",
    "Voice 8 Pan ([-1,+1], default 0 = dead center, bit-neutral; R47): "
    "where voice 8 stands on the stage (manual: own position x Voice "
    "Spread; chord: the offset on the recipe slot's position).",
    // R48 (ids 63..65): the Morphing Layer
    "Morph Target (0=none -- the morph layer inert at every amount; 1..13 "
    "the fixed presets; 14=Random via the Morph Seed; R48): the B side of "
    "the recipe morph. The live chord (Chord Mode + Chord Seed) is the A "
    "side; the Morph parameter walks the whole stage picture between "
    "them -- every voice glides to its seat in the target, the singer "
    "lateness and stage positions travel, the gain profiles crossfade at "
    "equal power with the count compensation (leaving the endpoint "
    "changes WHO sings, not how loud the choir is). A target equal to "
    "the live mode is the identity morph (the knob changes nothing).",
    "Morph Seed (0..4095; meaningful only when Morph Target = 14): the "
    "target recipe's Random seed -- the same splitmix64 determinism as "
    "the live Chord Seed (every seed a different deterministic target "
    "choir).",
    "Morph ([0,1], default 0 = the live recipe BIT FOR BIT -- "
    "bit-neutral; R48): the continuous recipe morph toward the Morph "
    "Target. 1.0 = the target recipe BIT FOR BIT (the endpoint law: a "
    "full morph IS the target). The interior walks the equal-power "
    "crossfade (wA=sqrt(1-t), wB=sqrt(t): the choir does not dip while "
    "reshaping); the voices' pitch travel rides the engine's own ratio "
    "glide -- click-free by construction. AUTOMATABLE: a morph ramp is "
    "the musical gesture (a choir reshaping itself over a bar). Active "
    "only in a chord mode with a nonzero target.",
    // R49 (id 66): the Section-Wandering Stage
    "Chord Wander ([0,1], default 0 = off; R49): the choir's spatial "
    "breath -- the standing picture becomes a living choir. Each SECTION "
    "of the register (bass below -5 st, middle around, high above +8) "
    "slowly trades its place across the stage as one body (the section "
    "block walk, +-0.40) while each singer drifts around the moving "
    "section (the within-section shuffle, +-0.15); each section doubler's "
    "Haas trail breathes within the section band [8, 40] ms (never combs "
    "into the leader, never detaches into an echo). All three walks ride "
    "the ONE amount on seeded splitmix64 LFO clocks -- three INDEPENDENT "
    "stream families derived from the live CHORD SEED (the seed that "
    "fixes the chord fixes its stage walk; never correlating with the R43 "
    "pitch drift). The edit is layer-defining (the cycle restarts at its "
    "home phase, like the drift); bit-exact deterministic everywhere; "
    "inert at chord Off.",
    // R52 (ids 67..79): the Bank Kernel
    "Banks Master (on/off, default off; R52): the single neutrality gate "
    "for the whole engine-bank layer. OFF: every bank is inert and the "
    "default output is bit-identical to the R49 record (the lockstep law). "
    "ON: the enabled banks run as additive wet sections beside the frozen "
    "core — the same mono input, the same per-voice surface (ratios, panned "
    "gains, singer delays), mixed in before the low-end/width chain end "
    "(the chain stages see every bank), computed on the shared worker pool "
    "(the audio thread never waits; not-ready frames are served "
    "latency-compensated dry and counted).",
    "Bank 1 On (on/off, default off; R52): enables bank 1. The bank's "
    "engine (see Bank 1 Engine) sings the whole voice surface alongside "
    "the core at the Bank 1 Mix level.",
    "Bank 1 Engine (choice; R53: 0 = Vardelay — the Doppler-style musical "
    "shifter from the collector line, per-voice; 1 = PV Classic — the "
    "phase vocoder baseline; 2 = PV Phase-Locked — the L-D'99 peak-locked "
    "spectral shifter; 3 = Varispeed — the rate-following tape reference "
    "[windowed-splice geometry]; R54: 4 = TimePitch — the TD-PSOLA "
    "character voice [pitch-synchronous, the streaming pYIN tracker]; "
    "5 = Signalsmith — the spectral glass with the tracked formant base "
    "[the float class, per-build pinned]; R55: 6 = WORLD — the deep bank, "
    "the source-filter vocoder voice [F0/envelope/aperiodicity "
    "resynthesis, the heaviest class under the admission cap: the first 6 "
    "voices sing the WORLD character, the rest stay on the core; the deep-L "
    "report ~0.25 s when a WORLD bank runs]). The registry's stable order, "
    "indices never move; a live change crossfades to the new engine (the "
    "retire/fade/adopt law).",
    "Bank 1 Mix ([0,1], default 1 = full wet): bank 1's contribution level.",
    "Bank 2 On (on/off, default off; R52): see Bank 1 On.",
    "Bank 2 Engine (choice; see Bank 1 Engine).",
    "Bank 2 Mix ([0,1], default 1): bank 2's contribution level.",
    "Bank 3 On (on/off, default off; R52): see Bank 1 On.",
    "Bank 3 Engine (choice; see Bank 1 Engine).",
    "Bank 3 Mix ([0,1], default 1): bank 3's contribution level.",
    "Bank 4 On (on/off, default off; R52): see Bank 1 On.",
    "Bank 4 Engine (choice; see Bank 1 Engine).",
    "Bank 4 Mix ([0,1], default 1): bank 4's contribution level.",
};

static_assert(sizeof(kParamHelp) / sizeof(kParamHelp[0]) == kNumParams,
              "help text table must cover all 80 parameters");

}  // namespace

const ParamSpec& paramSpec(uint32_t id) {
    return kSpecs[id < static_cast<uint32_t>(kNumParams) ? id : 0];
}

/// R21-P0: static per-parameter help text (see kParamHelp above).
const char* paramHelp(uint32_t id) {
    return kParamHelp[id < static_cast<uint32_t>(kNumParams) ? id : 0];
}

//--------------------------------------------------------------------------
// Conversions
//--------------------------------------------------------------------------

ParamDomain domainOf(uint32_t id) { return paramSpec(id).domain; }

double plainFromNormalized(uint32_t id, double norm) {
    const ParamDomain d = domainOf(id);
    if (std::isnan(norm)) norm = 0.0;
    if (norm < 0.0) norm = 0.0;
    if (norm > 1.0) norm = 1.0;
    const double span = d.maxPlain - d.minPlain;
    double plain;
    if (d.stepPlain > 0.0) {
        // Quantize to the step grid. For step-aligned normalized values the
        // round-trip is exact (the quantization absorbs <=1e-12 rounding).
        const double steps = (norm * span) / d.stepPlain;
        plain = d.minPlain + std::floor(steps + 0.5) * d.stepPlain;
    } else {
        plain = d.minPlain + norm * span;
    }
    if (plain < d.minPlain) plain = d.minPlain;
    if (plain > d.maxPlain) plain = d.maxPlain;
    return plain;
}

double normalizedFromPlain(uint32_t id, double plain) {
    const ParamDomain d = domainOf(id);
    if (std::isnan(plain)) plain = d.minPlain;
    if (plain < d.minPlain) plain = d.minPlain;
    if (plain > d.maxPlain) plain = d.maxPlain;
    const double span = d.maxPlain - d.minPlain;
    double norm = (plain - d.minPlain) / span;
    if (d.stepPlain > 0.0) {
        const double steps = std::floor((plain - d.minPlain) / d.stepPlain + 0.5);
        norm = (steps * d.stepPlain) / span;
    }
    if (norm < 0.0) norm = 0.0;
    if (norm > 1.0) norm = 1.0;
    return norm;
}

double msToBaseDelaySamples(double ms, double sampleRate, double grain) {
    if (!(sampleRate > 0.0) || std::isnan(sampleRate)) sampleRate = 48000.0;
    if (std::isnan(ms) || ms < 0.0) ms = 0.0;
    double s = ms * sampleRate / 1000.0;
    const double lo = 1.0;  // the core requires delay > 0 STRICTLY
    const double hi = maxBaseDelaySamples(grain);
    if (s < lo) s = lo;
    if (s > hi) s = hi;
    return s;
}

//--------------------------------------------------------------------------
// Surface
//--------------------------------------------------------------------------

Surface defaultSurface() {
    Surface s{};
    s.bypass = 0.0;
    s.pitchSemi = 0.0;
    s.voices = 1.0;   // core Config default
    s.spread = 1.0;   // core Config default (true)
    s.feedback = 0.0; // core Config default
    s.wetDry = 1.0;   // core default: bit-neutral all-wet path
    for (int v = 0; v < kMaxVoices; ++v) {
        s.offset[v] = 0.0;
        s.gain[v] = 1.0;
        s.mute[v] = 0.0;
        s.baseMs[v] = kDefaultBaseMs[v];
        s.pan[v] = 0.0;  // R47: dead center (bit-neutral at every spread)
    }
    s.stereoWidth = 1.0;  // R34: the bit-neutral original image
    // R35: the Low End section defaults (both sections OFF, duck 0 = the
    // stage is bit-neutral; see the R35 research record)
    s.subEnable = 0.0;
    s.subLevelDb = 0.0;
    s.subOctaves = 1.0;
    s.subRangeLoHz = 20.0;
    s.subRangeHiHz = 60.0;
    s.harmEnable = 0.0;
    s.harmLevelDb = 0.0;
    s.harmShape = 0.0;
    s.lowDuck = 0.0;
    s.lowXoverHz = 100.0;
    s.lowSolo = 0.0;  // R38: the normal mix (bit-neutral)
    // R42: the Chord Architecture defaults (mode 0 = Off: the chord layer
    // is INERT -- bit-neutral; seed 0)
    s.chordMode = 0.0;
    s.chordSeed = 0.0;
    // R43: the dynamic layer defaults (0/0/0 = the layer is INERT,
    // bit-neutral -- the pre-R43 matrices untouched by construction)
    s.chordMotion = 0.0;
    s.chordDrift = 0.0;
    s.chordPan = 0.0;
    // R48: the Morphing Layer defaults (0/0/0: no target, the layer
    // INERT -- it touches the engine ZERO times, bit-neutral)
    s.morphMode = 0.0;
    s.morphSeed = 0.0;
    s.morphAmount = 0.0;
    // R49: the Section-Wandering Stage default (0: the wander layer
    // INERT -- it touches the engine ZERO times, bit-neutral)
    s.chordWander = 0.0;
    // R52: the Bank Kernel defaults (master off + banks off + mix 1:
    // the BankHosts are never prepared at the default surface — the
    // layer is INERT, bit-neutral — the lockstep law)
    s.bankMaster = 0.0;
    for (int b = 0; b < kBankCount; ++b) {
        s.bankEnable[b] = 0.0;
        s.bankEngine[b] = 0.0;
        s.bankMix[b] = 1.0;
    }
    return s;
}

namespace {

inline double clampPlain(uint32_t id, double plain) {
    const ParamDomain d = domainOf(id);
    if (std::isnan(plain)) plain = d.minPlain;
    if (plain < d.minPlain) plain = d.minPlain;
    if (plain > d.maxPlain) plain = d.maxPlain;
    return plain;
}

}  // namespace

void surfaceToPlainArray(const Surface& s, double out[kNumParams]) {
    out[kBypass] = s.bypass;
    out[kPitch] = s.pitchSemi;
    out[kVoices] = s.voices;
    out[kSpread] = s.spread;
    out[kFeedback] = s.feedback;
    out[kWetDry] = s.wetDry;
    for (int v = 0; v < kMaxVoices; ++v) {
        out[voiceOffsetId(v)] = s.offset[v];
        out[voiceGainId(v)] = s.gain[v];
        out[voiceMuteId(v)] = s.mute[v];
        out[voiceDelayId(v)] = s.baseMs[v];
        out[voicePanId(v)] = s.pan[v];  // R47 (ids 55..62)
    }
    out[kStereoWidth] = s.stereoWidth;
    out[kSubEnable] = s.subEnable;
    out[kSubLevel] = s.subLevelDb;
    out[kSubOctaves] = s.subOctaves;
    out[kSubRangeLo] = s.subRangeLoHz;
    out[kSubRangeHi] = s.subRangeHiHz;
    out[kHarmEnable] = s.harmEnable;
    out[kHarmLevel] = s.harmLevelDb;
    out[kHarmShape] = s.harmShape;
    out[kLowDuck] = s.lowDuck;
    out[kLowXover] = s.lowXoverHz;
    out[kLowSolo] = s.lowSolo;
    out[kChordMode] = s.chordMode;
    out[kChordSeed] = s.chordSeed;
    out[kChordMotion] = s.chordMotion;
    out[kChordDrift] = s.chordDrift;
    out[kChordPan] = s.chordPan;
    out[kMorphMode] = s.morphMode;    // R48 (ids 63..65)
    out[kMorphSeed] = s.morphSeed;
    out[kMorphAmount] = s.morphAmount;
    out[kChordWander] = s.chordWander;  // R49 (id 66)
    out[kBankMaster] = s.bankMaster;    // R52 (ids 67..79)
    for (int b = 0; b < kBankCount; ++b) {
        out[bankEnableId(b)] = s.bankEnable[b];
        out[bankEngineId(b)] = s.bankEngine[b];
        out[bankMixId(b)] = s.bankMix[b];
    }
}

void plainArrayToSurface(const double in[kNumParams], Surface& s) {
    // Clamp every plain value into its parameter domain (defensive against
    // corrupt/hand-edited state blobs).
    s.bypass = clampPlain(kBypass, in[kBypass]);
    s.pitchSemi = clampPlain(kPitch, in[kPitch]);
    s.voices = clampPlain(kVoices, in[kVoices]);
    s.spread = clampPlain(kSpread, in[kSpread]);
    s.feedback = clampPlain(kFeedback, in[kFeedback]);
    s.wetDry = clampPlain(kWetDry, in[kWetDry]);
    for (int v = 0; v < kMaxVoices; ++v) {
        s.offset[v] = clampPlain(voiceOffsetId(v), in[voiceOffsetId(v)]);
        s.gain[v] = clampPlain(voiceGainId(v), in[voiceGainId(v)]);
        s.mute[v] = clampPlain(voiceMuteId(v), in[voiceMuteId(v)]);
        s.baseMs[v] = clampPlain(voiceDelayId(v), in[voiceDelayId(v)]);
        s.pan[v] = clampPlain(voicePanId(v), in[voicePanId(v)]);  // R47
    }
    s.stereoWidth = clampPlain(kStereoWidth, in[kStereoWidth]);
    s.subEnable = clampPlain(kSubEnable, in[kSubEnable]);
    s.subLevelDb = clampPlain(kSubLevel, in[kSubLevel]);
    s.subOctaves = clampPlain(kSubOctaves, in[kSubOctaves]);
    s.subRangeLoHz = clampPlain(kSubRangeLo, in[kSubRangeLo]);
    s.subRangeHiHz = clampPlain(kSubRangeHi, in[kSubRangeHi]);
    s.harmEnable = clampPlain(kHarmEnable, in[kHarmEnable]);
    s.harmLevelDb = clampPlain(kHarmLevel, in[kHarmLevel]);
    s.harmShape = clampPlain(kHarmShape, in[kHarmShape]);
    s.lowDuck = clampPlain(kLowDuck, in[kLowDuck]);
    s.lowXoverHz = clampPlain(kLowXover, in[kLowXover]);
    s.lowSolo = clampPlain(kLowSolo, in[kLowSolo]);
    s.chordMode = clampPlain(kChordMode, in[kChordMode]);
    s.chordSeed = clampPlain(kChordSeed, in[kChordSeed]);
    s.chordMotion = clampPlain(kChordMotion, in[kChordMotion]);
    s.chordDrift = clampPlain(kChordDrift, in[kChordDrift]);
    s.chordPan = clampPlain(kChordPan, in[kChordPan]);
    s.morphMode = clampPlain(kMorphMode, in[kMorphMode]);    // R48
    s.morphSeed = clampPlain(kMorphSeed, in[kMorphSeed]);
    s.morphAmount = clampPlain(kMorphAmount, in[kMorphAmount]);
    s.chordWander = clampPlain(kChordWander, in[kChordWander]);  // R49
    s.bankMaster = clampPlain(kBankMaster, in[kBankMaster]);      // R52
    for (int b = 0; b < kBankCount; ++b) {
        s.bankEnable[b] = clampPlain(bankEnableId(b), in[bankEnableId(b)]);
        s.bankEngine[b] = clampPlain(bankEngineId(b), in[bankEngineId(b)]);
        s.bankMix[b] = clampPlain(bankMixId(b), in[bankMixId(b)]);
    }
}

//--------------------------------------------------------------------------
// State blob
//--------------------------------------------------------------------------

namespace {

constexpr uint32_t kStateMagic = 0x3152564Fu;  // 'O','V','R','1' (LE byte order)
// R19: version 2 adds the four 16.0.0 Config fields after bypass_seconds
// (detector_mode + the three transition-time fields). Version 1 blobs (the
// R16-R18 'OctavoxNative' and R18-WDB variant blobs) remain READABLE: the
// new fields take the 16.0.0 defaults and the caller (the processor) forces
// the compile-time selections on top.
// R34: version 3 appends the 39th plain double (the Stereo Width value,
// param id 38) after the per-voice block. Version 1/2 blobs remain
// READABLE: the width takes the bit-neutral default 1.0 (a restored
// pre-R34 session is bit-identical to a pre-R34 build).
// R35: version 4 appends the 10 Low End plain doubles (param ids 39..48)
// after the width. Version 1/2/3 blobs remain READABLE: the Low End slots
// take the bit-neutral defaults (both sections OFF, duck 0 -- a restored
// pre-R35 session is bit-identical to a pre-R35 build).
// R38: version 5 appends the Low End Solo double (param id 49). Version
// 1/2/3/4 blobs remain READABLE: the solo takes the bit-neutral default 0
// (a restored pre-R38 session is bit-identical to a pre-R38 build).
// R42: version 6 appends the two Chord Architecture doubles (param ids
// 50..51: Chord Mode + Chord Seed). Version 1..5 blobs remain READABLE:
// the chord slots take the bit-neutral defaults (mode 0 = Off, seed 0 --
// a restored pre-R42 session is bit-identical to a pre-R42 build: the
// chord layer is INERT at mode 0).
// R43: version 7 appends the three dynamic-layer doubles (param ids
// 52..54: Chord Motion + Chord Drift + Chord Pan). Version 1..6 blobs
// remain READABLE: the dynamic slots take the bit-neutral defaults
// (0/0/0 -- a restored pre-R43 session is bit-identical to a pre-R43
// build: the dynamic layer is INERT at 0/0/0).
// R47: version 8 appends the eight per-voice pan doubles (param ids
// 55..62: Voice 1..8 Pan). Version 1..7 blobs remain READABLE: the pan
// slots take the bit-neutral default 0 (dead center -- a restored
// pre-R47 session is bit-identical to a pre-R47 build at the same Voice
// Spread: every recipe position is the recipe's own, every manual voice
// stands center).
// R48: version 9 appends the three Morphing Layer doubles (param ids
// 63..65: Morph Target + Morph Seed + Morph). Version 1..8 blobs remain
// READABLE: the morph slots take the bit-neutral defaults (0/0/0 -- no
// target, amount 0: a restored pre-R48 session is bit-identical to a
// pre-R48 build: the morph layer is INERT at no-target).
// R49: version 10 appends the Section-Wandering double (param id 66:
// Chord Wander). Version 1..9 blobs remain READABLE: the wander slot
// takes the bit-neutral default 0 (a restored pre-R49 session is
// bit-identical to a pre-R49 build: the wander layer is INERT at 0).
// R52: version 11 appends the 13 Bank Kernel doubles (param ids 67..79).
// Version 1..10 blobs remain READABLE: the bank slots take the
// bit-neutral defaults (master off, banks off, mix 1).
// R56: version 12 appends the BANK BAG section -- 4 banks x 10 canonical
// slot doubles (bank-major, BagKey order), the per-engine configuration
// knobs that are NOT host parameters (the R52 iron rule 3 intact: the
// parameter count stays 80; the bag rides the STATE section, never the
// param count). Version 1..11 blobs remain READABLE: the whole bag
// restores at the CANONICAL defaults -- exactly the R55 preset-baked
// constants (the default-neutrality law: a restored pre-R56 session is
// bit-identical to a pre-R56 build at every engine choice).
// R57: version 13 appends the ENGINE-VOICE section -- 2 doubles (the mode
// flag 0/1 + the remembered pre-mode WetDry), the editor switch's state
// that is NOT a host parameter (the R52 iron rule 3 intact: the
// parameter count stays 80; the mode rides the STATE section, the bag's
// own precedent). Version 1..12 blobs remain READABLE: the pair restores
// at {0, 1} (mode OFF -- a restored pre-R57 session is bit-identical to a
// pre-R57 build; the v13 default-neutrality law).
constexpr int32_t kStateVersion = 13;
constexpr int32_t kStateVersionLegacy12 = 12;
constexpr int32_t kStateVersionLegacy11 = 11;
constexpr int32_t kStateVersionLegacy10 = 10;
constexpr int32_t kStateVersionLegacy9 = 9;
constexpr int32_t kStateVersionLegacy8 = 8;
constexpr int32_t kStateVersionLegacy7 = 7;
constexpr int32_t kStateVersionLegacy6 = 6;
constexpr int32_t kStateVersionLegacy5 = 5;
constexpr int32_t kStateVersionLegacy4 = 4;
constexpr int32_t kStateVersionLegacy3 = 3;
constexpr int32_t kStateVersionLegacy2 = 2;
constexpr int32_t kStateVersionLegacy1 = 1;

bool finiteD(double x) { return std::isfinite(x); }

/// Clamp the config into the core prepare() validity domain. Returns false
/// if a value is non-finite or structurally unfixable (caller rejects).
bool sanitizeConfig(Config& c) {
    if (!finiteD(c.sample_rate) || c.sample_rate <= 0.0) return false;
    if (c.sample_rate > 1.0e6) c.sample_rate = 1.0e6;
    if (!finiteD(c.ratio) || c.ratio <= 0.0) c.ratio = 1.0;
    if (c.max_voices < 1) c.max_voices = 1;
    if (c.max_voices > 64) c.max_voices = 64;
    if (c.voices < 1) c.voices = 1;
    if (c.voices > c.max_voices) c.voices = c.max_voices;
    if (!finiteD(c.grain) || c.grain <= 0.0) return false;
    if (!finiteD(c.base_delay) || c.base_delay < 8.0) c.base_delay = 8.0;
    // ring-range law: base + 32*(mv-1) + 3*grain + 8 < 2^18
    if (c.base_delay + 32.0 * (c.max_voices - 1) + 3.0 * c.grain + 8.0 >= 262144.0)
        return false;
    if (!finiteD(c.fmin) || c.fmin <= 0.0) c.fmin = 55.0;
    if (!finiteD(c.fmax) || c.fmax <= c.fmin) c.fmax = c.fmin + 1.0;
    if (!finiteD(c.s_hysteresis) || c.s_hysteresis < 0.0) c.s_hysteresis = 0.0;
    if (c.f0_history < 1) c.f0_history = 1;
    if (c.f0_history > 64) c.f0_history = 64;
    if (c.detection_interval < 1) c.detection_interval = 1;
    if (!finiteD(c.engagement_seconds) || c.engagement_seconds < 0.0)
        c.engagement_seconds = 0.0;
    if (!finiteD(c.gain_ramp_seconds) || c.gain_ramp_seconds < 0.0)
        c.gain_ramp_seconds = 0.0;
    if (!finiteD(c.bypass_seconds) || c.bypass_seconds < 0.0) c.bypass_seconds = 0.0;
    // R19 fields (v2 blobs; v1 blobs carry the 16.0.0 defaults already)
    if (!finiteD(c.commit_crossfade_seconds) || c.commit_crossfade_seconds < 0.0)
        c.commit_crossfade_seconds = 0.0;
    if (!finiteD(c.delay_crossfade_seconds) || c.delay_crossfade_seconds < 0.0)
        c.delay_crossfade_seconds = 0.0;
    if (!finiteD(c.voice_fade_seconds) || c.voice_fade_seconds < 0.0)
        c.voice_fade_seconds = 0.0;
    if (!finiteD(c.feedback)) c.feedback = 0.0;
    if (c.feedback > 0.999999) c.feedback = 0.999999;
    if (c.feedback < -0.999999) c.feedback = -0.999999;
    const int interp = static_cast<int>(c.interpolation);
    if (interp < 0 || interp > 3) return false;  // reject unknown modes
    const int dmode = static_cast<int>(c.detector_mode);
    if (dmode != static_cast<int>(DetectorMode::FullRate) &&
        dmode != static_cast<int>(DetectorMode::Decimated) &&
        dmode != static_cast<int>(DetectorMode::Hybrid))
        return false;  // reject unknown detector modes
    return true;
}

}  // namespace

bool writeStateData(Steinberg::IBStream* stream, const StateData& st) {
    if (!stream) return false;
    Steinberg::IBStreamer w(stream, kLittleEndian);

    if (!w.writeInt32u(kStateMagic)) return false;
    if (!w.writeInt32(kStateVersion)) return false;

    // Config (17 fields, fixed order)
    if (!w.writeDouble(st.cfg.sample_rate)) return false;
    if (!w.writeDouble(st.cfg.ratio)) return false;
    if (!w.writeInt32(st.cfg.voices)) return false;
    if (!w.writeInt32(st.cfg.max_voices)) return false;
    if (!w.writeInt32(st.cfg.spread ? 1 : 0)) return false;
    if (!w.writeDouble(st.cfg.feedback)) return false;
    if (!w.writeInt32(static_cast<int32>(st.cfg.interpolation))) return false;
    if (!w.writeDouble(st.cfg.grain)) return false;
    if (!w.writeDouble(st.cfg.base_delay)) return false;
    if (!w.writeDouble(st.cfg.fmin)) return false;
    if (!w.writeDouble(st.cfg.fmax)) return false;
    if (!w.writeDouble(st.cfg.s_hysteresis)) return false;
    if (!w.writeInt32(st.cfg.f0_history)) return false;
    if (!w.writeInt32(st.cfg.detection_interval)) return false;
    if (!w.writeDouble(st.cfg.engagement_seconds)) return false;
    if (!w.writeDouble(st.cfg.gain_ramp_seconds)) return false;
    if (!w.writeDouble(st.cfg.bypass_seconds)) return false;
    // R19 (version 2): the 16.0.0 fields
    if (!w.writeInt32(static_cast<int32>(st.cfg.detector_mode))) return false;
    if (!w.writeDouble(st.cfg.commit_crossfade_seconds)) return false;
    if (!w.writeDouble(st.cfg.delay_crossfade_seconds)) return false;
    if (!w.writeDouble(st.cfg.voice_fade_seconds)) return false;

    if (!w.writeInt32(st.channels)) return false;

    // The plain values, fixed order (slot i == parameter id i; v11 = 80)
    double vals[kNumParams];
    surfaceToPlainArray(st.surface, vals);
    if (!w.writeDoubleArray(vals, kNumParams)) return false;
    // R56 (version 12): the BANK BAG section -- 4 banks x 10 canonical
    // slot doubles, bank-major, BagKey order (the sanitised values; the
    // caller guarantees the rows are law-sanitised -- the processor's
    // bag lives sanitised by construction, the pack writer applies the
    // recipes through the same law).
    for (int b = 0; b < kBankCount; ++b) {
        double row[bag::kSlotCount];
        for (int k = 0; k < bag::kSlotCount; ++k)
            row[k] = bag::sanitizeSlot(k, st.bag[b][k]);
        if (!w.writeDoubleArray(row, bag::kSlotCount)) return false;
    }
    // R57 (version 13): the ENGINE-VOICE section -- the mode flag (0/1)
    // and the remembered pre-mode WetDry (sanitised: [0,1], non-finite ->
    // the default 1.0 -- the same defensive class every tail section
    // applies).
    {
        double mode = (st.engineVoiceMode > 0.5) ? 1.0 : 0.0;
        if (!w.writeDouble(mode)) return false;
        double sw = st.engineVoiceSavedWet;
        if (!std::isfinite(sw) || sw < 0.0 || sw > 1.0) sw = 1.0;
        if (!w.writeDouble(sw)) return false;
    }
    return true;
}

bool readStateData(Steinberg::IBStream* stream, StateData& out) {
    if (!stream) return false;
    Steinberg::IBStreamer r(stream, kLittleEndian);

    uint32_t magic = 0;
    int32_t version = 0;
    if (!r.readInt32u(magic) || magic != kStateMagic) return false;
    if (!r.readInt32(version) ||
        (version != kStateVersion && version != kStateVersionLegacy12 &&
         version != kStateVersionLegacy11 &&
         version != kStateVersionLegacy10 &&
         version != kStateVersionLegacy9 &&
         version != kStateVersionLegacy8 &&
         version != kStateVersionLegacy7 &&
         version != kStateVersionLegacy6 &&
         version != kStateVersionLegacy5 &&
         version != kStateVersionLegacy4 &&
         version != kStateVersionLegacy3 &&
         version != kStateVersionLegacy2 && version != kStateVersionLegacy1))
        return false;
    const bool v2 = (version >= kStateVersionLegacy2);
    const bool v3 = (version >= kStateVersionLegacy3);
    const bool v4 = (version >= kStateVersionLegacy4);
    const bool v5 = (version >= kStateVersionLegacy5);
    const bool v6 = (version >= kStateVersionLegacy6);
    const bool v7 = (version >= kStateVersionLegacy7);
    const bool v8 = (version >= kStateVersionLegacy8);
    const bool v9 = (version >= kStateVersionLegacy9);
    const bool v10 = (version >= kStateVersionLegacy10);
    const bool v11 = (version >= kStateVersionLegacy11);
    const bool v12 = (version >= kStateVersionLegacy12);
    const bool v13 = (version >= kStateVersion);

    Config c{};
    int32_t i32 = 0;
    if (!r.readDouble(c.sample_rate)) return false;
    if (!r.readDouble(c.ratio)) return false;
    if (!r.readInt32(c.voices)) return false;
    if (!r.readInt32(c.max_voices)) return false;
    if (!r.readInt32(i32)) return false;
    c.spread = (i32 != 0);
    if (!r.readDouble(c.feedback)) return false;
    if (!r.readInt32(i32)) return false;
    c.interpolation = static_cast<Interpolation>(i32);
    if (!r.readDouble(c.grain)) return false;
    if (!r.readDouble(c.base_delay)) return false;
    if (!r.readDouble(c.fmin)) return false;
    if (!r.readDouble(c.fmax)) return false;
    if (!r.readDouble(c.s_hysteresis)) return false;
    if (!r.readInt32(c.f0_history)) return false;
    if (!r.readInt32(c.detection_interval)) return false;
    if (!r.readDouble(c.engagement_seconds)) return false;
    if (!r.readDouble(c.gain_ramp_seconds)) return false;
    if (!r.readDouble(c.bypass_seconds)) return false;
    if (v2) {
        // R19 (version 2): the 16.0.0 fields
        if (!r.readInt32(i32)) return false;
        c.detector_mode = static_cast<DetectorMode>(i32);
        if (!r.readDouble(c.commit_crossfade_seconds)) return false;
        if (!r.readDouble(c.delay_crossfade_seconds)) return false;
        if (!r.readDouble(c.voice_fade_seconds)) return false;
    }  // else: the 16.0.0 defaults stand (Config{} initialisation)
    if (!r.readInt32(i32)) return false;
    const int32_t channels = i32;

    double vals[kNumParams];
    // v1/v2 blobs carry 38 plain doubles (ids 0..37); v3 appends the R34
    // Stereo Width (id 38); v4 appends the 10 R35 Low End doubles (ids
    // 39..48); v5 appends the R38 Low End Solo (id 49); v6 appends the two
    // R42 Chord Architecture doubles (ids 50..51); v7 appends the three
    // R43 dynamic-layer doubles (ids 52..54); v8 appends the eight R47
    // per-voice pan doubles (ids 55..62); v9 appends the three R48
    // Morphing Layer doubles (ids 63..65); v10 appends the R49
    // Section-Wandering double (id 66); v11 appends the 13 R52 Bank
    // Kernel doubles (ids 67..79). Pre-fill the whole array with
    // the DEFAULT surface so a v1..v10 read leaves every missing slot at
    // its bit-neutral default (width 1.0, both Low End sections off,
    // duck 0, solo off, chord mode Off, motion/drift/pan 0, every voice
    // pan dead center, no morph target at amount 0, the wander 0, the
    // banks master off with every bank off).
    {
        double defaults[kNumParams];
        surfaceToPlainArray(defaultSurface(), defaults);
        for (int i = 0; i < kNumParams; ++i) vals[i] = defaults[i];
    }
    const int blobCount = v11 ? kNumParams
                          : v10 ? 67
                          : v9  ? 66
                          : v8  ? 63
                          : v7  ? 55
                          : v6  ? 52
                          : v5  ? 50
                          : v4  ? 49
                          : v3  ? 39
                                : 38;
    if (!r.readDoubleArray(vals, blobCount))
        return false;

    if (!sanitizeConfig(c)) return false;
    out.cfg = c;
    out.channels = (channels >= 0 && channels <= 64) ? channels : 0;
    plainArrayToSurface(vals, out.surface);
    // R56: the BANK BAG section. Every v1..v11 blob restores with the
    // whole bag at the CANONICAL defaults (exactly the R55 preset-baked
    // constants -- the default-neutrality law, the blob chain law's own
    // cut-blob case). A v12 blob carries 4 banks x 10 slot doubles
    // (bank-major, BagKey order); each slot sanitises through the
    // descriptor table's value law (the blob sanitiser, generated from
    // the table).
    for (int b = 0; b < kBankCount; ++b) {
        if (v12) {
            double row[bag::kSlotCount];
            if (!r.readDoubleArray(row, bag::kSlotCount)) return false;
            for (int k = 0; k < bag::kSlotCount; ++k)
                out.bag[b][k] = bag::sanitizeSlot(k, row[k]);
        } else {
            for (int k = 0; k < bag::kSlotCount; ++k)
                out.bag[b][k] = bag::kCanonicalDefaults[k];
        }
    }
    // R57 (version 13): the ENGINE-VOICE section. Every v1..v12 blob
    // restores with the pair at {0, 1} (mode OFF -- the v13
    // default-neutrality law: a restored pre-R57 session is
    // bit-identical to a pre-R57 build). A v13 blob carries the mode
    // flag + the remembered pre-mode WetDry (sanitised through the same
    // defensive domain).
    if (v13) {
        double mode = 0.0, sw = 1.0;
        if (!r.readDouble(mode)) return false;
        if (!r.readDouble(sw)) return false;
        out.engineVoiceMode = (mode > 0.5) ? 1.0 : 0.0;
        if (!std::isfinite(sw) || sw < 0.0 || sw > 1.0) sw = 1.0;
        out.engineVoiceSavedWet = sw;
    } else {
        out.engineVoiceMode = 0.0;
        out.engineVoiceSavedWet = 1.0;
    }
    return true;
}

//--------------------------------------------------------------------------
// OctavoxParameter
//--------------------------------------------------------------------------

OctavoxParameter::OctavoxParameter(uint32_t id, const Steinberg::Vst::TChar* title,
                                    const Steinberg::Vst::TChar* shortTitle,
                                    const Steinberg::Vst::TChar* units, double minPlain,
                                    double maxPlain, double stepPlain, double defaultPlain,
                                    int32 flags, Steinberg::Vst::UnitID unitId)
    : Parameter(), minPlain_(minPlain), maxPlain_(maxPlain), stepPlain_(stepPlain) {
    ParameterInfo& info = getInfo();
    info.id = id;
    Steinberg::UString(info.title, str16BufferSize(Steinberg::Vst::String128)).assign(title);
    if (shortTitle)
        Steinberg::UString(info.shortTitle, str16BufferSize(Steinberg::Vst::String128))
            .assign(shortTitle);
    if (units)
        Steinberg::UString(info.units, str16BufferSize(Steinberg::Vst::String128))
            .assign(units);
    info.stepCount = (stepPlain > 0.0)
                         ? static_cast<int32>(std::floor((maxPlain - minPlain) / stepPlain + 0.5))
                         : 0;
    info.defaultNormalizedValue = normalizedFromPlain(id, defaultPlain);
    info.flags = flags;
    info.unitId = unitId;
    // R20-P0 (default-parameter initialization): a freshly registered
    // parameter must REPORT the declared default as its CURRENT value.
    // The SDK's Parameter() default constructor initialises valueNormalized
    // {0.} -- NOT the declared default (vstparameters.cpp:48, SDK 3.7.12) --
    // and every host-visible reading path (IEditController::
    // getParamNormalized, the Generic Editor, host automation-flush
    // snapshots) reads the CURRENT value, not info.defaultNormalizedValue.
    // Before this fix a fresh instance reported 0-based values (Pitch
    // -24.00, Wet/Dry 0.00, Spread off, voice gains 0.0, voice offsets
    // -24.00, voice delays 0 ms) while the engine ran the true defaults
    // from defaultSurface() -- inconsistent until the first manual edit
    // pushed a real value through the parameter queue. setNormalized() is
    // called AFTER info is complete; the object is not yet added to any
    // container, so it has no listeners and the changed() notification is
    // a no-op (pure value initialisation, no host-visible side effect).
    setNormalized(info.defaultNormalizedValue);
}

Steinberg::Vst::ParamValue PLUGIN_API OctavoxParameter::toPlain(
    Steinberg::Vst::ParamValue valueNormalized) const {
    // Same formula as the free function (the audio path uses the free one).
    const double span = maxPlain_ - minPlain_;
    double norm = valueNormalized;
    if (std::isnan(norm)) norm = 0.0;
    if (norm < 0.0) norm = 0.0;
    if (norm > 1.0) norm = 1.0;
    double plain;
    if (stepPlain_ > 0.0)
        plain = minPlain_ + std::floor((norm * span) / stepPlain_ + 0.5) * stepPlain_;
    else
        plain = minPlain_ + norm * span;
    if (plain < minPlain_) plain = minPlain_;
    if (plain > maxPlain_) plain = maxPlain_;
    return plain;
}

Steinberg::Vst::ParamValue PLUGIN_API OctavoxParameter::toNormalized(
    Steinberg::Vst::ParamValue plainValue) const {
    const double span = maxPlain_ - minPlain_;
    double plain = plainValue;
    if (std::isnan(plain)) plain = minPlain_;
    if (plain < minPlain_) plain = minPlain_;
    if (plain > maxPlain_) plain = maxPlain_;
    double norm = (plain - minPlain_) / span;
    if (stepPlain_ > 0.0) {
        const double steps = std::floor((plain - minPlain_) / stepPlain_ + 0.5);
        norm = (steps * stepPlain_) / span;
    }
    if (norm < 0.0) norm = 0.0;
    if (norm > 1.0) norm = 1.0;
    return norm;
}

void PLUGIN_API OctavoxParameter::toString(Steinberg::Vst::ParamValue valueNormalized,
                                           Steinberg::Vst::String128 string) const {
    const double plain = toPlain(valueNormalized);
    char buf[32];
    if (stepPlain_ >= 1.0)
        std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::llround(plain)));
    else
        std::snprintf(buf, sizeof(buf), "%.4g", plain);
    Steinberg::UString(string, str16BufferSize(Steinberg::Vst::String128)).fromAscii(buf);
}

bool PLUGIN_API OctavoxParameter::fromString(const Steinberg::Vst::TChar* string,
                                             Steinberg::Vst::ParamValue& valueNormalized) const {
    if (!string) return false;
    Steinberg::UString u(const_cast<Steinberg::Vst::TChar*>(string), -1);
    double plain = 0.0;
    if (!u.scanFloat(plain)) return false;
    valueNormalized = toNormalized(plain);
    return true;
}

//--------------------------------------------------------------------------
// Registration
//--------------------------------------------------------------------------

void registerParameters(Steinberg::Vst::ParameterContainer& parameters) {
    parameters.init(kNumParams + 8, 16);
    for (uint32_t id = 0; id < static_cast<uint32_t>(kNumParams); ++id) {
        const ParamSpec& sp = paramSpec(id);
        Steinberg::Vst::String128 title, shortT, units;
        Steinberg::UString(title, str16BufferSize(Steinberg::Vst::String128))
            .fromAscii(sp.title);
        Steinberg::UString(shortT, str16BufferSize(Steinberg::Vst::String128))
            .fromAscii(sp.shortTitle);
        Steinberg::UString(units, str16BufferSize(Steinberg::Vst::String128))
            .fromAscii(sp.units ? sp.units : "");
        parameters.addParameter(new OctavoxParameter(
            id, title, shortT, units, sp.domain.minPlain, sp.domain.maxPlain,
            sp.domain.stepPlain, sp.defaultPlain, sp.flags, sp.unitId));
    }
}

void registerUnits(Steinberg::Vst::EditControllerEx1& controller) {
    auto addUnit = [&controller](int id, const char* name, int parent) {
        Steinberg::Vst::String128 n;
        Steinberg::UString(n, str16BufferSize(Steinberg::Vst::String128)).fromAscii(name);
        controller.addUnit(new Steinberg::Vst::Unit(
            n, static_cast<Steinberg::Vst::UnitID>(id),
            static_cast<Steinberg::Vst::UnitID>(parent)));
    };
    addUnit(kUnitGlobal, "Global", Steinberg::Vst::kRootUnitId);
    addUnit(kUnitLowEnd, "Low End", Steinberg::Vst::kRootUnitId);  // R35
    addUnit(kUnitChord, "Chord", Steinberg::Vst::kRootUnitId);     // R42
    addUnit(kUnitBanks, "Banks", Steinberg::Vst::kRootUnitId);     // R52
    for (int v = 0; v < kMaxVoices; ++v) {
        char name[32];
        std::snprintf(name, sizeof(name), "Voice %d", v + 1);
        addUnit(kUnitVoiceBase + v, name, kUnitGlobal);
    }
}

}  // namespace vst3wrap
}  // namespace octavox
