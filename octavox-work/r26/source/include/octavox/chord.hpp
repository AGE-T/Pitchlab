// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the chord recipe module (R42, Chord Architecture I
// + R44, the Choir Voicing)
// ============================================================================
// PROVENANCE: our own independent chord-voicing layer for the octavox native
// DSP core. This module is NOT part of the original Eventide Octavox design
// and contains no target code; it is the PitchLab Chord Architecture's static
// layer (round 42: the 13 chord presets + the seeded random generator + the
// 16-voice capacity law; round 44: the CHOIR VOICING -- the register window,
// the sectional doubling, the singer time/pan offsets). See
// PITCHLAB_ROUND42_FINDINGS.md and PITCHLAB_ROUND44_FINDINGS.md for the
// design records.
//
// WHAT THIS MODULE IS:
//   * a RECIPE provider: `chordRecipe(mode, seed)` returns a 16-voice table
//     {nActive, semi[16], gain[16], delayMs[16], pan[16], windowCenter} --
//     per-voice semitone offsets vs the GLOBAL pitch (the engine application
//     law is `setVoiceRatio(v, globalRatio * pow(2.0, semi/12.0))`, the SAME
//     formula as the manual voice-offset path: ONE bit-exact ratio path
//     through the whole plugin), a per-voice linear gain profile (the
//     engine's own 1/nActive normalisation still applies on top), the
//     R44 SINGER LATENESS in milliseconds (the per-voice micro time offset
//     a section's doublers carry -- ADDED to the engine's own per-voice
//     default base-delay spacing by the wrapper, never replacing it), and
//     the R44 STAGE POSITION in [-1, +1] (where the singer stands: the
//     pan law's per-voice position, scaled by the host's Chord Pan
//     parameter).
//   * the SEMITONES of the SPECTRAL family (Harmonic Series, Subharmonic,
//     Bell Cloud, Natural Harmonic) may exceed the manual surface's +-24 st
//     bound (the 16th harmonic is +48 st = ratio 16, the 16th subharmonic
//     is -48): the recipe rides the DIRECT motor API (setVoiceRatio accepts
//     any positive ratio -- dsp.cpp:1853), not the manual parameter surface.
//     Their identity is the physical partial series; they are NOT choirs.
//   * the CHORDAL family (the other 9 presets + Random) is R44-VOICED as a
//     CHOIR: every semitone lives inside the CHOIR REGISTER WINDOW
//     [kChoirSemiLo, kChoirSemiHi] = [-14, +16] st (2.5 octaves AROUND the
//     input -- deep voices below, middle voices around, high voices above;
//     never the full +-24 spread, never the whole [0, +48] ladder), a chord
//     tone may be sung by SEVERAL voices IN THE SAME REGISTER (the SECTION
//     DOUBLING law: one section leader at 0 ms near center + doublers at
//     +8..40 ms on the stage sides -- the user's own example: "Pl. -3
//     félhangból szól egyszerre három. Egy 30 ms-el eltolva, egy 0ban egy
//     pedig pannolva jobbra vagy balra"), and nActive is the music's own
//     singer count (NOT always 16).
//   * the RANDOM mode (14) is a SEEDED, INTEGER-ONLY CHOIR GENERATOR: the
//     PRNG is splitmix64 (integer arithmetic, no floats); every musical
//     decision (chord quality, section plan, singer counts, doubler
//     delays/pans) is an integer draw, and the resulting semitones are
//     integers. A seed therefore produces a BIT-EXACT reproducible choir
//     on every platform (the gain/delay/pan values are precomputed
//     constants or constant-table copies).
//
// DETERMINISM LAW: same (mode, seed) -> bitwise-identical ChordRecipe. No
// floating-point control flow anywhere in this module; the only non-integer
// values are the precomputed semitone/gain/delay/pan CONSTANTS of the fixed
// presets (and the spectral fan's pair/maxPair division, an exact IEEE
// operation re-derived identically at every call).
//
// NOT a host-surface module: this header defines no parameter ids; the R42
// wrapper surface (ids 50/51) maps onto these entry points. R44 adds NO
// host parameters -- the choir voicing is the recipe's own law.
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

// -- R44: the choir voicing constants ----------------------------------------

/// The CHOIR REGISTER WINDOW's floor: the deepest bass voice sits 14 st
/// (a bit over an octave) below the input. The whole chordal family lives
/// in [kChoirSemiLo, kChoirSemiHi] -- 2.5 octaves around the melody, the
/// SATB spread of a choir standing on a stage (deep / middle / high), never
/// the manual surface's full +-24 st, never the R42 [0, +47] ladder.
constexpr double kChoirSemiLo = -14.0;
/// The CHOIR REGISTER WINDOW's ceiling: the highest soprano voice sits 16 st
/// (a major tenth) above the input. With the 1200 Hz input ceiling the top
/// choir voice is 2.52x -> 3024 Hz -- far inside Nyquist at every supported
/// rate (the anti-aliasing domain law, EASIER than every R42 recipe).
constexpr double kChoirSemiHi = +16.0;

/// The section boundaries inside the choir window: BASS [-14, -5] (the deep
/// voices), MIDDLE [-4, +7] (around the input), HIGH [+8, +16] (above).
constexpr double kChoirBassTop = -5.0;
constexpr double kChoirHighBottom = +8.0;

/// The SINGER LATENESS domain: a section doubler's micro time offset, in
/// milliseconds. The law: the section LEADER sings at 0 ms (in time with
/// the engine's own per-voice default spacing); the doublers trail by
/// 8..40 ms -- the Haas/precedence region (below ~8 ms a copy combs into
/// the leader, above ~40 ms it detaches into an echo; between them the ear
/// hears ONE wider section -- exactly how a real choir section's singers
/// never land together).
constexpr double kChoirDelayMsMin = 8.0;
constexpr double kChoirDelayMsMax = 40.0;

/// One chord recipe: the complete 16-voice target for the engine's voice
/// layer -- the R44 full "who sings what, when, and where" stage picture.
struct ChordRecipe {
    int nActive = 0;                    ///< 0 = the INERT recipe (Off /
                                        ///< out-of-range -- never applied);
                                        ///< a real recipe carries 1..16
    double semi[kRecipeVoices] = {0};   ///< semitones vs the global pitch
    double gain[kRecipeVoices] = {0};   ///< 0 for slots >= nActive
    double delayMs[kRecipeVoices] = {0};///< R44: the singer's lateness in
                                        ///< ms, 0 for the section leaders
                                        ///< and every slot >= nActive; the
                                        ///< wrapper ADDS it to the engine's
                                        ///< own per-voice default base
                                        ///< delay (256 + 32*v samples) --
                                        ///< 0 reproduces the R42/R43
                                        ///< placement bit-exactly
    double pan[kRecipeVoices] = {0};    ///< R44: the stage position in
                                        ///< [-1, +1] (negative = the left
                                        ///< side of the stage); the host's
                                        ///< Voice Spread parameter scales
                                        ///< the whole stage around the
                                        ///< center (0 = everyone dead
                                        ///< center, the bit-neutral R43
                                        ///< law). R47: the spectral family
                                        ///< carries the CENTERED-FAN grid
                                        ///< (the fundamental dead center,
                                        ///< the partials in symmetric
                                        ///< pairs -- the measured fix for
                                        ///< the fundamental-hard-left lean
                                        ///< of the R43/R44 even grid)
    double windowCenter = 24.0;         ///< R44: the Shepard window's center
                                        ///< for this recipe (st): 24.0 = the
                                        ///< R43 law [0, 48) for the spectral
                                        ///< family, 0.0 = the CENTERED
                                        ///< window [-24, +24) for the choir
                                        ///< family (the choir's mass sits
                                        ///< AROUND the input -- the glide
                                        ///< must fade the edges, not the
                                        ///< sections)
};

/// The recipe of a fixed preset (mode 1..13) or the seeded random recipe
/// (mode 14). mode 0 (Off) and any out-of-range value return the all-zero
/// inert recipe (nActive = 0 -- the caller never applies it: the Off gate
/// short-circuits before the engine is touched).
ChordRecipe chordRecipe(int mode, uint32_t seed);

// ---------------------------------------------------------------------------
// R48: THE MORPHING LAYER -- the recipe-space morph (the recorded third
// stage of the accepted Chord Architecture split, R42 static / R43 dynamic
// / R44 the choir voicing; deferred through R45..R47 by the user's bug
// reports, now shipped). ONE pure function, the exact surface the wrapper
// drives: morphRecipe(a, b, t) is the CONTINUOUS interpolation of the
// whole stage picture -- every voice glides to its seat in the other
// recipe (the engine's own per-voice ratio glide carries the pitch
// travel), the singer lateness and the stage positions travel linearly,
// the Shepard window's center travels with them, and the GAIN PROFILES
// crossfade on the EQUAL-POWER law (the R46 doctrine carried to the
// morph: a crossfading choir must not dip).
//
// THE LAW (pinned, exact IEEE arithmetic; std::sqrt only -- the ONE
// transcendental-class function IEEE 754 requires to be correctly
// rounded, i.e. bit-reproducible on every platform, the same guarantee
// the engine's own voiceNorm 1/sqrt(nActive) already relies on):
//
//   t <= 0        -> a BIT FOR BIT (the compatibility law: morph 0 is
//                    the live chord, the R47 law untouched)
//   t >= 1        -> b BIT FOR BIT (the endpoint law: a full morph IS
//                    the target recipe -- probe-pinned bit-identical to
//                    running the target plainly on R47)
//   a == b (bits) -> a at EVERY t (the identity morph: turning the knob
//                    toward the same recipe changes nothing)
//   interior t:
//     nActive = max(a.nActive, b.nActive)  -- the UNION stage: voices
//                only A uses fade out (their lerped gains walk to 0),
//                voices only B uses fade in; the count transition rides
//                the engine's own per-sample norm ramp + the 15 ms
//                per-voice gain ramps (click-free by construction)
//     wA = sqrt(1 - t), wB = sqrt(t)       -- the EQUAL-POWER weights
//                (wA^2 + wB^2 == 1 exactly: the uncorrelated crossfade
//                keeps the total power -- the linear-gain crossfade
//                would dip -3 dB at the middle, the exact class the
//                user's R46 loudness report flagged)
//     compX = sqrt(nMax / nX)             -- the COUNT COMPENSATION:
//                at the engine's 1/sqrt(nActive) normalisation, the
//                endpoint's per-voice amplitude g/sqrt(nA) and the
//                interior's g*compA/sqrt(nMax) are THE SAME VALUE --
//                leaving the endpoint changes the count, not the sound
//                (the uncompensated law would dip -10*log10(nA/nMax)
//                dB: -6 dB morphing a 4-voice Powerchord toward a
//                16-voice spectral -- measured, rejected)
//     gain[v]  = wA*a.gain[v]*compA + wB*b.gain[v]*compB
//     semi[v], delayMs[v], pan[v], windowCenter:
//                the two-sided IEEE lerp a + (b - a)*t (the travel axes
//                -- a pitch, a lateness and a stage seat carry no power;
//                the linear travel is the glide the engine renders)
//
// THE HONEST BOUND (documented, test-pinned): voices that share a pitch
// in both recipes (both choirs' bass roots, say) sum COHERENTLY at the
// middle of the knob -- up to +3.01 dB for the shared voice (wA+wB =
// sqrt(2) at t = 0.5 with equal gains). This is the R44 SECTION-DOUBLING
// law's own physics (two singers on one pitch are one louder singer),
// not a defect: the crossfade passes THROUGH it, and the engine's
// different per-voice base delays keep real shared voices partially
// decorrelated.
// ---------------------------------------------------------------------------
ChordRecipe morphRecipe(const ChordRecipe& a, const ChordRecipe& b, double t);

// ---------------------------------------------------------------------------
// R49: THE SECTION-WANDERING STAGE -- the choir's spatial breath (the
// recorded fourth stage of the accepted Chord Architecture split, R42
// static / R43 dynamic / R44 the choir voicing / R48 the morphing layer).
// ONE pure recipe-space transform, the exact surface the wrapper drives
// AFTER the morph (the wander breathes over whatever picture the morph
// mixed): each SECTION of the choir slowly trades its place on the stage,
// and each section's DOUBLERS let their Haas trails breathe within the
// band -- the standing picture becomes a living choir, rearranging itself
// over tens of seconds without ever leaving its seats.
//
// THE LAW (pinned, exact IEEE arithmetic; splitmix64 integer draws only --
// the drift module's own doctrine, with INDEPENDENT stream salts so the
// wander clocks never correlate with the R43 pitch drift):
//
//   wander <= 0 (or NaN)  -> r BIT FOR BIT (the neutrality gate: the layer
//                            touches the engine ZERO times at the default)
//   tSec <= 0 (or NaN)    -> r BIT FOR BIT (the cycle's home phase -- the
//                            wander warms up as the clock advances; the
//                            drift's own tSec gate shape)
//   per ACTIVE voice v (v < r.nActive; inactive slots and the recipe's
//   every other field are UNTOUCHED):
//     section(v) from the recipe's own register position (the R44
//               boundaries): bass (r.semi[v] <= -5) / middle / high
//               (r.semi[v] >= +8) -- the section map is REGISTER-based,
//               family-agnostic (the spectral partials wander their
//               fan seats by the same law)
//     pan[v]    = clamp(r.pan[v] + wander * (0.40 * (2*triSec_s - 1)
//                                            + 0.15 * (2*triVoice_v - 1)),
//                        -1, +1)
//               -- the SECTION BLOCK WALK (the whole section trades its
//                  place across the stage as one body, +-0.40) plus the
//                  WITHIN-SECTION SHUFFLE (each singer drifts around the
//                  moving section, +-0.15): at wander 1 a seat travels
//                  +-0.55 around its home -- a section crossing most of
//                  the stage, never silently snapping (the clamp keeps
//                  the field)
//     if r.delayMs[v] > 0 (a section DOUBLER -- the R46 micro-detune's
//                          own gate; the leaders and the spectral family
//                          stay exact in time):
//       delayMs[v] = clamp(r.delayMs[v] + wander * 12.0 * (2*triDelay_v - 1),
//                           8.0, 40.0)
//               -- the Haas trail breathes WITHIN the section band (never
//                  combs into the leader below 8 ms, never detaches into
//                  an echo above 40 ms -- the R44 lateness domain law)
//
//   the LFO clocks (all splitmix64 over (seed, voice-or-section), integer
//   draws, exact triangles -- one stream family per axis, all independent
//   of the R43 drift's own stream):
//     section pan walk   periods [25, 44) s   (the whole-stage rearrange)
//     voice pan shuffle  periods [31, 52) s   (the within-section drift)
//     doubler trail walk periods [17, 29) s   (the ensemble breath --
//                                             faster than the stage walk,
//                                             the sections' spread breathes)
//
// DETERMINISM: same (r, seed, wander, tSec) -> bitwise-identical recipe on
// every platform (integer draws; the only float ops are +, *, /, floor,
// fabs -- all exactly-rounded IEEE basics; NO libm transcendental).
// ---------------------------------------------------------------------------
ChordRecipe wanderRecipe(const ChordRecipe& r, uint32_t seed, double wander,
                         double tSec);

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

/// The number of DISTINCT chord tones in a recipe's active slots (the
/// choir's tone count -- the UI's "N voices - M tones" line). Repeated
/// semitones (a section's doublers) count once.
int recipeToneCount(const ChordRecipe& r);

/// Splitmix64 -- the module's PRNG (integer-only; the seed streams are
/// golden-ratio spaced). Exposed for the core test's determinism battery.
uint64_t splitmix64(uint64_t& state);

}  // namespace chord
}  // namespace octavox
