// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the chord recipe module: implementation (R42)
// ============================================================================
// The 13 fixed presets are compile-time 16-slot tables {semi, gain}. The
// semitone constants of the inharmonic families are precomputed to 6
// decimals from their exact laws (the core test re-derives the laws and
// pins the tables to them at 0.001 st -- the constants ARE the determinism,
// the laws are the provenance):
//
//   HarmonicSeries / NaturalHarmonic :  semi_n = 12*log2(n)
//   Subharmonic                      :  semi_n = -12*log2(n)
//   BellCloud                        :  semi_n = 12*log2(((2n+1)/3)^2)
//                                       (the uniform-beam / tubular-bell
//                                       stretched-partial law: partial 2 at
//                                       2.78x, partial 3 at 5.44x -- the
//                                       measured 2.76x/5.4x family)
//
// The gain profiles are the three precomputed 16-entry families:
//   FLAT 1.0 | DECAY 1/sqrt(i+1) | ARCH sin(pi*(i+1)/17)
// (the random generator draws the FAMILY as an integer and copies the
// table -- no floating-point control flow, bit-exact everywhere).
// ---------------------------------------------------------------------------
#include "octavox/chord.hpp"

#include <cstdint>

namespace octavox {
namespace chord {

namespace {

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

// -- the 13 fixed presets ----------------------------------------------------
// 1. POWERCHORD WALL -- the wall of unisons: 5x unison, 5x octave, 3x fifth,
//    3x octave+fifth. Flat gain: the wall's density IS the design.
constexpr double kPowerchordSemi[kRecipeVoices] = {
    0, 0, 0, 0, 0, 12, 12, 12, 12, 12, 7, 7, 7, 19, 19, 19,
};
// 2. CATHEDRALS -- the organ registration: a full major-add9 tablature over
//    two octaves with the 16' octave below (C,, through c'''); the lows
//    carry (a gentle decay), the mixture ranks shimmer on top.
constexpr double kCathedralsSemi[kRecipeVoices] = {
    -12, 0, 4, 7, 11, 12, 14, 16, 19, 23, 24, 26, 28, 31, 35, 36,
};
// 3. SUSPENDED -- the quartal-sus ladder: 5ths/2nds stacked three octaves
//    (C-F-G-C-D-F-G-C...); an arch gain (the middle rungs speak).
constexpr double kSuspendedSemi[kRecipeVoices] = {
    0, 5, 7, 12, 14, 17, 19, 24, 26, 29, 31, 36, 38, 41, 0, 0,
};
// 4. MAJ9 -- the wide major-9th voicing doubled over two octaves; flat.
constexpr double kMaj9Semi[kRecipeVoices] = {
    0, 4, 7, 11, 12, 14, 16, 19, 23, 24, 26, 28, 0, 0, 0, 0,
};
// 5. QUARTAL -- the quartal stack sixteens deep (0,5,10,... both down and
//    up from the root); decay gain (the deep stack thins as it climbs).
constexpr double kQuartalSemi[kRecipeVoices] = {
    -20, -15, -10, -5, 0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55,
};
// 6. POLYCHORD -- bitonality: C major below (two octaves), F# minor a
//    sixth above (+18 st); arch gain (both keys speak as equals).
constexpr double kPolychordSemi[kRecipeVoices] = {
    0, 4, 7, 12, 16, 19, 18, 21, 25, 30, 33, 37, 0, 0, 0, 0,
};
// 7. ALTERED -- the altered-dominant tension stack (b9, #9, b5, #5 over the
//    root and octave); flat gain: the tensions sit forward.
constexpr double kAlteredSemi[kRecipeVoices] = {
    0, 1, 4, 6, 8, 10, 12, 13, 16, 18, 20, 22, 0, 0, 0, 0,
};
// 8. CLUSTER -- the chromatic cluster over two octaves; decay gain (the
//    cluster focuses toward its low edge instead of mud).
constexpr double kClusterSemi[kRecipeVoices] = {
    0, 1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15, 16, 17, 18, 19,
};
// 11. BELL CLOUD -- the stretched-partial law, 12 partials; decay gain.
// 12. CHORD CLOUD -- the major scale over two octaves, 16 voices; arch.
constexpr double kChordCloudSemi[kRecipeVoices] = {
    0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23, 24, 26,
};

struct PresetDef {
    const double* semi;         // kRecipeVoices entries
    const double* gain;         // kRecipeVoices entries
    int nActive;
};

constexpr PresetDef kPresets[kNumPresets] = {
    // 1 PowerchordWall
    {kPowerchordSemi, kGainFlat, 16},
    // 2 Cathedrals
    {kCathedralsSemi, kGainDecay, 16},
    // 3 Suspended
    {kSuspendedSemi, kGainArch, 14},
    // 4 Maj9
    {kMaj9Semi, kGainFlat, 12},
    // 5 Quartal
    {kQuartalSemi, kGainDecay, 16},
    // 6 Polychord
    {kPolychordSemi, kGainArch, 12},
    // 7 Altered
    {kAlteredSemi, kGainFlat, 12},
    // 8 Cluster
    {kClusterSemi, kGainDecay, 16},
    // 9 HarmonicSeries: semi = 12*log2(n), gain = 1/n (the natural
    // partial roll-off; the DECAY table IS 1/sqrt -- see kHarmonicGain).
    {kHarmonicSemi, nullptr, 16},  // gain wired at build (1/n -- below)
    // 10 Subharmonic: semi = -12*log2(n), gain = 1/sqrt(n) (the acoustic
    // recede law: deep partials fall off -- the R41 Low End doctrine).
    {kSubharmonicSemi, kGainDecay, 16},
    // 11 BellCloud: the stretched partials, 12 voices, decay gain.
    {kBellSemi, kGainDecay, 12},
    // 12 ChordCloud: the diatonic two-octave field, arch gain.
    {kChordCloudSemi, kGainArch, 16},
    // 13 NaturalHarmonic: the user's original 8-voice +36 st table
    // (n = 1..8; beyond the manual +-24 surface by design), gain 1/n.
    {kHarmonicSemi, nullptr, 8},   // gain wired at build (1/n -- below)
};

// The natural partial roll-off 1/n (i = 0..15 -> n = i+1).
constexpr double kGainHarmonic[kRecipeVoices] = {
    1.000000, 0.500000, 0.333333, 0.250000, 0.200000, 0.166667, 0.142857,
    0.125000, 0.111111, 0.100000, 0.090909, 0.083333, 0.076923, 0.071429,
    0.066667, 0.062500,
};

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

// -- the random generator's musical vocabulary (integer semitone tables) -----
constexpr int kScaleIonian[7] = {0, 2, 4, 5, 7, 9, 11};
constexpr int kScaleAeolian[7] = {0, 2, 3, 5, 7, 8, 10};
constexpr int kScaleDorian[7] = {0, 2, 3, 5, 7, 9, 10};

}  // namespace

uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

namespace {

// The seeded random recipe: an INTEGER-ONLY decision tree (see the header).
// Every musical choice is an integer draw; every output semitone is an
// integer; the gain family is a constant-table copy. Bit-exact everywhere.
ChordRecipe randomRecipe(uint32_t seed) {
    ChordRecipe r;
    uint64_t s = 0x9E3779B97F4A7C15ULL * (static_cast<uint64_t>(seed) + 1ULL);
    const int nActive =
        6 + static_cast<int>(splitmix64(s) % 11ULL);   // 6..16
    const int structure = static_cast<int>(splitmix64(s) % 4ULL);   // 0..3
    const int scaleSel = static_cast<int>(splitmix64(s) % 3ULL);    // 0..2
    const int disp = static_cast<int>(splitmix64(s) % 3ULL);        // 0..2
    const int gsel = static_cast<int>(splitmix64(s) % 3ULL);        // 0..2

    const int* scale = (scaleSel == 0) ? kScaleIonian
                      : (scaleSel == 1) ? kScaleAeolian
                                        : kScaleDorian;
    // The octave-dispersion law: how far above the root the stack may
    // spread (0: <= 1 octave, 1: <= 2, 2: <= 3) -- the per-voice octave
    // lift is drawn from the range the family allows. The TOTAL spread is
    // bounded by this law alone (the structure walk moves PITCH CLASSES,
    // never octaves: a quartal stack's 15th voice is the (15*3 mod 7)th
    // degree in a drawn octave, NOT +90 semitones up -- the anti-aliasing
    // domain law: with fmax = 1200 Hz input, the widest recipe's top voice
    // is +47 st = 14.3x -> 17.2 kHz < Nyquist at every supported rate).
    const int maxLift = (disp == 0) ? 1 : (disp == 1) ? 2 : 3;

    // The structure walk: voice i's DEGREE (pitch class) on the 7-step
    // scale.
    //   0 scale-run : consecutive degrees (the diatonic stack)
    //   1 quartal   : every 3rd degree (the 5th steps -- a quartal stack)
    //   2 third-run : every 2nd degree (a third stack)
    //   3 scatter   : a fresh degree draw per voice (a scattered field)
    int degree = 0;
    for (int i = 0; i < nActive; ++i) {
        int step;
        if (structure == 3) {
            step = static_cast<int>(splitmix64(s) % 7ULL);
        } else {
            step = degree % 7;  // a pitch class on the scale
            degree += (structure == 1) ? 3 : (structure == 2) ? 2 : 1;
        }
        const int oct = static_cast<int>(splitmix64(s) %
                                         static_cast<uint64_t>(maxLift + 1));
        const int semi = scale[step] + 12 * oct;
        r.semi[i] = static_cast<double>(semi);
        const double* g = (gsel == 0) ? kGainFlat
                          : (gsel == 1) ? kGainDecay
                                        : kGainArch;
        r.gain[i] = g[i];
    }
    r.nActive = nActive;
    return r;
}

}  // namespace

ChordRecipe chordRecipe(int mode, uint32_t seed) {
    ChordRecipe r;  // all-zero inert default (the Off gate never applies it)
    if (mode <= Off || mode > kRandomMode) return r;
    if (mode == kRandomMode) return randomRecipe(seed);

    const PresetDef& p = kPresets[mode - 1];
    r.nActive = p.nActive;
    const double* gain =
        (p.gain != nullptr) ? p.gain : kGainHarmonic;  // the 1/n family
    for (int i = 0; i < kRecipeVoices; ++i) {
        r.semi[i] = p.semi[i];
        r.gain[i] = (i < p.nActive) ? gain[i] : 0.0;
    }
    return r;
}

const char* chordModeName(int mode) {
    if (mode < 0 || mode > kRandomMode) return "Off";
    return kModeNames[mode];
}

}  // namespace chord
}  // namespace octavox
