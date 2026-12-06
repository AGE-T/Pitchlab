// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- the chord dynamics module (R43, Chord
// Architecture II: the dynamic layer)
// ============================================================================
// PROVENANCE: our own independent time-variation layer for the octavox
// native DSP core. This module is NOT part of the original Eventide Octavox
// design and contains no target code; it is the PitchLab Chord
// Architecture's DYNAMIC layer (round 43: the Shepard glide + the seeded
// per-voice drift + the per-voice pan law -- the three features the R42
// round deliberately deferred; see PITCHLAB_ROUND43_FINDINGS.md for the
// design record).
//
// WHAT THIS MODULE IS:
//   * THREE PURE LAW PROVIDERS -- no engine state, no allocation, no
//     libm transcendentals. Every function is a pure mapping
//     (parameters + time) -> targets, computed with IEEE-754 double
//     arithmetic (+, *, /, floor, fabs) and PINNED CONSTANT TABLES only:
//       1. shepardVoice() -- the Shepard glide law: each recipe voice
//          rides a 4-octave window [0, +48] st (the R42 anti-aliasing
//          domain law's own width) with a TENT envelope over the window
//          (0 at the edges, 1 at the center). The whole lattice glides at
//          rate 48*m*|m| st/s (m = the Motion parameter; the sign is the
//          direction -- m*|m| keeps the quadratic magnitude law while
//          carrying the sign); a voice crossing a window edge wraps to the
//          other side at ZERO envelope -- the wrap is inaudible by
//          construction (the Risset continuity law). At m = 0 the law is
//          BIT-NEUTRAL: {recipeSemi, 1.0} exactly.
//       2. driftCents() -- the seeded per-voice slow detune wander: each
//          voice carries a TRIANGLE LFO whose period (21..34 s) and phase
//          offset are integer draws from the same splitmix64 stream family
//          as the R42 random recipe (seeded by the CHORD SEED -- the same
//          seed that fixes the recipe fixes its drift). Range: +-50*drift
//          cents. At drift = 0 the law is BIT-NEUTRAL: exactly 0.0.
//       3. panGains() -- the per-voice equal-power pan law, unity-anchored
//          at the center: voice v of n slots sits at position
//          a_v = 2*v/(n-1) - 1 (an even spread across the field); the
//          deviation angle dev = |a_v|*pan rides TWO PINNED 129-entry
//          TABLES (the cos(pi/4 -+ dev)/cos(pi/4) law, 6-decimal
//          constants, linear interpolation) so that gainL^2 + gainR^2 = 2
//          EXACTLY (constant power x2: panning a voice never changes its
//          energy) while the CENTER (pan = 0) carries gain {1.0, 1.0}
//          EXACTLY (the bit-neutrality gate). At pan = 0 the law is
//          BIT-NEUTRAL: {1.0, 1.0} exactly.
//
// DETERMINISM LAW: same inputs -> bitwise-identical outputs, on every
// platform (no libm transcendental is consulted anywhere -- std::cos /
// std::sin are NOT used at runtime; the transcendental laws live ONLY in
// the pinned tables, whose provenance the core test re-derives against
// libm within 2e-4 and pins at the exact 6-decimal constants).
//
// NOT a host-surface module: this header defines no parameter ids; the R43
// wrapper surface (ids 52/53/54) maps onto these entry points, and the
// WRAPPER owns the block scheduler (the phase advance -- see
// octavox_native_processor.cpp's process() R43 tick).
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>

namespace octavox {
namespace dynamics {

/// The Shepard window width in semitones: 4 octaves, EXACTLY the R42
/// anti-aliasing domain law's width (the random recipe's [0, +47 st] grid
/// with the top voice at 14.3x -> 17.2 kHz at the 1200 Hz input ceiling).
/// A window position w is in [0, kWindowSt).
constexpr double kWindowSt = 48.0;

/// The Motion parameter's top rate: |m| = 1 glides the lattice at 48 st/s
/// (the full 4-octave window in exactly 1 second); the quadratic law
/// rate = kMotionTopRate * m * m gives fine control at the musical end
/// (|m| = 0.5 -> 12 st/s, |m| = 0.25 -> 3 st/s).
constexpr double kMotionTopRate = 48.0;

/// The drift LFO's ceiling in cents: drift = 1 wanders each voice up to
/// +-50 cents (a quarter tone -- the widest musically useful detune walk).
constexpr double kDriftMaxCents = 50.0;

/// The drift LFO period law: period_v = 21 + 13*q seconds, q in [0,1)
/// drawn from the per-voice splitmix64 stream (periods in [21, 34) s --
/// the slow "cloud breathing" register; fast enough to hear within a bar,
/// slow enough to never sound like vibrato).
constexpr double kDriftPeriodLo = 21.0;
constexpr double kDriftPeriodSpan = 13.0;

/// One Shepard-law voice target: the windowed semitone (in [lo, lo+48) for
/// the window's own lo edge = windowCenter - 24) and the tent envelope
/// (in [0, 1]).
struct ShepardVoice {
    double semi;  ///< the windowed semitone position, [center-24, center+24)
    double env;   ///< the tent envelope, [0, 1] (0 at the window edges)
};

/// The Shepard window's DEFAULT center: 24 st -- the R43 law's window
/// [0, 48), full envelope at +24 (the spectral family's glide window,
/// bit-exact the R43 arithmetic at this value).
constexpr double kWindowCenterDefault = kWindowSt * 0.5;

/// The Shepard glide of ONE recipe voice.
///
///   motion  the Motion parameter in [-1, +1] (sign = direction,
///           |m|^2 = speed); 0 = the bit-neutral no-op
///   tSec    the dynamic phase in SECONDS since the cycle's home position
///           (the wrapper's scheduler clock; 0 = the recipe's own
///           semitones)
///   windowCenter  the window's center in st (R44): kWindowCenterDefault
///           (24) = the R43 law [0, 48) -- the call is BIT-EXACT the R43
///           arithmetic (the lo edge 24-24 = 0 exactly, so the wrap
///           expression degenerates to R43's own x - 48*floor(x/48));
///           0.0 = the CHOIR family's CENTERED window [-24, +24), full
///           envelope AT THE INPUT's pitch -- the choir's mass sits around
///           the melody, so the glide must fade the window's edges (the
///           deep and high sections), never the sections themselves
///           (R43's [0, 48) window would fold a -3 st voice to +45 st at
///           a near-zero edge envelope -- the exact thinness the R44
///           round exists to remove).
///
/// Law: x = recipeSemi + kMotionTopRate*m*|m|*t; lo = center - 24;
/// w = x - 48*floor((x - lo)/48) (the wrap into [lo, lo+48), both
/// directions); env = 1 - |w - center|/24 (the tent: full at the center,
/// silent at both edges).
///
/// BIT-NEUTRALITY: motion == 0.0 returns {recipeSemi, 1.0} EXACTLY (no
/// arithmetic touches the value -- the R42 static path is reproduced bit
/// for bit, at every window center). tSec == 0 (or negative, clamped) with
/// motion != 0 is the cycle's HOME position: w = the recipe semitone
/// wrapped into the window with its honest tent envelope -- a voice whose
/// recipe semitone sits at a window edge legitimately starts faded (the
/// Shepard energy distribution is the law from the first sample of motion).
ShepardVoice shepardVoice(double recipeSemi, double motion, double tSec,
                          double windowCenter = kWindowCenterDefault);

/// The seeded per-voice drift, in CENTS (added to the -- possibly
/// Shepard-windowed -- semitone by the caller: the composition law
/// semi_eff = shepard.semi + driftCents(...)/100).
///
///   voice   the voice index (0..15; the stream is per-voice)
///   seed    the CHORD SEED (the same seed that fixes the recipe fixes
///           its drift -- one identity, one behavior)
///   drift   the Drift parameter in [0, 1] (the cents ceiling scaler)
///   tSec    the dynamic phase in seconds (the same clock as the motion)
///
/// Law: a per-voice splitmix64 stream (seeded once per (seed, voice) with
/// a fixed salt) draws the period fraction and the phase offset; the LFO
/// is the exact triangle  1 - |1 - 2*frac(t/period + off)|  in [0, 1] and
/// cents = drift * 50 * (2*tri - 1).
///
/// BIT-NEUTRALITY: drift <= 0 returns exactly 0.0 (the caller's
/// semi + 0.0/100 path stays bit-exact).
double driftCents(int voice, uint32_t seed, double drift, double tSec);

/// One pan-law voice target: the linear gains for the LEFT and RIGHT
/// channel engines (the composition law gainL/R = layerGain * gainL/R
/// here; the engine's own gain ramps carry the transition).
struct PanGains {
    double gainL;
    double gainR;
};

/// The per-voice equal-power pan law, unity-anchored at the center.
///
///   voice   the voice index (0..nSlots-1)
///   nSlots  the layer's slot count (16 for the chord layer, 8 for the
///           manual layer -- the position grid adapts to the layer)
///   pan     the Pan parameter in [0, 1] (0 = every voice dead center at
///           UNITY gain -- the bit-neutrality gate; 1 = the full spread)
///
/// Law: position a_v = 2*v/(nSlots-1) - 1 (voice 0 full left, the last
///           voice full right); deviation dev = |a_v| * pan; the two pinned
///           tables carry  nearGain(dev) = cos(pi/4 - dev*pi/4)/cos(pi/4)
///           and farGain(dev) = cos(pi/4 + dev*pi/4)/cos(pi/4)
/// (linear interpolation over the 129-entry, 6-decimal constants). The
/// law satisfies gainL^2 + gainR^2 == 2 (constant power x2: a panned
/// voice keeps its energy; center = unity 1.0/1.0, hard over = 1.414/0).
///
/// BIT-NEUTRALITY: pan <= 0 (or nSlots < 2) returns {1.0, 1.0} EXACTLY.
PanGains panGains(int voice, int nSlots, double pan);

/// The POSITION-based pan law (R44): the same equal-power-x2 law, with
/// the position given EXPLICITLY instead of derived from the voice index
/// -- the chord recipes carry their own STAGE POSITIONS (the choir's
/// standing picture: bass/middle/high sections spread across the stage).
///
///   pos     the voice's stage position in [-1, +1] (negative = the left
///           side); values outside the domain are clamped
///   spread  the Pan parameter in [0, 1] (the SPREAD scaler: 0 = everyone
///           dead center at UNITY gain -- the bit-neutral R43 law; 1 = the
///           recipe's full stage picture)
///
/// Law: dev = |pos| * spread (the SAME floating-point path as panGains'
/// dev = |a_v| * pan -- a spectral recipe carrying pos = a_v reproduces
/// the R43 pan field BIT FOR BIT, core-pinned); the pinned tables and the
/// L/R mirror are the shared law.
///
/// BIT-NEUTRALITY: spread <= 0 returns {1.0, 1.0} EXACTLY; pos == 0.0
/// returns {1.0, 1.0} EXACTLY (the table's unity row 0).
PanGains panGainsPos(double pos, double spread);

/// The pan tables' resolution (the interpolated grid: 128 steps over the
/// quarter-arc [0, pi/4]; the interpolation error is <= 7e-6, pinned by
/// the core test).
constexpr int kPanSteps = 128;

}  // namespace dynamics
}  // namespace octavox
