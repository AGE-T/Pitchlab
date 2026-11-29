// ---------------------------------------------------------------------------
// OCTAVOX R38 -- the harmonics-layer real-material flicker probe.
// ============================================================================
// PURPOSE (the audit's measuring instrument, BEFORE/AFTER the R38 fix):
// the user-reported symptom: "the harmonics generator produces a strange
// mid-range noise" on real material. This probe makes the symptom
// MEASURABLE end to end:
//
//   LEG 1 (capture): run the REAL engine detector (default Config:
//   Decimated, f0_min 60, interval 64) on three real-material-class
//   signals and record the per-block (estimate, confidence) sequence --
//   exactly the R31 id-7/id-11 stream the LowEndStage consumes.
//
//   LEG 2 (replay): feed the recorded sequence + the same signal into the
//   LowEndStage (harmonics ON, sub OFF, duck 0 -> the layer is EXACTLY
//   out - in) and measure the layer:
//     * layer_rms                    -- how much is generated at all
//     * tonality (median over 50 ms windows): the strongest Goertzel
//       line's amplitude vs the window's RMS*sqrt(2) (1.0 = a pure
//       tone; ~0 = noise)
//     * peak_wander_hz (stddev of the per-window strongest line) -- a
//       clean layer sits on stable lines; a flicker-driven layer wanders
//       (FM smear = the "strange mid-range noise")
//
//   LEG 3 (controlled): a synthetic ALTERNATING OCTAVE FLIP source
//   (70/140 Hz every block, conf 0.95) -- the controlled replica of the
//   detector's octave instability, isolating the consumption law.
//
//   LEG 4 (AM): a steady 82.41 Hz sine -- the generated layer's envelope
//   ripple at 2*f0 (the R36 audit's F6 observation, measured before and
//   after the R38 envelope fix).
//
// Usage: r38_flicker_probe            -> human-readable report
// The metrics lines are prefixed "M " for machine parsing.
// ---------------------------------------------------------------------------
#include "octavox/dsp.hpp"
#include "octavox/low_end.hpp"
#ifdef R38_PROBE_LEGACY
// The BEFORE reference: the shipped 16.5.1 stage (the R37 cross-version
// probe's pinned copy) lives in its own namespace; the replay below
// instantiates IT, so the before/after numbers share the exact probe
// metrics, engine and signals.
#include "low_end_1651.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int SR = 48000;
constexpr int kBlk = 64;  // the engine's detection_interval default

// -- deterministic LCG noise (reproducible) --------------------------------
struct Rng {
    unsigned s;
    explicit Rng(unsigned seed) : s(seed) {}
    double next() {  // uniform [-1, 1)
        s = s * 1664525u + 1013904223u;
        return ((double)((s >> 8) & 0xFFFF) / 32768.0) - 1.0;
    }
};

// -- one Goertzel magnitude: (2/N)|sum x e^{-i2pifj/fs}| --------------------
double goertzelMag(const float* x, int n, double f, double fs) {
    const double w = 2.0 * kPi * f / fs;
    const double cw = 2.0 * std::cos(w);
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    for (int j = 0; j < n; ++j) {
        s0 = x[j] + cw * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s1 - s2 * std::cos(w);
    const double im = -s2 * std::sin(w);
    return 2.0 * std::sqrt(re * re + im * im) / (double)n;
}

// -- the three real-material-class signals ---------------------------------
std::vector<float> makeSignal(int which, int n) {
    std::vector<float> x(n, 0.0f);
    Rng rng(20240501u + which);
    for (int i = 0; i < n; ++i) {
        const double t = (double)i / SR;
        double v = 0.0;
        if (which == 0) {
            // S1: sub-floor bass -- 45 Hz saw (below the 60 Hz detector floor)
            const double ph = std::fmod(45.0 * t, 1.0);
            v = 0.40 * (2.0 * ph - 1.0);
        } else if (which == 1) {
            // S2: bass polyphony -- 55 Hz + 82.41 Hz (a fifth apart)
            v = 0.30 * std::sin(2.0 * kPi * 55.0 * t) +
                0.30 * std::sin(2.0 * kPi * 82.41 * t);
        } else {
            // S3: the mix -- 45 Hz saw + kick thumps (55 Hz, decaying,
            // 2 Hz repetition) + noise floor at -40 dB
            const double ph = std::fmod(45.0 * t, 1.0);
            const double kb = std::fmod(t, 0.5);
            const double kick =
                (kb < 0.25) ? std::sin(2.0 * kPi * 55.0 * kb) *
                                  std::exp(-kb / 0.060) : 0.0;
            v = 0.35 * (2.0 * ph - 1.0) + 0.35 * kick + 0.010 * rng.next();
        }
        x[i] = (float)v;
    }
    return x;
}

struct Estimate {
    double hz;
    double conf;
};

// -- LEG 1: run the real engine detector, record the id-7/id-11 stream ----
std::vector<Estimate> captureEstimates(const std::vector<float>& x) {
    octavox::MultichannelShifter m;
    octavox::Config cfg;  // defaults: Decimated, f0_min 60, interval 64
    if (!m.prepare(cfg, 1)) {
        std::fprintf(stderr, "engine prepare failed\n");
        std::exit(1);
    }
    std::vector<float> out(x.size(), 0.0f);
    std::vector<Estimate> seq;
    seq.reserve(x.size() / kBlk);
    for (int i = 0; i < (int)x.size(); i += kBlk) {
        const float* in[1] = {x.data() + i};
        float* o[1] = {out.data() + i};
        m.process(in, o, 1, kBlk);
        Estimate e;
        e.hz = m.lastEstimateHz();
        e.conf = 1.0 - m.lastEstimateCmndfMin();
        seq.push_back(e);
    }
    return seq;
}

// -- LEG 2/3: replay a sequence into the stage; return the LAYER + the
// consumed-pitch trajectory (one sample per block) -------------------------
struct ReplayResult {
    std::vector<float> layer;
    std::vector<double> consumedHz;  // st.consumedHz() after each block
};
ReplayResult replayLayer(const std::vector<float>& x,
                          const std::vector<Estimate>& seq,
                          double harmLevelDb, double shape) {
    std::vector<float> buf = x;
#ifdef R38_PROBE_LEGACY
    using Stage = octavox_v1651::LowEndStage;
    using Params = octavox_v1651::LowEndParams;
#else
    using Stage = octavox::LowEndStage;
    using Params = octavox::LowEndParams;
#endif
    Stage st;
    st.prepare(SR);
    Params p;
    p.harmOn = true;
    p.harmLevelDb = harmLevelDb;
    p.harmShape = shape;
    p.lowDuck = 0.0;
    st.setParams(p);
    ReplayResult r;
    r.consumedHz.reserve(x.size() / kBlk);
    const int nBlocks = (int)x.size() / kBlk;
    for (int b = 0; b < nBlocks; ++b) {
        const int i = b * kBlk;
        const Estimate& e = seq[(size_t)b % seq.size()];
        st.setPitchSource(e.hz, e.conf);
        float* ch[1] = {buf.data() + i};
        st.process(ch, 1, kBlk);
#ifndef R38_PROBE_LEGACY
        r.consumedHz.push_back(st.consumedHz());
#else
        // the 16.5.1 reference stage has no consumedHz() -- the before-run
        // reports the layer metrics only (harmHz() is gated; the honest
        // before-consumed trajectory is not available).
#endif
    }
    r.layer.resize(x.size(), 0.0f);
    for (int i = 0; i < (int)x.size(); ++i) r.layer[i] = buf[i] - x[i];
    return r;
}

// -- the layer metrics over a window ---------------------------------------
// THE COMB METRIC (the honest "is the layer a harmonic stack or a smear"):
// for each 50 ms window, find the fundamental f0 in [30,150] Hz whose
// 5-line harmonic comb (n = 2..6) captures the most Goertzel power; the
// fraction = comb power / window power. A clean bank ~ 0.9+; a flicker
// smear much less. combF0StdHz = the stddev of the best comb f0 across
// windows = the layer's pitch stability.
struct LayerMetrics {
    double rms;
    double combFraction;   // median over 50 ms windows
    double combF0StdHz;    // stddev of the per-window best comb f0
    double consumedStdHz;  // stddev of the stage's consumed f0 (blocks)
    double consumedMinHz;
    double consumedMaxHz;
};

LayerMetrics measureLayer(const std::vector<float>& layer,
                          const std::vector<double>& consumed, int from,
                          int to) {
    LayerMetrics m{0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    double acc = 0.0;
    for (int i = from; i < to; ++i) acc += (double)layer[i] * layer[i];
    m.rms = std::sqrt(acc / (double)(to - from));
    // the consumed-pitch trajectory stats (blocks fully inside [from,to))
    {
        std::vector<double> v;
        const int b0 = from / kBlk, b1 = to / kBlk;
        for (int b = b0; b < b1 && b < (int)consumed.size(); ++b)
            if (consumed[(size_t)b] > 0.0) v.push_back(consumed[(size_t)b]);
        if (!v.empty()) {
            double mean = 0.0;
            for (double h : v) mean += h;
            mean /= (double)v.size();
            double var = 0.0;
            m.consumedMinHz = m.consumedMaxHz = v[0];
            for (double h : v) {
                var += (h - mean) * (h - mean);
                m.consumedMinHz = std::min(m.consumedMinHz, h);
                m.consumedMaxHz = std::max(m.consumedMaxHz, h);
            }
            m.consumedStdHz = std::sqrt(var / (double)v.size());
        }
    }
    const int kWin = 2400;  // 50 ms
    std::vector<double> fracs;
    std::vector<double> f0s;
    for (int s = from; s + kWin <= to; s += kWin) {
        double wp = 0.0;
        for (int j = 0; j < kWin; ++j)
            wp += (double)layer[s + j] * layer[s + j];
        wp /= (double)kWin;
        if (wp < 1.0e-8) continue;  // silent window
        double bestComb = 0.0, bestF0 = 0.0;
        for (double f = 30.0; f <= 150.0; f += 0.5) {
            double comb = 0.0;
            for (int n = 2; n <= 6; ++n) {
                const double a =
                    goertzelMag(layer.data() + s, kWin, n * f, SR);
                comb += 0.5 * a * a;
            }
            if (comb > bestComb) { bestComb = comb; bestF0 = f; }
        }
        fracs.push_back(bestComb / wp);
        f0s.push_back(bestF0);
    }
    if (!fracs.empty()) {
        std::sort(fracs.begin(), fracs.end());
        m.combFraction = fracs[fracs.size() / 2];
        double mean = 0.0;
        for (double f : f0s) mean += f;
        mean /= (double)f0s.size();
        double var = 0.0;
        for (double f : f0s) var += (f - mean) * (f - mean);
        m.combF0StdHz = std::sqrt(var / (double)f0s.size());
    }
    return m;
}

// -- LEG 4: the AM leakage of the layer on a steady tone -----------------
// The bank generates NO fundamental (n starts at 2), so any energy AT f0
// in the layer is AM cross-talk: (1+m*cos(2wt))*sin(n*wt) leaks m/2 into
// (n-2)*wt -- for n=3 that is exactly f0. am_leak_dB = 20*log10(A(f0)/A(2f0)).
double amLeakDb(const std::vector<float>& layer, double f0, int from, int to) {
    const double aF0 = goertzelMag(layer.data() + from, to - from, f0, SR);
    const double aF2 = goertzelMag(layer.data() + from, to - from,
                                    2.0 * f0, SR);
    return (aF0 > 1e-12 && aF2 > 1e-12) ? 20.0 * std::log10(aF0 / aF2)
                                         : -999.0;
}

void reportSequence(const char* name, const std::vector<Estimate>& seq) {
    int nonzero = 0, confHigh = 0;
    std::vector<double> vals;
    double maxJumpCents = 0.0;
    double prev = 0.0;
    int stableRun = 1, bestRun = 1;
    for (const Estimate& e : seq) {
        if (e.hz > 0.0) { ++nonzero; vals.push_back(e.hz); }
        if (e.conf >= 0.80) ++confHigh;
        if (e.hz > 0.0 && prev > 0.0) {
            const double cents = 1200.0 * std::log2(e.hz / prev);
            if (std::fabs(cents) > std::fabs(maxJumpCents))
                maxJumpCents = cents;
            if (std::fabs(cents) < 10.0) { ++stableRun; bestRun = std::max(bestRun, stableRun); }
            else stableRun = 1;
        }
        if (e.hz > 0.0) prev = e.hz;
    }
    std::vector<double> sorted(vals);
    std::sort(sorted.begin(), sorted.end());
    const double p5 = sorted.empty() ? 0.0 : sorted[(size_t)(0.05 * sorted.size())];
    const double p50 = sorted.empty() ? 0.0 : sorted[sorted.size() / 2];
    const double p95 = sorted.empty() ? 0.0 : sorted[(size_t)(0.95 * sorted.size())];
    std::printf("  seq[%s]: blocks=%zu nonzero=%.1f%% conf>=0.80=%.1f%% "
                "p5/p50/p95 = %.1f / %.1f / %.1f Hz  maxJump=%+.0f cents  "
                "bestStableRun=%d blocks\n",
                name, seq.size(), 100.0 * nonzero / (double)seq.size(),
                100.0 * confHigh / (double)seq.size(), p5, p50, p95,
                maxJumpCents, bestRun);
}

}  // namespace

int main() {
    std::printf("OCTAVOX R38 flicker probe (engine 48 kHz, block 64, "
                "detector defaults: Decimated / f0_min 60)\n");
    const int n = SR * 3;  // 3 s each

    // ---- LEG 1+2: the three real-material signals ------------------------
    const char* names[3] = {"S1: 45 Hz saw (sub-floor)",
                            "S2: 55+82.41 Hz (bass fifth)",
                            "S3: 45 Hz saw + kick + noise"};
    for (int s = 0; s < 3; ++s) {
        const auto x = makeSignal(s, n);
        const auto seq = captureEstimates(x);
        reportSequence(names[s], seq);
        const auto rep = replayLayer(x, seq, 0.0, 0.5);
        const LayerMetrics m =
            measureLayer(rep.layer, rep.consumedHz, SR, n);  // skip 1 s onset
        std::printf("  layer: rms=%.4f  combFraction(median)=%.3f  "
                    "combF0Std=%.2f Hz  consumedStd=%.2f Hz  "
                    "consumedRange=[%.1f, %.1f] Hz\n", m.rms, m.combFraction,
                    m.combF0StdHz, m.consumedStdHz, m.consumedMinHz,
                    m.consumedMaxHz);
        std::printf("M %s rms=%.6f comb=%.4f combstd=%.2f consumedstd=%.2f\n",
                    names[s], m.rms, m.combFraction, m.combF0StdHz,
                    m.consumedStdHz);
        std::printf("\n");
    }

    // ---- LEG 3: the controlled in-range alternating jump ------------------
    // 60 <-> 90 Hz every block (both inside the harm range f0 <= 100): the
    // linear EMA averages the flip into an IN-BETWEEN pitch (~75 Hz) that
    // matches NEITHER estimate -- the in-between-averaging failure mode.
    // Plus a 65 <-> 130 alternating octave flip (the 130 side closes the
    // range gate; the EMA sits ~97.5, wobbling across the 100 Hz edge).
    {
        std::vector<Estimate> seq((size_t)(n / kBlk));
        for (size_t i = 0; i < seq.size(); ++i) {
            seq[i].hz = (i % 2 == 0) ? 60.0 : 90.0;
            seq[i].conf = 0.95;
        }
        const auto x = makeSignal(1, n);  // any low-band input for the env
        const auto rep = replayLayer(x, seq, 0.0, 0.5);
        const LayerMetrics m =
            measureLayer(rep.layer, rep.consumedHz, SR, n);
        std::printf("LEG3 alternating jump (60/90 every block, conf 0.95):\n");
        std::printf("  layer: rms=%.4f  combFraction(median)=%.3f  "
                    "combF0Std=%.2f Hz  consumedStd=%.2f Hz  "
                    "consumedRange=[%.1f, %.1f] Hz\n", m.rms, m.combFraction,
                    m.combF0StdHz, m.consumedStdHz, m.consumedMinHz,
                    m.consumedMaxHz);
        std::printf("M LEG3_flip rms=%.6f comb=%.4f combstd=%.2f "
                    "consumedstd=%.2f\n", m.rms, m.combFraction,
                    m.combF0StdHz, m.consumedStdHz);
        std::printf("\n");
    }

    // ---- LEG 5: the adversarial random flicker (66/76/138 + conf dips) ----
    {
        std::vector<Estimate> seq((size_t)(n / kBlk));
        unsigned rng = 987654321u;
        const double cand[3] = {66.0, 76.0, 138.0};
        for (size_t i = 0; i < seq.size(); ++i) {
            rng = rng * 1664525u + 1013904223u;
            seq[i].hz = cand[(rng >> 9) % 3];
            seq[i].conf = (((i / 20) % 2) == 1) ? 0.30 : 0.95;
        }
        const auto x = makeSignal(1, n);
        const auto rep = replayLayer(x, seq, 0.0, 0.5);
        const LayerMetrics m =
            measureLayer(rep.layer, rep.consumedHz, SR, n);
        std::printf("LEG5 adversarial random flicker (66/76/138, dips):\n");
        std::printf("  layer: rms=%.4f  combFraction(median)=%.3f  "
                    "combF0Std=%.2f Hz  consumedStd=%.2f Hz\n", m.rms,
                    m.combFraction, m.combF0StdHz, m.consumedStdHz);
        std::printf("M LEG5_advflick rms=%.6f comb=%.4f combstd=%.2f "
                    "consumedstd=%.2f\n", m.rms, m.combFraction,
                    m.combF0StdHz, m.consumedStdHz);
        std::printf("\n");
    }

    // ---- LEG 4: the AM leakage on a steady tone ---------------------------
    {
        std::vector<float> x(n, 0.0f);
        for (int i = 0; i < n; ++i)
            x[i] = (float)(0.5 * std::sin(2.0 * kPi * 82.41 * i / SR));
        const auto seq = captureEstimates(x);
        reportSequence("AM: steady 82.41 Hz sine", seq);
        const auto rep = replayLayer(x, seq, 0.0, 0.5);
        // measure at the CONSUMED pitch (the generator's actual basis)
        std::vector<double> cs;
        for (int b = SR / kBlk; b < (int)rep.consumedHz.size(); ++b)
            if (rep.consumedHz[(size_t)b] > 0.0)
                cs.push_back(rep.consumedHz[(size_t)b]);
        std::sort(cs.begin(), cs.end());
        const double fC = cs.empty() ? 82.41 : cs[cs.size() / 2];
        const double leak = amLeakDb(rep.layer, fC, SR * 2, n);
        std::printf("  consumed(median)=%.3f Hz (input 82.41; %.1f cents %s)\n",
                    fC, std::fabs(1200.0 * std::log2(fC / 82.41)),
                    fC < 82.41 ? "flat" : "sharp");
        std::printf("  layer AM leakage A(f0)/A(2f0): %.1f dB (the missing-"
                    "fundamental band carries AM cross-talk)\n", leak);
        std::printf("M LEG4_am leak_db=%.3f consumed=%.3f\n", leak, fC);
        double cmin = 1e9, cmax = 0.0;
        for (double h : cs) {
            cmin = std::min(cmin, h);
            cmax = std::max(cmax, h);
        }
        std::printf("  diag consumed range after 1 s: [%.3f, %.3f] Hz\n",
                    cmin, cmax);
    }
    return 0;
}
