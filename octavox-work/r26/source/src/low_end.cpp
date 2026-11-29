// ---------------------------------------------------------------------------
// OCTAVOX native DSP core -- R35 low-end stage implementation (16.5.1)
// ============================================================================
// PROVENANCE: our own design (see include/octavox/low_end.hpp for the full
// contract + OCTAVOX_R35_SUB_BASS_RESEARCH.md for the decision record).
// R36 AUDIT ROUND: four fixes, each derived + measured in
// OCTAVOX_R36_AUDIT.md and pinned by an r36_* regression gate (the header
// note summarises them).
// ---------------------------------------------------------------------------

#include "octavox/low_end.hpp"

#include <algorithm>

namespace octavox {

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;
/// Butterworth Q = 1/sqrt(2) (the maximally-flat 2nd-order choice).
constexpr double kButterQ = 0.70710678118654752440;

/// The host-parameter domain bounds the wrapper exposes (defensive clamps
/// here are WIDER: the core is also driven directly by the test suites).
constexpr double kSubLevelMin = -24.0, kSubLevelMax = 12.0;
constexpr double kHarmLevelMin = -24.0, kHarmLevelMax = 12.0;

inline double clampFinite(double v, double lo, double hi, double fallback) {
    if (!std::isfinite(v)) return fallback;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline double dbToLin(double db) { return std::pow(10.0, db / 20.0); }

}  // namespace

//==========================================================================
// Biquad (RBJ cookbook, Butterworth Q; coefficients on the control path
// only -- tick() is pure arithmetic)
//==========================================================================

void LowEndStage::Biquad::setLP2(double fc, double fs) {
    if (!(fc > 0.0) || !(fs > 0.0)) fc = 100.0;
    if (fc > 0.45 * fs) fc = 0.45 * fs;
    const double w0 = kTwoPi * fc / fs;
    const double cs = std::cos(w0), sn = std::sin(w0);
    const double alpha = sn * kButterQ;
    const double a0 = 1.0 + alpha;
    const double k = (1.0 - cs) / a0;
    b0 = 0.5 * k;
    b1 = k;
    b2 = 0.5 * k;
    a1 = -2.0 * cs / a0;
    a2 = (1.0 - alpha) / a0;
}

void LowEndStage::Biquad::setHP2(double fc, double fs) {
    if (!(fc > 0.0) || !(fs > 0.0)) fc = 100.0;
    if (fc > 0.45 * fs) fc = 0.45 * fs;
    const double w0 = kTwoPi * fc / fs;
    const double cs = std::cos(w0), sn = std::sin(w0);
    const double alpha = sn * kButterQ;
    const double a0 = 1.0 + alpha;
    const double k = (1.0 + cs) / a0;
    b0 = 0.5 * k;
    b1 = -k;
    b2 = 0.5 * k;
    a1 = -2.0 * cs / a0;
    a2 = (1.0 - alpha) / a0;
}

//==========================================================================
// Lifecycle
//==========================================================================

void LowEndStage::prepare(double sampleRate) {
    rate_ = (std::isfinite(sampleRate) && sampleRate > 0.0) ? sampleRate
                                                            : 48000.0;
    invRate_ = 1.0 / rate_;
    // The R34 Euler-pole law: ema gain = 1/(tau*fs) (no transcendental).
    attEma_ = 1.0 / (kAttackSeconds * rate_);
    relEma_ = 1.0 / (kReleaseSeconds * rate_);
    if (attEma_ > 1.0) attEma_ = 1.0;
    if (relEma_ > 1.0) relEma_ = 1.0;
    if (attEma_ <= 0.0) attEma_ = 1.0;
    if (relEma_ <= 0.0) relEma_ = 1.0;
    rampStep_ = 1.0 / (kRampSeconds * rate_);
    rampSamples_ = static_cast<int>(kRampSeconds * rate_ + 0.5);
    if (rampSamples_ < 1) rampSamples_ = 1;
    // R37: the headroom-safety constants (control path; exp is fine here --
    // the same law as duckAlpha_). The per-sample path stays pure
    // arithmetic + comparisons.
    pkDecay_ = std::exp(-1.0 / (kSafetyDecaySeconds * rate_));
    safetyDownStep_ = 1.0 / (kSafetyDownSeconds * rate_);
    safetyUpStep_ = 1.0 / (kSafetyUpSeconds * rate_);
    if (safetyDownStep_ > 1.0) safetyDownStep_ = 1.0;
    if (safetyUpStep_ > 1.0) safetyUpStep_ = 1.0;
    updateCoefficients();
    reset();
}

void LowEndStage::reset() {
    // States only -- the coefficients/gains are control-path data and the
    // parameter/bypass TARGETS persist (the core's reset() contract).
    keyLP_.clear();
    harmHP_.clear();
    duckAlpha_ = 0.0;
    duckState_[0][0] = duckState_[0][1] = 0.0;
    duckState_[1][0] = duckState_[1][1] = 0.0;
    updateCoefficients();
    env_ = 0.0;
    silenceSecs_ = 1.0;  // cold: the silence counter starts "already silent"
    subGate_ = 0.0;
    harmGate_ = 0.0;
    subPhase_ = 0.0;
    theta_ = 0.0;
    duckEff_ = 0.0;
    subDip_ = 0;
    subHz_ = 0.0;
    harmHz_ = 0.0;
    smoothHz_ = 0.0;
    subStepHold_ = 0.0;
    harmStepHold_ = 0.0;
    needDef_ = 0.0;
    safety_ = 1.0;  // R37: transparent until the sum would exceed the ceil
    sourceHz_ = 0.0;
    sourceConf_ = 0.0;
    confHoldSecs_ = 0.0;
    wasTrack_ = false;
    reseedPending_ = false;
    for (int i = 0; i < kKeyHistory; ++i) keyHist_[i] = 0.0;
    keyPos_ = 0;
}

//==========================================================================
// Control path
//==========================================================================

void LowEndStage::updateCoefficients() {
    const double fc = clampFinite(params_.crossoverHz, 10.0, 1000.0, 100.0);
    keyLP_.setLP2(fc, rate_);
    harmHP_.setHP2(fc, rate_);
    // The duck path's one-pole coefficient (the exact discrete form;
    // computed on the control path only).
    duckAlpha_ = 1.0 - std::exp(-kTwoPi * fc / rate_);
    if (!(duckAlpha_ > 0.0)) duckAlpha_ = 0.0;
    if (duckAlpha_ > 1.0) duckAlpha_ = 1.0;
}

void LowEndStage::setParams(const LowEndParams& p) {
    LowEndParams q = p;
    q.subLevelDb = clampFinite(p.subLevelDb, kSubLevelMin, kSubLevelMax, 0.0);
    q.subOctaves = (p.subOctaves == 2) ? 2 : 1;
    q.subRangeLoHz = clampFinite(p.subRangeLoHz, 1.0, 500.0, 20.0);
    q.subRangeHiHz = clampFinite(p.subRangeHiHz, 1.0, 1000.0, 60.0);
    if (q.subRangeHiHz < q.subRangeLoHz) std::swap(q.subRangeHiHz, q.subRangeLoHz);
    q.harmLevelDb = clampFinite(p.harmLevelDb, kHarmLevelMin, kHarmLevelMax, 0.0);
    q.harmShape = clampFinite(p.harmShape, 0.0, 1.0, 0.0);
    q.lowDuck = clampFinite(p.lowDuck, 0.0, 1.0, 0.0);
    q.crossoverHz = clampFinite(p.crossoverHz, 10.0, 1000.0, 100.0);

    // An octave switch (1 <-> 2) mid-generation: close the sub gate for
    // two ramp times and re-open it -- a ~10 ms level dip hides the
    // frequency change. The sub's own phase accumulator keeps RUNNING
    // (at the new rate) through the dip: re-zeroing it here would step
    // the still-open generator by a full sample (the click the R35 test
    // caught -- max_step 0.27 vs the 0.007 steady slope); a free-running,
    // wrapped accumulator is continuous across the switch by
    // construction.
    if (q.subOctaves != params_.subOctaves) {
        subDip_ = 2 * rampSamples_;
    }

    const bool xoverMoved = (q.crossoverHz != params_.crossoverHz);
    params_ = q;
    if (xoverMoved) updateCoefficients();

    // Gains (control path; pow is fine here).
    subGain_ = dbToLin(params_.subLevelDb);
    harmGain_ = dbToLin(params_.harmLevelDb);
    // The harmonic recipe: g_n = lerp(1/n, 1, shape), RMS-normalised so the
    // level parameter means "bank RMS vs the key-band envelope".
    {
        double acc = 0.0;
        double g[kMaxHarmonic + 1] = {};
        for (int n = 2; n <= kMaxHarmonic; ++n) {
            const double base = (1.0 - params_.harmShape) / n + params_.harmShape;
            g[n] = base;
            acc += base * base;
        }
        const double nrm = (acc > 0.0) ? 1.0 / std::sqrt(acc) : 0.0;
        for (int n = 2; n <= kMaxHarmonic; ++n) harmN_[n] = g[n] * nrm;
        harmN_[0] = harmN_[1] = 0.0;
    }
}

void LowEndStage::setBypass(bool on) {
    bypass_ = on;
}

void LowEndStage::setPitchSource(double f0, double confidence) {
    // The R31 id-7/id-11 source laws (see the header note): f0 = the
    // validated tracked value when the engine's tracking gate is on and
    // locked, else the raw detector estimate; confidence = the periodicity
    // score. The gate + hold are applied at block rate inside process().
    if (!std::isfinite(f0) || f0 < 0.0) f0 = 0.0;
    if (!std::isfinite(confidence)) confidence = 0.0;
    if (confidence < 0.0) confidence = 0.0;
    if (confidence > 1.0) confidence = 1.0;
    sourceHz_ = f0;
    sourceConf_ = confidence;
}

//==========================================================================
// The Goertzel phase re-seed (see the header note for the derivation:
// C = sum key[j] * e^{-i*w*j} over the last tracked period => Re(C) ~
// (P/2) sin(Phi), Im(C) ~ (P/2) cos(Phi) => Phi = atan2(Re, Im))
//==========================================================================

double LowEndStage::keyPhaseEstimate(double f0) const {
    if (!(f0 > 0.0) || !(rate_ > 0.0)) return 0.0;
    int period = static_cast<int>(rate_ / f0 + 0.5);
    if (period < 2) period = 2;
    if (period > kKeyHistory) period = kKeyHistory;
    const double w = kTwoPi * f0 / rate_;
    // Iterate the complex rotation w^j by the angle-addition recurrence
    // (pure arithmetic; the seed is exact at j = 0).
    // R36 AUDIT FIX 1: the recurrence must rotate FORWARD --
    // (cos(wj), sin(wj)) -> (cos(w(j+1)), sin(w(j+1))). The previous form
    // (cs*dcs + sn*dsn / sn*dcs - cs*dsn) rotates BACKWARD, computing
    // e^{-iwj}; with the kernel then taken as cos(wj) - i*sin(wj) the
    // effective correlation ran at e^{+iwj} and atan2(re, im) returned
    // Pi - Phi (a REFLECTED phase) instead of Phi -- numerically pinned
    // (10/12 probe phases off by up to 180 deg; end-to-end: a +15 deg
    // onset-phase shift moved the generated 2nd harmonic by -30 deg).
    double cs = 1.0, sn = 0.0;               // e^{-i*w*j} = cs - i*sn
    const double dcs = std::cos(w), dsn = std::sin(w);
    double re = 0.0, im = 0.0;
    int idx = keyPos_;  // keyPos_ is the NEXT write slot = the newest sample
    for (int j = 0; j < period; ++j) {
        // newest is keyHist_[(keyPos_-1+H)%H]; step backwards with age j.
        if (idx == 0) idx = kKeyHistory;
        --idx;
        const double s = keyHist_[idx];
        re += s * cs;
        im += -s * sn;
        const double ncs = cs * dcs - sn * dsn;
        const double nsn = sn * dcs + cs * dsn;
        cs = ncs;
        sn = nsn;
    }
    // With the raw-mid history (R36 fix 3) and s[j] = P*sin(Phi - w*j):
    // C = sum s*e^{-iwj} = (P*N/2)(sin Phi + i cos Phi) => Phi = atan2(re, im).
    return std::atan2(re, im);
}

//==========================================================================
// process()
//==========================================================================

void LowEndStage::process(float* const* ch, int channels, int n) {
    if (inert() || n <= 0 || channels < 1 || ch == nullptr || ch[0] == nullptr)
        return;
    // Settled bypass: byte-exact no-op (the R34 width-stage discipline).
    if (bypass_ && subGate_ == 0.0 && harmGate_ == 0.0 && duckEff_ == 0.0)
        return;

    // ---- block-rate gate targets (block-boundary semantics) --------------
    // The confidence gate + hold (the R23 laws): the periodicity score must
    // be >= kConfidenceGate to (re)arm; once armed, the layer survives
    // dips for kConfHoldSeconds. A gate (re)open schedules the Goertzel
    // re-seed (a new note onset re-phases the harmonic bank).
    const bool confOk = sourceConf_ >= kConfidenceGate;
    if (confOk)
        confHoldSecs_ = kConfHoldSeconds;
    else {
        confHoldSecs_ -= static_cast<double>(n) * invRate_;
        if (confHoldSecs_ < 0.0) confHoldSecs_ = 0.0;
    }
    const bool track = sourceHz_ > 0.0 && confHoldSecs_ > 0.0 &&
                       silenceSecs_ < kEnvHoldSeconds;
    // R36 AUDIT FIX 4: the consumed f0 is the block-rate one-pole of the
    // raw id-7 estimate (Euler law, kSmoothSeconds), SNAPPED on the re-lock
    // edge -- a fresh note starts at its own pitch (no cross-note glide),
    // and the sustained tone is steadied against detector jitter (the
    // audit measured a 35-cent peak-to-peak sub warble under a +-2.5 Hz
    // random-walk source with the raw passthrough).
    if (track) {
        if (!wasTrack_) {
            smoothHz_ = sourceHz_;  // snap (fresh note = fresh pitch)
        } else if (kSmoothSeconds > 0.0) {
            double a = static_cast<double>(n) * invRate_ / kSmoothSeconds;
            if (a > 1.0) a = 1.0;
            smoothHz_ += a * (sourceHz_ - smoothHz_);
        } else {
            smoothHz_ = sourceHz_;
        }
    }
    if (track && !wasTrack_) reseedPending_ = true;
    wasTrack_ = track;
    const double f0 = track ? smoothHz_ : 0.0;
    // The sub divisor: 1 octave down = f0/2, 2 octaves down = f0/4
    // (2^octaves; the parameter counts OCTAVES, the phase advance divides).
    const int div = (params_.subOctaves == 2) ? 4 : 2;
    const double subF = (track && f0 > 0.0) ? f0 / div : 0.0;
    const bool subRange =
        subF >= params_.subRangeLoHz && subF <= params_.subRangeHiHz;
    const bool subOpen =
        params_.subOn && !bypass_ && track && subRange && subDip_ == 0;
    const bool harmRange = track && f0 > 0.0 && f0 <= params_.crossoverHz;
    const bool harmOpen = params_.harmOn && !bypass_ && harmRange;

    subHz_ = subOpen ? subF : 0.0;
    harmHz_ = harmOpen ? f0 : 0.0;

    // Phase steps for THIS block (block-constant, feed-forward).
    const double subStep = (subF > 0.0) ? kTwoPi * subF / rate_ : 0.0;
    const double harmStep = (track && f0 > 0.0) ? kTwoPi * f0 / rate_ : 0.0;
    // R36 AUDIT FIX 5 (THE POP): the generators must NEVER stall. The
    // output used to live inside `if (subRun && subStep > 0)` -- when the
    // tracker lost confidence (the hold expiring) subStep/harmStep went to
    // 0 and BOTH LAYERS VANISHED IN ONE SAMPLE, bypassing the gate ramp
    // entirely (a measured 0.105 output step vs the 0.0054 input slew --
    // a hard pop on every confidence dip: note changes, transients,
    // vibrato -- exactly what the user heard). The flywheel: the
    // oscillators keep advancing at the LAST tracked frequency while the
    // gates slew closed; the gate (never the phase advance) owns the
    // amplitude. A pitch change during the dip is corrected by the
    // re-seed at the re-lock edge.
    if (subStep > 0.0) subStepHold_ = subStep;
    if (harmStep > 0.0) harmStepHold_ = harmStep;
    const double subStepRun = (subStep > 0.0) ? subStep : subStepHold_;
    const double harmStepRun = (harmStep > 0.0) ? harmStep : harmStepHold_;

    const bool subRun = params_.subOn && !bypass_;
    const bool harmRun = params_.harmOn && !bypass_;
    const double duckTarget = params_.lowDuck;
    // R36 AUDIT FIX 2: the re-seed defers until both gates have settled at
    // exactly 0. A confidence dip of ~100--105 ms expires the hold with the
    // gates mid-slew; consuming the re-seed then hard-reset subPhase_ and
    // jumped theta_ (a measured 19.6x output sample-step -- the click). If
    // the gates never settle (the dip ended before closing), the pending
    // flag simply survives and the frequency-lock continues -- correct.
    bool doReseed = reseedPending_;
    if (doReseed && (subGate_ > 0.0 || harmGate_ > 0.0)) {
        doReseed = false;  // keep reseedPending_: retry at the next block
    } else {
        reseedPending_ = false;
    }

    const int nch = (channels >= 2 && ch[1] != nullptr) ? 2 : 1;
    const double subTarget = subOpen ? 1.0 : 0.0;
    const double harmTarget = harmOpen ? 1.0 : 0.0;

    for (int i = 0; i < n; ++i) {
        const double x0 = ch[0][i];
        const double x1 = (nch > 1) ? ch[1][i] : x0;
        const double mid = (nch > 1) ? 0.5 * (x0 + x1) : x0;

        // Key band (feed-forward from the STAGE INPUT, never the output).
        const double key = keyLP_.tick(mid);
        // R36 AUDIT FIX 3: the Goertzel history stores the RAW mid, not the
        // LP2-filtered key -- the one-period correlation at f0 is itself the
        // band selector (harmonics cancel over an integer period window),
        // and the seed then carries the RAW fundamental phase instead of
        // the key filter's rotation (about -60 deg at 70 Hz vs a 100 Hz
        // crossover). keyHist_ feeds nothing else (the envelope uses `key`).
        keyHist_[keyPos_] = mid;
        keyPos_ = (keyPos_ + 1 == kKeyHistory) ? 0 : keyPos_ + 1;

        // The re-lock re-seed happens HERE (the history now includes this
        // sample, so the estimate is the phase AT this sample). The bank
        // generates at theta+step, so seed one step back for exactness.
        if (doReseed) {
            doReseed = false;
            if (f0 > 0.0) {
                theta_ = keyPhaseEstimate(f0) - harmStepRun;
                if (theta_ < 0.0) theta_ += kTwoPi;
            }
            subPhase_ = 0.0;  // the sub has nothing to beat against (2.5)
        }

        // Key-envelope follower (attack/release one-pole, Euler law).
        const double a = std::fabs(key);
        if (a > env_) env_ += attEma_ * (a - env_);
        else env_ += relEma_ * (a - env_);
        if (env_ < kEnvFloor) {
            silenceSecs_ += invRate_;
            if (silenceSecs_ > 1.0) silenceSecs_ = 1.0;  // bounded
        } else {
            silenceSecs_ = 0.0;
        }

        // Gate slews (linear, click-free; the core's transition law).
        if (subGate_ < subTarget)
            subGate_ = std::min(subTarget, subGate_ + rampStep_);
        else if (subGate_ > subTarget)
            subGate_ = std::max(subTarget, subGate_ - rampStep_);
        if (harmGate_ < harmTarget)
            harmGate_ = std::min(harmTarget, harmGate_ + rampStep_);
        else if (harmGate_ > harmTarget)
            harmGate_ = std::max(harmTarget, harmGate_ - rampStep_);
        if (subDip_ > 0) --subDip_;

        // ---- generated layers (mono-centered: identical into L and R) ----
        double add = 0.0;

        if (subRun && subStepRun > 0.0) {
            subPhase_ += subStepRun;
            if (subPhase_ >= kTwoPi) subPhase_ -= kTwoPi;
            if (subGate_ > 0.0)
                add += subGain_ * env_ * subGate_ * std::sin(subPhase_);
        }

        if (harmRun && harmStepRun > 0.0) {
            theta_ += harmStepRun;
            if (theta_ >= kTwoPi) theta_ -= kTwoPi;
            double bank = 0.0;
            if (harmGate_ > 0.0) {
                for (int k = 2; k <= kMaxHarmonic; ++k)
                    bank += harmN_[k] * std::sin(k * theta_);
            }
            bank = harmHP_.tick(bank);  // state decays naturally when gated
            add += harmGain_ * env_ * harmGate_ * bank;
        }

        // ---- low duck (per channel, PRE-addition, rides the harm gate) ----
        // A PHASE-EXACT complementary one-pole pair: LP1 + HP1 == x
        // sample-exactly, so the crossfade (1-dg)*y + dg*HP1(y) cancels
        // the band WITHOUT the phase rotation a naive 2nd-order
        // subtraction would suffer (see the header note for the measured
        // failure of the biquad form).
        duckEff_ = duckTarget * harmGate_;
        double dry0 = x0, dry1 = x1;
        if (harmRun) {
            double& la = duckState_[0][0];
            double& lb = duckState_[0][1];
            la += duckAlpha_ * (x0 - la);
            const double y1 = x0 - duckEff_ * la;
            lb += duckAlpha_ * (y1 - lb);
            dry0 = y1 - duckEff_ * lb;
            if (nch > 1) {
                double& ra = duckState_[1][0];
                double& rb = duckState_[1][1];
                ra += duckAlpha_ * (x1 - ra);
                const double z1 = x1 - duckEff_ * ra;
                rb += duckAlpha_ * (z1 - rb);
                dry1 = z1 - duckEff_ * rb;
            }
        }

        // ---- R37 output headroom safety (the audit's F7b, promoted to a
        // fix): the ADDED layers carry a hybrid auto-headroom gain so the
        // stage never pushes the sum past kSafetyCeil (0 dBFS). The law,
        // all feed-forward (dry + the PRE-GAIN layer; the output is never
        // read back):
        //   (1) the instantaneous UNITY-NEED: would THIS sample clip if
        //       the layer ran at full gain? need = (ceil-|dry|)/|add|;
        //   (2) the smooth target: a MIN-HOLD of the unity-need deficit
        //       (instant capture, kSafetyDecaySeconds exponential release)
        //       -- anticipates the sustained overload with zero per-sample
        //       wiggle; it NEVER engages on material whose actual sum
        //       respects the ceiling (non-coincident peaks are free);
        //   (3) the smooth gain safety_ slews toward the target (down
        //       kSafetyDownSeconds, up kSafetyUpSeconds -- no pumping);
        //   (4) a sample-exact residual clamp for the transients the
        //       down-slew cannot yet cover (engages ONLY on samples that
        //       would actually exceed; s <= safety_ by construction).
        // At safety_ == 1.0 with a clip-free sum the multiply is SKIPPED
        // entirely -- the render is bit-identical to 16.5.1 (pinned by
        // r37_safety_transparent + the cross-version probe). The DRY path
        // is NEVER touched; only `add` is scaled.
        {
            const double dm = (nch > 1)
                ? std::max(std::fabs(dry0), std::fabs(dry1))
                : std::fabs(dry0);
            const double am = std::fabs(add);
            // (1) the instantaneous unity-need.
            double needInst = 1.0;
            if (am > kSafetyFloor && dm + am > kSafetyCeil)
                needInst = std::max(0.0, kSafetyCeil - dm) / am;
            // (2) the min-held deficit (the smooth target's memory).
            const double dInst = 1.0 - needInst;
            if (dInst > needDef_) needDef_ = dInst;
            else needDef_ *= pkDecay_;
            const double gt = 1.0 - needDef_;
            // (3) slew the smooth gain toward the target.
            if (gt < safety_) {
                safety_ -= safetyDownStep_;
                if (safety_ < gt) safety_ = gt;
            } else {
                safety_ += safetyUpStep_;
                if (safety_ > gt) safety_ = gt;
                if (safety_ > 1.0) safety_ = 1.0;
            }
            // (4) the sample-exact residual clamp (transients only).
            double s = safety_;
            if (am > kSafetyFloor && dm + am * s > kSafetyCeil) {
                const double need = std::max(0.0, kSafetyCeil - dm) / am;
                if (need < s) s = need;
            }
            if (s < 1.0) add *= s;
        }

        ch[0][i] = static_cast<float>(dry0 + add);
        if (nch > 1) ch[1][i] = static_cast<float>(dry1 + add);
    }
}

}  // namespace octavox
