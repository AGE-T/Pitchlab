// OCTAVOX independent native DSP core -- R41 deep-ceiling revision (16.6.1)
// ============================================================================
// R38 REAL-MATERIAL ROUND (the user report: "the harmonics generator
// produces a strange mid-range noise" + "I cannot solo the sub and the
// harmonics to listen to them separately"). The flicker probe
// (cli/r38_flicker_probe.cpp) MEASURED the symptom end to end on the real
// engine-detector stream: on polyphonic/mixed material the raw id-7
// estimate flickers block-to-block (a 55+82 Hz bass fifth: p5/p50/p95 =
// 66/76/139 Hz, jumps up to 5100 cents) and the R36 linear EMA CONSUMED
// the flicker as in-between pitches + FM smear -- the generated layer was
// only ~41-49 % tonal (the probe's median 50 ms-window tonality metric)
// with the strongest line wandering up to 54 Hz: exactly the reported
// "strange mid-range noise". Three laws, all in the stage, all pinned by
// r38_* gates:
//   6. THE PITCH STABILIZER (supersedes the R36 fix-4 EMA; the snap and
//      the r36 gate bounds are PRESERVED): the consumed f0 is driven by
//      the MEDIAN of the last kMedN raw estimates (a majority decision --
//      a flickering detector cannot drag the generator), then
//        * SAME-NOTE band (within kOctBandRatio of the consumed pitch):
//          a kDeadbandCents deadband (no movement at all -- kills the
//          residual micro-FM warble) and a kSlewCentsPerSec LOG-domain
//          slew (cents, never linear Hz: linear averaging of octave
//          flips creates pitches that were never played);
//        * ANY jump beyond the same-note band (octave or not): HELD
//          until it persists kOctConfirmSeconds consistently (flicker
//          never confirms -- an alternating flip is rejected forever),
//          then adopted with a fast log glide (kSlewFastCentsPerSec).
//      The re-lock SNAP is unchanged (a fresh note starts at its own
//      pitch); the median ring resets on the snap.
//   7. THE LAYER AM SMOOTHER: the key envelope's 5 ms attack leaves AM
//      ripple on the generated layers (the R36 F6 observation; measured
//      -39 dB of AM cross-talk at the missing fundamental on a steady
//      82.41 Hz tone). The layers are now multiplied by an ADDITIONAL
//      one-pole-smoothed copy of the envelope (kAMSeconds), taking the
//      AM leakage below -60 dB. The raw envelope still owns the silence
//      gate + the R35 envelope gates (envelope() is unchanged).
//   8. THE SOLO LAW (the audition feature): soloMode 0 = normal mix
//      (bit-neutral default), 1 = ONLY the sub layer, 2 = ONLY the
//      harmonics layer, 3 = BOTH generated layers (the dry muted). The
//      dry path fades with the same 5 ms linear gate-slew law (the
//      sample-exact zero: once settled, the dry contributes EXACTLY 0);
//      a soloed-out layer's gate targets closed. The duck rides the
//      harmonics gate as before (it self-cancels through the muted dry).
// ============================================================================
// R36 AUDIT ROUND (the user-reported "there is a problem with them" -- the
// four fixes below are fully derived + measured in OCTAVOX_R36_AUDIT.md;
// every fix is pinned by a new r36_* regression gate):
//   1. GOERTZEL RE-SEED ROTATION (CRITICAL): the angle-addition recurrence
//      in keyPhaseEstimate() rotated the WRONG WAY (e^{+iwj} instead of
//      e^{-iwj}), so the estimate returned Pi - Phi instead of Phi -- a
//      REFLECTED phase. At every (re)lock the harmonic bank was seeded at
//      an essentially arbitrary phase (error 2*Phi - Pi, uniform over
//      onsets): the generated harmonics alternated constructive/
//      destructive against the input's real ones note-by-note (the
//      "phasey / inconsistent / sometimes hollow" the user heard). The R35
//      suite missed it because every gate was phase-blind (Goertzel
//      amplitudes + autocorrelation). Measured: +15 deg onset-phase shift
//      moved the generated 2nd harmonic by -30 deg (must be +30).
//   2. RE-SEED DEFERRAL (click safety): a confidence dip of ~100--105 ms
//      expires the hold with the gates still mid-slew; the re-lock re-seed
//      then hard-reset subPhase_ and jumped theta_ -- a measured 19.6x
//      output sample-step vs the input's own. The re-seed now DEFERS until
//      both gates have settled at exactly 0 (if they never settle, the
//      frequency-lock simply continues -- the correct behavior for a dip
//      that never fully closed the layer).
//   3. RAW-MID GOERTZEL HISTORY: the history stored the LP2-filtered key,
//      so the seed carried the key filter's phase rotation (about -60 deg
//      at 70 Hz vs a 100 Hz crossover) -- even a correct seed misaligned
//      the bank against the input's real harmonics by n*Delta. The history
//      now stores the RAW mid: the Goertzel's one-period correlation at f0
//      is itself the band selector (harmonics cancel over an integer
//      period window), so the seed is the raw fundamental's phase. The
//      history feeds nothing else (verified: keyHist_ is read only by
//      keyPhaseEstimate).
//   4. BLOCK-RATE PITCH SMOOTHING: the stage consumed the raw id-7 estimate
//      sample-exactly; detector jitter passed straight into both
//      generators (a measured 35-cent peak-to-peak warble of the sub under
//      a +-2.5 Hz random-walk source). The consumed f0 is now a block-rate
//      Euler one-pole (kSmoothSeconds) that SNAPS on the re-lock edge (a
//      fresh note starts at its own pitch -- no cross-note glide) and
//      steadies the sustained tone.
//   5. R37 OUTPUT HEADROOM SAFETY (the audit's F7b observation, promoted to
//      a fix): with shape = 1 the RMS-normalised bank's worst-case peak is
//      ~2.2x the key-band envelope, and the sub adds up to its full gain
//      on top -- on hot material the ADDED LAYERS could push the stage
//      output past 0 dBFS and clip DOWNSTREAM (the audition tool shipped
//      with a safety limiter; the plugin had nothing). The fix (a HYBRID
//      law on the ADDED layer path only -- the pass-through is never
//      touched; everything feed-forward, the output never read back):
//      (1) the instantaneous UNITY-NEED of each sample -- would it clip
//      with the layer at full gain? (2) a MIN-HOLD of that need's deficit
//      (instant capture, kSafetyDecaySeconds release) forms the smooth
//      target, so the anticipation NEVER engages on material whose actual
//      sum respects the ceiling (non-coincident peaks are free); (3) the
//      smooth gain slews down kSafetyDownSeconds / up
//      kSafetyUpSeconds (no pumping); (4) a sample-exact residual clamp
//      covers what the down-slew cannot yet (engages only on samples that
//      would actually exceed). At safety_ == 1.0 with a clip-free sum the
//      multiply is SKIPPED entirely -- every clip-free render is
//      BIT-IDENTICAL to 16.5.1 (pinned by r37_safety_transparent and the
//      cross-version probe; the ceiling itself by r37_headroom_safety).
// ============================================================================
// PROVENANCE / MANDATE: our own design (see OCTAVOX_R35_SUB_BASS_RESEARCH.md
// -- the user-requested round-35 feature: a sub-octave generator + a
// bass-harmonics generator at the chain end, the LOVEND/LoAir/Lowender
// subharmonic class + the R-Bass/MaxxBass psychoacoustic class). No code
// from any referenced product; the referenced products' internals are NOT
// reverse-engineered (the research record derives the method space from the
// published principles: the analog octave-divider canon, subharmonic
// synthesis, Schouten's missing-fundamental residue pitch, the published
// MaxxBass principle).
//
// THE LAW (the approved decision record, research §4 -- Option B + Option E
// in the Option-G arrangement, driven by the EXISTING R31 telemetry):
//
//   stage position:  engines -> wet/dry -> LOW-END STAGE -> R34 width -> out
//   (deliberately BEFORE the width stage: the width stage's mid path is
//   EXACT -- L'+R' = k*(L+R) -- so a sub injected symmetrically into L/R
//   passes through any width setting with exactly the mid treatment; the
//   sub stays centered at w=0 and w=1 alike. Placing it AFTER would let the
//   width stage's side path touch the sub. Wrong: subs must be mono.)
//
//   f0/conf source:  the reference engine's (channel 0) pitch +
//   periodicity, read ONCE PER BLOCK at the BLOCK START (pure feed-forward:
//   the values the detector published at the END of the previous block;
//   zero new analysis on the golden path). The PITCH law is exactly the R31
//   telemetry's id-7 law: the control layer's validated tracked value when
//   the engine's tracking gate is on and locked, else the RAW detector
//   estimate (the default configuration runs the gate OFF -- the legacy
//   accept law -- where trackedHz() stays 0 and lastEstimateHz() is the
//   live pitch). The CONFIDENCE is the periodicity score 1 - cmndf_min
//   (the id-11 ingredient), gated at the R23 periodicity_gate threshold
//   with a 100 ms hold (the R23 hold_seconds law -- brief dips do not
//   chop the layer). NOTE: the engine's tracker runs on the INPUT stream
//   (the same source as the R31 pitch-correction telemetry), so the stage
//   tracks the INPUT's dominant periodicity -- with the engine transposing,
//   the generated layers reinforce the SOURCE bass note (documented limit,
//   research §6).
//
//   SUB section (Option B -- the pitch-tracked sub sine):
//     phi += 2*pi*(f0/2^octaves)/fs, output  g_sub * env * gate * sin(phi)
//     (1 octave down = f0/2, 2 octaves down = f0/4). Gated by:
//       * confidence: the periodicity score >= kConfidenceGate with a
//                     kConfHoldSeconds hold (the R23 accept/hold laws),
//       * range:      the generated sub f0/2^octaves in [SubRangeLo,
//                     SubRangeHi] Hz (default
//                     20..60 -- the musical sub band; with the engine's
//                     default detector domain f0_min = 60 Hz the effectively
//                     generating f0 window at octaves=1 is [60,120] -> sub
//                     30..60 Hz -- the honest statement),
//       * level:      the stage input's key-band envelope above the floor
//                     (no droning into silence; exact zero after release).
//     The sub frequency is NEW (an octave below the tracked fundamental),
//     so there is nothing in the original to beat against (research §2.5);
//     the sub's own phase accumulator is INDEPENDENT of the harmonic
//     accumulator (a single theta wrapped at 2*pi would flip the sub's
//     slope at every fundamental wrap -- sin(theta/2) is NOT continuous
//     across theta's 2*pi wrap; the "one accumulator" of the research
//     record is the phase LAW, implemented as two wrapped accumulators
//     driven by the same f0).
//     An octave switch (1 <-> 2) closes the sub gate for one ramp time and
//     re-opens it (a ~10 ms level dip; click-free frequency change).
//
//   HARMONICS section (Option E -- the pitch-tracked harmonic bank;
//     R41 DEEP-CEILING REVISION):
//     theta += 2*pi*f0/fs, output  g_harm * env * gate * HP2( sum_{n=2..N}
//     g_n * sin(n*theta) ),  g_n = lerp(1/n, 1, shape) / rms-normalised
//     over the ACTIVE n only.
//     THE R41 LAW (the user report: "a harmonikus generátor 5-6 harmonikust
//     generál E3 feletti zónában ... egy mély hangot kellene generálnia"):
//     NOTHING the bank generates may land above the E3 line
//     (kDeepCeilingHz = 165.0 Hz). The partial COUNT is derived per block
//     as N = floor(E3 / f0), clamped to [0, kMaxHarmonic]: the bank plays
//     only the partials 2f0..N*f0 that fit BELOW the ceiling. The R35
//     design bounded the INPUT (f0 <= crossover) and the BOTTOM (the bank
//     HP2 sat AT the crossover -- the missing-fundamental school) but let
//     the TOP run to 6*f0 unbounded -- every note near the crossover put
//     its whole 5-partial stack into the E3..B4 mid range (a 70 Hz note:
//     140..420 Hz, four of five partials above E3; an E2 note: E3..B4
//     entirely). The R41 law makes the mid-range buzz impossible BY
//     CONSTRUCTION: at f0 = 55 Hz the bank is {110, 165}; at 61.7..82.4 Hz
//     it is the single deep octave line {2f0}; above ~82.4 Hz (E2) no
//     partial fits below E3 and the bank stays closed. The low notes get
//     richer reinforcement exactly as they get deeper. (Through the ENGINE
//     path the consumed f0 >= f0_min = 60 Hz, so the shipped plugin's bank
//     is the single 120..165 Hz octave line; the full stack law is
//     reachable through any direct pitch feed -- the stage API's domain.)
//     THE HP2 MOVES to a 20 Hz infrasonic guard (was: the crossover): the
//     deep partials of low notes (2*E1 = 82.4 Hz) ARE the point now and
//     must NOT be filtered out; the filter only removes envelope
//     sideband/DC drift below the audible floor. The DUCK interplay: the
//     duck thins the TRUE low band while the bank adds deep partials --
//     duck = 0 (the default) is the additive-deep mode, duck > 0 is the
//     thin-and-replace mode (both documented, both musical).
//     COUNT CHANGES (a glide crossing an E3/n boundary swaps N) re-
//     normalise every partial's gain -- an audible step under an open
//     gate. The swap rides the SUB'S DIP LAW mirrored: the gate closes for
//     one ramp time (2 x kRampSeconds), the recipe swaps once the gate has
//     settled at 0, then it re-opens (harmDip_ / harmNMaxPending_).
//     A harmonic-ONLY series at the tracked f0 remains the anti-IMD
//     guarantee (research §3 D), shape stays 0 = the 1/n recipe,
//     1 = equal-brightness over the ACTIVE partials. Range gate: f0 <=
//     crossover (unchanged; the R-Bass-class band-edge semantics).
//     PHASE RE-SEED ON RE-LOCK: when the tracker (re)acquires lock, theta
//     is re-seeded from the key band's measured phase -- a Goertzel
//     correlation over the last tracked period of the key history (the
//     "seeds theta from the input's low-band phase estimate" of the
//     research record; keeps the generated harmonics constructive with the
//     real ones at onsets). Frequency-locked, not phase-locked (the full
//     PLL is the deferred Option F; the re-seed handles the attack case).
//
//   LOW DUCK (the R-Bass "small speaker" signature): crossfades the TRUE
//   low band down as the harmonic layer comes up, per channel, as a
//   PHASE-EXACT complementary one-pole pair (12 dB/oct):
//       y1  = x - duck*gate*LP1(x)          (= (1-dg)*x + dg*HP1(x))
//       out = y1 - duck*gate*LP1(y1)        (= (1-dg)*y1 + dg*HP1(y1))
//   The sample-exact identity LP1 + HP1 == x makes the dip PHASE-PERFECT:
//   a naive 2nd-order subtraction (x - LP2(x)) rotates the band ~64 deg
//   at 0.7*fc and fails to cancel the fundamental at all (measured: 0.7 %
//   reduction; the one-pole pair attenuates it to 33 % at duck=100 %).
//   The duck rides the HARMONICS gate (never thins the bass while no
//   harmonic layer is generated) and is computed on the PRE-addition
//   signal (the generated layers are never self-ducked). 0 = additive-
//   only (bit-exact: x - 0*s == x for every sample).
//
// DESIGN CONTRACT (the R34 discipline, word for word where it applies):
//   * BIT-NEUTRAL DEFAULT: both sections ship OFF and the duck at 0 -- the
//     stage is INERT, process() returns without touching a single byte
//     (the pre-R35 output is bit-identical; the r15acc hashes and the
//     whole pre-R35 matrix stay green).
//   * FEED-FORWARD: every filter (key LP2, the duck's complementary
//     one-pole pair per channel, harmonics HP2) runs on the stage's INPUT,
//     never on the stage's own output; the f0 source is read at block start
//     (previous block's tracker state); no loop anywhere.
//   * DETERMINISM: the per-sample path is pure arithmetic + std::sin --
//     sin/cos are the only transcendentals (the research record's stated
//     law). The ACTIVE stage is deterministic and reproducible
//     bit-for-bit on a given platform/libm build (same-binary reruns are
//     bit-identical -- the r35 determinism gate). Cross-platform
//     bit-identity is NOT claimed for the active stage (libm sin may
//     differ); the INERT default is bit-identical everywhere (it touches
//     nothing).
//   * COEFFICIENTS: the biquad coefficients (RBJ cookbook, Butterworth
//     Q = 1/sqrt(2)) are recomputed ONLY on prepare()/setParams() -- the
//     control path, never per sample. A crossover change swaps
//     coefficients at the block boundary (the engine's own filter-domain
//     parameter class; documented).
//   * GATE SLEW: the section gates slew linearly (kRampSeconds full-scale)
//     -- click-free opens/closes/octave switches/bypass toggles (the
//     core's transition law).
//   * BYPASS GATING: while the wrapper's bypass is engaged both gates
//     target closed and the duck targets 0; once settled the stage is a
//     byte-exact no-op (bypass = the plugin does nothing).
//   * MONO DISCIPLINE: the generated layers (sub + harmonics) are added
//     IDENTICALLY into both channels (mono-centered); the duck LP2 runs
//     per channel (a spectral operation keeps the input's image). The
//     first two channels are L/R; further channels pass untouched (the
//     width stage's law).
//   * Silence: below kEnvFloor the key-envelope silence counter runs;
//     after kEnvHoldSeconds of key silence both gates close -> after the
//     ramp the additions are EXACTLY zero and the duck exactly 0 -- the
//     output is bit-identical to the input (the R34 silence discipline).
//   * RT-safety: process() and every setter are allocation-free,
//     lock-free, single-threaded audio-thread code (gated by the
//     allocation counter).
// ---------------------------------------------------------------------------
#ifndef OCTAVOX_LOW_END_HPP
#define OCTAVOX_LOW_END_HPP

#include <cmath>
#include <cstdint>

namespace octavox {

//--------------------------------------------------------------------------
// The stage's parameter block (mirrors the 10 host parameters, R35 ids
// 39..48; the wrapper owns the mapping -- the core takes plain values).
//--------------------------------------------------------------------------
struct LowEndParams {
    bool subOn = false;        ///< Sub section enable (default OFF)
    double subLevelDb = 0.0;   ///< [-24, +12] dB vs the key-band envelope
    int subOctaves = 1;        ///< 1 | 2 (divide-by-2 / divide-by-4)
    double subRangeLoHz = 20.0;///< sub gate: f0/div >= this
    double subRangeHiHz = 60.0;///< sub gate: f0/div <= this
    bool harmOn = false;       ///< Harmonics section enable (default OFF)
    double harmLevelDb = 0.0;  ///< [-24, +12] dB (RMS-normalised bank)
    double harmShape = 0.0;    ///< [0,1]: 0 = 1/n saw-ish, 1 = equal
    double lowDuck = 0.0;      ///< [0,1]: true-low-band crossfade-down
    double crossoverHz = 100.0;///< key/duck/harm-HP crossover (Hz)
    int soloMode = 0;          ///< R38: 0 = off, 1 = solo sub, 2 = solo
                                ///< harmonics, 3 = solo layers (dry muted).
                                ///< Default 0 = bit-neutral. A soloed-out
                                ///< layer's gate targets closed; the dry
                                ///< fades with the gate-slew law. Does NOT
                                ///< enable a disabled section (solo makes
                                ///< the mix hear ONLY what is enabled).
};

//--------------------------------------------------------------------------
// LowEndStage -- the chain-end sub + bass-harmonics stage (the full
// contract in the header note above).
//--------------------------------------------------------------------------
class LowEndStage {
public:
    LowEndStage() = default;
    LowEndStage(const LowEndStage&) = delete;
    LowEndStage& operator=(const LowEndStage&) = delete;

    /// Compute all rate-dependent constants and reset every state (cold).
    /// A non-finite or non-positive rate falls back to 48000 (defensive;
    /// the wrapper always passes a prepared rate). Allocation-free.
    void prepare(double sampleRate);

    /// Back to the freshly-prepared state; the parameter/bypass TARGETS
    /// keep their values (the core's reset() contract: parameters persist).
    void reset();

    /// New parameter targets (the control path; recomputes coefficients
    /// when the crossover moved). Every field is defensively clamped;
    /// non-finite values fall back to the domain default.
    void setParams(const LowEndParams& p);

    /// Bypass gating (the wrapper's bypass parameter): while on, both
    /// gates target closed and the duck targets 0; once settled the stage
    /// is inert.
    void setBypass(bool on);

    /// Feed the tracker source, ONCE PER BLOCK, AT THE BLOCK START (pure
    /// feed-forward: the values published at the end of the previous
    /// block). `f0` = the reference engine's current pitch -- the R31
    /// id-7 law: the control layer's validated tracked value when the
    /// engine's tracking gate is on and locked, else the raw detector
    /// estimate (0 = none). `confidence` = the periodicity score in [0,1]
    /// (1 - cmndf_min; the id-11 ingredient). The stage applies the
    /// confidence gate + hold internally (block-rate, in process()).
    void setPitchSource(double f0, double confidence);

    /// Apply the stage IN PLACE to the first two channels of `ch`
    /// (planar). channels < 2: the single channel is processed as the mid
    /// (mono in = mono out; the sub stays centered trivially). Inert:
    /// exact no-op (returns without reading or writing anything -- the
    /// bit-neutral default). RT-safe: no allocation, no locks; sin() is
    /// the only transcendental on the active path.
    void process(float* const* ch, int channels, int n);

    // -- diagnostics (tests + reports only; no audio-path role) ----------
    /// True when the stage will not touch anything (both sections off).
    bool inert() const { return !params_.subOn && !params_.harmOn; }
    /// The current (slewed) sub gate value in [0,1].
    double subGate() const { return subGate_; }
    /// The current (slewed) harmonics gate value in [0,1].
    double harmGate() const { return harmGate_; }
    /// The current key-band envelope (linear amplitude).
    double envelope() const { return env_; }
    /// The sub frequency currently generating (0 = gated off / unlocked).
    double subHz() const { return subHz_; }
    /// The tracked f0 the harmonics currently generate from (0 = off).
    double harmHz() const { return harmHz_; }
    /// R38: the stabilizer's consumed f0 (the generators' actual pitch
    /// basis; equals harmHz() while the harmonics gate is open).
    double consumedHz() const { return smoothHz_; }
    /// R38: the current solo dry gain in [0,1] (1.0 = the dry path at
    /// unity -- the bit-neutral default).
    double dryGain() const { return dryGain_; }
    /// The effective duck currently applied (duck * harmGate).
    double duckEffective() const { return duckEff_; }
    /// R37: the current output-safety gain on the added layers in [0,1]
    /// (exactly 1.0 = full headroom, the transparent no-op path).
    double safetyGain() const { return safety_; }
    /// The parameter targets (post-clamp).
    const LowEndParams& params() const { return params_; }

    // -- documented constants (see the header contract) -------------------
    /// Confidence gate: the periodicity score that opens the section
    /// gates (the R23 periodicity_gate default -- the documented accept
    /// threshold of this codebase's detector law).
    static constexpr double kConfidenceGate = 0.80;
    /// Confidence hold: the layer survives confidence dips this long
    /// (the R23 hold_seconds default).
    static constexpr double kConfHoldSeconds = 0.100;
    /// Key-envelope attack (one-pole tau).
    static constexpr double kAttackSeconds = 0.005;
    /// Key-envelope release (one-pole tau; the release bound of the
    /// r35_sub_envelope_follows gate).
    static constexpr double kReleaseSeconds = 0.100;
    /// Full-scale gate slew (open/close/octave-switch dip).
    static constexpr double kRampSeconds = 0.005;
    /// Key-band amplitude below which the silence counter runs.
    static constexpr double kEnvFloor = 1.0e-7;
    /// Key silence that long closes both gates (exact-zero discipline).
    static constexpr double kEnvHoldSeconds = 0.030;
    /// R36: block-rate smoothing of the consumed f0 (Euler one-pole tau).
    /// Snaps on the re-lock edge (fresh note = fresh pitch); steadies the
    /// sustained tone against raw-estimate jitter (the audit's 35-cent
    /// warble measurement). 0 disables (not a valid domain value).
    /// R38: SUPERSEDED by the pitch stabilizer (the constant survives as
    /// the documentation of the R36 law; the stabilizer's own constants
    /// are below -- the r36_pitch_smoothing gate bounds still hold).
    static constexpr double kSmoothSeconds = 0.025;
    /// R38: the pitch stabilizer's median window (blocks). 7 = a majority
    /// decision over ~30 ms at 64-sample blocks / ~70 ms at 480-sample
    /// blocks; a flickering estimate stream cannot drag the generator.
    static constexpr int kMedN = 7;
    /// R38: the same-note band -- a median target within this RATIO of the
    /// consumed pitch tracks directly (deadband + log slew); anything
    /// beyond (an octave flip, a large jump) must PERSIST
    /// kOctConfirmSeconds before it is adopted (flicker never confirms).
    /// 1.3 = a major third (289 cents) -- vibrato and normal estimator
    /// wobble stay on the direct path; a fourth or larger (a different
    /// NOTE) takes the confirm path, so an alternating flip can never
    /// park the generator on an in-between pitch.
    static constexpr double kOctBandRatio = 1.3;
    /// R38: the persistence a beyond-band jump must show before adoption.
    static constexpr double kOctConfirmSeconds = 0.030;
    /// R38: the consistency tolerance of a jump candidate (cents).
    static constexpr double kOctTolCents = 60.0;
    /// R38: deadband -- the consumed pitch does not SLEW while the median
    /// target stays within this error (kills the residual micro-FM
    /// warble); inside the band a slow CREEP (below) still converges the
    /// static error so the generator cannot stay parked off-pitch.
    static constexpr double kDeadbandCents = 20.0;
    /// R38: the in-deadband creep rate (cents per second) -- converges a
    /// static pitch error in a few hundred ms while remaining far too
    /// slow to pass estimator jitter (the median is already smooth).
    static constexpr double kCreepCentsPerSec = 60.0;
    /// R38: the target-stability freeze -- a median target that JUMPED by
    /// more than this since the previous block freezes the same-note
    /// movement for that block (an in-band alternator jumps every block
    /// and therefore never moves the generator; a real glide's target
    /// moves smoothly and never triggers the freeze).
    static constexpr double kTargetJumpCents = 40.0;
    /// R38: same-note log-domain slew cap (cents per second; vibrato-safe).
    static constexpr double kSlewCentsPerSec = 2500.0;
    /// R38: the layer AM smoother tau (one-pole on the key envelope; only
    /// the GENERATED layers' amplitude rides the smoothed copy -- the
    /// silence gate + envelope() keep the raw follower).
    static constexpr double kAMSeconds = 0.015;
    /// Highest POSSIBLE generated harmonic (n = 2..kMaxHarmonic); the
    /// ACTIVE top is harmNMax_ = floor(kDeepCeilingHz / f0) (R41).
    static constexpr int kMaxHarmonic = 6;
    /// R41 DEEP-CEILING LAW: nothing the bank generates may land above
    /// the E3 line. E3 = 164.81 Hz in 12-TET; the constant is 165.0 so a
    /// 55 Hz root's 3rd partial (165.0 Hz = E3 + 2 cents) and E1's 4th
    /// (165.0 = E3 + 2 cents against 4 x 41.25) sit inside the law --
    /// the boundary is the user's own reported line ("E3 felett").
    static constexpr double kDeepCeilingHz = 165.0;
    /// R41: the bank HP2's infrasonic guard corner (was: the crossover --
    /// the R35 missing-fundamental placement the deep law retires).
    static constexpr double kHarmRumbleHz = 20.0;
    /// Key-history length for the Goertzel re-seed (samples; covers one
    /// period of f0 >= 11.7 Hz at 48 kHz).
    static constexpr int kKeyHistory = 4096;
    /// R37 headroom safety: the output ceiling the added layers respect
    /// (1.0 = 0 dBFS; the pass-through itself is never touched).
    static constexpr double kSafetyCeil = 1.0;
    /// R37: release tau of the min-held unity-need deficit (the smooth
    /// target's memory; instant capture, exponential release).
    static constexpr double kSafetyDecaySeconds = 0.150;
    /// Safety-gain reduction slew (full-scale, seconds).
    static constexpr double kSafetyDownSeconds = 0.010;
    /// Safety-gain recovery slew (seconds; slow = no pumping).
    static constexpr double kSafetyUpSeconds = 0.300;
    /// Layer magnitude below this = no layer (the safety idles at 1.0).
    static constexpr double kSafetyFloor = 1.0e-9;

private:
    /// RBJ Butterworth (Q = 1/sqrt(2)) biquad, transposed direct form I.
    /// Coefficients are set ONLY on the control path; tick() is pure
    /// arithmetic (deterministic).
    struct Biquad {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;
        void setLP2(double fc, double fs);
        void setHP2(double fc, double fs);
        inline double tick(double x) {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void clear() { z1 = z2 = 0.0; }
    };

    /// Recompute the filter coefficients + gains from params_/rate_.
    void updateCoefficients();
    /// The Goertzel phase estimate over the last tracked period of the
    /// key history (the re-lock re-seed; see the header note).
    double keyPhaseEstimate(double f0) const;
    /// R38: the median of the rolling estimate ring (0 = empty).
    double medianOfRing() const;
    /// R41: rebuild harmN_ over the ACTIVE partials 2..harmNMax_ (the
    /// lerp(1/n, 1, shape) recipe, RMS-normalised over the active count).
    void recomputeHarmRecipe();

    LowEndParams params_{};   ///< targets (post-clamp)
    bool bypass_ = false;     ///< bypass gate
    double rate_ = 48000.0;   ///< prepared sample rate

    // -- control-path derived constants ------------------------------------
    double subGain_ = 1.0;    ///< linear from subLevelDb
    double harmGain_ = 1.0;   ///< linear from harmLevelDb
    double harmN_[kMaxHarmonic + 1] = {};  ///< g_n for the ACTIVE n (0,1 unused)
    double attEma_ = 0.0;     ///< envelope attack one-pole gain (Euler law)
    double relEma_ = 0.0;     ///< envelope release one-pole gain (Euler law)
    double amEma_ = 0.0;      ///< R38: the layer AM-smoother one-pole gain
    double rampStep_ = 0.0;   ///< per-sample gate slew step (1/samples)
    double invRate_ = 0.0;    ///< 1/rate_ (the silence counter increment)
    int rampSamples_ = 1;     ///< kRampSeconds in samples (dip length)
    double pkDecay_ = 0.0;        ///< R37: per-sample peak-hold decay
    double safetyDownStep_ = 0.0; ///< R37: per-sample down-slew (fast)
    double safetyUpStep_ = 0.0;   ///< R37: per-sample recovery slew (slow)

    // -- filters (all fed from the stage INPUT, never the output) ----------
    Biquad keyLP_;            ///< key band: LP2 of the mid at the crossover
    Biquad harmHP_;           ///< 2nd-order HP on the harmonic bank
    // -- duck path: a phase-exact complementary one-pole pair per channel --
    double duckAlpha_ = 0.0;      ///< the one-pole coefficient at the xover
    double duckState_[2][2] = {}; ///< per channel: [LP stage A, LP stage B]

    // -- per-sample state ---------------------------------------------------
    double env_ = 0.0;        ///< key-band envelope follower
    double silenceSecs_ = 0.0;///< time since env_ was above the floor
    double subGate_ = 0.0;    ///< slewed sub gate
    double harmGate_ = 0.0;   ///< slewed harmonics gate
    double subPhase_ = 0.0;   ///< sub accumulator, wrapped [0, 2*pi)
    double theta_ = 0.0;      ///< harmonic accumulator, wrapped [0, 2*pi)
    double duckEff_ = 0.0;    ///< slewed duck target (duck * harm gate)
    int subDip_ = 0;          ///< samples left of the octave-switch dip
    int harmDip_ = 0;         ///< R41: samples left of the count-change dip
    int harmNMax_ = 0;        ///< R41: ACTIVE top partial (0 = none, else 2..kMaxHarmonic)
    int harmNMaxPending_ = -1;///< R41: count swap waiting for the gate to settle at 0
    double subHz_ = 0.0;      ///< diagnostics: generating sub frequency
    double harmHz_ = 0.0;     ///< diagnostics: tracked f0 in harm gate
    double smoothHz_ = 0.0;   ///< R38: the stabilizer's consumed f0
    double medRing_[kMedN] = {};  ///< R38: the raw-estimate median ring
    int medCount_ = 0;        ///< R38: valid entries in the ring
    int medPos_ = 0;          ///< R38: the ring's next write slot
    double octCandHz_ = 0.0;  ///< R38: the pending jump candidate
    double octAccumSec_ = 0.0;///< R38: the candidate's persistence timer
    double prevTargetHz_ = 0.0;///< R38: last block's median target (freeze)
    double envAM_ = 0.0;      ///< R38: the layers' AM-smoothed envelope
    double dryGain_ = 1.0;    ///< R38: the solo dry gain (slewed)
    double subStepHold_ = 0.0;   ///< R36 fix 5: flywheel phase step (sub)
    double harmStepHold_ = 0.0;  ///< R36 fix 5: flywheel phase step (harm)
    double needDef_ = 0.0;       ///< R37: min-held unity-need deficit [0,1]
    double safety_ = 1.0;        ///< R37: the added-layer headroom gain

    // -- block-rate source state (setPitchSource + the in-process hold) ----
    double sourceHz_ = 0.0;      ///< the tracker's f0 (0 = none)
    double sourceConf_ = 0.0;    ///< the periodicity score in [0,1]
    double confHoldSecs_ = 0.0;  ///< confidence hold countdown (the R23 law)
    bool wasTrack_ = false;      ///< gate-edge detection (the re-seed edge)
    bool reseedPending_ = false; ///< gate (re)open: re-seed at next process

    // -- key history (the Goertzel window; plain ring, no wrap arithmetic
    //    on the audio path beyond the index increment) ----------------------
    double keyHist_[kKeyHistory] = {};
    int keyPos_ = 0;
};

}  // namespace octavox

#endif  // OCTAVOX_LOW_END_HPP
