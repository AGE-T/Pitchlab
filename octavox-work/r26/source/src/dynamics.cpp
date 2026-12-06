// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the chord dynamics module: implementation (R43)
// ============================================================================
// The three laws as pinned-constant arithmetic (see the header for the
// full contracts):
//
//   SHEPARD   x = semi + 48*m^2*t ; w = x - 48*floor(x/48) in [0,48)
//             env = 1 - |w - 24|/24                (the tent envelope)
//   DRIFT     per-voice splitmix64 period/offset ; the exact triangle
//             tri = 1 - |1 - 2*frac(t/period + off)| ; cents = 50*d*(2*tri-1)
//   PAN       the two pinned 129-entry tables (the cos(pi/4 -+ dev)/cos(pi/4)
//             law, 6-decimal constants, linear interpolation)
//
// The transcendental LAWS (cos for the pan arc) live ONLY in the pinned
// constants -- no libm transcendental is consulted at runtime, so every
// output is bit-exact reproducible on every IEEE-754 platform (the R42
// chord module's own determinism doctrine, extended to time).
// ---------------------------------------------------------------------------
#include "octavox/dynamics.hpp"

#include <cmath>

#include "octavox/chord.hpp"  // splitmix64 (the R42 module's PRNG)

namespace octavox {
namespace dynamics {

namespace {

// -- the pan tables (R43) ----------------------------------------------------
// nearGain(dev_i) = cos(pi/4 - dev_i)/cos(pi/4), dev_i = (i/128)*(pi/4):
// the gain of the side the voice leans TOWARD. dev_0 = 0 -> exactly 1.0
// (the unity center); dev_128 = pi/4 -> cos(0)/cos(pi/4) = 1.414214 (the
// +3 dB near-side compensation of the constant-power-x2 law).
constexpr double kPanNear[kPanSteps + 1] = {
    1.000000, 1.006117, 1.012196, 1.018237,
    1.024240, 1.030204, 1.036130, 1.042016,
    1.047863, 1.053671, 1.059439, 1.065167,
    1.070855, 1.076503, 1.082110, 1.087676,
    1.093202, 1.098686, 1.104129, 1.109531,
    1.114890, 1.120208, 1.125483, 1.130716,
    1.135907, 1.141055, 1.146160, 1.151221,
    1.156240, 1.161214, 1.166145, 1.171033,
    1.175876, 1.180674, 1.185429, 1.190138,
    1.194803, 1.199423, 1.203998, 1.208527,
    1.213011, 1.217450, 1.221842, 1.226189,
    1.230489, 1.234743, 1.238950, 1.243111,
    1.247225, 1.251292, 1.255312, 1.259285,
    1.263210, 1.267088, 1.270918, 1.274700,
    1.278434, 1.282120, 1.285758, 1.289347,
    1.292888, 1.296380, 1.299823, 1.303218,
    1.306563, 1.309859, 1.313106, 1.316303,
    1.319451, 1.322549, 1.325598, 1.328596,
    1.331544, 1.334443, 1.337291, 1.340088,
    1.342836, 1.345532, 1.348178, 1.350774,
    1.353318, 1.355811, 1.358254, 1.360645,
    1.362985, 1.365274, 1.367511, 1.369697,
    1.371831, 1.373914, 1.375945, 1.377924,
    1.379851, 1.381726, 1.383550, 1.385321,
    1.387040, 1.388707, 1.390321, 1.391883,
    1.393393, 1.394850, 1.396255, 1.397607,
    1.398907, 1.400154, 1.401348, 1.402489,
    1.403578, 1.404614, 1.405597, 1.406527,
    1.407404, 1.408228, 1.408999, 1.409717,
    1.410382, 1.410993, 1.411552, 1.412058,
    1.412510, 1.412909, 1.413255, 1.413548,
    1.413788, 1.413974, 1.414107, 1.414187,
    1.414214,
};
// farGain(dev_i) = cos(pi/4 + dev_i)/cos(pi/4): the gain of the OPPOSITE
// side. dev_0 = 0 -> exactly 1.0; dev_128 = pi/4 -> cos(pi/2)/cos(pi/4)
// = 0 (the hard-over silence).
constexpr double kPanFar[kPanSteps + 1] = {
    1.000000, 0.993845, 0.987653, 0.981424,
    0.975158, 0.968855, 0.962515, 0.956139,
    0.949728, 0.943280, 0.936797, 0.930279,
    0.923726, 0.917138, 0.910515, 0.903858,
    0.897168, 0.890443, 0.883685, 0.876893,
    0.870069, 0.863212, 0.856322, 0.849400,
    0.842446, 0.835460, 0.828443, 0.821395,
    0.814316, 0.807206, 0.800066, 0.792895,
    0.785695, 0.778465, 0.771206, 0.763918,
    0.756601, 0.749255, 0.741882, 0.734480,
    0.727051, 0.719594, 0.712111, 0.704600,
    0.697063, 0.689500, 0.681911, 0.674296,
    0.666656, 0.658990, 0.651300, 0.643585,
    0.635846, 0.628084, 0.620297, 0.612487,
    0.604654, 0.596799, 0.588920, 0.581020,
    0.573098, 0.565154, 0.557189, 0.549203,
    0.541196, 0.533169, 0.525122, 0.517055,
    0.508968, 0.500863, 0.492738, 0.484595,
    0.476434, 0.468255, 0.460058, 0.451844,
    0.443613, 0.435365, 0.427101, 0.418821,
    0.410525, 0.402213, 0.393886, 0.385545,
    0.377189, 0.368819, 0.360434, 0.352037,
    0.343626, 0.335202, 0.326766, 0.318317,
    0.309856, 0.301384, 0.292900, 0.284405,
    0.275899, 0.267383, 0.258857, 0.250322,
    0.241777, 0.233222, 0.224659, 0.216088,
    0.207508, 0.198921, 0.190326, 0.181724,
    0.173115, 0.164499, 0.155878, 0.147250,
    0.138617, 0.129979, 0.121336, 0.112688,
    0.104036, 0.095380, 0.086721, 0.078058,
    0.069392, 0.060724, 0.052053, 0.043381,
    0.034707, 0.026031, 0.017355, 0.008677,
    0.000000,
};

// The drift stream's fixed salt (independent of the R42 recipe stream:
// the recipe decisions and the drift clocks must never correlate -- a
// different constant family by construction).
constexpr uint64_t kDriftSalt = 0x5A17C0FFEE00D31FULL;

// 2^53 as a double (the integer->fraction denominator: (draw >> 11) /
// 2^53 is a 53-bit fraction in [0, 1) -- exact in double arithmetic).
constexpr double kFracDen = 9007199254740992.0;

}  // namespace

ShepardVoice shepardVoice(double recipeSemi, double motion, double tSec,
                          double windowCenter) {
    // The bit-neutrality gate: no arithmetic touches the recipe value
    // (the R42 static path is reproduced bit for bit, at EVERY window
    // center). NOTE: t = 0 with motion != 0 is NOT the gate -- it is the
    // cycle's HOME position (w = the semitone wrapped into the window,
    // env = the tent): the voices whose recipe semitones sit at the window
    // edges legitimately start faded (the Shepard energy distribution is
    // the law from the first sample of motion).
    if (motion == 0.0) return ShepardVoice{recipeSemi, 1.0};
    const double t = (tSec > 0.0) ? tSec : 0.0;
    // The glide rate: 48*m*|m| st/s -- the QUADRATIC speed law with the
    // SIGN preserved (m*|m| keeps the magnitude law m^2 while carrying
    // the direction; a plain m^2 would lose the sign).
    const double rate = kMotionTopRate * motion * std::fabs(motion);
    const double x = recipeSemi + rate * t;
    // R44: the window's lo edge. At the default center 24 the subtraction
    // is 24 - 24 = 0 EXACTLY, and (x - 0.0) == x exactly -- the wrap
    // expression below degenerates to the R43 law's own
    //   x - 48*floor(x/48)
    // bit for bit (the lo-edge formulation is the GENERAL law; the R43
    // arithmetic is its default instance -- core-pinned).
    const double lo = windowCenter - kWindowSt * 0.5;
    // The window wrap: floor keeps w in [lo, lo+48) in BOTH directions
    // (a descending voice wraps at the bottom edge exactly as an ascending
    // one wraps at the top -- the same inaudible zero-envelope crossing).
    const double w = x - kWindowSt * std::floor((x - lo) / kWindowSt);
    // The tent envelope: full at the window center, zero at both edges
    // -- the Shepard energy distribution (the classic raised-cosine
    // substitute as pure arithmetic; the corners are inaudible at the
    // glide rates this law serves).
    const double env =
        1.0 - std::fabs(w - windowCenter) / (kWindowSt * 0.5);
    return ShepardVoice{w, env};
}

double driftCents(int voice, uint32_t seed, double drift, double tSec) {
    // The bit-neutrality gate: exactly 0.0 (the caller's additive path
    // stays bit-exact).
    if (!(drift > 0.0) || !(tSec > 0.0)) return 0.0;
    if (voice < 0) voice = 0;
    // The per-voice stream: splitmix64 over (seed, voice) with the fixed
    // drift salt -- INTEGER arithmetic only, so the periods and offsets
    // are bit-exact reproducible everywhere (the R42 doctrine).
    uint64_t st = kDriftSalt ^
                  (static_cast<uint64_t>(seed) << 32) ^
                  (static_cast<uint64_t>(voice) * 0x9E3779B97F4A7C15ULL);
    const uint64_t a = chord::splitmix64(st);  // the period fraction
    const uint64_t b = chord::splitmix64(st);  // the phase offset
    const double period = kDriftPeriodLo +
                          kDriftPeriodSpan * (static_cast<double>(a >> 11) /
                                              kFracDen);
    const double off = static_cast<double>(b >> 11) / kFracDen;
    // The exact triangle in [0, 1]: frac in [0,1) -> tri peaks at frac
    // 0.5, zero at the integer boundaries.
    const double phase = tSec / period + off;
    const double frac = phase - std::floor(phase);
    const double tri = 1.0 - std::fabs(1.0 - 2.0 * frac);
    return kDriftMaxCents * drift * (2.0 * tri - 1.0);
}

namespace {

// The shared table walk (R44): dev in [0, 1] -> the pinned near/far pair
// (linear interpolation over the 129-entry constants). Both pan laws
// (index-based and position-based) walk the SAME tables with the SAME
// arithmetic -- the position law with a spectral recipe's pos reproduces
// the index law BIT FOR BIT.
void panWalk(double dev, double& nearG, double& farG) {
    const double x = dev * static_cast<double>(kPanSteps);
    if (x >= static_cast<double>(kPanSteps)) {
        nearG = kPanNear[kPanSteps];
        farG = kPanFar[kPanSteps];
    } else {
        const int i = static_cast<int>(x);  // x < 128 -> i in [0, 127]
        const double f = x - static_cast<double>(i);
        nearG = kPanNear[i] + (kPanNear[i + 1] - kPanNear[i]) * f;
        farG = kPanFar[i] + (kPanFar[i + 1] - kPanFar[i]) * f;
    }
}

}  // namespace

PanGains panGains(int voice, int nSlots, double pan) {
    // The bit-neutrality gate: every voice dead center at UNITY gain.
    if (!(pan > 0.0) || nSlots < 2)
        return PanGains{1.0, 1.0};
    if (voice < 0) voice = 0;
    if (voice > nSlots - 1) voice = nSlots - 1;
    // The even position grid: voice 0 full left, the last voice full
    // right (the layer's own width -- 16 slots for the chord layer, 8 for
    // the manual layer). The numerator is computed as an EXACT INTEGER
    // and divided ONCE, so the field mirrors BITWISE: voice v and voice
    // n-1-v carry exactly negated numerators, and IEEE division is
    // sign-symmetric (|a_v| == |a_{n-1-v}| to the last bit -- pinned by
    // the core test).
    const double a = static_cast<double>(2 * voice - (nSlots - 1)) /
                     static_cast<double>(nSlots - 1);
    // The deviation: |a| * pan in [0, 1] -> the table coordinate.
    const double dev = std::fabs(a) * pan;
    double nearG, farG;
    panWalk(dev, nearG, farG);
    // a <= 0 (the left half): L is the near side. a > 0: R is the near
    // side. At a == 0 (the exact center of an odd slot count) the law is
    // symmetric -- L takes the near side (the tie is irrelevant: both
    // sides carry the same value at dev = 0 and the center of an EVEN
    // grid is never hit: nSlots even -> a is never 0).
    return (a <= 0.0) ? PanGains{nearG, farG} : PanGains{farG, nearG};
}

PanGains panGainsPos(double pos, double spread) {
    // R44: the POSITION law -- the recipe's stage position scaled by the
    // host's Pan parameter (the SPREAD around the center). The deviation
    // is computed as fabs(pos) * spread: the SAME two IEEE operations as
    // panGains' fabs(a) * pan, so a spectral recipe carrying pos = a_v
    // (the exact division chordRecipe performs) reproduces the R43 pan
    // field BIT FOR BIT (core-pinned by the r44 equivalence battery).
    if (!(spread > 0.0)) return PanGains{1.0, 1.0};
    if (!(pos >= -1.0)) pos = -1.0;  // NaN-safe clamp (the defensive domain)
    if (pos > 1.0) pos = 1.0;
    const double dev = std::fabs(pos) * spread;
    double nearG, farG;
    panWalk(dev, nearG, farG);
    // pos <= 0 (the left half of the stage): L is the near side.
    return (pos <= 0.0) ? PanGains{nearG, farG} : PanGains{farG, nearG};
}

}  // namespace dynamics
}  // namespace octavox
