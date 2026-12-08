// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the chord recipe module: implementation (R42 + R44)
// ============================================================================
// TWO FAMILIES, ONE TABLE SHAPE (the R44 Choir Voicing):
//
//   THE CHORDAL FAMILY (9 presets + Random) is a CHOIR on a stage: every
//   semitone inside the register window [-14, +16] (deep / middle / high
//   sections AROUND the input -- never the R42 [0, +47] upward ladder),
//   chord tones DOUBLED in the same register by section singers (the leader
//   at 0 ms near center, the doublers trailing 8..40 ms on the stage sides
//   -- the user's own law: "Pl. -3 félhangból szól egyszerre három. Egy
//   30 ms-el eltolva, egy 0ban egy pedig pannolva jobbra vagy balra, vagy
//   akár mind a két irányba"), and nActive is the music's singer count,
//   not always 16.
//
//   THE SPECTRAL FAMILY (Harmonic Series, Subharmonic, Bell Cloud, Natural
//   Harmonic) keeps its exact R42 physical-partial tables (the constants
//   ARE the determinism, the laws are the provenance):
//     HarmonicSeries / NaturalHarmonic :  semi_n = 12*log2(n)
//     Subharmonic                      :  semi_n = -12*log2(n)
//     BellCloud                        :  semi_n = 12*log2(((2n+1)/3)^2)
//   with delayMs = 0 (the R42/R43 placement, bit-exact), pan = the R47
//   CENTERED-FAN stage grid (spectralFanPos below -- the fundamental
//   DEAD CENTER, the partials unfolding in symmetric pairs; see the
//   fan law's measured record), and windowCenter = 24 (the R43 Shepard
//   window [0, 48)).
//
// The gain profiles are precomputed constant families; the choir tables
// carry their own per-singer gains (the leader forward, the doublers
// supporting -- a section is somewhat louder than a solo voice, never 3x:
// the engine's 1/nActive normalisation applies on top of every gain).
// ---------------------------------------------------------------------------
#include "octavox/chord.hpp"

#include <cmath>
#include <cstdint>

namespace octavox {
namespace chord {

namespace {

// -- R49 (the Section-Wandering Stage): the law constants --------------------
// The three walk ceilings. The SECTION BLOCK WALK (the whole section trades
// its place across the stage as one body): +-0.40 in stage units. The
// WITHIN-SECTION SHUFFLE (each singer drifts around the moving section):
// +-0.15. At wander 1 a seat travels +-0.55 around its home -- a section
// crossing most of the stage, never silently snapping (the clamp keeps
// the field). The DOUBLER TRAIL WALK: the Haas trail breathes +-12 ms
// around the recipe's lateness, clamped INTO the section band [8, 40] ms
// (never combs into the leader below 8 ms, never detaches into an echo
// above 40 -- the R44 lateness domain law).
constexpr double kWanderSectionPan = 0.40;
constexpr double kWanderVoicePan = 0.15;
constexpr double kWanderDelayMs = 12.0;
// The three LFO period laws (all SLOWER-or-faster than the R43 pitch
// drift's 21..34 s by design: the stage rearranges on the tens-of-seconds
// scale; the ensemble breath is the fastest -- the sections' spread
// breathes; the within-section shuffle is the slowest -- a singer settles
// into the moving section over most of a minute).
constexpr double kWanderSecPeriodLo = 25.0, kWanderSecPeriodSpan = 19.0;    // [25, 44)
constexpr double kWanderVoicePeriodLo = 31.0, kWanderVoicePeriodSpan = 21.0; // [31, 52)
constexpr double kWanderDelayPeriodLo = 17.0, kWanderDelayPeriodSpan = 12.0; // [17, 29)
// The three INDEPENDENT stream salts (the R43 pitch drift's own
// 0x5A17C0FFEE00D31E family is a fourth, separate stream -- the wander
// clocks and the pitch drift must never correlate; a different constant
// family per axis by construction).
constexpr uint64_t kWanderSecSalt = 0x1C0FFEE00D31F57ULL;
constexpr uint64_t kWanderVoiceSalt = 0x2D1FFEE00D31E6AULL;
constexpr uint64_t kWanderDelaySalt = 0x3E2FFEE00D31D7BULL;
// 2^53 as the double fraction denominator (the drift module's own
// convention: (draw >> 11) / 2^53 is a 53-bit fraction in [0, 1) -- exact
// in double arithmetic).
constexpr double kWanderFracDen = 9007199254740992.0;

// -- the three gain-profile families (i = 0..15) -----------------------------
constexpr double kGainFlat[kRecipeVoices] = {
    1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0,
    1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0,
};
constexpr double kGainDecay[kRecipeVoices] = {
    1.000000, 0.707107, 0.577350, 0.500000, 0.447214, 0.408248, 0.377964,
    0.353553, 0.333333, 0.316228, 0.301511, 0.288675, 0.277350, 0.267261,
    0.258199, 0.250000,
};
constexpr double kGainArch[kRecipeVoices] = {
    0.183750, 0.361242, 0.526432, 0.673696, 0.798017, 0.895163, 0.961826,
    0.995734, 0.995734, 0.961826, 0.895163, 0.798017, 0.673696, 0.526432,
    0.361242, 0.183750,
};

// -- the inharmonic semitone laws (precomputed; see the header comment) ------
// semi_n = 12*log2(n), n = 1..16.
constexpr double kHarmonicSemi[kRecipeVoices] = {
    0.000000,  12.000000, 19.019550, 24.000000, 27.863137, 31.019550,
    33.688259, 36.000000, 38.039100, 39.863137, 41.513179, 43.019550,
    44.405277, 45.688259, 46.882687, 48.000000,
};
// semi_n = -12*log2(n), n = 1..16.
constexpr double kSubharmonicSemi[kRecipeVoices] = {
    0.000000,   -12.000000, -19.019550, -24.000000, -27.863137, -31.019550,
    -33.688259, -36.000000, -38.039100, -39.863137, -41.513179, -43.019550,
    -44.405277, -45.688259, -46.882687, -48.000000,
};
// semi_n = 12*log2(((2n+1)/3)^2), n = 1..12 (the stretched-partial law).
constexpr double kBellSemi[12] = {
    0.000000,  17.687174, 29.337418, 38.039100, 44.987259, 50.771453,
    55.726274, 60.060008, 63.911160, 67.376518, 70.526387, 73.413449,
};

// The natural partial roll-off 1/n (i = 0..15 -> n = i+1).
constexpr double kGainHarmonic[kRecipeVoices] = {
    1.000000, 0.500000, 0.333333, 0.250000, 0.200000, 0.166667, 0.142857,
    0.125000, 0.111111, 0.100000, 0.090909, 0.083333, 0.076923, 0.071429,
    0.066667, 0.062500,
};

// -- R44: the choir tables ----------------------------------------------------
// One singer: {semitone, gain, lateness ms, stage position}. The layout law:
//   * sections ordered bass -> middle -> high (ascending semitone);
//   * a repeated semitone = one SECTION: exactly ONE leader (delayMs 0, the
//     stage's center lane, |pan| <= 0.55) + 1..2 doublers (delayMs in
//     [8, 40] -- the Haas trail region, distinct per doubler; |pan| >= 0.4,
//     the stage sides, either direction);
//   * a lone singer is always a leader (delayMs 0);
//   * every semitone inside the choir window [-14, +16].
constexpr int kChPowerchordN = 12;
constexpr double kChPowerchord[kChPowerchordN][4] = {
    // BASS: the root an octave down + the fifth below
    {-12.0, 1.00, 0.0,  0.00},   // bass root leader
    {-12.0, 0.62, 22.0, -0.70},  //   doubler: 22 ms, left
    { -5.0, 0.90, 0.0, +0.45},   // bass fifth leader (right lane)
    { -5.0, 0.58, 28.0, -0.50},  //   doubler: 28 ms, left
    // MIDDLE: the root section -- the user's own example shape (three
    // singers on ONE pitch: at 0, at +30 ms left, at +16 ms right)
    {  0.0, 1.00, 0.0,  0.00},   // middle root leader
    {  0.0, 0.62, 30.0, -0.70},  //   doubler: 30 ms, hard left
    {  0.0, 0.58, 16.0, +0.70},  //   doubler: 16 ms, hard right
    {  7.0, 0.90, 0.0,  0.00},   // middle fifth leader
    {  7.0, 0.60, 26.0, +0.70},  //   doubler: 26 ms, right
    {  7.0, 0.55, 12.0, -0.55},  //   doubler: 12 ms, left
    // HIGH: the octave
    { 12.0, 0.80, 0.0,  0.00},   // high octave leader
    { 12.0, 0.50, 20.0, +0.60},  //   doubler: 20 ms, right
};
constexpr int kChCathedralsN = 12;
constexpr double kChCathedrals[kChCathedralsN][4] = {
    // the organ-choir: bass-heavy, the mixture ranks shimmering above
    {-12.0, 1.00, 0.0,  0.00},
    {-12.0, 0.60, 26.0, -0.70},
    { -5.0, 0.85, 0.0, +0.50},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.60, 18.0, +0.65},
    {  4.0, 0.90, 0.0, -0.35},
    {  4.0, 0.55, 24.0, -0.70},
    {  7.0, 0.90, 0.0, +0.35},
    {  7.0, 0.55, 30.0, +0.70},
    { 12.0, 0.80, 0.0,  0.00},
    { 12.0, 0.50, 22.0, -0.55},
    { 16.0, 0.50, 0.0, +0.55},
};
constexpr int kChSuspendedN = 10;
constexpr double kChSuspended[kChSuspendedN][4] = {
    // the sus4 choir: root / fourth / fifth, the quartal openness
    {-12.0, 1.00, 0.0,  0.00},
    {-12.0, 0.60, 24.0, -0.65},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.60, 30.0, +0.70},
    {  5.0, 0.90, 0.0, -0.40},
    {  5.0, 0.55, 16.0, -0.70},
    {  7.0, 0.90, 0.0, +0.40},
    {  7.0, 0.55, 28.0, +0.70},
    { 12.0, 0.80, 0.0,  0.00},
    { 12.0, 0.50, 20.0, -0.60},
};
constexpr int kChMaj9N = 11;
constexpr double kChMaj9[kChMaj9N][4] = {
    // the warm choir: the wide major-9th voicing
    {-12.0, 1.00, 0.0,  0.00},
    {-12.0, 0.60, 28.0, -0.70},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.60, 15.0, +0.65},
    {  4.0, 0.90, 0.0, -0.35},
    {  4.0, 0.55, 30.0, -0.70},
    {  7.0, 0.90, 0.0, +0.35},
    {  7.0, 0.55, 22.0, +0.70},
    { 14.0, 0.75, 0.0,  0.00},
    { 14.0, 0.50, 18.0, -0.55},
    { 16.0, 0.45, 0.0, +0.55},
};
constexpr int kChQuartalN = 11;
constexpr double kChQuartal[kChQuartalN][4] = {
    // the quartal stack, choir-centered: perfect fourths through the window
    {-10.0, 0.85, 0.0, -0.45},
    { -5.0, 1.00, 0.0,  0.00},
    { -5.0, 0.60, 26.0, +0.65},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.60, 30.0, -0.70},
    {  0.0, 0.55, 14.0, +0.70},
    {  5.0, 0.90, 0.0,  0.00},
    {  5.0, 0.55, 20.0, -0.65},
    { 10.0, 0.75, 0.0, +0.45},
    { 10.0, 0.50, 24.0, +0.70},
    { 15.0, 0.45, 0.0, -0.55},
};
constexpr int kChPolychordN = 12;
constexpr double kChPolychord[kChPolychordN][4] = {
    // bitonality, choir-sized: C below (bass + middle), F# above (the
    // right-hand choir) -- the two keys stand on opposite stage sides
    {-12.0, 0.90, 0.0,  0.00},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.60, 28.0, -0.65},
    {  4.0, 0.90, 0.0, -0.35},
    {  4.0, 0.55, 18.0, +0.65},
    {  7.0, 0.90, 0.0, +0.35},
    {  7.0, 0.55, 30.0, -0.70},
    {  6.0, 0.85, 0.0, +0.55},   // F# major above -- the second key
    {  6.0, 0.50, 22.0, -0.55},
    { 10.0, 0.80, 0.0, -0.55},
    { 10.0, 0.50, 26.0, +0.65},
    { 13.0, 0.50, 0.0, +0.55},
};
constexpr int kChAlteredN = 12;
constexpr double kChAltered[kChAlteredN][4] = {
    // the altered-dominant tensions, held inside the choir window
    {-12.0, 1.00, 0.0,  0.00},
    {-12.0, 0.60, 24.0, +0.65},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.60, 30.0, -0.70},
    {  1.0, 0.60, 0.0, -0.55},   // b9
    {  4.0, 0.85, 0.0,  0.00},   // 3
    {  4.0, 0.50, 20.0, +0.65},
    {  6.0, 0.75, 0.0, +0.55},   // b5
    {  6.0, 0.50, 26.0, -0.60},
    {  8.0, 0.60, 0.0, -0.45},   // #5
    { 10.0, 0.75, 0.0,  0.00},   // b7
    { 10.0, 0.50, 16.0, +0.70},
};
constexpr int kChClusterN = 12;
constexpr double kChCluster[kChClusterN][4] = {
    // the close cluster, bounded to ONE octave of the middle section + the
    // octave bass below (the R42 two-octave chromatic smear, folded home)
    {-12.0, 1.00, 0.0,  0.00},
    {-12.0, 0.60, 22.0, -0.65},
    { -1.0, 0.70, 0.0, -0.45},
    { -1.0, 0.45, 18.0, +0.60},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.50, 30.0, +0.70},
    {  1.0, 0.70, 0.0, +0.45},
    {  1.0, 0.45, 24.0, -0.60},
    {  2.0, 0.65, 0.0,  0.00},
    {  2.0, 0.40, 15.0, -0.70},
    {  3.0, 0.60, 0.0, -0.40},
    {  3.0, 0.40, 28.0, +0.65},
};
constexpr int kChChordCloudN = 14;
constexpr double kChChordCloud[kChChordCloudN][4] = {
    // the diatonic wash, sectioned: the scale degrees as a full choir
    {-12.0, 1.00, 0.0,  0.00},
    {-12.0, 0.60, 26.0, -0.70},
    { -5.0, 0.85, 0.0, +0.50},
    {  0.0, 1.00, 0.0,  0.00},
    {  0.0, 0.55, 30.0, +0.70},
    {  2.0, 0.60, 0.0, -0.45},
    {  4.0, 0.85, 0.0,  0.00},
    {  4.0, 0.50, 18.0, -0.70},
    {  5.0, 0.60, 0.0, +0.45},
    {  7.0, 0.85, 0.0,  0.00},
    {  7.0, 0.50, 24.0, +0.70},
    {  9.0, 0.55, 0.0, -0.50},
    { 12.0, 0.70, 0.0,  0.00},
    { 14.0, 0.55, 0.0, +0.55},
};

/// The chordal family's preset descriptor (R44): a choir table.
struct ChoirDef {
    const double (*rows)[4];  ///< nActive rows of {semi, gain, delayMs, pan}
    int nActive;
};

// Indexed by (mode - 1) for the CHORDAL modes only; the spectral modes
// (9 HarmonicSeries, 10 Subharmonic, 11 BellCloud, 13 NaturalHarmonic)
// keep the R42 PresetDef path below.
constexpr int kChordalModeCount = 9;  // modes 1..8 + 12 (ChordCloud)
constexpr ChoirDef kChordalPresets[kChordalModeCount] = {
    {kChPowerchord, kChPowerchordN},  // 1 PowerchordWall
    {kChCathedrals, kChCathedralsN},  // 2 Cathedrals
    {kChSuspended, kChSuspendedN},    // 3 Suspended
    {kChMaj9, kChMaj9N},              // 4 Maj9
    {kChQuartal, kChQuartalN},        // 5 Quartal
    {kChPolychord, kChPolychordN},    // 6 Polychord
    {kChAltered, kChAlteredN},        // 7 Altered
    {kChCluster, kChClusterN},        // 8 Cluster
    {kChChordCloud, kChChordCloudN},  // 12 ChordCloud (index 8)
};

/// Is this mode a CHOIR mode (the R44 voicing)? Modes 1..8 + 12.
constexpr bool isChoirMode(int mode) {
    return (mode >= 1 && mode <= 8) || mode == 12;
}

// -- the spectral family (the R42 tables, unchanged) --------------------------
struct PresetDef {
    const double* semi;         // kRecipeVoices entries
    const double* gain;         // kRecipeVoices entries
    int nActive;
};

// The spectral modes only (indexed by their own mode ids in the switch
// below -- kept as plain constants, the R42 values VERBATIM).
constexpr PresetDef kSpectralHarmonic{kHarmonicSemi, nullptr, 16};
constexpr PresetDef kSpectralSub{kSubharmonicSemi, kGainDecay, 16};
constexpr PresetDef kSpectralBell{kBellSemi, kGainDecay, 12};

const char* const kModeNames[15] = {
    "Off",
    "Powerchord Wall",
    "Cathedrals",
    "Suspended",
    "Maj9",
    "Quartal",
    "Polychord",
    "Altered",
    "Cluster",
    "Harmonic Series",
    "Subharmonic",
    "Bell Cloud",
    "Chord Cloud",
    "Natural Harmonic",
    "Random",
};

// -- R44: the choir random generator's musical vocabulary ---------------------
// The qualities (pitch classes, root first, ascending; the last entry of a
// four-note quality is the color tone -- a 7th or a 9th).
constexpr int kQualMaj[3] = {0, 4, 7};
constexpr int kQualMin[3] = {0, 3, 7};
constexpr int kQualSus[3] = {0, 5, 7};
constexpr int kQualDim[3] = {0, 3, 6};
constexpr int kQualAug[3] = {0, 4, 8};
constexpr int kQualMaj7[4] = {0, 4, 7, 11};
constexpr int kQualMin7[4] = {0, 3, 7, 10};
constexpr int kQualDom7[4] = {0, 4, 7, 10};
constexpr int kQualMaj9[4] = {0, 4, 7, 14};
constexpr int kQualMin9[4] = {0, 3, 7, 14};

// The section gain lanes (bass / middle / high): leaders forward, the
// doublers supporting (a doubled section is somewhat louder than a solo
// voice, never 3x -- the engine's 1/nActive normalisation rides on top).
constexpr double kLeadGain[3] = {1.00, 0.90, 0.75};
constexpr double kDoubleGain[3] = {0.62, 0.55, 0.50};

// The doublers' stage sides (either direction, off the center lane).
constexpr double kPanLeft[3] = {-0.70, -0.55, -0.45};
constexpr double kPanRight[3] = {+0.45, +0.55, +0.70};

// The section of a middle-mapped semitone (0 = bass, 1 = middle, 2 = high).
constexpr int sectionOf(double semi) {
    if (semi <= kChoirBassTop) return 0;
    if (semi < kChoirHighBottom) return 1;
    return 2;
}

// R47 (the Centered Stage): the spectral family's stage position -- the
// CENTERED FAN. The R43/R44 even-index grid (2i-15)/15 anchored the
// FUNDAMENTAL (voice 0, gain 1.0 -- the series' dominant partial, the
// perceived tone) at HARD LEFT (-1.0) and spanned all 16 SLOTS regardless
// of the active count: the harmonic gains decay 1/n, so the energy-weighted
// centroid of the Harmonic Series sat at -0.85 (the sound was essentially
// MONO LEFT -- the user's report: "HARMONIC SERIES + PAN 1: a hang bal
// oldalrol szol. Egy hang mellett is ilyen"), and Natural Harmonic's 8
// active voices ALL stood at or left of center (+1/15 at the widest).
// THE FAN LAW (the measured fix -- centroid within ~0.03 of center on
// every spectral recipe):
//   pos(0) = 0            the fundamental stands DEAD CENTER;
//   pos(i) = side*pair/maxPair for i >= 1: the partials unfold in
//     SYMMETRIC PAIRS around the fundamental -- pair(i) = (i+1)/2 (the
//     2nd+3rd partials are pair 1, the 4th+5th pair 2, ...), side(i) =
//     -1 on the odd i (the lower of each pair stands left), and maxPair =
//     nActive/2 (the WIDEST pair reaches the field edge -- the loudest
//     low partials near the center, the quiet high partials at the sides,
//     exactly how a partial series unfolds around its root).
// A single-voice spectral recipe (nActive 1) stands DEAD CENTER (the old
// grid put it hard left at every spread). Exact IEEE arithmetic, no
// control flow on floats (the module's determinism law).
constexpr double spectralFanPos(int i, int nActive) {
    if (i <= 0 || nActive < 2) return 0.0;  // the fundamental: dead center
    const int pair = (i + 1) / 2;
    const int maxPair = nActive / 2;
    const double side = (i % 2 == 1) ? -1.0 : +1.0;
    return side * static_cast<double>(pair) / static_cast<double>(maxPair);
}

}  // namespace

uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

namespace {

// The seeded CHOIR generator (R44): an INTEGER-ONLY decision tree. Every
// musical choice is an integer draw; the semitones are integers inside the
// choir window; the delays/pans are constant-table copies; the gains are
// the section lanes. Bit-exact reproducible everywhere (the R42 doctrine).
//
// THE LAYOUT LAW (the SATB stage picture):
//   BASS   : the root an octave down (2..3 singers) + the quality's own
//            fifth below (1 singer, drawn)
//   MIDDLE : the quality's tones around the input (pc <= 7 at pc, pc > 7
//            folded down an octave to pc-12 -- the close-position lane
//            [-4, +7]); the root doubled (2..3 singers), the color tones
//            1..2 singers each
//   HIGH   : the root's octave up (1..2 singers) + the color top (the 9th
//            at +14, or the tenth +16/+15 drawn on the non-9th qualities)
// The singers are stacked ascending (bass first -- the stage's depth
// order), trimmed to the 16-slot capacity from the top if a wide quality
// draws wide everywhere (the high doublers drop first -- deterministic).
ChordRecipe randomRecipe(uint32_t seed) {
    ChordRecipe r;
    r.windowCenter = 0.0;  // the choir's centered Shepard window
    uint64_t s = 0x9E3779B97F4A7C15ULL * (static_cast<uint64_t>(seed) + 1ULL);

    // 1. the quality
    const int q = static_cast<int>(splitmix64(s) % 10ULL);
    const int* tones = kQualMaj;
    int nTones = 3;
    switch (q) {
    case 0: tones = kQualMaj; nTones = 3; break;
    case 1: tones = kQualMin; nTones = 3; break;
    case 2: tones = kQualSus; nTones = 3; break;
    case 3: tones = kQualDim; nTones = 3; break;
    case 4: tones = kQualAug; nTones = 3; break;
    case 5: tones = kQualMaj7; nTones = 4; break;
    case 6: tones = kQualMin7; nTones = 4; break;
    case 7: tones = kQualDom7; nTones = 4; break;
    case 8: tones = kQualMaj9; nTones = 4; break;
    default: tones = kQualMin9; nTones = 4; break;
    }
    const int fifthPc = tones[2];            // 7 / 6 / 8 -- the quality's own
    const int colorPc = tones[nTones - 1];   // the 3rd, or the 7th/9th color

    // 2. the singers (accumulated, then stacked ascending)
    struct Singer {
        int semi;
        double gain, delayMs, pan;
    };
    Singer sg[kRecipeVoices + 8];
    int count = 0;
    auto addLeader = [&](double semi) {
        sg[count].semi = static_cast<int>(semi);
        sg[count].gain = kLeadGain[sectionOf(semi)];
        sg[count].delayMs = 0.0;
        sg[count].pan = 0.0;
        ++count;
    };
    auto addDoubler = [&](double semi) {
        // The two doubler lanes: the LEFT singer trails 12..30 ms (even),
        // the RIGHT singer 18..34 ms (even) -- both inside the Haas trail
        // region [8, 40] ms, both off the center lane (either direction).
        const uint64_t d = splitmix64(s);
        const uint64_t d2 = splitmix64(s);
        const int side = static_cast<int>(d % 2ULL);
        const double delay = (side == 0)
                                 ? 12.0 + 2.0 * static_cast<double>(d2 % 10ULL)
                                 : 18.0 + 2.0 * static_cast<double>(d2 % 9ULL);
        const double pan = (side == 0)
                               ? kPanLeft[d % 3ULL]
                               : kPanRight[d % 3ULL];
        sg[count].semi = static_cast<int>(semi);
        sg[count].gain = kDoubleGain[sectionOf(semi)];
        sg[count].delayMs = delay;
        sg[count].pan = pan;
        ++count;
    };

    // BASS: the root an octave down (2..3 singers)
    addLeader(-12.0);
    addDoubler(-12.0);
    if (splitmix64(s) % 2ULL == 0ULL) addDoubler(-12.0);
    // BASS: the quality's own fifth below (drawn) -- the PERFECT fifth
    // only (maj/min/sus/sevenths/ninths carry 7; the dim/aug fifths fold
    // into the middle lane as their own tones below, so the bass keeps
    // the consonant foundation and no semi ever collides with the middle
    // mapping)
    if (fifthPc == 7 && splitmix64(s) % 2ULL == 0ULL)
        addLeader(-5.0);

    // MIDDLE: the quality's tones in the close-position lane
    for (int i = 0; i < nTones; ++i) {
        const int pc = tones[i];
        const double semi = (pc <= 7) ? static_cast<double>(pc)
                                      : static_cast<double>(pc - 12);
        addLeader(semi);
        if (i == 0) {                      // the root carries the section
            addDoubler(semi);
            if (splitmix64(s) % 2ULL == 0ULL) addDoubler(semi);
        } else if (splitmix64(s) % 2ULL == 0ULL) {
            addDoubler(semi);
        }
    }

    // HIGH: the root's octave (1..2 singers) + the color top
    addLeader(12.0);
    if (splitmix64(s) % 2ULL == 0ULL) addDoubler(12.0);
    if (colorPc >= 14) {
        addLeader(14.0);                   // the 9th -- the classic top
        if (splitmix64(s) % 2ULL == 0ULL) addDoubler(14.0);
    } else if (tones[1] <= 4 &&
               splitmix64(s) % 2ULL == 0ULL) {
        // the tenth (15/16 -- the min/maj third over the octave; the sus's
        // own fourth would sit at +17, OUTSIDE the choir window -> the sus
        // keeps its open top instead)
        addLeader(static_cast<double>(12 + tones[1]));
    }

    // 3. stack the singers ascending (a stable insertion sort on the
    // INTEGER semitone -- comparisons exact, order deterministic).
    for (int i = 1; i < count; ++i) {
        const Singer key = sg[i];
        int j = i - 1;
        while (j >= 0 && sg[j].semi > key.semi) {
            sg[j + 1] = sg[j];
            --j;
        }
        sg[j + 1] = key;
    }
    // 4. the capacity trim: never more than 16 (the high doublers drop
    // first -- the sort puts the highest tones last).
    if (count > kRecipeVoices) count = kRecipeVoices;

    for (int i = 0; i < count; ++i) {
        r.semi[i] = static_cast<double>(sg[i].semi);
        r.gain[i] = sg[i].gain;
        r.delayMs[i] = sg[i].delayMs;
        r.pan[i] = sg[i].pan;
    }
    r.nActive = count;
    return r;
}

}  // namespace

ChordRecipe chordRecipe(int mode, uint32_t seed) {
    ChordRecipe r;  // all-zero inert default (the Off gate never applies it)
    if (mode <= Off || mode > kRandomMode) return r;
    if (mode == kRandomMode) return randomRecipe(seed);

    if (isChoirMode(mode)) {
        // R44: the choir family -- the register window, the sectional
        // doubling, the singer time/pan offsets, the centered window.
        const ChoirDef& p =
            kChordalPresets[(mode <= 8) ? (mode - 1) : 8];  // 12 -> index 8
        r.nActive = p.nActive;
        r.windowCenter = 0.0;  // the centered Shepard window [-24, +24)
        for (int i = 0; i < kRecipeVoices; ++i) {
            if (i < p.nActive) {
                r.semi[i] = p.rows[i][0];
                r.gain[i] = p.rows[i][1];
                r.delayMs[i] = p.rows[i][2];
                r.pan[i] = p.rows[i][3];
            } else {
                r.semi[i] = 0.0;
                r.gain[i] = 0.0;
                r.delayMs[i] = 0.0;
                r.pan[i] = 0.0;
            }
        }
        return r;
    }

    // The spectral family: the exact R42 tables, with the R44 carrier
    // fields at their BIT-COMPATIBLE values (delay 0 = the R42/R43
    // placement; pan = the R43 even-index stage grid, the exact division
    // panGains() performs; windowCenter 24 = the R43 Shepard window).
    const PresetDef* p = nullptr;
    switch (mode) {
    case HarmonicSeries: p = &kSpectralHarmonic; break;
    case Subharmonic: p = &kSpectralSub; break;
    case BellCloud: p = &kSpectralBell; break;
    default: p = &kSpectralHarmonic; break;  // NaturalHarmonic (8 rows)
    }
    const int nActive = (mode == NaturalHarmonic) ? 8 : p->nActive;
    const double* gain = (p->gain != nullptr) ? p->gain : kGainHarmonic;
    r.nActive = nActive;
    r.windowCenter = 24.0;  // the R43 window law [0, 48)
    for (int i = 0; i < kRecipeVoices; ++i) {
        // R45 FIX (found by the round's own ASan pass): the inactive
        // slots carry the identity semitone 0 -- NOT p->semi[i]. The
        // Bell table is 12 rows (kBellSemi[12]) and reading it to 16
        // walked 4 doubles past the end (ASan: global-buffer-overflow at
        // chord.cpp's spectral fill; the garbage landed on gain-0 slots
        // -- inaudible but NONDETERMINISTIC across builds, a determinism
        // hazard the R44 evidence missed: its ASan record predated the
        // spectral-carrier rewrite). The 0-fill matches the R42
        // no-stale-state doctrine (a switch between presets of different
        // widths can never leave a carrier behind).
        r.semi[i] = (i < nActive) ? p->semi[i] : 0.0;
        r.gain[i] = (i < nActive) ? gain[i] : 0.0;
        r.delayMs[i] = 0.0;  // the R42/R43 placement, bit-exact
        // R47: the CENTERED-FAN stage grid -- the fundamental DEAD CENTER,
        // the partials unfolding in symmetric pairs (spectralFanPos above;
        // the measured fix for the fundamental-hard-left left lean). The
        // INACTIVE slots carry 0 (the R42 no-stale-state doctrine: a
        // switch between presets of different widths can never leave a
        // carrier behind -- their gains are 0 anyway, but the recipe's own
        // table stays clean).
        r.pan[i] = (i < nActive) ? spectralFanPos(i, nActive) : 0.0;
    }
    return r;
}

const char* chordModeName(int mode) {
    if (mode < 0 || mode > kRandomMode) return "Off";
    return kModeNames[mode];
}

ChordRecipe morphRecipe(const ChordRecipe& a, const ChordRecipe& b, double t) {
    // R48 (the Morphing Layer): the EQUAL-POWER RECIPE MORPH -- the full
    // law record lives at the header declaration (include/octavox/
    // chord.hpp). Implementation notes:
    //   * the endpoint branches return the input recipes BY VALUE with
    //     ZERO arithmetic -- a returned recipe is bitwise the input (the
    //     compatibility law: t <= 0 is the live R47 chord; t >= 1 IS the
    //     target recipe);
    //   * !(t > 0.0) also catches NaN (every NaN comparison is false --
    //     a NaN morph knob degrades to the endpoint, never a NaN recipe);
    //   * the identity gate is a plain field compare loop (memcmp over a
    //     double array is not guaranteed by the standard to be the value
    //     compare we mean -- == is exact IEEE and cannot trap here);
    //   * std::sqrt is the ONE correctly-rounded function IEEE 754
    //     REQUIRES -- bit-reproducible on every platform, the same
    //     guarantee voiceNorm's 1/sqrt(nActive) already carries.
    if (!(t > 0.0)) return a;  // t <= 0 (or NaN): A, bit for bit
    if (t >= 1.0) return b;    // t >= 1: B, bit for bit
    bool identical = (a.nActive == b.nActive) &&
                     (a.windowCenter == b.windowCenter);
    for (int i = 0; identical && i < kRecipeVoices; ++i)
        identical = (a.semi[i] == b.semi[i]) && (a.gain[i] == b.gain[i]) &&
                    (a.delayMs[i] == b.delayMs[i]) && (a.pan[i] == b.pan[i]);
    if (identical) return a;  // the identity morph: nothing changes

    ChordRecipe r;
    const int nMax = (a.nActive > b.nActive) ? a.nActive : b.nActive;
    r.nActive = nMax;  // the UNION stage (the interior count law)
    // The equal-power weights: wA^2 + wB^2 == (1-t) + t == 1 exactly.
    const double wA = std::sqrt(1.0 - t);
    const double wB = std::sqrt(t);
    // The count compensations: g*compX/sqrt(nMax) == g/sqrt(nX) -- the
    // endpoint's per-voice amplitude survives the count change (the
    // interior of the knob changes WHO sings, not HOW LOUD the choir is).
    // An inert side (nX == 0) contributes nothing (its gains are all 0;
    // compX 0 keeps the arithmetic finite even on hostile inputs).
    const double compA =
        (a.nActive > 0)
            ? std::sqrt(static_cast<double>(nMax) / static_cast<double>(a.nActive))
            : 0.0;
    const double compB =
        (b.nActive > 0)
            ? std::sqrt(static_cast<double>(nMax) / static_cast<double>(b.nActive))
            : 0.0;
    for (int v = 0; v < kRecipeVoices; ++v) {
        // the travel axes: the two-sided IEEE lerp (exact at both ends by
        // the branch law; the interior is the glide the engine renders)
        r.semi[v] = a.semi[v] + (b.semi[v] - a.semi[v]) * t;
        r.delayMs[v] = a.delayMs[v] + (b.delayMs[v] - a.delayMs[v]) * t;
        r.pan[v] = a.pan[v] + (b.pan[v] - a.pan[v]) * t;
        // the power axis: the equal-power crossfade with the compensation
        r.gain[v] = wA * a.gain[v] * compA + wB * b.gain[v] * compB;
    }
    r.windowCenter =
        a.windowCenter + (b.windowCenter - a.windowCenter) * t;
    return r;
}

int recipeToneCount(const ChordRecipe& r) {
    // The distinct semitones among the active slots (a section's doublers
    // count once) -- the UI's "N voices - M tones" line.
    if (r.nActive <= 0) return 0;
    int tones = 0;
    for (int i = 0; i < r.nActive && i < kRecipeVoices; ++i) {
        bool seen = false;
        for (int j = 0; j < i; ++j)
            if (r.semi[j] == r.semi[i]) {
                seen = true;
                break;
            }
        if (!seen) ++tones;
    }
    return tones;
}

// ---------------------------------------------------------------------------
// R49: THE SECTION-WANDERING STAGE -- the implementation. The full law
// record lives at the header declaration (include/octavox/chord.hpp).
// Implementation notes:
//   * the neutrality gates return the input recipe BY VALUE with ZERO
//     arithmetic (wander 0 / NaN, tSec 0 / NaN: the layer touches the
//     engine ZERO times at the default surface -- the master neutrality
//     law, the same gate shape as the R43 drift's own tSec gate);
//   * the three LFO axes carry INDEPENDENT stream salts (the drift's
//     0x5A17C0FFEE00D31E family is a fourth, separate stream -- the
//     wander clocks and the pitch drift must never correlate); every
//     draw is splitmix64 INTEGER arithmetic, so the periods and phase
//     offsets are bit-exact reproducible everywhere (the R42 doctrine);
//   * the section map is REGISTER-based (the R44 boundaries
//     kChoirBassTop -5 / kChoirHighBottom +8), evaluated on the CURRENT
//     recipe -- whatever the morph mixed: a spectral partial above +8 st
//     walks with the high section, a choir bass below -5 with the bass
//     section; family-agnostic by construction;
//   * only pan[] and the doublers' delayMs[] move; semi/gain/windowCenter/
//     nActive are the recipe's own law -- the wander is a STAGE-BREATH
//     layer (who sings what and how loud is never the wander's business).
// ---------------------------------------------------------------------------
ChordRecipe wanderRecipe(const ChordRecipe& r, uint32_t seed, double wander,
                         double tSec) {
    if (!(wander > 0.0)) return r;  // wander 0 (or NaN): r, bit for bit
    if (!(tSec > 0.0)) return r;    // the cycle's home phase (the drift's
                                    // own gate shape; the wander warms up
                                    // as the clock advances)
    if (r.nActive <= 0) return r;   // the inert recipe: nothing to wander

    ChordRecipe w = r;  // start from the input: only pan[] and the
                         // doublers' delayMs[] are touched below
    for (int v = 0; v < r.nActive && v < kRecipeVoices; ++v) {
        // (1) the SECTION BLOCK WALK: the section's shared pan offset.
        // The section map from the R44 register boundaries.
        const int sec = (r.semi[v] <= kChoirBassTop)
                             ? 0
                             : (r.semi[v] >= kChoirHighBottom ? 2 : 1);
        // The section stream: one LFO per section (bass / middle / high)
        // -- every voice of the section carries the SAME block offset.
        uint64_t stS = kWanderSecSalt ^
                        (static_cast<uint64_t>(seed) << 32) ^
                        (static_cast<uint64_t>(sec) * 0x9E3779B97F4A7C15ULL);
        const uint64_t aS = splitmix64(stS);  // the period fraction
        const uint64_t bS = splitmix64(stS);  // the phase offset
        const double periodS =
            kWanderSecPeriodLo +
            kWanderSecPeriodSpan *
                (static_cast<double>(aS >> 11) / kWanderFracDen);
        const double offS = static_cast<double>(bS >> 11) / kWanderFracDen;
        const double phaseS = tSec / periodS + offS;
        const double fracS = phaseS - std::floor(phaseS);
        const double triSec = 1.0 - std::fabs(1.0 - 2.0 * fracS);

        // (2) the WITHIN-SECTION SHUFFLE: the singer's own pan drift
        // around the moving section (its own per-voice stream).
        uint64_t stV = kWanderVoiceSalt ^
                        (static_cast<uint64_t>(seed) << 32) ^
                        (static_cast<uint64_t>(v) * 0x9E3779B97F4A7C15ULL);
        const uint64_t aV = splitmix64(stV);
        const uint64_t bV = splitmix64(stV);
        const double periodV =
            kWanderVoicePeriodLo +
            kWanderVoicePeriodSpan *
                (static_cast<double>(aV >> 11) / kWanderFracDen);
        const double offV = static_cast<double>(bV >> 11) / kWanderFracDen;
        const double phaseV = tSec / periodV + offV;
        const double fracV = phaseV - std::floor(phaseV);
        const double triVoice = 1.0 - std::fabs(1.0 - 2.0 * fracV);

        // The stage seat: home + the section block walk + the shuffle,
        // clamped into the field (never past a hard side).
        double pan = r.pan[v] + wander *
                         (kWanderSectionPan * (2.0 * triSec - 1.0) +
                          kWanderVoicePan * (2.0 * triVoice - 1.0));
        if (!(pan >= -1.0)) pan = -1.0;  // NaN-safe clamp
        if (pan > 1.0) pan = 1.0;
        w.pan[v] = pan;

        // (3) the DOUBLER TRAIL WALK: only a section doubler's Haas trail
        // breathes (delayMs > 0 -- the R46 micro-detune's own gate; the
        // leaders and the spectral family stay exact in time). The walk
        // is clamped INTO the section band [8, 40] ms: never combs into
        // the leader, never detaches into an echo (the R44 domain law).
        if (r.delayMs[v] > 0.0) {
            uint64_t stD = kWanderDelaySalt ^
                            (static_cast<uint64_t>(seed) << 32) ^
                            (static_cast<uint64_t>(v) *
                             0x9E3779B97F4A7C15ULL);
            const uint64_t aD = splitmix64(stD);
            const uint64_t bD = splitmix64(stD);
            const double periodD =
                kWanderDelayPeriodLo +
                kWanderDelayPeriodSpan *
                    (static_cast<double>(aD >> 11) / kWanderFracDen);
            const double offD =
                static_cast<double>(bD >> 11) / kWanderFracDen;
            const double phaseD = tSec / periodD + offD;
            const double fracD = phaseD - std::floor(phaseD);
            const double triDelay = 1.0 - std::fabs(1.0 - 2.0 * fracD);
            double d = r.delayMs[v] +
                       wander * kWanderDelayMs * (2.0 * triDelay - 1.0);
            if (!(d >= kChoirDelayMsMin)) d = kChoirDelayMsMin;  // NaN-safe
            if (d > kChoirDelayMsMax) d = kChoirDelayMsMax;
            w.delayMs[v] = d;
        }
    }
    return w;
}

}  // namespace chord
}  // namespace octavox
