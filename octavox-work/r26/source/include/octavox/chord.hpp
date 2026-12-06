// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the chord recipe module (R42, Chord Architecture I)
// ============================================================================
// PROVENANCE: our own independent chord-voicing layer for the octavox native
// DSP core. This module is NOT part of the original Eventide Octavox design
// and contains no target code; it is the PitchLab Chord Architecture's static
// layer (round 42: the 13 chord presets + the seeded random generator + the
// 16-voice capacity law). See PITCHLAB_ROUND42_FINDINGS.md for the design
// record.
//
// WHAT THIS MODULE IS:
//   * a RECIPE provider: `chordRecipe(mode, seed)` returns a 16-voice table
//     {nActive, semi[16], gain[16]} -- per-voice semitone offsets vs the
//     GLOBAL pitch (the engine application law is
//     `setVoiceRatio(v, globalRatio * pow(2.0, semi/12.0))`, the SAME
//     formula as the manual voice-offset path: ONE bit-exact ratio path
//     through the whole plugin) plus a per-voice linear gain profile (the
//     engine's own 1/nActive normalisation still applies on top).
//   * the SEMITONES may exceed the manual surface's +-24 st bound (the 16th
//     harmonic is +48 st = ratio 16, the 16th subharmonic is -48 st): the
//     recipe rides the DIRECT motor API (setVoiceRatio accepts any positive
//     ratio -- dsp.cpp:1853), not the manual parameter surface.
//   * the RANDOM mode (14) is a SEEDED, INTEGER-ONLY decision tree: the
//     PRNG is splitmix64 (integer arithmetic, no floats); every musical
//     decision (voice count, structure family, scale, octave dispersion,
//     gain family) is an integer draw, and the resulting semitones are
//     integers. A seed therefore produces a BIT-EXACT reproducible chord on
//     every platform (the gain tables are precomputed constants).
//
// DETERMINISM LAW: same (mode, seed) -> bitwise-identical ChordRecipe. No
// floating-point control flow anywhere in this module; the only non-integer
// values are the precomputed semitone/gain CONSTANTS of the fixed presets.
//
// NOT a host-surface module: this header defines no parameter ids; the R42
// wrapper surface (ids 50/51) maps onto these entry points.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>

namespace octavox {
namespace chord {

/// The engine voice capacity of the Chord Architecture (R42): the wrapper
/// prepares the core with max_voices = 16. Every recipe table has exactly
/// this many slots (unused slots carry semi = 0, gain = 0 -- a recipe
/// application NEVER leaves stale state from a previously-wider preset).
constexpr int kRecipeVoices = 16;

/// Chord mode ids (the R42 host parameter kChordMode domain, 0..14).
enum Mode : int {
    Off = 0,
    PowerchordWall = 1,
    Cathedrals = 2,
    Suspended = 3,
    Maj9 = 4,
    Quartal = 5,
    Polychord = 6,
    Altered = 7,
    Cluster = 8,
    HarmonicSeries = 9,
    Subharmonic = 10,
    BellCloud = 11,
    ChordCloud = 12,
    NaturalHarmonic = 13,
    Random = 14,
};

/// One chord recipe: the complete 16-voice target for the engine's voice
/// layer. semi[] are semitone offsets vs the GLOBAL pitch; gain[] are
/// linear per-voice gains (the engine's 1/nActive normalisation applies on
/// top of them, exactly as the manual per-voice Gain parameter does).
struct ChordRecipe {
    int nActive = 0;                    ///< 0 = the INERT recipe (Off /
                                        ///< out-of-range -- never applied);
                                        ///< a real recipe carries 1..16
    double semi[kRecipeVoices] = {0};   ///< semitones vs the global pitch
    double gain[kRecipeVoices] = {0};   ///< 0 for slots >= nActive
};

/// The recipe of a fixed preset (mode 1..13) or the seeded random recipe
/// (mode 14). mode 0 (Off) and any out-of-range value return the all-zero
/// inert recipe (nActive = 0 -- the caller never applies it: the Off gate
/// short-circuits before the engine is touched).
ChordRecipe chordRecipe(int mode, uint32_t seed);

/// The user-facing mode name ("Off", "Powerchord Wall", ..., "Random").
/// ASCII, never null; the UI and the parameter help consume it.
const char* chordModeName(int mode);

/// The number of fixed (non-random) presets (13) -- the host parameter's
/// domain is 0..14 with 14 = Random (kRandomMode).
constexpr int kNumPresets = 13;
constexpr int kRandomMode = 14;

/// The random recipe's seed domain (0..4095): the R button steps the seed
/// (seed + 1) mod (kSeedRange), so every press is a new deterministic chord.
constexpr uint32_t kSeedRange = 4096;

/// Splitmix64 -- the module's PRNG (integer-only; the seed streams are
/// golden-ratio spaced). Exposed for the core test's determinism battery.
uint64_t splitmix64(uint64_t& state);

}  // namespace chord
}  // namespace octavox
