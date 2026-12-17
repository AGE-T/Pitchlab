// ---------------------------------------------------------------------------
// OCTAVOX native core -- VST3 wrapper: parameter surface definitions (R16-P4b)
// ============================================================================
// PROVENANCE: this wrapper is OUR OWN independent harmonizer implementation
// built around the octavox native DSP core (itself our own design; see
// native/include/octavox/dsp.hpp). It is NOT a reproduction of the original
// Eventide Octavox plug-in; no target code is contained here and the original
// binary was never executed. The VST3 SDK (v3.7.12_build_20, Steinberg dual
// license) is used as-is and is NOT redistributed with this evidence package.
//
// This header defines:
//   * the 39-parameter surface (ids, titles, domains, defaults),
//   * the exact normalized<->plain conversions (reversible, step-quantized),
//   * the live Surface model (the audio-thread mirror of all 39 plain values,
//     in a fixed serialization order = parameter id order),
//   * the versioned binary state blob layout ('OVR1', version 1),
//   * the ms->samples conversion for per-voice base delays incl. the clamping
//     into the core's ring-range validity constraint.
//
// The core defaults (Config in octavox/dsp.hpp) are kept for EVERY parameter:
//   voices default 1, spread default true, feedback default 0, wet/dry
//   default 1.0 (the bit-neutral wet path), per-voice gain 1 / mute off /
//   pitch offset 0 / base delay = the core's per-voice default (256+32*v
//   samples) expressed in ms at the 48 kHz nominal rate.
// ---------------------------------------------------------------------------

#pragma once

#include "octavox_bank_bag.h"  // R56: the bag descriptor table (the slot space)

// The SingleComponentEffect include MUST come first in any translation
// unit that also includes vstparameters.h/vsteditcontroller.h: it renames
// EditController's setState/getState to setEditorState/getEditorState
// while including them, and the rename must be active before their include
// guards are first hit.
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"

#include "octavox_build_config.h"
#include "octavox/dsp.hpp"

#include "base/source/fstring.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "public.sdk/source/vst/vstparameters.h"

#include <cstdint>

namespace Steinberg {
class IBStream;
namespace Vst {
class EditControllerEx1;
}
}

namespace octavox {
namespace vst3wrap {

//--------------------------------------------------------------------------
// Sizes / constants
//--------------------------------------------------------------------------

/// The MANUAL voice surface's depth (the per-voice host parameters cover
/// voices 1..8 -- the pre-R42 instrument; unchanged by R42: a manual
/// extension to 16 is a recorded R43+ decision point).
constexpr int kMaxVoices = 8;
/// The ENGINE voice capacity (R42, Chord Architecture I): the wrapper
/// prepares the core with max_voices = 16; the chord recipes address all
/// 16 slots. Capacity is engine plumbing, NOT a host parameter.
constexpr int kEngineVoiceCapacity = 16;
/// Total exposed parameters: 6 global + 4 per voice * 8 voices + 1 (R34)
/// + 10 (R35: the Low End section) + 1 (R38: the Low End solo/audition
/// mode) + 2 (R42: the Chord Architecture -- Chord Mode + Chord Seed)
/// + 3 (R43: the Chord Architecture's dynamic layer -- Chord Motion +
/// Chord Drift + Chord Pan) + 8 (R47: the per-voice pan -- one L/R
/// position parameter per manual voice) + 3 (R48: the Morphing Layer --
/// the morph target's mode + seed + the continuous Morph amount)
/// + 1 (R49: the Section-Wandering Stage -- the Chord Wander amount)
/// + 13 (R52: the Bank Kernel -- the banks master + 4 banks x
/// [enable, engine, mix]; the FULL schema in ONE step, the iron rule 3).
constexpr int kNumParams = 80;
/// Fixed queue-table capacity in process(); a host creates at most one queue
/// per parameter id (80 here), so 82 can never bind (documented).
constexpr int kMaxQueues = 82;

//--------------------------------------------------------------------------
// Parameter ids (VST3 ParamID = index into the fixed serialization order)
//--------------------------------------------------------------------------

enum ParamId : uint32_t {
    kBypass = 0,   ///< bool (stepCount 1), flags kCanAutomate|kIsBypass
    kPitch = 1,    ///< semitones, [-24,+24], step 0.01 (stepCount 4800)
    kVoices = 2,   ///< integer 1..8 (stepCount 7)
    kSpread = 3,   ///< bool (core's musical spread table on/off)
    kFeedback = 4, ///< [0, 0.9] (subset of the core's clamped (-1,1) domain)
    kWetDry = 5,   ///< [0,1], 1.0 = the core's bit-neutral all-wet default

    kVoiceOffsetBase = 6, ///< + 4*v: voice v pitch offset, semitones
    kVoiceGainBase = 7,   ///< + 4*v: voice v gain, [0,2]
    kVoiceMuteBase = 8,   ///< + 4*v: voice v mute, bool
    kVoiceDelayBase = 9,  ///< + 4*v: voice v base delay, ms [0,200]

    /// R34: the chain-end stereo image width [0,1], default 1.0 = the
    /// original image (BIT-NEUTRAL: the core's width stage is inert),
    /// 0.0 = full mono collapse, with correlation-adaptive energy
    /// preservation (see include/octavox/stereo_width.hpp + the R34
    /// research record). APPENDED after the per-voice block: all
    /// pre-R34 ids (0..37) are unchanged (DAW automation compatibility).
    /// Distinct from the Harmony Map (id 3), which is the musical
    /// per-voice interval switch, NOT stereo widening.
    kStereoWidth = 38,

    // -- R35: the Low End section (ids 39..48; see the R35 research record
    // -- the pitch-tracked sub sine (Option B) + the pitch-tracked bass-
    // harmonic bank (Option E) in the Option-G arrangement, driven by the
    // existing R31 telemetry). All ids APPENDED: every pre-R35 id (0..38)
    // is unchanged (DAW automation compatibility). Defaults keep BOTH
    // sections off and the duck at 0 = the stage is BIT-NEUTRAL.
    kSubEnable = 39,   ///< bool: the sub section (default off)
    kSubLevel = 40,    ///< dB [-24,+12] vs the key-band envelope (default 0)
    kSubOctaves = 41,  ///< 1 | 2 (divide-by-2 / divide-by-4; default 1)
    kSubRangeLo = 42,  ///< sub gate lower bound, Hz [10,40] (default 20)
    kSubRangeHi = 43,  ///< sub gate upper bound, Hz [30,120] (default 60)
    kHarmEnable = 44,  ///< bool: the harmonics section (default off)
    kHarmLevel = 45,   ///< dB [-24,+12], RMS-normalised bank (default 0)
    kHarmShape = 46,   ///< [0,1]: 0 = 1/n saw-ish, 1 = equal (default 0)
    kLowDuck = 47,     ///< [0,1]: true-low-band crossfade-down (default 0)
    kLowXover = 48,    ///< Hz [40,400]: the section crossover (default 100)

    /// R38: the Low End SOLO / audition mode, integer 0..3 (stepCount 3):
    /// 0 = the normal mix (bit-neutral default), 1 = ONLY the sub layer,
    /// 2 = ONLY the harmonics layer, 3 = BOTH generated layers (the dry
    /// muted). The dry fades with the stage's 5 ms gate-slew law; a
    /// soloed-out layer's gate targets closed. Solo does NOT enable a
    /// disabled section -- it makes the mix hear ONLY what is enabled
    /// (the "listen to the generators as standalone effects" request).
    /// APPENDED after every pre-R38 id (0..48 unchanged: DAW automation
    /// compatibility).
    kLowSolo = 49,

    // -- R42 (Chord Architecture I, the static layer; ids 50..51; see
    // include/octavox/chord.hpp + PITCHLAB_ROUND42_FINDINGS.md). Both
    // APPENDED: every pre-R42 id (0..49) is unchanged (DAW automation
    // compatibility). Default mode 0 = Off: the chord layer is INERT
    // (BIT-NEUTRAL -- the pre-R42 matrices are untouched by construction).
    /// The chord mode: 0 Off (default) · 1..13 the fixed chord presets
    /// (Powerchord Wall, Cathedrals, Suspended, Maj9, Quartal, Polychord,
    /// Altered, Cluster, Harmonic Series, Subharmonic, Bell Cloud, Chord
    /// Cloud, Natural Harmonic) · 14 Random (the seeded generator). In a
    /// nonzero mode the CHORD LAYER OWNS the voice layer (ratios, gains,
    /// active count, up to 16 voices, placed directly through the engine
    /// API -- preset semitones may exceed the manual +-24 st surface); the
    /// global layer stays live (Pitch transposes the whole chord).
    kChordMode = 50,
    /// The Random mode's seed, 0..4095 (inert unless mode = 14). Every
    /// seed is a different DETERMINISTIC chord (the splitmix64 decision
    /// tree; bit-exact reproducible). The UI's R button steps the seed:
    /// every press is a new random chord.
    kChordSeed = 51,

    // -- R43 (Chord Architecture II, the dynamic layer; ids 52..54; see
    // include/octavox/dynamics.hpp + PITCHLAB_ROUND43_FINDINGS.md). All
    // three APPENDED: every pre-R43 id (0..51) and every domain is
    // unchanged (DAW automation compatibility). All three defaults are
    // the bit-neutral 0 (the dynamic layer touches the engine ZERO
    // times at the default surface -- the pre-R43 matrices untouched by
    // construction, gated by the wrapper suite).
    /// The Shepard glide: [-1,+1] continuous, default 0 = off. The sign
    /// is the DIRECTION (rising / falling), the magnitude the SPEED via
    /// the quadratic law rate = 48*|m|*m st/s (|m| = 1: the full
    /// 4-octave window per second; 0.5: 12 st/s; 0.25: 3 st/s). Active
    /// only in a chord mode (inert at Off): every recipe voice rides the
    /// 4-octave window [0,+48] st with the tent envelope (0 at the
    /// edges, full at the center) -- a voice crossing an edge wraps to
    /// the other side at ZERO envelope (the inaudible Risset crossing),
    /// so the chord keeps its interval content mod 4 octaves while the
    /// whole lattice glides forever. Automatable (a motion ramp is a
    /// musical gesture); the glide rides the engine's own per-voice
    /// ratio glide (click-free by construction).
    kChordMotion = 52,
    /// The per-voice drift: [0,1] continuous, default 0 = off. Each
    /// voice wanders up to +-50*drift cents on its own SEEDED triangle
    /// LFO (periods 21..34 s and phase offsets drawn from the CHORD
    /// SEED by the same splitmix64 family as the random recipe -- the
    /// seed that fixes the chord fixes its drift). Active only in a
    /// chord mode; bit-exact deterministic everywhere.
    kChordDrift = 53,
    /// The per-voice pan spread: [0,1] continuous, default 0 = every
    /// voice dead center at UNITY gain (bit-neutral). > 0: the voices'
    /// stage positions open up around the center on the equal-power-x2
    /// law -- gainL^2 + gainR^2 = 2 (a panned voice keeps its energy; the
    /// center carries unity gain, a hard-panned side carries sqrt(2) vs
    /// 0). RENAMED "Voice Spread" at R47 (title-only: ids, domains and
    /// the state layout are UNCHANGED -- hosts persist ids, not titles):
    /// the control is the stage WIDTH scaler, not a left/right balance.
    /// WHAT IT SCALES (R47): in a CHORD mode, the recipe's own stage
    /// picture (the choir's standing picture; the spectral family's
    /// R47 CENTERED-FAN grid -- the fundamental dead center, the partials
    /// in symmetric pairs) plus each voice's PAN knob offset; in manual
    /// mode, each voice's PAN knob position. Works in BOTH layers --
    /// the pan is a voice-layer law; mono configurations ignore it (one
    /// channel = no field).
    kChordPan = 54,

    // -- R47 (the Per-Voice Pan; ids 55..62, ALL APPENDED: every pre-R47
    // -- id (0..54) and every domain is unchanged -- DAW automation
    // -- compatibility). One L/R stage-position parameter per MANUAL
    // -- voice (v = 0..7): [-1,+1] continuous, -1 = hard left, 0 = dead
    // -- center (the DEFAULT -- bit-neutral: panGainsPos(0, s) is exactly
    // -- {1.0, 1.0} at every spread), +1 = hard right. APPLICATION LAW:
    // --   * MANUAL mode: the voice stands at its own position, scaled by
    // --     the Voice Spread (panGainsPos(voicePan, spread)) -- the user
    // --     draws the stage, Spread sets its width. The R43/R44 auto
    // --     even-slot grid (voice 0 hard left over the full 8-slot grid
    // --     regardless of the active count -- the measured "1 voice =
    // --     hard left" bug) is RETIRED from the manual layer: a single
    // --     voice now stands DEAD CENTER until the user places it.
    // --   * CHORD mode: the knob OFFSETS the recipe's stage position of
    // --     slot v (clamped into [-1,+1]), scaled by Spread with the
    // --     recipe -- nudge any of the first 8 recipe voices without
    // --     leaving the preset.
    kVoicePanBase = 55,

    // -- R48 (the Morphing Layer; ids 63..65, ALL APPENDED: every pre-R48
    // -- id (0..62) and every domain is unchanged -- DAW automation
    // -- compatibility). The recorded third stage of the Chord
    // -- Architecture: the continuous crossfade of the WHOLE recipe
    // -- toward a TARGET recipe (chord::morphRecipe -- the equal-power
    // -- recipe morph; see include/octavox/chord.hpp for the full law
    // -- record). The live chord (Chord Mode + Chord Seed) is the A
    // -- side; the target below is the B side; the Morph parameter walks
    // -- between them. All three defaults are the inert 0/0/0 (the morph
    // -- layer touches the engine ZERO times -- bit-neutral).
    /// The morph TARGET's chord mode: 0 Off (the DEFAULT -- no target,
    /// the morph layer INERT at every amount), 1..13 the fixed presets,
    /// 14 Random (the seeded generator, driven by the target seed).
    /// Meaningful only in a chord mode (the A side must be live); a
    /// target equal to the live mode is the identity morph (the knob
    /// changes nothing -- structurally excluded in the law).
    kMorphMode = 63,
    /// The morph target's Random seed, 0..4095 (inert unless the target
    /// mode = 14; the SAME splitmix64 determinism as the live seed).
    kMorphSeed = 64,
    /// The MORPH AMOUNT [0,1], default 0 = the live recipe BIT FOR BIT
    /// (the compatibility law). 1.0 = the target recipe BIT FOR BIT
    /// (the endpoint law -- a full morph IS the target). The interior
    /// walks the equal-power crossfade: every voice glides to its seat
    /// in the target (the engine's own ratio glide carries the travel),
    /// the singer lateness and stage positions travel linearly, the
    /// gain profiles crossfade at equal power with the count
    /// compensation (leaving the endpoint changes WHO sings, not how
    /// loud the choir is). AUTOMATABLE: a morph ramp is the musical
    /// gesture (a choir reshaping itself over a bar). No phase reset
    /// on the knob (the amount is a mix position, like Voice Spread --
    /// the target mode/seed edits ARE layer-defining and reset the
    /// cycle home, like the chord mode/seed).
    kMorphAmount = 65,

    // -- R49 (the Section-Wandering Stage; id 66, APPENDED: every pre-R49
    // -- id (0..65) and every domain is unchanged -- DAW automation
    // -- compatibility). The recorded fourth stage of the Chord
    // -- Architecture: the choir's spatial breath. ONE amount parameter:
    // -- the section block walk (each register section slowly trades its
    // -- place across the stage as one body, +-0.40), the within-section
    // -- shuffle (each singer drifts around the moving section, +-0.15)
    // -- and the doubler trail walk (each section doubler's Haas trail
    // -- breathes within [8, 40] ms) all ride the SAME amount, on
    // -- seeded splitmix64 LFO clocks (three INDEPENDENT stream families,
    // -- never correlating with the R43 pitch drift) derived from the
    // -- live CHORD SEED -- the seed that fixes the chord fixes its
    // -- stage walk. Default 0 = bit-neutral (the layer touches the
    // -- engine ZERO times).
    /// The section-wandering amount [0,1], default 0 = off (the wander
    /// layer is INERT, bit-neutral). > 0: the whole standing picture
    /// breathes -- the sections trade places on the stage over tens of
    /// seconds, the doublers' trails breathe within the section band.
    /// Active only in a chord mode (inert at Off); the edit is
    /// layer-defining (the cycle restarts at its home phase, like the
    /// drift); bit-exact deterministic everywhere.
    kChordWander = 66,

    // -- R52 (the Bank Kernel; ids 67..79, ALL APPENDED: every pre-R52
    // -- id (0..66) and every domain is unchanged -- DAW automation
    // -- compatibility; the FULL schema in ONE step, the iron rule 3 —
    // -- later rounds only APPEND ENGINE CHOICES to the engine parameter's
    // -- value domain, never parameters). Defaults: master OFF + all banks
    // -- OFF = the banks layer touches the engine ZERO times (BIT-NEUTRAL:
    // -- the default output is bit-identical to the R49 record, the
    // -- lockstep 0/144000 law).
    /// The banks master enable, bool (default off: every bank is inert
    /// regardless of its own switch — the single neutrality gate).
    kBankMaster = 67,
    /// Per bank b (0..3): enable (bool, default off), engine (the bank
    /// engine CHOICE — the plain value indexes the exteng bank-engine list;
    /// R52: 0 = vardelay; R53+ appends: 1 = pv.classic, 2 = pv.phaselocked,
    /// 3 = varispeed, ... — the indices are the registry's stable order),
    /// mix ([0,1], default 1 = the bank's full wet contribution).
    kBankEnableBase = 68,  ///< + 3*b: bank b enable (68, 71, 74, 77)
    kBankEngineBase = 69,  ///< + 3*b: bank b engine choice (69, 72, 75, 78)
    kBankMixBase = 70      ///< + 3*b: bank b wet mix (70, 73, 76, 79)
};

/// R52: the number of bank slots the schema reserves (the geometry of the
/// appended ids; a constant, not a parameter).
constexpr int kBankCount = 4;
constexpr uint32_t bankEnableId(int b) { return kBankEnableBase + 3 * b; }
constexpr uint32_t bankEngineId(int b) { return kBankEngineBase + 3 * b; }
constexpr uint32_t bankMixId(int b) { return kBankMixBase + 3 * b; }

constexpr uint32_t voiceOffsetId(int v) { return kVoiceOffsetBase + 4 * v; }
constexpr uint32_t voiceGainId(int v) { return kVoiceGainBase + 4 * v; }
constexpr uint32_t voiceMuteId(int v) { return kVoiceMuteBase + 4 * v; }
constexpr uint32_t voiceDelayId(int v) { return kVoiceDelayBase + 4 * v; }
/// R47: the per-voice stage position parameter (ids 55..62).
constexpr uint32_t voicePanId(int v) { return kVoicePanBase + v; }

/// Unit ids (units registered by the processor; root unit is 0).
enum UnitIds : Steinberg::Vst::UnitID {
    kUnitGlobal = 1,  ///< "Global"
    kUnitLowEnd = 2,  ///< "Low End" (R35: the sub + harmonics section)
    kUnitChord = 3,   ///< "Chord" (R42: the Chord Architecture section)
    kUnitBanks = 4,   ///< "Banks" (R52: the Bank Kernel section)
    kUnitVoiceBase = 10 ///< + v: "Voice v+1"
};

//--------------------------------------------------------------------------
// Domains + exact conversions
//--------------------------------------------------------------------------

struct ParamDomain {
    double minPlain;
    double maxPlain;
    double stepPlain; ///< 0 = continuous
};

/// Domain of a parameter (hardcoded table matching the definitions below).
ParamDomain domainOf(uint32_t id);

/// Normalized [0,1] -> plain (step-quantized, clamped). Exact and reversible
/// for step-aligned values (see VST3_WRAPPER.md, "Parameter conversions").
double plainFromNormalized(uint32_t id, double norm);

/// Plain -> normalized [0,1] (step-aligned). get/setParamNormalized round-trip.
double normalizedFromPlain(uint32_t id, double plain);

/// The maximum per-voice base delay in SAMPLES accepted by the core's
/// setVoiceBaseDelay: d + 3*grain + 8 < 2^18 (strict) -- keep one sample of
/// margin below the strict bound.
inline double maxBaseDelaySamples(double grain) {
    return 262144.0 - 3.0 * grain - 8.0 - 1.0;
}

/// ms -> per-voice base delay in samples at the given sample rate, clamped
/// into [1, maxBaseDelaySamples(grain)]:
///   * the core requires delay > 0 STRICTLY (0 is a rejected no-op), so the
///     lower clamp is 1 sample (a 0 ms parameter maps to the core's minimum);
///   * the upper clamp implements the ring-range law above. With the fixed
///     grain of 4096 (default) the cap is 249847 samples, which is above the
///     200 ms parameter maximum at every sample rate the core accepts
///     (<= 1e6 Hz => <= 200000 samples), so the clamp is a pure safety net.
double msToBaseDelaySamples(double ms, double sampleRate, double grain);

/// R44 (the Choir Voicing): the CHOIR BASE-DELAY LAW -- a recipe singer's
/// lateness in MILLISECONDS lands on top of the engine's OWN per-voice
/// default spacing (cfg.base_delay + 32*voice samples -- the core's init
/// law at prepare), never replacing it:
///   * delayMs == 0 (the spectral family, the section leaders, every
///     inactive slot) reproduces the default placement EXACTLY -- the same
///     value the engine already carries, so the push is bit-neutral (the
///     R42/R43 matrices untouched, core-pinned);
///   * delayMs in [8, 40] (a section doubler -- the Haas trail region the
///     user asked for: "Egy 30 ms-el eltolva, egy 0ban egy pedig pannolva
///     jobbra vagy balra") ADDS real audio delay to that voice only.
/// The sum is clamped into the core's ring-range validity domain (a pure
/// safety net: the widest lawful recipe delay at the highest supported
/// rate stays far below the cap).
inline double choirBaseDelaySamples(int voice, double delayMs,
                                    double sampleRate, const Config& cfg) {
    double d = cfg.base_delay + 32.0 * static_cast<double>(voice) +
               delayMs * sampleRate / 1000.0;
    if (!(d > 1.0)) d = 1.0;
    const double cap = maxBaseDelaySamples(cfg.grain);
    if (d > cap) d = cap;
    return d;
}

/// R46 (the ensemble scatter): the DOUBLER MICRO-DETUNE -- a choir singer
/// trailing behind the leader (delayMs > 0) carries a small FIXED per-slot
/// detune in CENTS (the ensemble-scatter real choirs sing with; two
/// consecutive doublers of one section draw different rows so they
/// decorrelate from each other too). THE MEASURED REASON (r46 probe P6):
/// an exactly-pitched doubler sums with its leader into a STATIC comb
/// (the 0.67..30 ms offsets notch the harmonics; the 3-singer Powerchord
/// middle section measured L/solo = 0.47 under the pre-R46 laws -- the
/// R44 "a section is somewhat louder than a solo" law was INVERTED by the
/// comb). The micro-detune rotates each doubler's phase against its
/// leader at ~0.5 Hz (a 220 Hz tone at 4 cents) -- the comb notches
/// smear into a gentle ensemble wash instead of sitting still. The
/// LEADERS (delayMs == 0) and the whole SPECTRAL family (delayMs == 0
/// everywhere -- the physical partial series, exactness is their
/// identity) stay EXACT. The table is FIXED and deterministic (no seed,
/// no time -- the R42 determinism doctrine). Shared by the processor's
/// application law AND the tests' hand-driven reference (ONE source).
inline double doublerDetuneCents(int voice, double delayMs) {
    if (!(delayMs > 0.0)) return 0.0;
    static constexpr double kDet[4] = {4.0, -3.0, 5.0, -4.0};
    return kDet[voice & 3];
}

//--------------------------------------------------------------------------
// The live parameter surface (39 plain values; the audio-thread mirror)
//--------------------------------------------------------------------------

struct Surface {
    // global (param ids 0..5)
    double bypass;   ///< 0/1
    double pitchSemi;///< semitones
    double voices;   ///< 1..8
    double spread;   ///< 0/1
    double feedback; ///< [0,0.9]
    double wetDry;   ///< [0,1]

    // per voice (param ids 6+4v .. 9+4v; the pan params live in their own
    // appended block, ids 55..62 -- R47)
    double offset[kMaxVoices]; ///< semitones
    double gain[kMaxVoices];   ///< linear amplitude
    double mute[kMaxVoices];   ///< 0/1
    double baseMs[kMaxVoices]; ///< milliseconds
    double pan[kMaxVoices];    ///< R47: the stage position [-1,+1]
                                ///< (0 = dead center, the default)

    // R34 (param id 38)
    double stereoWidth;        ///< [0,1], default 1.0 (bit-neutral)

    // R35 (param ids 39..48) -- the Low End section (defaults = OFF/OFF/0
    // duck: the stage is bit-neutral; see the R35 research record)
    double subEnable;          ///< 0/1
    double subLevelDb;         ///< [-24,+12] dB
    double subOctaves;         ///< 1 | 2
    double subRangeLoHz;       ///< [10,40] Hz
    double subRangeHiHz;       ///< [30,120] Hz
    double harmEnable;         ///< 0/1
    double harmLevelDb;        ///< [-24,+12] dB
    double harmShape;          ///< [0,1]
    double lowDuck;            ///< [0,1]
    double lowXoverHz;         ///< [40,400] Hz

    // R38 (param id 49) -- the Low End solo/audition mode (default 0 =
    // the normal bit-neutral mix)
    double lowSolo;            ///< 0..3 (off / sub / harm / layers)

    // R42 (param ids 50..51) -- the Chord Architecture static layer
    // (defaults = Off/0: the chord layer is INERT, bit-neutral)
    double chordMode;          ///< 0..14 (0 Off, 1..13 presets, 14 Random)
    double chordSeed;          ///< 0..4095 (the Random recipe's seed)

    // R43 (param ids 52..54) -- the Chord Architecture's dynamic layer
    // (defaults = 0/0/0: the dynamic layer is INERT, bit-neutral)
    double chordMotion;        ///< [-1,+1] (the Shepard glide; sign =
                              ///< direction, |m|*m = speed law)
    double chordDrift;         ///< [0,1] (the seeded per-voice wander,
                              ///< +-50c ceiling)
    double chordPan;           ///< [0,1] (the per-voice equal-power pan
                              ///< spread; 0 = unity center, bit-neutral)

    // R48 (param ids 63..65) -- the Morphing Layer (the recorded third
    // stage of the Chord Architecture; defaults = 0/0/0: the morph layer
    // is INERT, bit-neutral -- it touches the engine ZERO times)
    double morphMode;          ///< 0..14 (the morph TARGET's mode; 0 =
                              ///< no target, the layer inert)
    double morphSeed;          ///< 0..4095 (the target's Random seed)
    double morphAmount;        ///< [0,1] (0 = the live recipe bit for
                              ///< bit; 1 = the target bit for bit)

    // R49 (param id 66) -- the Section-Wandering Stage (the recorded
    // fourth stage of the Chord Architecture; default = 0: the wander
    // layer is INERT, bit-neutral -- it touches the engine ZERO times)
    double chordWander;        ///< [0,1] (the section block walk + the
                              ///< within-section shuffle + the doubler
                              ///< trail walk, all on the one amount)

    // R52 (param ids 67..79) -- the Bank Kernel (defaults: master off +
    // banks off + mix 1: the layer is INERT, bit-neutral -- the BankHosts
    // are never prepared at the default surface)
    double bankMaster;         ///< 0/1 (the single neutrality gate)
    double bankEnable[kBankCount];  ///< 0/1 per bank
    double bankEngine[kBankCount];  ///< the engine choice index per bank
    double bankMix[kBankCount];     ///< [0,1] per bank
};

/// The default surface: every value is the core's own default (see header
/// comment). baseMs default = (256 + 32*v) samples at 48000 Hz expressed in
/// ms (the core's per-voice default delay table).
Surface defaultSurface();

/// Fixed-order plain array (slot i = plain value of parameter id i).
void surfaceToPlainArray(const Surface& s, double out[kNumParams]);
void plainArrayToSurface(const double in[kNumParams], Surface& s);

/// The engine configuration the wrapper uses: the pure core defaults
/// (Config{} -- see octavox/dsp.hpp) with the WRAPPER's compile-time
/// interpolation selection substituted (octavox_build_config.h -- the
/// generic DSP core default stays Interpolation::Lagrange6, UNCHANGED;
/// only this wrapper configuration layer selects the variant kernel),
/// with sampleRate substituted at prepare time. All timbre/buffer fields
/// stay at the core defaults unless a restored state blob carries others.
/// R42: the engine voice capacity is normalised to kEngineVoiceCapacity
/// (16 -- the Chord Architecture's recipes address all 16 slots). Capacity
/// is plumbing, not musical state: the ACTIVE voice count (voices, 1..8
/// manual) keeps the core default, and with the default surface (chord
/// Off) the engine's processing prefix never exceeds the manual count --
/// the default audio is BIT-IDENTICAL to pre-R42 (the R42 coexistence
/// probe's law).
inline Config defaultConfig() {
    Config c = build::referenceConfig();
    c.max_voices = kEngineVoiceCapacity;
    return c;
}

//--------------------------------------------------------------------------
// Versioned binary state blob ('OVR1' version 1) -- exact layout in
/// VST3_WRAPPER.md. All multi-byte fields are little-endian (IBStreamer).
//--------------------------------------------------------------------------

struct StateData {
    Config cfg;      ///< full engine config (cfg.sample_rate = the rate the
                     ///< engine is to be prepared at)
    int32_t channels;///< informational: bus channel count at save time
    Surface surface; ///< the 67 plain values
    /// R56: the BANK BAG -- 4 banks x 10 canonical slots (the v12 blob
    /// section; every v1..v11 blob restores with the canonical defaults
    /// -- the default-neutrality law). bag::kCanonicalDefaults == the R55
    /// preset-baked constants verbatim.
    double bag[kBankCount][bag::kSlotCount];
    /// R57: the ENGINE-VOICE mode (1.0 = ON -- the pitch-model banks are
    /// THE voice motor, the core's wet muted by the editor's macro; 0.0 =
    /// OFF) + the remembered pre-mode WetDry (the OFF macro's restore
    /// value). The v13 blob section; every v1..v12 blob restores with
    /// {0.0, 1.0} (mode OFF, the saved-wet at the default -- the
    /// default-neutrality law, the bag's own precedent: a restored
    /// pre-R57 session is bit-identical to a pre-R57 build).
    double engineVoiceMode = 0.0;
    double engineVoiceSavedWet = 1.0;

    /// The bag rows initialise at the CANONICAL defaults (the R55
    /// constants -- a StateData that never assigns the bag carries the
    /// R55 configuration exactly: the default-neutrality law, by
    /// construction). The engine-voice pair initialises at the OFF
    /// default (the v13 default-neutrality law, by construction).
    StateData() {
        for (int b = 0; b < kBankCount; ++b)
            for (int k = 0; k < bag::kSlotCount; ++k)
                bag[b][k] = bag::kCanonicalDefaults[k];
        engineVoiceMode = 0.0;
        engineVoiceSavedWet = 1.0;
    }
};

/// Write magic + version + Config(21 fields) + channels + 80 plain doubles
/// + the v12 BANK BAG section (4 banks x 10 doubles, bank-major, BagKey
/// order) + the v13 ENGINE-VOICE section (2 doubles: the mode flag 0/1
/// + the remembered pre-mode WetDry) -- see the version history at the
/// layout constants.
/// Returns false on stream errors.
bool writeStateData(Steinberg::IBStream* stream, const StateData& st);

/// Read + validate. Returns false on short/corrupt input, wrong magic or
/// unsupported version. Config/surface values are clamped into their valid
/// domains defensively. cfg.sample_rate is used as-is by the caller (the
/// processor substitutes the host's current rate).
bool readStateData(Steinberg::IBStream* stream, StateData& out);

//--------------------------------------------------------------------------
// The VST3 Parameter object with our exact conversions and plain display
//--------------------------------------------------------------------------

class OctavoxParameter : public Steinberg::Vst::Parameter {
public:
    OctavoxParameter(uint32_t id, const Steinberg::Vst::TChar* title,
                     const Steinberg::Vst::TChar* shortTitle,
                     const Steinberg::Vst::TChar* units, double minPlain,
                     double maxPlain, double stepPlain, double defaultPlain,
                     Steinberg::int32 flags, Steinberg::Vst::UnitID unitId);

    Steinberg::Vst::ParamValue PLUGIN_API toPlain(
        Steinberg::Vst::ParamValue valueNormalized) const SMTG_OVERRIDE;
    Steinberg::Vst::ParamValue PLUGIN_API toNormalized(
        Steinberg::Vst::ParamValue plainValue) const SMTG_OVERRIDE;
    void PLUGIN_API toString(Steinberg::Vst::ParamValue valueNormalized,
                             Steinberg::Vst::String128 string) const SMTG_OVERRIDE;
    bool PLUGIN_API fromString(const Steinberg::Vst::TChar* string,
                               Steinberg::Vst::ParamValue& valueNormalized) const SMTG_OVERRIDE;

private:
    double minPlain_;
    double maxPlain_;
    double stepPlain_;
};

//--------------------------------------------------------------------------
// Full descriptive metadata for one parameter (used to build the container).
//--------------------------------------------------------------------------

struct ParamSpec {
    uint32_t id;
    const char* title;      ///< ASCII (converted to UTF-16)
    const char* shortTitle; ///< ASCII
    const char* units;      ///< ASCII
    ParamDomain domain;
    double defaultPlain;
    Steinberg::int32 flags;       ///< ParameterInfo::ParameterFlags
    Steinberg::Vst::UnitID unitId;
};

/// The 55 parameter specifications, indexed by parameter id (0..54).
const ParamSpec& paramSpec(uint32_t id);

/// R21-P0: static per-parameter help text (one ASCII line per id; explains
/// the pitch composition law ratio_v = global*voice and the Harmony Map
/// semantics). Consumed by the validation kit's parameter dump, the wrapper
/// documentation and future GUI tooltip layers. Never null.
const char* paramHelp(uint32_t id);

/// Register the parameter objects on a parameter container (call from
/// the processor's initialize(), which has access to the protected member).
void registerParameters(Steinberg::Vst::ParameterContainer& parameters);

/// Register the Global + per-voice units on the controller.
void registerUnits(Steinberg::Vst::EditControllerEx1& controller);

}  // namespace vst3wrap
}  // namespace octavox
