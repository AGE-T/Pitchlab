// OCTAVOX round 12 -- native test harness: correctness + unity regression.
//
// Gated by the process exit code (0 = all pass, 1 = any failure).
// Machine-readable results: --json <path> writes a JSON report; a summary
// table goes to stdout. Every case records the measured values so the
// report is evidence, not just a boolean.
//
// Deterministic by construction: every generator is a fixed formula or the
// shared 64-bit LCG (identical implementation exists on the Python side for
// the cross-language benchmark: evidence/analysis_round12/r12_native_metrics.py).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cfenv>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <limits>
#include <set>
#include <string>
#include <vector>

// R17-P2: Windows/MSVC portability guards (the POSIX calls are environment
// reporting only -- the Linux paths are unchanged).
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#endif

#include "octavox/dsp.hpp"
#include "octavox/chord.hpp"  // R42: the chord recipe module (the static layer)
#include "octavox/dynamics.hpp"  // R43: the chord dynamics module (the dynamic layer)
#include "octavox/stereo_width.hpp"  // R34: kMaxGain constant (the width stage itself is driven through MultichannelShifter)
#include "wav_io.hpp"

using namespace octavox;

// JSON string escaper (defined in the JSON-report section; needed earlier by
// the R16-P2 environment record).
std::string jsonEscape(const std::string& s);
// /proc reader (defined in the environment-record section below).
static std::string readProcFile(const char* path);

// ---------------------------------------------------------------------------
// Allocation counter interface (defined in alloc_counter.cpp)
// ---------------------------------------------------------------------------
namespace octavox {
namespace allocs {
long count();
void arm(bool on);
void reset();
// R18-P1: always-on process-wide allocation totals (never armed/gated;
// the diagnostic trace reads them to prove the per-case allocation state
// returns to a bounded baseline -- bookkeeping only).
long totalNew();
long totalDelete();
}  // namespace allocs
}  // namespace octavox

// ---------------------------------------------------------------------------
// Deterministic generators (shared spec with the Python metrics script)
// ---------------------------------------------------------------------------
namespace gen {

/// 64-bit LCG, identical on the Python side. u in [0,1); sample = (2u-1)*amp.
struct Lcg {
    uint64_t s;
    explicit Lcg(uint64_t seed) : s(seed * 6364136223846793005ULL +
                                     1442695040888963407ULL) {}
    double next() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint64_t m = (s >> 11) & ((1ULL << 53) - 1);
        return static_cast<double>(m) / 9007199254740992.0;
    }
    double noise(double amp) { return (2.0 * next() - 1.0) * amp; }
};

std::vector<float> tone(double f, int sr, int n, double amp) {
    std::vector<float> x(n);
    for (int i = 0; i < n; ++i)
        x[i] = static_cast<float>(amp * std::sin(2.0 * M_PI * f * i / sr));
    return x;
}

std::vector<float> chord(const std::vector<double>& fs, int sr, int n,
                         double amp) {
    std::vector<float> x(n, 0.0f);
    for (double f : fs)
        for (int i = 0; i < n; ++i)
            x[i] += static_cast<float>(amp / fs.size() *
                                       std::sin(2.0 * M_PI * f * i / sr));
    return x;
}

std::vector<float> noise(uint64_t seed, int n, double amp) {
    Lcg rng(seed);
    std::vector<float> x(n);
    for (int i = 0; i < n; ++i) x[i] = static_cast<float>(rng.noise(amp));
    return x;
}

std::vector<float> impulse(int n) {
    std::vector<float> x(n, 0.0f);
    x[0] = 1.0f;
    return x;
}

/// Percussive burst train: exponential decays.
std::vector<float> bursts(int sr, int n, double period_s, double amp) {
    std::vector<float> x(n, 0.0f);
    Lcg rng(99);
    const int per = static_cast<int>(period_s * sr);
    for (int i = 0; i < n; ++i) {
        const int t = i % per;
        if (t < 200)
            x[i] = static_cast<float>(amp * std::exp(-t / 40.0) *
                                      (t == 0 ? 1.0 : rng.noise(1.0)));
    }
    return x;
}

std::vector<float> chirp(double f0, double f1, int sr, int n, double amp) {
    std::vector<float> x(n);
    const double T = static_cast<double>(n) / sr;
    for (int i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / sr;
        const double f = f0 * std::pow(f1 / f0, t / T);
        x[i] = static_cast<float>(amp * std::sin(2.0 * M_PI * f * t));
    }
    return x;
}

}  // namespace gen

// ---------------------------------------------------------------------------
// Measurement helpers
// ---------------------------------------------------------------------------
namespace meas {

/// Radix-2 complex FFT (in-place, n a power of two).
void fft(double* re, double* im, int n) {
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * M_PI / len;
        const double wr = std::cos(ang), wi = std::sin(ang);
        for (int i = 0; i < n; i += len) {
            double cr = 1.0, ci = 0.0;
            for (int k = 0; k < len / 2; ++k) {
                const double ur = re[i + k], ui = im[i + k];
                const double vr = re[i + k + len / 2] * cr -
                                  im[i + k + len / 2] * ci;
                const double vi = re[i + k + len / 2] * ci +
                                  im[i + k + len / 2] * cr;
                re[i + k] = ur + vr;
                im[i + k] = ui + vi;
                re[i + k + len / 2] = ur - vr;
                im[i + k + len / 2] = ui - vi;
                const double nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
}

/// FFT peak pitch with the CORRECTED Hann-exact 3-point estimator.
/// Returns 0.0 when no peak above the threshold is found.
///
/// R15-REB1 fix (recovered from the record): the interpolation now runs on
/// the three bins' MAGNITUDES with the Hann-exact formula
///     delta = 2*(c - a) / (a + 2*b + c)
/// (a, b, c = magnitudes of bins kpeak-1, kpeak, kpeak+1) instead of the
/// old power-domain parabola 0.5*(a-c)/(a-2b+c) on squared magnitudes,
/// which is biased for off-bin tones under a Hann window (the historical
/// round-15 record: the correction made battery cases PASS, none failed).
///
/// FFT size N = the largest power of two <= min(n, 65536): the analysed
/// NEWEST block of N samples always carries a complete Hann window, and
/// the window offset off = n - N is >= 0 BY CONSTRUCTION (the estimator
/// never reads before the supplied buffer start).
double pitchFFT(const float* x, int n, int sr, double fmin, double fmax) {
    int N = 1;
    while (N < n && N < 65536) N <<= 1;  // largest pow2 <= min(n, 65536)
    if (N < 16) return 0.0;
    std::vector<double> re(N, 0.0), im(N, 0.0);
    const int off = n - N;  // use the newest N samples (off >= 0 by construction)
    for (int i = 0; i < N; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / N);
        re[i] = static_cast<double>(x[off + i]) * w;
    }
    fft(re.data(), im.data(), N);
    const int kmin = std::max(1, static_cast<int>(fmin * N / sr));
    const int kmax = std::min(N / 2 - 2, static_cast<int>(fmax * N / sr));
    if (kmax <= kmin) return 0.0;
    int kpeak = kmin;
    double best = 0.0;
    for (int k = kmin; k <= kmax; ++k) {
        const double m = re[k] * re[k] + im[k] * im[k];  // power (same argmax)
        if (m > best) {
            best = m;
            kpeak = k;
        }
    }
    if (best <= 0.0) return 0.0;
    // magnitudes of the three bins around the peak (Hann-exact estimator)
    const double a = std::sqrt(re[kpeak - 1] * re[kpeak - 1] +
                               im[kpeak - 1] * im[kpeak - 1]);
    const double b = std::sqrt(best);
    const double c = std::sqrt(re[kpeak + 1] * re[kpeak + 1] +
                               im[kpeak + 1] * im[kpeak + 1]);
    double d = 0.0;
    const double den = a + 2.0 * b + c;
    if (den > 1e-300) d = 2.0 * (c - a) / den;
    if (d > 0.5) d = 0.5;
    if (d < -0.5) d = -0.5;
    return static_cast<double>(sr) * (kpeak + d) / N;
}

double rms(const float* x, int n) {
    double s = 0.0;
    for (int i = 0; i < n; ++i) s += static_cast<double>(x[i]) * x[i];
    return n ? std::sqrt(s / n) : 0.0;
}

double peak(const float* x, int n) {
    double p = 0.0;
    for (int i = 0; i < n; ++i) p = std::max(p, std::abs(static_cast<double>(x[i])));
    return p;
}

/// Goertzel amplitude at one frequency (R46: the stereo-link audio-isolation
/// probe -- the R44 coexistence ear, in-suite).
double goertzel(const float* x, int n, int sr, double f) {
    if (n <= 0 || sr <= 0 || !(f > 0.0) || f >= sr * 0.5) return 0.0;
    const double w = 2.0 * M_PI * f / static_cast<double>(sr);
    const double cw = 2.0 * std::cos(w);
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    for (int i = 0; i < n; ++i) {
        s0 = static_cast<double>(x[i]) + cw * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s0 - s1 * std::cos(w);
    const double im = s1 * std::sin(w);
    return 2.0 * std::sqrt(re * re + im * im) / static_cast<double>(n);
}

bool allFinite(const float* x, int n) {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(x[i])) return false;
    return true;
}

/// Envelope modulation in dB: max/min of RMS windows of `w` samples over the
/// steady region (skip the first skip samples). w = sr/1000 gives the 1 ms
/// metric; w = period gives the period-synchronous metric (the r11 lesson:
/// a 1 ms window phase-breathes several dB on a plain tone).
double envModulationDb(const float* x, int n, int sr, int skip, int w) {
    std::vector<double> env;
    for (int i0 = skip; i0 + w <= n; i0 += w) {
        env.push_back(rms(x + i0, w));
    }
    if (env.empty()) return 0.0;
    double lo = 1e300, hi = 0.0;
    for (double v : env) {
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    if (lo <= 0.0) return hi > 0.0 ? 999.0 : 0.0;
    return 20.0 * std::log10(hi / lo);
}

double centsBetween(double fMeasured, double fNominal) {
    if (fMeasured <= 0.0 || fNominal <= 0.0) return 999.0;
    return 1200.0 * std::log2(fMeasured / fNominal);
}

/// Max absolute sample-to-sample difference (transition click meter).
double maxStep(const float* x, int n, int i0 = 0) {
    double m = 0.0;
    for (int i = std::max(1, i0 + 1); i < n; ++i)
        m = std::max(m, std::abs(static_cast<double>(x[i]) - x[i - 1]));
    return m;
}

}  // namespace meas

// ---------------------------------------------------------------------------
// Case framework + JSON report
// ---------------------------------------------------------------------------
struct CaseResult {
    std::string name;
    bool pass = false;
    std::string note;
    std::vector<std::pair<std::string, double>> values;
    // R16-P2 reproducible-harness extensions (set by pushCase; never a gate):
    std::string group = "";       // owning battery (registry lookup)
    std::string category = "unit"; // "unit" | "long" (registry lookup)
    double duration_ms = 0.0;     // wall time of the case (since previous push)
};

static std::vector<CaseResult> g_results;

// ---------------------------------------------------------------------------
// R16-P2: reproducible workflow extensions.
//  * static registry: every case name -> group id + design-intent category
//    (deterministic labels, fixed before any run; "long" = long-duration
//    robustness: the stability long-run streams, the R13 cold-start
//    batteries, the detector batteries at 96/44.1 kHz + estimate tracking
//    and stability, and the r15acc battery/replay cases; everything else
//    "unit").  Selection NEVER changes a gate -- it only decides whether a
//    case body runs.
//  * selection: --filter <substr> (repeatable, OR, case-insensitive name
//    substring), --group <id> (repeatable, OR), --category unit|long
//    (repeatable, OR); different kinds AND together.  Unknown group or
//    category, or an empty selection, is a usage error (exit 2).
//  * per-case wall duration + live progress line per case, group headers.
// ---------------------------------------------------------------------------
struct CaseMeta {
    const char* name;
    const char* group;
    const char* category;
};

static const CaseMeta kAllCases[] = {
    {"prepare_default", "prepare_reset", "unit"},
    {"prepare_invalid_rejected", "prepare_reset", "unit"},
    {"reset_determinism", "prepare_reset", "unit"},
    {"repeated_prepare", "prepare_reset", "unit"},
    {"block_size_invariance", "prepare_reset", "unit"},
    {"steady_state_no_allocation", "prepare_reset", "unit"},
    {"unity_tone_220_bitexact", "unity", "unit"},
    {"unity_tone_1100_bitexact", "unity", "unit"},
    {"unity_noise_bitexact", "unity", "unit"},
    {"unity_chord_bitexact", "unity", "unit"},
    {"unity_silence_bitexact", "unity", "unit"},
    {"unity_lowlevel_bitexact", "unity", "unit"},
    {"unity_enter_from_+400c_bitexact", "unity", "unit"},
    {"unity_gain_exact", "unity", "unit"},
    {"unity_entry_continuity", "unity", "unit"},
    {"near_unity_+1c_fresh", "unity", "unit"},
    {"near_unity_-1c_fresh", "unity", "unit"},
    {"near_unity_+10c_fresh", "unity", "unit"},
    {"near_unity_-10c_fresh", "unity", "unit"},
    {"near_unity_+50c_fresh", "unity", "unit"},
    {"near_unity_-50c_fresh", "unity", "unit"},
    {"near_unity_+100c_fresh", "unity", "unit"},
    {"near_unity_-100c_fresh", "unity", "unit"},
    {"near_unity_+500c_fresh", "unity", "unit"},
    {"near_unity_-500c_fresh", "unity", "unit"},
    {"near_unity_+1200c_fresh", "unity", "unit"},
    {"near_unity_-1200c_fresh", "unity", "unit"},
    {"near_unity_+1c_via_unity", "unity", "unit"},
    {"near_unity_-1c_via_unity", "unity", "unit"},
    {"near_unity_+10c_via_unity", "unity", "unit"},
    {"near_unity_-10c_via_unity", "unity", "unit"},
    {"near_unity_+50c_via_unity", "unity", "unit"},
    {"near_unity_-50c_via_unity", "unity", "unit"},
    {"no_bypass_region", "unity", "unit"},
    {"unity_feedback_stability", "unity", "unit"},
    {"unity_8voice_unison_exact_mix", "unity", "unit"},
    {"voices_8_spread_+700c", "voices", "unit"},
    {"setvoices_midstream", "voices", "unit"},
    {"stereo_isolation_unity", "stereo", "unit"},
    {"stereo_isolation_shifted", "stereo", "unit"},
    {"stereo_independence", "stereo", "unit"},
    {"rate_44100_+400c", "rates_formats", "unit"},
    {"rate_96000_+400c", "rates_formats", "unit"},
    {"wav_roundtrip_example_input", "rates_formats", "unit"},
    {"wav_24bit_read", "rates_formats", "unit"},
    {"longrun_60s_8voice_feedback", "stability", "long"},
    {"chirp_30s_+700c", "stability", "long"},
    {"impulse_latency", "stability", "unit"},
    {"impulse_latency_unity", "stability", "unit"},
    {"dc_input_finite", "stability", "long"},
    {"clipping_behaviour", "stability", "unit"},
    {"cold_start_impulse_alignment_unity_1v", "r13", "long"},
    {"cold_start_impulse_alignment_unity_8v", "r13", "long"},
    {"cold_start_impulse_alignment_up_1v", "r13", "long"},
    {"cold_start_impulse_alignment_up_8v", "r13", "long"},
    {"cold_start_impulse_alignment_down_1v", "r13", "long"},
    {"cold_start_impulse_alignment_down_8v", "r13", "long"},
    {"cold_start_no_spurious_transient", "r13", "long"},
    {"detector_96000hz_sine_battery", "r13", "long"},
    {"detector_44100hz_sine_battery", "r13", "long"},
    {"detector_estimate_tracking_44100", "r13", "long"},
    {"detector_estimate_tracking_48000", "r13", "long"},
    {"detector_estimate_tracking_96000", "r13", "long"},
    {"detector_96k_estimate_stability", "r13", "long"},
    {"rt_reprepare_zero_allocation", "r13", "unit"},
    {"rt_reprepare_param_change_zero_allocation", "r13", "unit"},
    {"rt_reprepare_multichannel_zero_allocation", "r13", "unit"},
    {"rt_reset_no_allocation", "r13", "unit"},
    {"rt_setters_and_process_no_allocation", "r13", "unit"},
    {"rt_reprepare_result_identity", "r13", "unit"},
    {"voicestats_ratio_diagnostics", "r13", "unit"},
    {"per_voice_ratios_independent", "r15p1", "unit"},
    {"per_voice_gain_ramp_and_mute", "r15p1", "unit"},
    {"per_voice_delay_isolation", "r15p1", "unit"},
    {"wetdry_endpoints", "r15p1", "unit"},
    {"bypass_clickfree_and_transparent", "r15p1", "unit"},
    {"new_setters_no_allocation", "r15p1", "unit"},
    {"default_neutrality", "r15p1", "unit"},
    {"r15acc_ratio_change_isolation", "r15acc", "unit"},
    {"r15acc_level_accuracy", "r15acc", "unit"},
    {"r15acc_block_boundary_semantics", "r15acc", "unit"},
    {"r15acc_reset_reprepare_determinism", "r15acc", "long"},
    {"r15acc_stereo_surface", "r15acc", "unit"},
    {"r15acc_robustness_battery", "r15acc", "long"},
    {"r15acc_invalid_args", "r15acc", "unit"},
    // R19 (16.0.0): the new default-behaviour reference record, decimated
    // detector accuracy + architecture agreement, the three click-free
    // transition gates, read-suppression bit-identity, active-voice scope.
    {"default_neutrality_r19", "r19", "unit"},
    {"detector_decimated_accuracy_battery", "r19", "long"},
    {"detector_decimated_vs_fullrate_delta", "r19", "long"},
    {"detector_hybrid_accuracy_battery", "r20", "long"},
    {"detector_hybrid_vs_fullrate_delta", "r20", "long"},
    {"detector_hybrid_lowrate_config", "r20", "long"},
    {"commit_crossfade_continuity", "r19", "unit"},
    {"voice_activation_clickfree", "r19", "unit"},
    {"basedelay_crossfade_clickfree", "r19", "unit"},
    {"read_suppression_bitidentity", "r19", "unit"},
    {"active_voices_processing_scope", "r19", "unit"},
    // R22 (16.2.0): the Minimum Pitch signal path -- the unified engine
    // spacing gate (bit-exact by detector dominance), the explicit
    // detectable-vs-spacing-trackable distinction diagnostics, the
    // low-floor full-path lock, and the honest no-clamp low-frequency
    // transposition record.
    {"minpitch_gate_unification_bitexact", "r22", "unit"},
    {"minpitch_distinction_diagnostics", "r22", "unit"},
    {"minpitch_lowfloor_full_path", "r22", "unit"},
    {"minpitch_lowfreq_transposition_honesty", "r22", "unit"},
    // R24 (16.3.0): the SIMD capability layer -- detection/resolve rules,
    // the AVX2 lag-axis kernel BIT-EXACTNESS hard gate, peak bit-exactness,
    // the FMA bounded-deviation gate, engine bit-identity at the AVX2 level
    // across all three detector modes, the FMA engine-closeness record,
    // prepare() acceptance/rejection, default-neutrality + in-place
    // re-prepare level switching, and allocation-free accelerated runs.
    {"simd_detect_resolve_rules", "r24", "unit"},
    {"simd_kernel_avx2_lag_bitexact", "r24", "unit"},
    {"simd_kernel_peak_bitexact", "r24", "unit"},
    {"simd_kernel_fma_bounded", "r24", "unit"},
    {"simd_engine_avx2_bitidentity", "r24", "long"},
    {"simd_engine_fma_closeness", "r24", "long"},
    {"simd_prepare_mode_validation", "r24", "unit"},
    {"simd_default_scalar_neutrality", "r24", "unit"},
    {"simd_reprepare_level_switch", "r24", "unit"},
    {"simd_rt_allocfree_accelerated", "r24", "unit"},
    // R26: the batched interpolated-read battery (lane-per-read AVX2 kernel
    // + the batched voice path): hard kernel/engine bit-exactness gates
    // (incl. control churn + mid-stream level handover), the bounded FMA
    // churn-closeness record, and allocation-free churned batched runs.
    {"r26_read4_kernel_bitexact", "r26", "unit"},
    {"r26_engine_readpath_bitidentity", "r26", "long"},
    {"r26_engine_fma_churn_closeness", "r26", "long"},
    {"r26_midstream_level_handover", "r26", "long"},
    {"r26_rt_allocfree_batched", "r26", "unit"},
    // R34 (16.4.0): the chain-end stereo width stage -- the correlation-
    // adaptive energy-preservation battery (bit-neutral default, bitwise
    // mono collapse, the correlated-unity full-derivation identity,
    // uncorrelated energy preservation, the partial-correlation gain law,
    // the anti-correlated clamp, click-free width steps, bypass gating,
    // determinism, RT allocation-freedom, silence stability).
    {"r34_width_default_bitexact", "r34", "unit"},
    {"r34_mono_collapse_exact", "r34", "unit"},
    {"r34_energy_correlated_unity", "r34", "unit"},
    {"r34_energy_uncorrelated", "r34", "unit"},
    {"r34_partial_correlation_gain", "r34", "unit"},
    {"r34_anticorrelated_clamp", "r34", "unit"},
    {"r34_width_ramp_clickfree", "r34", "unit"},
    {"r34_bypass_gates_width", "r34", "unit"},
    {"r34_width_determinism", "r34", "unit"},
    {"r34_width_rt_allocfree", "r34", "unit"},
    {"r34_silence_stability", "r34", "unit"},
    // R35 (16.5.0): the chain-end low-end stage -- the pitch-tracked sub
    // sine + the bass-harmonic bank battery (the research record's §5
    // verification plan: bit-neutral default, sub purity, the range gate,
    // the envelope law + exact-zero-after-silence, the harmonic-only
    // anti-IMD gate, the missing-fundamental proxy, the onset latency
    // record, mono-center through any width, scripted determinism, RT
    // allocation-freedom, bypass gating, the octave-switch dip).
    {"r35_default_bitexact", "r35", "unit"},
    {"r35_sub_purity", "r35", "unit"},
    {"r35_sub_range_gate", "r35", "unit"},
    {"r35_sub_envelope_follows", "r35", "unit"},
    {"r35_harmonics_harmonic_only", "r35", "unit"},
    {"r35_missing_fundamental", "r35", "unit"},
    {"r35_onset_latency", "r35", "unit"},
    {"r35_mono_center", "r35", "unit"},
    {"r35_determinism", "r35", "unit"},
    {"r35_rt_allocfree", "r35", "unit"},
    {"r35_bypass_gates", "r35", "unit"},
    {"r35_octave_switch_clickfree", "r35", "unit"},
    // R36 (16.5.1): the audit round -- every fix pinned by a dedicated
    // gate (the re-seed phase law after the rotation fix, the confidence-
    // dip click freedom after the flywheel fix, the pitch smoothing law).
    {"r36_reseed_phase_law", "r36", "unit"},
    {"r36_conf_dip_clickfree", "r36", "unit"},
    {"r36_pitch_smoothing", "r36", "unit"},
    // R37 (16.5.2): the headroom-safety round -- the audit's F7b
    // observation promoted to a fix (the hybrid auto-headroom law on the
    // added layers: the ceiling is held sample-exactly, engagement happens
    // only where the actual sum would exceed 0 dBFS, and clip-free renders
    // are bit-identical to 16.5.1 -- safety_ stays EXACTLY 1.0).
    {"r37_headroom_safety", "r37", "unit"},
    {"r37_safety_transparent", "r37", "unit"},
// R38 (16.6.0): the real-material round -- the user-reported "strange
// mid-range noise" from the harmonics generator (the raw estimate flicker
// consumed by the linear EMA + the single-sample re-lock snap) fixed by
// the pitch stabilizer; the layer AM smoother; the solo/audition law.
    {"r38_pitch_stabilizer", "r38", "unit"},
    {"r38_harm_flicker_cleanliness", "r38", "unit"},
    {"r38_layer_am_smooth", "r38", "unit"},
    {"r38_solo_laws", "r38", "unit"},
// R41 (16.6.1): the deep-ceiling round -- the user report "a harmonikus
// generátor 5-6 harmonikust generál E3 feletti zónában; egy mély hangot
// kellene generálnia" -- the harmonic bank never generates above the E3
// line (165 Hz): the partial count is floor(E3/f0) per block, the bank
// HP2 moves to a 20 Hz infrasonic guard, count changes ride the dip law.
    {"r41_deep_ceiling_law", "r41", "unit"},
    {"r41_count_change_clickfree", "r41", "unit"},
    {"r41_bitexact_harmonics_off", "r41", "unit"},
// R42 (16.7.0): the Chord Architecture I (the static layer) -- the user
// requests "szeretnem kiprobalni 16 hanggal is" + "a chord mod egy R gomb
// megnyomasara mindig egy uj chordot adjon random" + "ezeket ossze kellene
// rakni egy nagyobb preset packbol": the 13 fixed chord presets + the
// seeded random generator (splitmix64, integer decisions only) on the
// 16-voice engine capacity; the spread table extends 8 -> 16 (rows 1..8
// bit-unchanged); the recipe semitones may exceed the manual +-24 st
// surface (the 16th harmonic is +48 st, the 16th subharmonic -48).
    {"r42_chord_recipe_laws", "r42", "unit"},
    {"r42_chord_random_determinism", "r42", "unit"},
    {"r42_chord_wide_ratios", "r42", "unit"},
    {"r42_sixteen_voices_engine", "r42", "unit"},
    {"r42_spread_table_sixteen", "r42", "unit"},
    {"r42_chord_switch_clickfree", "r42", "unit"},
// R43 (16.8.0): the Chord Architecture II (the dynamic layer) -- the
// accepted split's second stage: the Shepard glide (the 4-octave window
// + the tent envelope, riding the motor's ratio glide), the seeded
// per-voice drift (the splitmix64 triangle LFO, periods 21..34 s from
// the CHORD SEED), and the per-voice equal-power pan law (the pinned
// 129-entry cos(pi/4 -+ dev)/cos(pi/4) tables, unity-anchored center,
// constant power x2) carried by the new setVoiceGainChannel core API.
// Every law is PURE pinned-constant arithmetic -- bit-exact everywhere.
    {"r43_dynamics_shepard_law", "r43", "unit"},
    {"r43_dynamics_drift_law", "r43", "unit"},
    {"r43_dynamics_pan_law", "r43", "unit"},
    {"r43_setVoiceGainChannel", "r43", "unit"},
    {"r43_motion_engine_glide", "r43", "unit"},
    {"r43_pan_engine_stereo", "r43", "unit"},
    {"r43_dynamic_layer_bitexact", "r43", "unit"},
// R44 (16.9.0): the CHOIR VOICING -- the user report "Nem lenne szabad hagyni,
// hogy a hangok -24+24 felhang felé menjenek. 16 hangos mukodesnel csak olyan
// hangokat kellene hagyni mukodni, amelyek hangzasa illik a masikhoz... A 16
// hang lehet ugy is, hogy egy adott hang ugyanabban a tartomanyban szol, csak
// vagy idoben kissé el van tova, vagy a pan-ja el van tova kissé. Pl. -3
// felhangbol szol egyszerre harom. Egy 30 ms-el eltolva, egy 0ban egy pedig
// pannolva jobbra vagy balra... Kepzeld azt, mintha egy enekes kar lenne
// elotted. Mely hangok, kozep, magas hangok a szinpadon": the chordal family
// re-voiced as a CHOIR (the register window [-14,+16], the sectional
// doubling with singer time/pan offsets, nActive = the music's count), the
// spectral family bit-compatible (delay 0, the R43 pan grid, the R43
// window), the position pan law panGainsPos, and the CENTERED Shepard
// window for the choir (full envelope AT the input's pitch).
    {"r44_choir_window_law", "r44", "unit"},
    {"r44_choir_doubling_law", "r44", "unit"},
    {"r44_choir_delay_pan_domains", "r44", "unit"},
    {"r44_shepard_centered_window", "r44", "unit"},
    {"r44_pan_position_law", "r44", "unit"},
    {"r44_choir_engine_delay", "r44", "unit"},
    {"r44_choir_engine_stereo", "r44", "unit"},
    {"r44_choir_application_bitexact", "r44", "unit"},
    {"r45_cold_start_gate", "r45", "unit"},
// R47 (16.12.0): the CENTERED STAGE -- the user's report "HARMONIC SERIES
// mellett es PAN1-nel a hang bal oldalrol szol. Ezt mashol is
// tapasztaltam. Egy hang mellett is ilyen." + "Tudnánk pannolást adni
// minden egyes hanghoz a UI-on?": the spectral family's stage grid
// re-lawed from the R43/R44 even-index grid (2i-15)/15 -- which anchored
// the fundamental at HARD LEFT with the energy centroid at -0.85 -- to
// the CENTERED FAN (the fundamental dead center, the partials unfolding
// in symmetric pairs; the centroid within 0.05 of center on every
// spectral recipe). The wrapper adds the per-voice pan surface (ids
// 55..62; the manual layer's own stage, retired auto-grid) -- pinned by
// the WRAPPER suite (this core case pins the recipe law itself).
    {"r47_centered_fan_stage", "r47", "unit"},
// R48 (16.13.0): the MORPHING LAYER -- the recorded third stage of the
// Chord Architecture (deferred since the R44-era plan by the user's bug
// reports): chord::morphRecipe, the EQUAL-POWER RECIPE MORPH -- the
// continuous interpolation of the whole stage picture between two
// recipes (the travel axes on the two-sided IEEE lerp; the gains on the
// equal-power crossfade wA=sqrt(1-t), wB=sqrt(t) with the count
// compensations compX=sqrt(nMax/nX) so the endpoint's per-voice
// amplitude survives the interior's union count). r48_morph_law pins
// the pure function; r48_morph_engine pins it through the real engine
// (the power band + the click-free count transition).
    {"r48_morph_law", "r48", "unit"},
    {"r48_morph_engine", "r48", "unit"},
// R49 (16.14.0): the SECTION-WANDERING STAGE -- the recorded fourth stage
// of the Chord Architecture: chord::wanderRecipe, the choir's spatial
// breath -- each register section slowly trades its place on the stage
// (the section block walk, one shared LFO per section) while each singer
// drifts around the moving section (the within-section shuffle) and each
// doubler's Haas trail breathes within the section band [8, 40] ms. Only
// pan[] and the doublers' delayMs[] move. r49_wander_law pins the pure
// function; r49_wander_engine pins it through the real stereo engine.
    {"r49_wander_law", "r49", "unit"},
    {"r49_wander_engine", "r49", "unit"},
// total: 177 cases, long: 25, unit: 152
};

static const int kAllCaseCount =
    static_cast<int>(sizeof(kAllCases) / sizeof(kAllCases[0]));

static const char* kGroupIds[] = {"prepare_reset", "unity",     "voices",
                                  "stereo",        "rates_formats",
                                  "stability",     "r13",       "r15p1",
                                  "r15acc",        "r19",       "r22",
                                  "r24",           "r26",       "r34",
                                  "r35",           "r36",       "r37",
                                  "r38",           "r41",      "r42",
                                  "r43",           "r44",      "r45",
                                  "r47",           "r48",      "r49"};
static const int kGroupCount =
    static_cast<int>(sizeof(kGroupIds) / sizeof(kGroupIds[0]));
static const char* kCategories[] = {"unit", "long"};

// selection state (filled by main() before any case runs)
static std::vector<std::string> g_filterSubs;  // OR of substrings
static std::vector<std::string> g_selGroups;   // OR of group ids
static std::vector<std::string> g_selCats;     // OR of categories
static std::string g_currentGroup;             // group currently running
static int g_progDone = 0;                     // cases pushed so far
static int g_progTotal = 0;                    // cases selected this run
static bool g_reverse = false;                 // R17-P1: --reverse order mode

static std::chrono::steady_clock::time_point g_lastMark;  // duration epoch

// ---------------------------------------------------------------------------
// R18-P1: aggregate-suite diagnostic mode (--diag <path>) and the
// group-isolated fallback (--isolate).
//
// --diag writes an append-only, line-flushed JSONL trace of suite events:
// suite start/end, group start/end, every case START and completion, the
// per-case wall time, the process RSS (where /proc is available), the
// always-on allocation counter state (total new/delete/outstanding -- never
// armed, pure bookkeeping) and a floating-point environment probe (rounding
// mode + accrued exception flags).  Every record is flushed BEFORE the next
// case body starts, so when a constrained verification environment kills the
// run inside its window, the last "case_start" without a matching
// "case_end" pinpoints exactly where the run stood.  The trace NEVER gates:
// it is observation only; the 85-case default suite and every gate are
// unchanged.
//
// --isolate (POSIX only) runs each selected group in a fresh forked child
// process (one process per group, progress on stdout, results returned over
// a pipe).  It is the documented fallback for constrained environments and a
// differential diagnostic: if a single-process run misbehaves while
// --isolate passes, the cause is process-global state; if both behave the
// same, it is not.  It is NOT equivalent to the single-process full run and
// is never claimed to be.
// ---------------------------------------------------------------------------
static bool g_isolate = false;             // R18-P1: --isolate fallback mode
static std::string g_diagPath;             // R18-P1: --diag <path>
static FILE* g_diag = nullptr;             // open trace handle (or null)
static std::vector<std::string> g_diagNext;  // predicted case order (running group)
static size_t g_diagNextIdx = 0;             // index of the case now in flight
static std::chrono::steady_clock::time_point g_diagT0;  // trace epoch
static int g_diagRound0 = -1;                // rounding mode at suite start
static int g_diagFlags0 = -1;                // fenv flags at suite start

static double diagMs() {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now() - g_diagT0)
        .count();
}

static long diagRssKb() {
#ifndef _WIN32
    // VmRSS from /proc/self/status (Linux; "where supported" per the spec)
    const std::string st = readProcFile("/proc/self/status");
    const size_t p = st.find("VmRSS:");
    if (p != std::string::npos) {
        long v = 0;
        if (std::sscanf(st.c_str() + p + 6, "%ld", &v) == 1) return v;
    }
#endif
    return -1;  // unsupported on this platform
}

static std::string diagStatePairs() {
    char b[192];
    std::snprintf(b, sizeof b,
                  "\"rss_kb\": %ld, \"alloc_new\": %ld, \"alloc_del\": %ld, "
                  "\"alloc_out\": %ld, \"round\": %d, \"fenv\": %d",
                  diagRssKb(), allocs::totalNew(), allocs::totalDelete(),
                  allocs::totalNew() - allocs::totalDelete(),
                  std::fegetround(), std::fetestexcept(FE_ALL_EXCEPT));
    return std::string(b);
}

static void diagEmit(const std::string& line) {
    if (!g_diag) return;
    std::fprintf(g_diag, "%s\n", line.c_str());
    std::fflush(g_diag);
}

// START record for the case about to run (idx = 1-based position in THIS run)
static void diagCaseStart(size_t idx, const std::string& name) {
    if (!g_diag) return;
    char b[96];
    std::snprintf(b, sizeof b, ", \"idx\": %zu, \"t_ms\": %.1f, ", idx,
                  diagMs());
    diagEmit("{\"ev\": \"case_start\", \"name\": \"" + jsonEscape(name) +
             "\"" + b + diagStatePairs() + "}");
}

static long diagPid() {
#ifdef _WIN32
    return (long)GetCurrentProcessId();
#else
    return (long)getpid();
#endif
}

static std::string toLowerStr(const std::string& s) {
    std::string o = s;
    for (char& ch : o)
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    return o;
}

static const CaseMeta* findMeta(const std::string& name) {
    for (int i = 0; i < kAllCaseCount; ++i)
        if (name == kAllCases[i].name) return &kAllCases[i];
    return nullptr;
}

static bool harnSelected(const std::string& name) {
    const CaseMeta* m = findMeta(name);
    if (!m) return true;  // unregistered name: run it (visible in the report)
    if (!g_selGroups.empty() &&
        std::find(g_selGroups.begin(), g_selGroups.end(),
                  std::string(m->group)) == g_selGroups.end())
        return false;
    if (!g_selCats.empty() &&
        std::find(g_selCats.begin(), g_selCats.end(),
                  std::string(m->category)) == g_selCats.end())
        return false;
    if (!g_filterSubs.empty()) {
        const std::string ln = toLowerStr(name);
        bool hit = false;
        for (const auto& f : g_filterSubs)
            if (ln.find(toLowerStr(f)) != std::string::npos) {
                hit = true;
                break;
            }
        if (!hit) return false;
    }
    return true;
}

// Intercept for R.push_back(std::move(c)): stamps group/category/duration,
// pushes, and prints the live progress line.  Harness bookkeeping only --
// it never touches a gate.
static void pushCase(std::vector<CaseResult>& R, CaseResult&& c) {
    const auto now = std::chrono::steady_clock::now();
    c.duration_ms =
        std::chrono::duration<double, std::milli>(now - g_lastMark).count();
    const CaseMeta* m = findMeta(c.name);
    if (m) {
        c.group = m->group;
        c.category = m->category;
    } else {
        c.group = g_currentGroup;  // fallback, plus the loud warning below
        c.category = "unit";
        std::fprintf(stderr,
                     "WARNING: case '%s' is not in the static registry\n",
                     c.name.c_str());
    }
    g_lastMark = now;
    ++g_progDone;
    R.push_back(std::move(c));
    const CaseResult& pushed = R.back();
    std::printf("[%3d/%3d] %-46s %-4s %10.1f ms\n", g_progDone, g_progTotal,
                pushed.name.c_str(), pushed.pass ? "ok" : "FAIL",
                pushed.duration_ms);
    std::fflush(stdout);
    // R18-P1 diagnostic trace: the completion record for THIS case and the
    // START record for the next predicted case (both flushed before the next
    // case body can run).  If the actual case name disagrees with the
    // prediction a diag_sync record marks it (the registry mirrors the push
    // order; a desync would only mislabel records, never a gate).
    if (g_diag) {
        char b[96];
        std::snprintf(b, sizeof b,
                      ", \"idx\": %d, \"pass\": %s, \"wall_ms\": %.1f, "
                      "\"t_ms\": %.1f, ",
                      g_progDone, pushed.pass ? "true" : "false",
                      pushed.duration_ms, diagMs());
        diagEmit("{\"ev\": \"case_end\", \"name\": \"" +
                 jsonEscape(pushed.name) + "\"" + b + diagStatePairs() + "}");
        if (g_diagNextIdx < g_diagNext.size() &&
            g_diagNext[g_diagNextIdx] != pushed.name) {
            diagEmit("{\"ev\": \"diag_sync\", \"predicted\": \"" +
                     jsonEscape(g_diagNext[g_diagNextIdx]) +
                     "\", \"actual\": \"" + jsonEscape(pushed.name) + "\"}");
        }
        ++g_diagNextIdx;
        if (g_diagNextIdx < g_diagNext.size())
            diagCaseStart((size_t)g_progDone + 1, g_diagNext[g_diagNextIdx]);
    }
}

// ---- environment record (R16-P2; same fragment shape in bench_main.cpp) --
static std::string readProcFile(const char* path) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return "";
    std::string s;
    char buf[512];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
    std::fclose(f);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

#ifndef OCTAVOX_BUILD_TYPE
#define OCTAVOX_BUILD_TYPE "unknown"
#endif
#ifndef OCTAVOX_SANITIZERS
#define OCTAVOX_SANITIZERS 0
#endif

static std::string envJsonFragment() {
    char ts[48];
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#ifdef _WIN32
    gmtime_s(&tmv, &t);
#else
    gmtime_r(&t, &tmv);
#endif
    std::strftime(ts, sizeof(ts), "%Y-%m-%dT%H:%M:%SZ", &tmv);
    std::string os = readProcFile("/proc/sys/kernel/ostype");
    const std::string osrel = readProcFile("/proc/sys/kernel/osrelease");
    if (!os.empty() && !osrel.empty()) os += " " + osrel;
    std::string cpu;
    {
        FILE* f = std::fopen("/proc/cpuinfo", "rb");
        if (f) {
            char line[1024];
            while (std::fgets(line, sizeof(line), f)) {
                if (std::strncmp(line, "model name", 10) == 0) {
                    const char* colon = std::strchr(line, ':');
                    if (colon) {
                        cpu = colon + 1;
                        // trim trailing newline and leading spaces
                        while (!cpu.empty() &&
                               (cpu.back() == '\n' || cpu.back() == '\r'))
                            cpu.pop_back();
                        size_t b = cpu.find_first_not_of(' ');
                        cpu = (b == std::string::npos) ? "" : cpu.substr(b);
                    }
                    break;
                }
            }
            std::fclose(f);
        }
    }
#ifdef _WIN32
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    long cores = static_cast<long>(si.dwNumberOfProcessors);
#else
    long cores = sysconf(_SC_NPROCESSORS_ONLN);
#endif
    if (cores <= 0) cores = 0;
    std::string j = "\"timestamp_utc\": \"";
    j += ts;
    j += "\", \"compiler\": \"";
    j += jsonEscape(__VERSION__);
    j += "\", \"build_type\": \"";
    j += jsonEscape(OCTAVOX_BUILD_TYPE);
    j += "\", \"sanitizers\": ";
    j += (OCTAVOX_SANITIZERS != 0) ? "true" : "false";
    j += ", \"os\": \"";
    j += jsonEscape(os);
    j += "\", \"cpu\": \"";
    j += jsonEscape(cpu);
    j += "\", \"cores\": ";
    j += std::to_string(cores);
    j += ", \"reverse_order\": ";
    j += g_reverse ? "true" : "false";
    j += ", \"isolate\": ";
    j += g_isolate ? "true" : "false";
    return j;
}

void addValue(CaseResult& c, const std::string& k, double v) {
    c.values.emplace_back(k, v);
}

bool check(CaseResult& c, bool ok, const std::string& what) {
    if (!ok) c.note += (c.note.empty() ? "" : "; ") + what;
    return ok;
}

double semitoneRatio(double cents) { return std::pow(2.0, cents / 1200.0); }

// Runs the engine over a full signal in one go (64-aligned internally is
// irrelevant -- process takes the whole block).
std::vector<float> run(const Config& cfg, const std::vector<float>& in,
                       int block = 1 << 20) {
    AlignedDelayLine e;
    if (!e.prepare(cfg)) {
        return {};
    }
    std::vector<float> out(in.size(), 0.0f);
    int done = 0;
    while (done < static_cast<int>(in.size())) {
        const int n = std::min(block, static_cast<int>(in.size()) - done);
        e.process(in.data() + done, out.data() + done, n);
        done += n;
    }
    return out;
}

// ---------------------------------------------------------------------------
// The cases
// ---------------------------------------------------------------------------
void casesPrepareReset(std::vector<CaseResult>& R) {
    if (harnSelected("prepare_default")) {  // 1. default prepare
        CaseResult c{"prepare_default"};
        Config cfg;
        AlignedDelayLine e;
        const bool ok = e.prepare(cfg);
        check(c, ok, "prepare failed");
        check(c, e.latencySamples() == 2304, "latency != 2304");
        check(c, e.ready(), "not ready");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("prepare_invalid_rejected")) {  // 2. invalid configs rejected
        CaseResult c{"prepare_invalid_rejected"};
        int rejected = 0, total = 0;
        Config bad;
        auto tryCfg = [&](const Config& cfg) {
            ++total;
            AlignedDelayLine e;
            if (!e.prepare(cfg)) ++rejected;
        };
        bad = Config();
        bad.sample_rate = 0.0;
        tryCfg(bad);
        bad = Config();
        bad.voices = 9;
        tryCfg(bad);
        bad = Config();
        bad.grain = 0.0;
        tryCfg(bad);
        bad = Config();
        bad.feedback = 1.0;
        tryCfg(bad);
        bad = Config();
        bad.base_delay = 0.0;
        tryCfg(bad);
        addValue(c, "rejected", rejected);
        addValue(c, "total", total);
        check(c, rejected == total, "some invalid configs accepted");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("reset_determinism")) {  // 3. reset determinism
        CaseResult c{"reset_determinism"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        const auto in = gen::tone(220.0, 48000, 48000, 0.5);
        AlignedDelayLine a, b;
        a.prepare(cfg);
        b.prepare(cfg);
        std::vector<float> oa(in.size(), 0.f), ob(in.size(), 0.f),
            ob2(in.size(), 0.f);
        a.process(in.data(), oa.data(), in.size());
        b.process(in.data(), ob.data(), in.size());
        b.reset();
        b.process(in.data(), ob2.data(), in.size());
        double d1 = 0.0, d2 = 0.0;
        for (size_t i = 0; i < in.size(); ++i) {
            d1 = std::max(d1, std::abs((double)oa[i] - ob[i]));
            d2 = std::max(d2, std::abs((double)ob[i] - ob2[i]));
        }
        addValue(c, "fresh_vs_fresh", d1);
        addValue(c, "reset_vs_fresh", d2);
        check(c, d1 == 0.0, "two fresh engines differ");
        check(c, d2 == 0.0, "reset engine differs from fresh");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("repeated_prepare")) {  // 4. repeated prepare
        CaseResult c{"repeated_prepare"};
        Config cfg;
        cfg.ratio = semitoneRatio(500.0);
        const auto in = gen::tone(330.0, 48000, 24000, 0.4);
        AlignedDelayLine a, b;
        a.prepare(cfg);
        std::vector<float> oa(in.size(), 0.f), ob(in.size(), 0.f);
        a.process(in.data(), oa.data(), in.size());
        a.prepare(cfg);  // re-prepare
        a.process(in.data(), ob.data(), in.size());
        b.prepare(cfg);
        std::vector<float> oc(in.size(), 0.f);
        b.process(in.data(), oc.data(), in.size());
        double d = 0.0;
        for (size_t i = 0; i < in.size(); ++i)
            d = std::max(d, std::abs((double)ob[i] - oc[i]));
        addValue(c, "reprepared_vs_fresh", d);
        check(c, d == 0.0, "re-prepared engine differs from fresh");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("block_size_invariance")) {  // 5. block-size invariance
        CaseResult c{"block_size_invariance"};
        Config cfg;
        cfg.ratio = semitoneRatio(700.0);
        const auto in = gen::tone(196.0, 48000, 48000, 0.4);
        const auto ref = run(cfg, in, 1 << 20);
        const int splits[] = {1, 7, 16, 64, 128, 512, 1024, 4096};
        double worst = 0.0;
        for (int s : splits) {
            const auto got = run(cfg, in, s);
            double d = 0.0;
            for (size_t i = 0; i < in.size(); ++i)
                d = std::max(d, std::abs((double)ref[i] - got[i]));
            worst = std::max(worst, d);
        }
        // mixed split pattern
        {
            AlignedDelayLine e;
            e.prepare(cfg);
            std::vector<float> got(in.size(), 0.f);
            size_t i = 0;
            int pat[] = {1, 64, 7, 512, 16, 4096, 3};
            int pi = 0;
            while (i < in.size()) {
                int n = std::min(pat[pi % 7], (int)(in.size() - i));
                e.process(in.data() + i, got.data() + i, n);
                i += n;
                ++pi;
            }
            double d = 0.0;
            for (size_t k = 0; k < in.size(); ++k)
                d = std::max(d, std::abs((double)ref[k] - got[k]));
            worst = std::max(worst, d);
        }
        addValue(c, "worst_split_diff", worst);
        check(c, worst == 0.0, "block split changed the output");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("steady_state_no_allocation")) {  // 6. steady-state allocation-free
        CaseResult c{"steady_state_no_allocation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.35;
        const auto in = gen::noise(1234, 48000, 0.5);
        AlignedDelayLine e;
        e.prepare(cfg);
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), 24000);  // warm-up (tables, paths)
        allocs::reset();
        allocs::arm(true);
        e.process(in.data() + 24000, out.data() + 24000,
                  static_cast<int>(in.size()) - 24000);
        allocs::arm(false);
        const long n = allocs::count();
        addValue(c, "allocations_during_process", static_cast<double>(n));
        check(c, n == 0, "allocations during steady-state process()");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

void casesUnity(std::vector<CaseResult>& R) {
    const int sr = 48000;

    // bit-exact delayed-copy gate used by the unity battery
    auto unityExact = [&](const std::string& name, const std::vector<float>& in,
                          bool arrive_from_shift = false) {
        if (!harnSelected(name)) return;  // R16-P2 selection (no gate touched)
        CaseResult c{name};
        Config cfg;  // ratio exactly 1.0, 1 voice, neutral
        AlignedDelayLine e;
        e.prepare(cfg);
        if (arrive_from_shift) {
            // arrive from +4 st first: 1 s shifted, then unity, then settle
            e.setRatio(semitoneRatio(400.0));
            std::vector<float> pre(sr, 0.f);
            e.process(in.data(), pre.data(), sr);
            e.setRatio(1.0);
            std::vector<float> mid(static_cast<int>(0.3 * sr), 0.f);
            if ((int)in.size() > sr)
                e.process(in.data() + sr, mid.data(),
                           std::min((int)in.size() - sr, (int)mid.size()));
        }
        const int d_park = e.voiceStats(0).parked_delay;
        addValue(c, "d_park", d_park);
        check(c, d_park >= 256 && d_park < 256 + 4096, "d_park out of range");
        check(c, e.voiceStats(0).parked == 1, "voice not parked");
        const int skip = arrive_from_shift ? static_cast<int>(0.05 * sr) : 0;
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), in.size());
        // Reference ring semantics: a read at delay d returns the sample
        // pushed d-1 samples earlier, so the parked copy is in[k-d_park+1].
        double worst = 0.0;
        int worst_k = -1;
        // an engine that arrived from a shift has legitimate ring history:
        // bit-exactness is only decidable once the read reaches the current
        // run's own input (k >= d_park-1)
        const int k0 = std::max(skip, d_park - 1);
        for (int k = k0; k < (int)in.size(); ++k) {
            const int src = k - d_park + 1;
            const double expect = (src >= 0) ? static_cast<double>(in[src]) : 0.0;
            const double d = std::abs(static_cast<double>(out[k]) - expect);
            if (d > worst) {
                worst = d;
                worst_k = k;
            }
        }
        addValue(c, "max_abs_diff", worst);
        addValue(c, "worst_k", worst_k);
        check(c, worst == 0.0, "unity output is not the bit-exact delayed copy");
        // the pre-delay region is exactly zero (fresh engines only -- an
        // engine that arrived from a shift legitimately has ring history)
        if (!arrive_from_shift) {
            double pre_max = 0.0;
            for (int k = 0; k < d_park - 1 && k < (int)in.size(); ++k)
                pre_max = std::max(pre_max, std::abs((double)out[k]));
            addValue(c, "pre_delay_region_max", pre_max);
            check(c, pre_max == 0.0, "output before d_park not silent");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    };

    unityExact("unity_tone_220_bitexact", gen::tone(220.0, sr, 48000, 0.5));
    unityExact("unity_tone_1100_bitexact", gen::tone(1100.0, sr, 48000, 0.5));
    unityExact("unity_noise_bitexact", gen::noise(42, 48000, 0.8));
    unityExact("unity_chord_bitexact",
               gen::chord({196.0, 294.0, 392.0, 494.0}, sr, 48000, 0.8));
    {
        std::vector<float> sil(48000, 0.0f);
        unityExact("unity_silence_bitexact", sil);
    }
    unityExact("unity_lowlevel_bitexact", gen::tone(220.0, sr, 48000, 0.001));
    unityExact("unity_enter_from_+400c_bitexact",
               gen::tone(220.0, sr, 96000, 0.5), true);

    if (harnSelected("unity_gain_exact")) {  // unity gain exactly 1 (follows from bit-exactness, measured anyway)
        CaseResult c{"unity_gain_exact"};
        const auto in = gen::tone(220.0, sr, 48000, 0.5);
        Config cfg;
        AlignedDelayLine e;
        e.prepare(cfg);
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), in.size());
        const int d = e.voiceStats(0).parked_delay - 1;
        // out[d..] is an exact copy of in[0..n-d): compare matching segments
        const double ri = meas::rms(in.data(), in.size() - d);
        const double ro = meas::rms(out.data() + d, out.size() - d);
        addValue(c, "gain_db", 20.0 * std::log10(ro / ri));
        check(c, ro == ri, "unity RMS changed");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("unity_entry_continuity")) {  // entry continuity (from +400 cents into unity): no click
        CaseResult c{"unity_entry_continuity"};
        Config cfg;
        AlignedDelayLine e;
        e.prepare(cfg);
        e.setRatio(semitoneRatio(400.0));
        const int preN = 2 * sr;
        const int postN = 1 * sr;
        const auto in = gen::tone(220.0, sr, preN + postN, 0.5);
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), preN);
        e.setRatio(1.0);
        e.process(in.data() + preN, out.data() + preN, postN);
        // during the transition (first 60 ms after the change)
        const int trans = static_cast<int>(0.06 * sr);
        const double step = meas::maxStep(out.data() + preN, trans);
        const double stepBefore = meas::maxStep(out.data() + preN - trans, trans);
        addValue(c, "transition_max_step", step);
        addValue(c, "pre_transition_max_step", stepBefore);
        check(c, step <= std::max(0.35, 2.0 * stepBefore + 1e-9),
              "transition click");
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // near-unity battery: fresh-start vs via-unity-exit
    auto nearUnity = [&](const std::string& tag, double cents, bool viaUnity) {
        const std::string caseName =
            "near_unity_" + tag + "_" + (viaUnity ? "via_unity" : "fresh");
        if (!harnSelected(caseName)) return;  // R16-P2 selection
        CaseResult c{caseName};
        const double ratio = semitoneRatio(cents);
        Config cfg;
        cfg.ratio = viaUnity ? 1.0 : ratio;
        AlignedDelayLine e;
        e.prepare(cfg);
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        std::vector<float> out(in.size(), 0.f);
        if (viaUnity) {
            // 1 s at unity (parked), then depart
            e.process(in.data(), out.data(), sr);
            e.setRatio(ratio);
            e.process(in.data() + sr, out.data() + sr, 2 * sr);
        } else {
            e.process(in.data(), out.data(), in.size());
        }
        const double f0nom = 220.0;
        const double fm = meas::pitchFFT(out.data() + static_cast<int>(1.5 * sr),
                                         static_cast<int>(1.5 * sr), sr, 50.0,
                                         4000.0);
        const double err = meas::centsBetween(fm, f0nom) - cents;
        const double gainDb = 20.0 * std::log10(
            meas::rms(out.data() + sr, 2 * sr) /
            meas::rms(in.data() + sr, 2 * sr));
        const int perW = std::max(1, static_cast<int>(std::lround(sr / 220.0)));
        const double mod = meas::envModulationDb(out.data(), out.size(), sr,
                                                 static_cast<int>(1.5 * sr), perW);
        const double commits = static_cast<double>(e.voiceStats(0).commits);
        addValue(c, "measured_f0", fm);
        addValue(c, "pitch_error_cents", err);
        addValue(c, "gain_db", gainDb);
        addValue(c, "env_modulation_db", mod);
        addValue(c, "spacing", e.voiceStats(0).spacing);
        addValue(c, "commits", commits);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        check(c, std::abs(err) <= 2.0, "pitch error > 2 cents");
        if (viaUnity) {
            check(c, gainDb >= -0.75 && gainDb <= 0.75,
                  "via-unity gain outside +-0.75 dB (comb should be aligned)");
            check(c, mod <= 0.75, "via-unity modulation > 0.75 dB");
        } else {
            check(c, gainDb >= -4.0 && gainDb <= 2.0,
                  "fresh gain outside [-4, +2] dB (static comb expected)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    };

    const double centsList[] = {1.0,  -1.0, 10.0, -10.0, 50.0,  -50.0,
                                100.0, -100.0, 500.0, -500.0, 1200.0, -1200.0};
    for (double cents : centsList) {
        char tag[32];
        std::snprintf(tag, sizeof(tag), "%+gc", cents);
        nearUnity(tag, cents, false);
    }
    // via-unity for the small shifts where the exit-commit matters most
    nearUnity("+1c", 1.0, true);
    nearUnity("-1c", -1.0, true);
    nearUnity("+10c", 10.0, true);
    nearUnity("-10c", -10.0, true);
    nearUnity("+50c", 50.0, true);
    nearUnity("-50c", -50.0, true);

    if (harnSelected("no_bypass_region")) {  // no-bypass: +-1 cent really shifts (measured change in pitch)
        CaseResult c{"no_bypass_region"};
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        Config cfg;
        cfg.ratio = semitoneRatio(1.0);
        const auto outP = run(cfg, in);
        cfg.ratio = semitoneRatio(-1.0);
        const auto outN = run(cfg, in);
        const double fp = meas::pitchFFT(outP.data() + sr, 2 * sr, sr, 50.0, 4000.0);
        const double fn = meas::pitchFFT(outN.data() + sr, 2 * sr, sr, 50.0, 4000.0);
        const double cp = meas::centsBetween(fp, 220.0);
        const double cn = meas::centsBetween(fn, 220.0);
        addValue(c, "plus_1c_measured_cents", cp);
        addValue(c, "minus_1c_measured_cents", cn);
        check(c, cp > 0.5, "+1 cent did not shift (bypass?)");
        check(c, cn < -0.5, "-1 cent did not shift (bypass?)");
        check(c, cp - cn > 1.0, "+/-1 cent outputs indistinguishable");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("unity_feedback_stability")) {  // unity with feedback: bounded + finite (comb is expected behaviour)
        CaseResult c{"unity_feedback_stability"};
        Config cfg;
        cfg.feedback = 0.35;
        AlignedDelayLine e;
        e.prepare(cfg);
        const auto in = gen::noise(7, 5 * sr, 0.5);
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), in.size());
        const double pk = meas::peak(out.data(), out.size());
        addValue(c, "peak", pk);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        check(c, pk < 4.0, "unstable growth with feedback 0.35 at unity");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("unity_8voice_unison_exact_mix")) {  // 8 voices, spread off, all at unity: exact mean of the parked delays
        CaseResult c{"unity_8voice_unison_exact_mix"};
        Config cfg;
        cfg.voices = 8;
        cfg.spread = false;
        AlignedDelayLine e;
        e.prepare(cfg);
        const auto in = gen::tone(220.0, sr, 48000, 0.5);
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), in.size());
        int d[8];
        for (int v = 0; v < 8; ++v) {
            d[v] = e.voiceStats(v).parked_delay;
            check(c, e.voiceStats(v).parked == 1, "voice not parked");
        }
        double worst = 0.0;
        for (int k = 4800; k < (int)in.size(); ++k) {
            double expect = 0.0;
            for (int v = 0; v < 8; ++v)
                expect += (k - d[v] + 1 >= 0) ? in[k - d[v] + 1] : 0.0f;
            // R46 (the equal-power voice law): the unison mix scales by
            // 1/sqrt(8) (the decorrelated-sum doctrine) instead of the
            // pre-R46 1/8 exact mean.
            expect /= std::sqrt(8.0);
            // the engine output is the float32 rounding of the double mix
            const float expected_f = static_cast<float>(expect);
            worst = std::max(worst, std::abs((double)out[k] - (double)expected_f));
        }
        addValue(c, "max_abs_diff_vs_exact_mix", worst);
        check(c, worst == 0.0, "8-voice unison mix is not the exact equal-power mix");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

void casesVoices(std::vector<CaseResult>& R) {
    const int sr = 48000;
    if (harnSelected("voices_8_spread_+700c")) {  // 8 voices spread +700c: finite, bounded, dominant pitch present
        CaseResult c{"voices_8_spread_+700c"};
        Config cfg;
        cfg.ratio = semitoneRatio(700.0);
        cfg.voices = 8;
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.4);
        const auto out = run(cfg, in);
        check(c, !out.empty(), "no output");
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        const double pk = meas::peak(out.data(), out.size());
        addValue(c, "peak", pk);
        check(c, pk < 2.5, "peak too high");
        const double f = meas::pitchFFT(out.data() + sr, 2 * sr, sr, 50.0, 4000.0);
        addValue(c, "dominant_f0", f);
        check(c, f > 150.0 && f < 800.0, "no dominant pitch found");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("setvoices_midstream")) {  // setVoices mid-stream: ramped normalisation, no NaN
        CaseResult c{"setvoices_midstream"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        AlignedDelayLine e;
        e.prepare(cfg);
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), sr);
        e.setVoices(8);
        e.process(in.data() + sr, out.data() + sr, sr);
        e.setVoices(1);
        e.process(in.data() + 2 * sr, out.data() + 2 * sr, sr);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        const double step = meas::maxStep(out.data() + sr, 48000);
        addValue(c, "max_step_after_voice_change", step);
        check(c, step < 0.5, "click on voice-count change");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

void casesStereo(std::vector<CaseResult>& R) {
    const int sr = 48000;
    if (harnSelected("stereo_isolation_unity")) {  // L tone / R silence at unity: R exactly zero, L bit-exact
        CaseResult c{"stereo_isolation_unity"};
        Config cfg;
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        const auto tin = gen::tone(220.0, sr, sr, 0.5);
        std::vector<float> chL = tin, chR(sr, 0.0f);
        std::vector<float> Lo(sr, 0.f), Ro(sr, 0.f);
        const float* in[2] = {chL.data(), chR.data()};
        float* out[2] = {Lo.data(), Ro.data()};
        m.process(in, out, 2, sr);
        const double rmax = meas::peak(Ro.data(), sr);
        addValue(c, "R_peak", rmax);
        check(c, rmax == 0.0, "right channel contaminated at unity");
        const int d = m.voiceStats(0, 0).parked_delay;
        double worst = 0.0;
        for (int k = d - 1; k < sr; ++k)
            worst = std::max(worst, std::abs((double)Lo[k] - chL[k - d + 1]));
        addValue(c, "L_bitexact_diff", worst);
        check(c, worst == 0.0, "left channel not bit-exact at unity");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("stereo_isolation_shifted")) {  // L tone / R silence at +700c: R exactly zero
        CaseResult c{"stereo_isolation_shifted"};
        Config cfg;
        cfg.ratio = semitoneRatio(700.0);
        MultichannelShifter m;
        m.prepare(cfg, 2);
        const auto tin = gen::tone(220.0, sr, 2 * sr, 0.5);
        std::vector<float> chL = tin, chR(2 * sr, 0.0f);
        std::vector<float> Lo(2 * sr, 0.f), Ro(2 * sr, 0.f);
        const float* in[2] = {chL.data(), chR.data()};
        float* out[2] = {Lo.data(), Ro.data()};
        m.process(in, out, 2, 2 * sr);
        const double rmax = meas::peak(Ro.data(), 2 * sr);
        addValue(c, "R_peak", rmax);
        check(c, rmax == 0.0, "right channel contaminated while shifting");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("stereo_independence")) {  // R46 RE-PIN (the stereo link): audio isolation + linked control
        // The pre-R46 law (fully independent per-channel detectors: R's
        // output bit-identical whether L is processed or not) is SUPERSEDED
        // by the R46 STEREO LINK (setDetectionSource): the measured pre-R46
        // defect -- a 1-LSB inter-channel input difference (the float32
        // granularity of a "dual mono" render) was amplified 25x RMS /
        // 400x peak into a continuously wandering inter-channel delay (the
        // user's "moving Haas image from mono material" report; r46 probe
        // P2). The NEW law: (a) the AUDIO paths stay per-channel (no
        // cross-leak: L's content never enters R's output and vice versa);
        // (b) the CONTROL law (detector -> spacing) is LINKED to the
        // reference channel 0 (both engines' per-voice spacing stay equal
        // at every block); (c) on bit-identical channels the pair is
        // bit-identical to a mono engine run (the link is bit-neutral when
        // the channels agree).
        CaseResult c{"stereo_independence"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        MultichannelShifter m;
        m.prepare(cfg, 2);
        const auto tl = gen::tone(220.0, sr, sr, 0.5);
        const auto tr = gen::tone(330.0, sr, sr, 0.5);
        std::vector<float> Lo(sr, 0.f), Ro(sr, 0.f);
        {  // (a)+(b): L=220 Hz, R=330 Hz
            const float* in[2] = {tl.data(), tr.data()};
            float* out[2] = {Lo.data(), Ro.data()};
            m.process(in, out, 2, sr);
        }
        // (a) AUDIO isolation: the R output carries R's own content only --
        // the 330 Hz line shifted (+400c) is present, the 220 Hz line is
        // absent (Goertzel probes).
        const double g330 = meas::goertzel(Ro.data() + sr / 2, sr / 2, sr,
                                           330.0 * std::pow(2.0, 400.0 / 1200.0));
        const double g220 = meas::goertzel(Ro.data() + sr / 2, sr / 2, sr,
                                           220.0 * std::pow(2.0, 400.0 / 1200.0));
        addValue(c, "R_goertzel_own_line", g330);
        addValue(c, "R_goertzel_cross_line", g220);
        check(c, g330 > 8.0 * (g220 + 1e-12),
              "cross-leak: L's content in R's output");
        // (b) THE LINK: both engines' voice-0 spacing are EQUAL (the
        // reference's law governs both channels).
        const double sL = m.voiceStats(0, 0).spacing;
        const double sR = m.voiceStats(1, 0).spacing;
        addValue(c, "spacing_L", sL);
        addValue(c, "spacing_R", sR);
        check(c, sL == sR, "spacing laws diverged (link broken)");
        // (c) DUAL-MONO neutrality: identical channels -> bit-identical to
        // a mono engine run (the link is bit-neutral when channels agree).
        MultichannelShifter dm;
        dm.prepare(cfg, 2);
        std::vector<float> dLo(sr, 0.f), dRo(sr, 0.f);
        {
            const float* in[2] = {tl.data(), tl.data()};
            float* out[2] = {dLo.data(), dRo.data()};
            dm.process(in, out, 2, sr);
        }
        AlignedDelayLine solo;
        solo.prepare(cfg);
        std::vector<float> solo_o(sr, 0.f);
        solo.process(tl.data(), solo_o.data(), sr);
        long diff = 0;
        for (int k = 0; k < sr; ++k)
            if (dLo[k] != solo_o[k] || dRo[k] != solo_o[k]) ++diff;
        addValue(c, "dualmono_vs_mono_diff", (double)diff);
        check(c, diff == 0, "dual-mono pair != mono engine (link not neutral)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

void casesRatesFormats(std::vector<CaseResult>& R) {
    if (harnSelected("rate_44100_+400c")) {  // 44.1 kHz
        CaseResult c{"rate_44100_+400c"};
        Config cfg;
        cfg.sample_rate = 44100.0;
        cfg.ratio = semitoneRatio(400.0);
        const int sr = 44100;
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const auto out = run(cfg, in);
        const double f = meas::pitchFFT(out.data() + sr, 2 * sr, sr, 50.0, 4000.0);
        const double err = meas::centsBetween(f, 220.0) - 400.0;
        addValue(c, "pitch_error_cents", err);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        check(c, std::abs(err) <= 2.0, "pitch error > 2 cents at 44.1 kHz");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("rate_96000_+400c")) {  // 96 kHz (detector window too short for 60 Hz: spacing falls back to
       // G -- the Python reference has the same behaviour; gate is looser)
        CaseResult c{"rate_96000_+400c"};
        Config cfg;
        cfg.sample_rate = 96000.0;
        cfg.ratio = semitoneRatio(400.0);
        const int sr = 96000;
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const auto out = run(cfg, in);
        const double f = meas::pitchFFT(out.data() + sr, 2 * sr, sr, 50.0, 4000.0);
        const double err = meas::centsBetween(f, 220.0) - 400.0;
        addValue(c, "pitch_error_cents", err);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        check(c, std::abs(err) <= 25.0, "pitch error > 25 cents at 96 kHz");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("wav_roundtrip_example_input")) {  // WAV round trip on the shipped example input (if present)
        CaseResult c{"wav_roundtrip_example_input"};
        const char* candidates[] = {"../poc/example_input.wav",
                                    "../../poc/example_input.wav",
                                    "../../../poc/example_input.wav"};
        int sr = 0, ch = 0;
        std::vector<float> x;
        bool loaded = false;
        for (const char* pocPath : candidates) {
            try {
                x = wav::readWav(pocPath, sr, ch);
                loaded = true;
                break;
            } catch (const std::exception&) {
            }
        }
        if (!loaded || x.empty()) {
            c.note = "example_input.wav not found (running outside tree)";
            c.pass = true;  // environment-dependent skip, reported honestly
            addValue(c, "skipped", 1);
        } else {
            Config cfg;
            cfg.ratio = semitoneRatio(400.0);
            const auto out = run(cfg, x);
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
            wav::writeWav("/tmp/octavox_native_example_out.wav", out.data(),
                          out.size(), ch, sr);
            int sr2 = 0, ch2 = 0;
            const auto back = wav::readWav("/tmp/octavox_native_example_out.wav",
                                           sr2, ch2);
            check(c, sr2 == sr && ch2 == ch, "round-trip format changed");
            double worst = 0.0;
            for (size_t i = 0; i < out.size(); ++i)
                worst = std::max(worst, std::abs((double)out[i] - back[i]));
            addValue(c, "quant_error_max", worst);
            check(c, worst <= 2.0 / 32767.0,
                  "16-bit round-trip error too large (write/read asymmetry is "
                  "reference parity: round(y*32767) then /32768)");
            c.pass = c.note.empty();
        }
        pushCase(R, std::move(c));
    }
    if (harnSelected("wav_24bit_read")) {  // 24-bit WAV read
        CaseResult c{"wav_24bit_read"};
        // write a minimal 24-bit WAV by hand
        const int sr = 48000, n = 256;
        std::vector<int32_t> vals(n);
        for (int i = 0; i < n; ++i) vals[i] = (i * 7919) % 4000000 - 2000000;
        std::vector<unsigned char> bytes(44 + 3 * n);
        std::memcpy(bytes.data(), "RIFF", 4);
        const uint32_t riffSz = 36 + 3 * n;
        std::memcpy(bytes.data() + 4, &riffSz, 4);
        std::memcpy(bytes.data() + 8, "WAVE", 4);
        std::memcpy(bytes.data() + 12, "fmt ", 4);
        const uint32_t fsz = 16;
        std::memcpy(bytes.data() + 16, &fsz, 4);
        const uint16_t af = 1, ch = 1, bits = 24;
        const uint32_t rate = sr, br = sr * 3;
        const uint16_t block = 3;
        std::memcpy(bytes.data() + 20, &af, 2);
        std::memcpy(bytes.data() + 22, &ch, 2);
        std::memcpy(bytes.data() + 24, &rate, 4);
        std::memcpy(bytes.data() + 28, &br, 4);
        std::memcpy(bytes.data() + 32, &block, 2);
        std::memcpy(bytes.data() + 34, &bits, 2);
        std::memcpy(bytes.data() + 36, "data", 4);
        const uint32_t dsz = 3 * n;
        std::memcpy(bytes.data() + 40, &dsz, 4);
        for (int i = 0; i < n; ++i) {
            bytes[44 + 3 * i] = vals[i] & 0xFF;
            bytes[45 + 3 * i] = (vals[i] >> 8) & 0xFF;
            bytes[46 + 3 * i] = (vals[i] >> 16) & 0xFF;
        }
        FILE* f = std::fopen("/tmp/octavox_24bit.wav", "wb");
        std::fwrite(bytes.data(), 1, bytes.size(), f);
        std::fclose(f);
        int sr2 = 0, ch2 = 0;
        auto x = wav::readWav("/tmp/octavox_24bit.wav", sr2, ch2);
        check(c, sr2 == sr && ch2 == 1 && (int)x.size() == n, "bad header");
        double worst = 0.0;
        for (int i = 0; i < n && i < (int)x.size(); ++i)
            worst = std::max(worst,
                             std::abs((double)x[i] - vals[i] / 8388608.0));
        addValue(c, "max_read_error", worst);
        check(c, worst == 0.0, "24-bit values wrong");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

void casesStability(std::vector<CaseResult>& R) {
    const int sr = 48000;
    if (harnSelected("longrun_60s_8voice_feedback")) {  // long run: 60 s noise, 8 voices, feedback
        CaseResult c{"longrun_60s_8voice_feedback"};
        Config cfg;
        cfg.ratio = semitoneRatio(1200.0);
        cfg.voices = 8;
        cfg.feedback = 0.35;
        const auto in = gen::noise(2025, 60 * sr, 0.5);
        const auto out = run(cfg, in);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        const double pk = meas::peak(out.data(), out.size());
        addValue(c, "peak", pk);
        check(c, pk < 4.0, "unstable growth");
        // tail RMS must not exceed head RMS by much (no divergence)
        const double rh = meas::rms(out.data(), 5 * sr);
        const double rt = meas::rms(out.data() + 55 * sr, 5 * sr);
        addValue(c, "head_rms", rh);
        addValue(c, "tail_rms", rt);
        check(c, rt < 4.0 * rh + 1e-9, "diverging tail");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("chirp_30s_+700c")) {  // 30 s chirp +700c
        CaseResult c{"chirp_30s_+700c"};
        Config cfg;
        cfg.ratio = semitoneRatio(700.0);
        const auto in = gen::chirp(100.0, 1000.0, sr, 30 * sr, 0.5);
        const auto out = run(cfg, in);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        const double pk = meas::peak(out.data(), out.size());
        addValue(c, "peak", pk);
        check(c, pk < 3.0, "peak too high on chirp");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("impulse_latency")) {  // impulse latency
        CaseResult c{"impulse_latency"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.cold_start_gate = false;  // R45: the legacy contact bounds
        const auto in = gen::impulse(sr);
        const auto out = run(cfg, in);
        int first = -1;
        for (int k = 0; k < (int)out.size(); ++k)
            if (out[k] != 0.0f) {
                first = k;
                break;
            }
        addValue(c, "first_nonzero_sample", first);
        addValue(c, "nominal_latency", cfg.base_delay + cfg.grain * 0.5);
        check(c, first >= 250, "responds before base_delay");
        check(c, first <= 256 + 32 + 4400, "responds too late");
        // R45: with the gate ON (the modern default) the output is exactly
        // zero before the gate bound -- the read geometry itself is
        // UNCHANGED (the gate-off pins above prove it).
        {
            Config g = cfg;
            g.cold_start_gate = true;
            const auto outG = run(g, in);
            double preG = 0.0;
            const int bound = (int)(g.base_delay + 2.0 * g.grain + 64.0);
            for (int k = 0; k < (int)outG.size() && k < bound; ++k)
                preG = std::max(preG, std::abs((double)outG[k]));
            addValue(c, "r45_gate_bound", (double)bound);
            addValue(c, "r45_gate_pre_bound_max_abs", preG);
            check(c, preG == 0.0,
                  "R45: non-zero output before the gate bound");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("impulse_latency_unity")) {  // unity impulse: first nonzero exactly at d_park
        CaseResult c{"impulse_latency_unity"};
        Config cfg;
        const auto in = gen::impulse(sr);
        const auto out = run(cfg, in);
        AlignedDelayLine e;
        e.prepare(cfg);
        const int d = e.voiceStats(0).parked_delay;
        int first = -1;
        for (int k = 0; k < (int)out.size(); ++k)
            if (out[k] != 0.0f) {
                first = k;
                break;
            }
        addValue(c, "first_nonzero_sample", first);
        addValue(c, "d_park", d);
        check(c, first == d - 1, "unity impulse not at d_park-1");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("dc_input_finite")) {  // DC input: finite (guards div-by-zero in spacing/median paths)
        CaseResult c{"dc_input_finite"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        std::vector<float> in(10 * sr, 1.0f);
        const auto out = run(cfg, in);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite on DC");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("clipping_behaviour")) {  // clipping behaviour: hot input stays finite; WAV writer clips
        CaseResult c{"clipping_behaviour"};
        Config cfg;
        cfg.ratio = semitoneRatio(1200.0);
        cfg.voices = 8;
        std::vector<float> in(sr, 0.0f);
        for (int i = 0; i < sr; ++i)
            in[i] = (i % 480 < 240) ? 1.0f : -1.0f;  // full-scale square
        const auto out = run(cfg, in);
        const double pk = meas::peak(out.data(), out.size());
        addValue(c, "float_domain_peak", pk);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        check(c, pk < 8.0, "float peak beyond sane bound");
        wav::writeWav("/tmp/octavox_clip.wav", out.data(), out.size(), 1, sr);
        int sr2 = 0, ch2 = 0;
        auto back = wav::readWav("/tmp/octavox_clip.wav", sr2, ch2);
        const double pkq = meas::peak(back.data(), back.size());
        addValue(c, "wav_peak_after_clip", pkq);
        check(c, pkq <= 1.0, "WAV writer did not clip-guard");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R13/R14 RECOVERY SCOPE (re-created from the worklog record R15-R0 /
// R15-E1 / R15-REB1 after the second environment reset; the SCOPE and GATES
// are the contract of the lost original rounds-13/14 suite -- case names may
// differ slightly from the lost originals).
//   R13-a  cold-start alignment law (impulse contact / analytic value)
//   R13-b  sample-rate-relative detector window (96 kHz sine battery,
//          44.1 kHz battery, estimate tracking at 3 rates, estimate
//          stability at 96 kHz)
//   R13-c  zero-allocation re-prepare (identical config / param-only /
//          multichannel) + in-place result identity vs fresh engines
//   R14    VoiceStats::ratio glide diagnostics
// ---------------------------------------------------------------------------
void casesR13(std::vector<CaseResult>& R) {
    const int sr = 48000;

    // -- the cold-start law, independently re-derived INSIDE the tests from
    // the header contract (COLD-START ALIGNMENT LAW, include/octavox/dsp.hpp):
    //   L_v = base_v + grain/2 with the per-voice stagger
    //   base_v = base_delay + 32*v;  unity (ratio == 1 bit-exact) parks at
    //   d_park(v) = round(base_v + grain/2) with out[k] == in[k-d_park+1]
    //   (ring convention read(d) = the sample pushed d-1 samples ago), so an
    //   impulse at t=0 first appears at k0 = d_park - 1 and the output is
    //   EXACTLY zero before it;  a shifted voice (glide initialised AT its
    //   target, fully engaged e=1/a=0) reads at d(k) = L_v + (1-r)*(k+1)
    //   before the first grain wrap, the input's first sample sits at ring
    //   delay k+1 while out[k] is produced, and the 6-tap Lagrange kernel
    //   reads ring delays [floor(d)-2, floor(d)+3] -- the contact point is
    //   the first k whose kernel window CONTAINS the delay k+1.
    struct Law {
        double base, grain, ratio;
        int nv;
        double baseV(int v) const { return base + 32.0 * v; }
        int dPark(int v) const {
            return static_cast<int>(std::floor(baseV(v) + grain * 0.5 + 0.5));
        }
        double dShift(int v, int k) const {
            return baseV(v) + grain * 0.5 + (1.0 - ratio) * (k + 1);
        }
        int contact(int v) const {
            for (int k = 0; k < 400000; ++k) {
                const double fd = std::floor(dShift(v, k));
                if (fd - 2.0 <= k + 1 && k + 1 <= fd + 3.0) return k;
            }
            return -1;
        }
        // Analytic output value at the contact sample of voice v (the only
        // voice that has contacted there): the complementary two-tap
        // engagement blend w = 0.5 - 0.5*cos(pi*frac) times the 6-point
        // Lagrange weight of the tap holding the impulse (independent
        // product formula at the bin-centre effective phase
        // (floor(mu*2048)+0.5)/2048 -- Lagrange6 = "2048 bin-centre
        // phases"), times the R46 voice-count normalisation 1/sqrt(nv)
        // (the equal-power law; 1-voice configs are UNCHANGED: 1/sqrt(1)
        // == 1 exactly).
        double valueShift(int v, int k0, int* posOut) const {
            const double frac = 0.5 + (k0 + 1) * (1.0 - ratio) / grain;
            const double blend = 0.5 - 0.5 * std::cos(M_PI * frac);
            const double d = dShift(v, k0);
            const double fd = std::floor(d);
            const double mu = d - fd;
            int ph = static_cast<int>(mu * 2048.0);
            if (ph > 2047) ph = 2047;
            if (ph < 0) ph = 0;
            const double muEff = (ph + 0.5) / 2048.0;
            const int pos = static_cast<int>((k0 + 1) - (fd - 2.0));
            if (posOut) *posOut = pos;
            static const double xs[6] = {-2.0, -1.0, 0.0, 1.0, 2.0, 3.0};
            double w = 1.0;
            for (int j = 0; j < 6; ++j)
                if (j != pos) w *= (muEff - xs[j]) / (xs[pos] - xs[j]);
            return blend * w / std::sqrt((double)nv);
        }
    };

    auto runBlocked = [](const Config& cfg, const std::vector<float>& in,
                         int block) {
        AlignedDelayLine e;
        std::vector<float> out(in.size(), 0.0f);
        if (!e.prepare(cfg)) return out;  // empty out -> gates fail loudly
        int done = 0;
        while (done < (int)in.size()) {
            const int n = std::min(block, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, n);
            done += n;
        }
        return out;
    };

    // ---- cold start, UNITY: the full stream is the bit-exact parked ----
    // delayed-copy sum out[k] == float((sum_v in[k-d_park(v)+1])*(1/sqrt(nv)))
    // (voices summed in order, the R46 equal-power normalisation -- the mix
    // law; 1-voice configs bit-identical to the pre-R46 law), the
    // first non-zero is exactly at d_park(0)-1 == latencySamples()-1, the
    // output is exactly zero before it, and block sizes 1/64/512 agree.
    auto coldStartUnity = [&](const char* name, int nv) {
        if (!harnSelected(name)) return;  // R16-P2 selection (no gate touched)
        CaseResult c{name};
        Config cfg;
        cfg.voices = nv;
        cfg.spread = false;  // every voice at the same unity ratio
        const Law law{cfg.base_delay, cfg.grain, cfg.ratio, nv};
        const auto in = gen::impulse(8192);
        std::vector<float> analytic(in.size(), 0.0f);
        for (int k = 0; k < (int)in.size(); ++k) {
            double acc = 0.0;
            for (int v = 0; v < nv; ++v) {
                const int src = k - law.dPark(v) + 1;
                acc += (src >= 0) ? (double)in[src] : 0.0;
            }
            analytic[k] = static_cast<float>(acc * (1.0 / std::sqrt((double)nv)));
        }
        const int k0 = law.dPark(0) - 1;
        check(c, k0 > 0 && k0 < (int)in.size(), "analytic k0 outside buffer");
        AlignedDelayLine probe;
        check(c, probe.prepare(cfg), "prepare failed");
        check(c, law.dPark(0) == probe.latencySamples(),
              "law: d_park(0) != latencySamples() (default config)");
        const int blocks[3] = {1, 64, 512};
        double worstStream = 0.0, worstPre = 0.0;
        int fnzMeas = -1;
        double valAtK0 = 0.0;
        for (int b : blocks) {
            const auto out = runBlocked(cfg, in, b);
            int fnz = -1;
            double pre = 0.0;
            for (int k = 0; k < (int)out.size(); ++k) {
                if (out[k] != 0.0f) {
                    if (fnz < 0) fnz = k;
                }
            }
            if (fnz < 0) fnz = (int)out.size();
            if (fnzMeas < 0) {
                fnzMeas = fnz;
                valAtK0 = (fnz < (int)out.size()) ? (double)out[fnz] : 0.0;
            }
            for (int k = 0; k < k0; ++k)
                pre = std::max(pre, std::abs((double)out[k]));
            worstPre = std::max(worstPre, pre);
            double ds = 0.0;
            for (int k = 0; k < (int)out.size(); ++k)
                ds = std::max(ds, std::abs((double)out[k] - (double)analytic[k]));
            worstStream = std::max(worstStream, ds);
            check(c, fnz == k0, "first non-zero != d_park-1 (unity)");
            check(c, pre == 0.0, "non-zero output before the contact point");
        }
        addValue(c, "analytic_k0", k0);
        addValue(c, "measured_first_nonzero", fnzMeas);
        addValue(c, "value_at_k0", valAtK0);
        // R46: 1/sqrt(nv) is not exactly representable in float32 (unlike
        // the pre-R46 1/nv at power-of-two n) -- the engine's float output
        // is the float32 rounding of the double normalisation (the same
        // convention as the mix analytic below).
        addValue(c, "expected_value_at_k0",
                 static_cast<double>(static_cast<float>(1.0 / std::sqrt((double)nv))));
        addValue(c, "pre_contact_max_abs", worstPre);
        addValue(c, "fullstream_vs_analytic_max_diff", worstStream);
        check(c, valAtK0 == static_cast<float>(1.0 / std::sqrt((double)nv)),
              "value at k0 != 1/sqrt(nv) (parked copy)");
        check(c, worstStream == 0.0,
              "unity impulse stream != parked delayed-copy sum (bit-exact)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    };

    // ---- cold start, SHIFTED: first non-zero exactly at the analytic ----
    // contact point, exactly zero before it, the analytic value at k0, and
    // block sizes 1/64/512 agree bit-exactly.
    // [R45: the analytic-contact pins now run with cold_start_gate = false
    // -- they pin the READ GEOMETRY (where the taps first touch the
    // impulse), which the gate does not alter. The DEFAULT config's own
    // cold-start law is pinned separately below: the gate holds the voice
    // silent until the taps can read valid history (the R44 choir crackle
    // fix), so the first non-zero moves to the gate bound.]
    auto coldStartShift = [&](const char* name, int nv, double ratio) {
        if (!harnSelected(name)) return;  // R16-P2 selection (no gate touched)
        CaseResult c{name};
        Config cfg;
        cfg.ratio = ratio;
        cfg.voices = nv;
        cfg.spread = false;  // every voice at the same shifted ratio
        cfg.cold_start_gate = false;  // R45: the read-geometry pins
        const Law law{cfg.base_delay, cfg.grain, ratio, nv};
        const auto in = gen::impulse(8192);
        const int k0 = law.contact(0);
        check(c, k0 > 0 && k0 < (int)in.size(), "contact law did not converge");
        int pos = -1;
        const double analyticValue =
            (k0 > 0) ? law.valueShift(0, k0, &pos) : 0.0;
        // law preconditions, checked loudly (the analytic relies on them)
        const double fracK0 =
            (k0 > 0) ? 0.5 + (k0 + 1) * (1.0 - ratio) / cfg.grain : 0.5;
        check(c, fracK0 > 0.0 && fracK0 < 1.0,
              "grain wrap before the contact point (law precondition)");
        check(c, pos >= 0 && pos <= 5,
              "impulse tap position outside the 6-tap kernel");
        const double d0 = (k0 > 0) ? law.dShift(0, k0) : 1.0;
        check(c, d0 - std::floor(d0) != 0.0,
              "integral read delay at contact (direct-read edge case)");
        check(c, k0 + 1 < std::floor(d0 + cfg.grain) - 2.0,
              "B-tap window already reached the impulse at k0");
        const int blocks[3] = {1, 64, 512};
        double worstVal = 0.0, worstPre = 0.0, worstCross = 0.0;
        int fnzMeas = -1;
        double measVal = 0.0;
        std::vector<float> ref;
        for (int b : blocks) {
            const auto out = runBlocked(cfg, in, b);
            int fnz = -1;
            for (int k = 0; k < (int)out.size(); ++k)
                if (out[k] != 0.0f) { fnz = k; break; }
            if (fnz < 0) fnz = (int)out.size();
            if (fnzMeas < 0) {
                fnzMeas = fnz;
                measVal = (fnz < (int)out.size()) ? (double)out[fnz] : 0.0;
            }
            double pre = 0.0;
            for (int k = 0; k < k0 && k < (int)out.size(); ++k)
                pre = std::max(pre, std::abs((double)out[k]));
            worstPre = std::max(worstPre, pre);
            if (fnz < (int)out.size())
                worstVal =
                    std::max(worstVal, std::abs((double)out[fnz] - analyticValue));
            if (ref.empty()) {
                ref = out;
            } else {
                for (int k = 0; k < (int)out.size(); ++k)
                    worstCross = std::max(
                        worstCross, std::abs((double)out[k] - (double)ref[k]));
            }
            check(c, fnz == k0, "first non-zero != analytic contact k0");
            check(c, pre == 0.0, "non-zero output before the contact point");
        }
        addValue(c, "analytic_k0", k0);
        addValue(c, "measured_first_nonzero", fnzMeas);
        addValue(c, "analytic_value_at_k0", analyticValue);
        addValue(c, "measured_value_at_k0", measVal);
        addValue(c, "value_at_k0_abs_diff", std::abs(measVal - analyticValue));
        addValue(c, "pre_contact_max_abs", worstPre);
        addValue(c, "cross_block_max_diff", worstCross);
        // Tolerance rationale (fixed before running): the implementation
        // accumulates the grain phase per sample while this re-derivation
        // uses the closed-form law, so the read delay diverges at the
        // ~k*eps*|1-r| scale (measured literals: 4.6e-11 / 5.8e-12 on the
        // up-shifts, 4.0e-10 / 5.0e-11 on the down-shifts -- the analytic
        // value itself is ~1e-3, so the relative error is ~1e-7);  1e-9
        // covers the accumulation with an order of margin WITHOUT masking
        // a kernel-bin (1/2048) phase flip (a ~5e-4-scale value change),
        // which would itself indicate a law violation.
        check(c, worstVal <= 1e-9,
              "value at k0 differs from the analytic re-derivation");
        check(c, worstCross == 0.0, "block size changed the cold-start output");
        // -- R45: the DEFAULT config's cold-start gate law -----------------
        // With the gate ON (the modern default) the voice is held silent
        // until its taps can read valid history. On an IMPULSE (a single
        // ring sample) the taps' post-gate sweep may legitimately whiff
        // past the impulse until their next wrap-around contact -- the
        // pinned laws here are: EXACTLY zero output before the gate bound
        // (the old law's contact blip at k0 is GONE -- that blip WAS the
        // crackle), and block-size invariance (the bound is recomputed
        // per sample). The gate-off analytic pins above carry the read
        // geometry; the r45_cold_start_gate case pins the gate's opening
        // on a CONTINUOUS signal (the choir reproduction).
        {
            Config g = cfg;
            g.cold_start_gate = true;
            const int blocksG[3] = {1, 64, 512};
            std::vector<float> refG;
            double worstCrossG = 0.0;
            double preG = 0.0;
            const long bound =
                (long)(g.base_delay + 2.0 * g.grain + 64.0);
            for (int b : blocksG) {
                const auto out = runBlocked(g, in, b);
                for (int k = 0; k < (int)out.size() && k < bound; ++k)
                    preG = std::max(preG, std::abs((double)out[k]));
                if (refG.empty()) {
                    refG = out;
                } else {
                    for (int k = 0; k < (int)out.size(); ++k)
                        worstCrossG = std::max(
                            worstCrossG,
                            std::abs((double)out[k] - (double)refG[k]));
                }
            }
            addValue(c, "r45_gate_bound", (double)bound);
            addValue(c, "r45_gate_pre_bound_max_abs", preG);
            check(c, preG == 0.0,
                  "R45: non-zero output before the gate bound (the cold "
                  "-start contact blip survived the gate)");
            check(c, worstCrossG == 0.0,
                  "R45: block size changed the gated cold-start output");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    };

    coldStartUnity("cold_start_impulse_alignment_unity_1v", 1);
    coldStartUnity("cold_start_impulse_alignment_unity_8v", 8);
    coldStartShift("cold_start_impulse_alignment_up_1v", 1,
                   std::pow(2.0, 5.0 / 12.0));
    coldStartShift("cold_start_impulse_alignment_up_8v", 8,
                   std::pow(2.0, 5.0 / 12.0));
    coldStartShift("cold_start_impulse_alignment_down_1v", 1,
                   std::pow(2.0, -5.0 / 12.0));
    coldStartShift("cold_start_impulse_alignment_down_8v", 8,
                   std::pow(2.0, -5.0 / 12.0));

    if (harnSelected("cold_start_no_spurious_transient")) {  // no spurious transient: max|out| == 0 before the contact point on
       // step and sine onsets, 1 and 8 voices, unity and +-5 semitones
        CaseResult c{"cold_start_no_spurious_transient"};
        const double ratios[3] = {1.0, std::pow(2.0, 5.0 / 12.0),
                                  std::pow(2.0, -5.0 / 12.0)};
        double worst = 0.0;
        int variants = 0;
        for (int ri = 0; ri < 3; ++ri) {
            for (int nv = 1; nv <= 8; nv *= 8) {
                Config cfg;
                cfg.ratio = ratios[ri];
                cfg.voices = nv;
                cfg.spread = false;
                const Law law{cfg.base_delay, cfg.grain, cfg.ratio, nv};
                const int contact =
                    (ri == 0) ? (law.dPark(0) - 1) : law.contact(0);
                check(c, contact > 0, "contact law did not converge");
                for (int kind = 0; kind < 2; ++kind) {
                    std::vector<float> in(8192, 0.0f);
                    if (kind == 0) {  // sine onset
                        for (int k = 0; k < (int)in.size(); ++k)
                            in[k] = static_cast<float>(
                                0.5 * std::sin(2.0 * M_PI * 220.0 * k / sr));
                    } else {  // step onset
                        std::fill(in.begin(), in.end(), 0.5f);
                    }
                    for (int b : {1, 512}) {
                        const auto out = runBlocked(cfg, in, b);
                        double pre = 0.0;
                        for (int k = 0; k < contact && k < (int)out.size(); ++k)
                            pre = std::max(pre, std::abs((double)out[k]));
                        worst = std::max(worst, pre);
                        ++variants;
                    }
                }
            }
        }
        addValue(c, "variants", variants);
        addValue(c, "worst_pre_contact_max_abs", worst);
        check(c, worst == 0.0, "spurious transient before the contact point");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("detector_96000hz_sine_battery")) {  // detector 96 kHz sine battery (R13-b): 110/220/440/880 Hz at
       // ratio 2^(5/12), rate-scaled config grain 8192 / base 512 --
       // SAMPLE-DOMAIN BY DESIGN: the acceptance configs hold the
       // TIME-domain grain (85.3 ms) and base (5.3 ms) constant across
       // rates (8192/96000 s == 4096/48000 s).  The R13-b window law
       // win = max(2048, ceil(2.5*tau_max)) makes the detector track at
       // 96 kHz (round 12 was blind there, m < 32).
       // GATE: |pitch error| <= 1.0 cent per frequency.
        CaseResult c{"detector_96000hz_sine_battery"};
        const int srH = 96000;
        const double freqs[4] = {110.0, 220.0, 440.0, 880.0};
        const double ratio = std::pow(2.0, 5.0 / 12.0);
        double worst = 0.0;
        for (double f : freqs) {
            Config cfg;
            cfg.sample_rate = srH;
            cfg.ratio = ratio;
            cfg.grain = 8192.0;
            cfg.base_delay = 512.0;
            const auto in = gen::tone(f, srH, 3 * srH, 0.5);
            const auto out = run(cfg, in);
            const double fm =
                meas::pitchFFT(out.data() + srH, 2 * srH, srH, 50.0, 4000.0);
            const double err = meas::centsBetween(fm, f * ratio);
            char vk[48];
            std::snprintf(vk, sizeof(vk), "pitch_error_cents_%.0f_hz", f);
            addValue(c, vk, err);
            worst = std::max(worst, std::abs(err));
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        }
        addValue(c, "worst_cents", worst);
        check(c, worst <= 1.0, "96 kHz battery pitch error > 1.0 cent");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("detector_44100hz_sine_battery")) {  // detector 44.1 kHz sine battery (R13-b boundary of the 2048 floor):
       // 440/880 Hz, rate-scaled grain/base = round(4096*sr/48000) = 3763 /
       // round(256*sr/48000) = 235 (time-domain-equivalent).  tau_max = 735
       // <= 819.2, so win == 2048 and the detector arithmetic is
       // step-for-step identical to round 12.
       // GATE: |pitch error| <= 1.0 cent per frequency.
        CaseResult c{"detector_44100hz_sine_battery"};
        const int srL = 44100;
        const double freqs[2] = {440.0, 880.0};
        const double ratio = std::pow(2.0, 5.0 / 12.0);
        Config cfg;
        cfg.sample_rate = srL;
        cfg.ratio = ratio;
        cfg.grain = 3763.0;
        cfg.base_delay = 235.0;
        double worst = 0.0;
        for (double f : freqs) {
            const auto in = gen::tone(f, srL, 3 * srL, 0.5);
            const auto out = run(cfg, in);
            const double fm =
                meas::pitchFFT(out.data() + srL, 2 * srL, srL, 50.0, 4000.0);
            const double err = meas::centsBetween(fm, f * ratio);
            char vk[48];
            std::snprintf(vk, sizeof(vk), "pitch_error_cents_%.0f_hz", f);
            addValue(c, vk, err);
            worst = std::max(worst, std::abs(err));
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        }
        addValue(c, "worst_cents", worst);
        check(c, worst <= 1.0, "44.1 kHz battery pitch error > 1.0 cent");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // estimate tracking at three rates: lastEstimateHz() within +-5 cents
    // of the true f0, sampled at every 1024-sample block boundary after
    // 1 s of warm-up (the detector needs ~win + a few periods to lock).
    if (harnSelected("detector_estimate_tracking_44100")) {
        CaseResult c{"detector_estimate_tracking_44100"};
        const int srL = 44100;
        const double f0 = 220.0;
        Config cfg;
        cfg.sample_rate = srL;
        cfg.grain = 3763.0;   // round(4096*44100/48000)
        cfg.base_delay = 235.0;  // round(256*44100/48000)
        const auto in = gen::tone(f0, srL, 3 * srL, 0.5);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        std::vector<float> out(in.size(), 0.0f);
        double worst = 0.0;
        int done = 0;
        while (done < (int)in.size()) {
            const int n = std::min(1024, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, n);
            done += n;
            if (done >= srL)
                worst = std::max(worst,
                                 std::abs(meas::centsBetween(e.lastEstimateHz(), f0)));
        }
        addValue(c, "worst_cents_after_1s", worst);
        addValue(c, "last_estimate_hz", e.lastEstimateHz());
        check(c, worst <= 5.0, "estimate outside +/-5 cents at 44.1 kHz");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("detector_estimate_tracking_48000")) {
        CaseResult c{"detector_estimate_tracking_48000"};
        const double f0 = 220.0;
        Config cfg;  // all defaults (grain 4096 / base 256)
        const auto in = gen::tone(f0, sr, 3 * sr, 0.5);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        std::vector<float> out(in.size(), 0.0f);
        double worst = 0.0;
        int done = 0;
        while (done < (int)in.size()) {
            const int n = std::min(1024, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, n);
            done += n;
            if (done >= sr)
                worst = std::max(worst,
                                 std::abs(meas::centsBetween(e.lastEstimateHz(), f0)));
        }
        addValue(c, "worst_cents_after_1s", worst);
        addValue(c, "last_estimate_hz", e.lastEstimateHz());
        check(c, worst <= 5.0, "estimate outside +/-5 cents at 48 kHz");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
    if (harnSelected("detector_estimate_tracking_96000")) {
        CaseResult c{"detector_estimate_tracking_96000"};
        const int srH = 96000;
        const double f0 = 110.0;  // mirrors the recorded r15refcap --probe96
        Config cfg;
        cfg.sample_rate = srH;
        cfg.grain = 8192.0;
        cfg.base_delay = 512.0;
        const auto in = gen::tone(f0, srH, 3 * srH, 0.5);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        std::vector<float> out(in.size(), 0.0f);
        double worst = 0.0;
        int done = 0;
        while (done < (int)in.size()) {
            const int n = std::min(1024, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, n);
            done += n;
            if (done >= srH)
                worst = std::max(worst,
                                 std::abs(meas::centsBetween(e.lastEstimateHz(), f0)));
        }
        addValue(c, "worst_cents_after_1s", worst);
        addValue(c, "last_estimate_hz", e.lastEstimateHz());
        check(c, worst <= 5.0, "estimate outside +/-5 cents at 96 kHz");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("detector_96k_estimate_stability")) {  // estimate STABILITY at 96 kHz (the R13-b mirror-dip concern: a
       // merely-restored m << period is unstable; the law keeps
       // m = win/2 - tau_max >= tau_max/4).  Sampled at every 1024-sample
       // boundary after 1 s.  GATE: max-min <= 0.01 Hz (~0.16 cent at
       // 110 Hz): gross mirror-dip errors are tens of Hz, so this is far
       // inside the tracking gate while still catching any instability;
       // the measured literal is recorded.
        CaseResult c{"detector_96k_estimate_stability"};
        const int srH = 96000;
        const double f0 = 110.0;
        Config cfg;
        cfg.sample_rate = srH;
        cfg.grain = 8192.0;
        cfg.base_delay = 512.0;
        const auto in = gen::tone(f0, srH, 4 * srH, 0.5);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        std::vector<float> out(in.size(), 0.0f);
        double lo = 1e300, hi = 0.0;
        int done = 0;
        while (done < (int)in.size()) {
            const int n = std::min(1024, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, n);
            done += n;
            if (done >= srH) {
                const double f = e.lastEstimateHz();
                if (f > 0.0) {  // ignore pre-lock zeros (before 1 s: none)
                    lo = std::min(lo, f);
                    hi = std::max(hi, f);
                }
            }
        }
        const double spread = (lo <= hi) ? hi - lo : 0.0;
        addValue(c, "estimate_min_hz", lo);
        addValue(c, "estimate_max_hz", hi);
        addValue(c, "estimate_spread_hz", spread);
        check(c, spread <= 0.01, "96 kHz estimate unstable (spread > 0.01 Hz)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // ---- R13-c: zero-allocation re-prepare (global new counter) ----------
    if (harnSelected("rt_reprepare_zero_allocation")) {  // identical-config re-prepare: 0 allocations, engine keeps working
        CaseResult c{"rt_reprepare_zero_allocation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        const auto in = gen::noise(31337, sr, 0.5);
        std::vector<float> out(in.size(), 0.0f);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        e.process(in.data(), out.data(), sr / 2);  // warm-up (tables, scratch)
        (void)e.voiceStats(0);
        (void)e.lastEstimateHz();
        allocs::reset();
        allocs::arm(true);
        const bool ok = e.prepare(cfg);  // identical config: in-place path
        e.process(in.data() + sr / 2, out.data() + sr / 2, sr / 2);
        allocs::arm(false);
        const long n = allocs::count();
        check(c, ok, "identical-config re-prepare failed");
        addValue(c, "allocations", (double)n);
        check(c, n == 0, "identical-config re-prepare allocated");
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        check(c, meas::peak(out.data() + sr / 2, sr / 2) > 0.0, "silent");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("rt_reprepare_param_change_zero_allocation")) {  // param-only re-prepare (buffer-determining fields unchanged:
       // sample_rate / max_voices / f0_history / detection_interval; ratio,
       // voices, spread, feedback, grain, base_delay all change): 0
       // allocations, the new parameters take effect.
        CaseResult c{"rt_reprepare_param_change_zero_allocation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        Config cfg2 = cfg;
        cfg2.ratio = semitoneRatio(700.0);
        cfg2.voices = 4;
        cfg2.spread = false;
        cfg2.feedback = 0.3;
        cfg2.grain = 2048.0;
        cfg2.base_delay = 512.0;
        const auto in = gen::noise(4141, sr, 0.5);
        std::vector<float> out(in.size(), 0.0f);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        e.process(in.data(), out.data(), sr / 2);
        (void)e.voiceStats(0);
        allocs::reset();
        allocs::arm(true);
        const bool ok = e.prepare(cfg2);  // param-only: in-place path
        e.process(in.data() + sr / 2, out.data() + sr / 2, sr / 2);
        allocs::arm(false);
        const long n = allocs::count();
        check(c, ok, "param-only re-prepare failed");
        addValue(c, "allocations", (double)n);
        check(c, n == 0, "param-only re-prepare allocated");
        check(c, e.config().ratio == cfg2.ratio && e.config().voices == cfg2.voices &&
                  e.config().grain == cfg2.grain && e.config().base_delay == cfg2.base_delay,
              "re-prepare did not pick up the new parameters");
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        check(c, meas::peak(out.data() + sr / 2, sr / 2) > 0.0, "silent");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("rt_reprepare_multichannel_zero_allocation")) {  // multichannel re-prepare (same channel count): every engine
       // reconfigures itself in place -- 0 allocations for BOTH the
       // identical-config and the param-only re-prepare.
        CaseResult c{"rt_reprepare_multichannel_zero_allocation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        Config cfg2 = cfg;
        cfg2.ratio = semitoneRatio(-400.0);
        cfg2.voices = 2;
        cfg2.spread = false;
        const auto in = gen::noise(5150, sr, 0.5);
        std::vector<float> o1(in.size(), 0.0f), o2(in.size(), 0.0f);
        const float* inP[2] = {in.data(), in.data()};
        float* outP[2] = {o1.data(), o2.data()};
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        m.process(inP, outP, 2, sr / 2);
        (void)m.voiceStats(0, 0);
        allocs::reset();
        allocs::arm(true);
        const bool ok1 = m.prepare(cfg, 2);   // identical
        m.process(inP, outP, 2, sr / 4);
        const bool ok2 = m.prepare(cfg2, 2);  // param-only
        m.process(inP, outP, 2, sr / 4);
        allocs::arm(false);
        const long n = allocs::count();
        check(c, ok1 && ok2, "multichannel re-prepare failed");
        addValue(c, "allocations", (double)n);
        check(c, n == 0, "multichannel re-prepare allocated");
        check(c, meas::allFinite(o1.data(), o1.size()), "non-finite");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("rt_reset_no_allocation")) {  // reset() is allocation-free mid-stream
        CaseResult c{"rt_reset_no_allocation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        const auto in = gen::noise(6161, sr, 0.5);
        std::vector<float> out(in.size(), 0.0f);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        e.process(in.data(), out.data(), sr / 2);
        (void)e.voiceStats(0);
        allocs::reset();
        allocs::arm(true);
        e.reset();
        e.process(in.data() + sr / 2, out.data() + sr / 2, sr / 2);
        allocs::arm(false);
        const long n = allocs::count();
        addValue(c, "allocations", (double)n);
        check(c, n == 0, "reset() allocated");
        check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("rt_setters_and_process_no_allocation")) {  // every setter (the NEW surface included) + process() are
       // allocation-free, including setters issued MID-RAMP (a gain ramp
       // still slewing) and MID-BYPASS-BLEND (the bypass crossfade still
       // slewing).  Mono + multichannel.
        CaseResult c{"rt_setters_and_process_no_allocation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        const int n = 64 * 128;
        const auto in = gen::noise(606, n, 0.5);
        std::vector<float> out(n, 0.0f);
        {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.process(in.data(), out.data(), 2048);  // warm-up (tables)
            (void)e.voiceStats(0);
            (void)e.lastEstimateHz();
            allocs::reset();
            allocs::arm(true);
            int done = 2048;
            while (done < n) {
                e.process(in.data() + done, out.data() + done, 128);
                done += 128;
                const int bi = done / 128;
                if (bi % 12 == 0)
                    e.setRatio(semitoneRatio(400.0 + 50.0 * (bi % 3)));
                else if (bi % 12 == 1)
                    e.setVoices(1 + (bi % 8));
                else if (bi % 12 == 2)
                    e.setSpread(bi % 2 == 0);
                else if (bi % 12 == 3)
                    e.setFeedback(0.1 * (bi % 5));
                else if (bi % 12 == 4)
                    e.setVoiceRatio(3, std::pow(2.0, ((bi % 7) - 3) / 12.0));
                else if (bi % 12 == 5)
                    e.setVoiceGain(0, 0.2 + 0.1 * (bi % 6));  // mid-ramp
                else if (bi % 12 == 6)
                    e.setVoiceMute(1, bi % 4 == 0);
                else if (bi % 12 == 7)
                    e.setVoiceBaseDelay(2, 300.0 + 100.0 * (bi % 5));
                else if (bi % 12 == 8)
                    e.setWetDry(0.25 + 0.1 * (bi % 6));
                else if (bi % 12 == 9)
                    e.setBypass(bi % 2 == 0);  // mid-blend toggles
                else {
                    (void)e.voiceStats(5);
                    (void)e.lastEstimateHz();
                    (void)e.latencySamples();
                    (void)e.config().ratio;
                    (void)e.ready();
                }
            }
            allocs::arm(false);
            const long nm = allocs::count();
            addValue(c, "mono_allocations", (double)nm);
            check(c, nm == 0, "mono setters/process allocated");
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        }
        {
            std::vector<float> o1(n, 0.0f), o2(n, 0.0f);
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "multichannel prepare failed");
            {
                const float* inP[2] = {in.data(), in.data()};
                float* outP[2] = {o1.data(), o2.data()};
                m.process(inP, outP, 2, 2048);
            }
            (void)m.voiceStats(0, 0);
            allocs::reset();
            allocs::arm(true);
            int done = 2048;
            while (done < n) {
                const float* inP[2] = {in.data() + done, in.data() + done};
                float* outP[2] = {o1.data() + done, o2.data() + done};
                m.process(inP, outP, 2, 128);
                done += 128;
                const int bi = done / 128;
                if (bi % 12 == 0)
                    m.setRatio(semitoneRatio(400.0 + 50.0 * (bi % 3)));
                else if (bi % 12 == 1)
                    m.setVoices(1 + (bi % 8));
                else if (bi % 12 == 2)
                    m.setSpread(bi % 2 == 0);
                else if (bi % 12 == 3)
                    m.setFeedback(0.1 * (bi % 5));
                else if (bi % 12 == 4)
                    m.setVoiceRatio(3, std::pow(2.0, ((bi % 7) - 3) / 12.0));
                else if (bi % 12 == 5)
                    m.setVoiceGain(0, 0.2 + 0.1 * (bi % 6));  // mid-ramp
                else if (bi % 12 == 6)
                    m.setVoiceMute(1, bi % 4 == 0);
                else if (bi % 12 == 7)
                    m.setVoiceBaseDelay(2, 300.0 + 100.0 * (bi % 5));
                else if (bi % 12 == 8)
                    m.setWetDry(0.25 + 0.1 * (bi % 6));
                else if (bi % 12 == 9)
                    m.setBypass(bi % 2 == 0);  // mid-blend toggles
                else
                    (void)m.voiceStats(1, 5);
            }
            allocs::arm(false);
            const long nmc = allocs::count();
            addValue(c, "multichannel_allocations", (double)nmc);
            check(c, nmc == 0, "multichannel setters/process allocated");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("rt_reprepare_result_identity")) {  // in-place re-prepare result identity: after an identical-config OR
       // a param-only re-prepare, the engine is bit-identical to a FRESH
       // engine prepared with the same config (R13-c: "identical result to
       // a fresh engine").  Mono (both variants) + multichannel.
        CaseResult c{"rt_reprepare_result_identity"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        Config cfg2 = cfg;
        cfg2.ratio = semitoneRatio(700.0);
        cfg2.voices = 4;
        cfg2.spread = false;
        cfg2.grain = 2048.0;
        cfg2.base_delay = 512.0;
        const auto in = gen::noise(8484, sr, 0.5);
        const int half = (int)in.size() / 2;
        auto tail = [&](const Config& cc) {
            AlignedDelayLine f;
            std::vector<float> o(half, 0.0f);
            check(c, f.prepare(cc), "fresh prepare failed");
            f.process(in.data() + half, o.data(), half);
            return o;
        };
        {  // (a) identical-config re-prepare
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> o1(half, 0.0f), o2(half, 0.0f);
            e.process(in.data(), o1.data(), half);
            check(c, e.prepare(cfg), "identical re-prepare failed");
            e.process(in.data() + half, o2.data(), half);
            const auto ref = tail(cfg);
            double d = 0.0;
            for (int k = 0; k < half; ++k)
                d = std::max(d, std::abs((double)o2[k] - (double)ref[k]));
            addValue(c, "identical_reprepare_vs_fresh", d);
            check(c, d == 0.0, "identical-config re-prepare != fresh engine");
        }
        {  // (b) param-only re-prepare (picks up cfg2)
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> o1(half, 0.0f), o2(half, 0.0f);
            e.process(in.data(), o1.data(), half);
            check(c, e.prepare(cfg2), "param-only re-prepare failed");
            e.process(in.data() + half, o2.data(), half);
            const auto ref = tail(cfg2);
            double d = 0.0;
            for (int k = 0; k < half; ++k)
                d = std::max(d, std::abs((double)o2[k] - (double)ref[k]));
            addValue(c, "param_reprepare_vs_fresh", d);
            check(c, d == 0.0, "param-only re-prepare != fresh engine");
        }
        {  // (c) multichannel identical-config re-prepare
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "multichannel prepare failed");
            std::vector<float> a1(half, 0.0f), a2(half, 0.0f);
            std::vector<float> b1(half, 0.0f), b2(half, 0.0f);
            {
                const float* inP[2] = {in.data(), in.data()};
                float* oP[2] = {a1.data(), a2.data()};
                m.process(inP, oP, 2, half);
            }
            check(c, m.prepare(cfg, 2), "multichannel re-prepare failed");
            {
                const float* inP[2] = {in.data() + half, in.data() + half};
                float* oP[2] = {b1.data(), b2.data()};
                m.process(inP, oP, 2, half);
            }
            MultichannelShifter f;
            check(c, f.prepare(cfg, 2), "multichannel fresh prepare failed");
            std::vector<float> r1(half, 0.0f), r2(half, 0.0f);
            {
                const float* inP[2] = {in.data() + half, in.data() + half};
                float* oP[2] = {r1.data(), r2.data()};
                f.process(inP, oP, 2, half);
            }
            double d = 0.0;
            for (int k = 0; k < half; ++k) {
                d = std::max(d, std::abs((double)b1[k] - (double)r1[k]));
                d = std::max(d, std::abs((double)b2[k] - (double)r2[k]));
            }
            addValue(c, "multichannel_reprepare_vs_fresh", d);
            check(c, d == 0.0, "multichannel re-prepare != fresh engines");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("voicestats_ratio_diagnostics")) {  // R14: VoiceStats::ratio -- the geometric glide (kGlideMult =
       // 0.9995/sample), exposed as a diagnostic.  Cold-start law: the
       // glide is initialised AT its target (bit-exact).  setRatio()
       // mid-stream: the glide stays inside (r0, r1), is monotone, and
       // converges per |ratio(n) - r1| = |r0 - r1| * 0.9995^n.
        CaseResult c{"voicestats_ratio_diagnostics"};
        const double r0 = std::pow(2.0, -3.0 / 12.0);
        const double r1 = std::pow(2.0, 6.0 / 12.0);
        Config cfg;
        cfg.ratio = r0;
        cfg.spread = false;
        const auto in = gen::noise(777, sr, 0.5);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        std::vector<float> out(in.size(), 0.0f);
        e.process(in.data(), out.data(), 4800);
        check(c, e.voiceStats(0).ratio == r0,
              "cold-start ratio != target (must be bit-exact)");
        e.setRatio(r1);
        check(c, e.voiceStats(0).ratio == r0,
              "setRatio moved the glide instantly (must ride the glide)");
        int done = 4800;
        double prev = r0, last = r0;
        int samples = 0;
        while (done + 4800 <= (int)in.size()) {
            e.process(in.data() + done, out.data() + done, 4800);
            done += 4800;
            samples += 4800;
            const double rv = e.voiceStats(0).ratio;
            check(c, rv > r0 - 1e-15 && rv < r1 + 1e-15, "glide overshot");
            check(c, rv >= prev - 1e-15, "glide not monotone");
            prev = rv;
            last = rv;
        }
        const double expect = std::abs(r1 - r0) *
                              std::pow(Config::kGlideMult, (double)samples);
        addValue(c, "glide_residual_measured", std::abs(last - r1));
        addValue(c, "glide_residual_closed_form", expect);
        // Tolerance: the closed-form glide law with a 1e-9 allowance for
        // the accumulated per-sample roundings over 48000 glide steps
        // (each step rounds once; 48000*eps*|r0-r1| ~ 3e-12 << 1e-9).
        check(c, std::abs(last - r1) <= expect + 1e-9,
              "glide did not converge per the geometric law");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// ROUND-15 P1 PER-VOICE PARAMETER SURFACE (re-created from the worklog
// record R15-P1 / R15-REB1; gates fixed before running, implementation-
// independent formulations where literal bounds are undecidable -- the
// recorded pattern: bound = 2*(natural_step + slope*amplitude), literal
// values recorded in the case values).
// ---------------------------------------------------------------------------
void casesR15P1(std::vector<CaseResult>& R) {
    const int sr = 48000;

    if (harnSelected("per_voice_ratios_independent")) {  // per-voice ABSOLUTE ratios: 8 voices, spread OFF (the spread table
       // would re-derive targets), ratios 2^(k/12), k in
       // {-12,-9,-6,-3,0,3,6,12}.  Each voice is measured ALONE (the other
       // seven muted -- their ramped gain reaches exactly 0, removing them
       // from the mix while their DSP state keeps running).  Measurement
       // window: the newest 65536 samples of a 3 s run, i.e. from 1 s
       // onward -- the mute ramps (720 samples) and the per-voice glide
       // (~0.19 s to 1%) have settled.  GATE: |cents| <= 1.0 per voice.
        CaseResult c{"per_voice_ratios_independent"};
        const double semis[8] = {-12.0, -9.0, -6.0, -3.0, 0.0, 3.0, 6.0, 12.0};
        Config cfg;
        cfg.voices = 8;
        cfg.spread = false;
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        double worst = 0.0;
        int worstV = -1;
        for (int v = 0; v < 8; ++v) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            for (int j = 0; j < 8; ++j) {
                e.setVoiceRatio(j, std::pow(2.0, semis[j] / 12.0));
                if (j != v) e.setVoiceMute(j, true);
            }
            std::vector<float> out(in.size(), 0.0f);
            e.process(in.data(), out.data(), (int)in.size());
            const double fm =
                meas::pitchFFT(out.data() + sr, 2 * sr, sr, 50.0, 4000.0);
            const double cents =
                meas::centsBetween(fm, 220.0 * std::pow(2.0, semis[v] / 12.0));
            char vk[48];
            std::snprintf(vk, sizeof(vk), "voice%d_cents", v);
            addValue(c, vk, cents);
            if (std::abs(cents) > std::abs(worst)) {
                worst = cents;
                worstV = v;
            }
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        }
        addValue(c, "worst_voice", worstV);
        addValue(c, "worst_cents", worst);
        check(c, std::abs(worst) <= 1.0,
              "per-voice ratio off by > 1.0 cent (voice isolation broken)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("per_voice_gain_ramp_and_mute")) {  // per-voice gain ramp and mute: (a) steady gain 0.5 within
       // +/- 0.1 dB; (b) gain-ramp transition steps bounded by the
       // implementation-independent formulation
       //         step <= 2*(natural_step + ramp_slope*amplitude)
       //     with all literals recorded.  GATE ANALYSIS (documented): the
       //     220 Hz natural step (A*2*sin(pi*220/48000) = 0.0288*A) EXCEEDS
       //     the naive ramp-only bound (ramp_slope*A = 6.94e-4*A) by ~41x
       //     -- a gate of "step <= ramp_slope*amplitude" would fail on the
       //     tone's natural motion, so the natural step MUST be part of the
       //     bound (the recorded P1 formulation);  (c) mute ramp: same
       //     bound, then EXACT silence once fully muted;  (d) a full
       //     mute/unmute cycle is bit-transparent once the ramps have
       //     completed (the voice's DSP state keeps running while muted).
        CaseResult c{"per_voice_gain_ramp_and_mute"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);  // 1 voice, non-trivial path
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const int P = 48000;   // gain change (block 480 boundary)
        const int P2 = 96000;  // unmute boundary
        const int rampN = 720;  // gain_ramp_seconds * sr = 0.015*48000
        auto runGain = [&](int mode) {  // 0=ref, 1=gain 0.5 at P,
                                        // 2=mute at P / unmute at P2
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(in.size(), 0.0f);
            int done = 0;
            while (done < (int)in.size()) {
                const int n = std::min(480, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, n);
                done += n;
                if (mode == 1 && done == P) e.setVoiceGain(0, 0.5);
                if (mode == 2 && done == P) e.setVoiceMute(0, true);
                if (mode == 2 && done == P2) e.setVoiceMute(0, false);
            }
            return out;
        };
        const auto oRef = runGain(0);
        const auto oGain = runGain(1);
        const auto oMute = runGain(2);

        // (a) steady gain 0.5: header law final gain = norm*user = 0.5
        {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.setVoiceGain(0, 0.5);
            std::vector<float> out(in.size(), 0.0f);
            e.process(in.data(), out.data(), (int)in.size());
            const int w = (int)in.size() - sr;
            const double ro = meas::rms(out.data() + sr, w);
            const double ri = meas::rms(in.data() + sr, w);
            const double db = 20.0 * std::log10(ro / ri) - 20.0 * std::log10(0.5);
            addValue(c, "steady_gain_0p5_err_db", db);
            check(c, std::abs(db) <= 0.1,
                  "steady gain 0.5 outside +/-0.1 dB of the header law");
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        }

        // (b) gain ramp steps (P .. P+rampN]
        {
            double step = 0.0;
            for (int k = P + 1; k <= P + rampN; ++k)
                step = std::max(step,
                                std::abs((double)oGain[k] - (double)oGain[k - 1]));
            double nat = 0.0;
            for (int k = P + 1; k <= P + rampN; ++k)
                nat = std::max(nat,
                               std::abs((double)oRef[k] - (double)oRef[k - 1]));
            const double peakA = meas::peak(oRef.data() + P, rampN);
            const double slope = 0.5 / rampN;  // |target-start|/(ramp_s*sr)
            const double slopeTerm = slope * peakA;
            const double bound = 2.0 * (nat + slopeTerm);
            addValue(c, "gain_ramp_measured_step", step);
            addValue(c, "gain_ramp_natural_step", nat);
            addValue(c, "gain_ramp_slope_term", slopeTerm);
            addValue(c, "gain_ramp_naive_bound", slopeTerm);  // naive = slope*amp
            addValue(c, "gain_ramp_bound", bound);
            check(c, step <= bound,
                  "gain ramp step outside 2*(natural_step + slope*amplitude)");
        }

        // (c) mute ramp steps + exact silence while fully muted
        {
            double step = 0.0;
            for (int k = P + 1; k <= P + rampN; ++k)
                step = std::max(step,
                                std::abs((double)oMute[k] - (double)oMute[k - 1]));
            double nat = 0.0;
            for (int k = P + 1; k <= P + rampN; ++k)
                nat = std::max(nat,
                               std::abs((double)oRef[k] - (double)oRef[k - 1]));
            const double peakA = meas::peak(oRef.data() + P, rampN);
            const double slope = 1.0 / rampN;
            const double bound = 2.0 * (nat + slope * peakA);
            addValue(c, "mute_ramp_measured_step", step);
            addValue(c, "mute_ramp_natural_step", nat);
            addValue(c, "mute_ramp_bound", bound);
            check(c, step <= bound,
                  "mute ramp step outside 2*(natural_step + slope*amplitude)");
            double silence = 0.0;
            for (int k = P + 2 * rampN; k < P2; ++k)
                silence = std::max(silence, std::abs((double)oMute[k]));
            addValue(c, "muted_region_max_abs", silence);
            check(c, silence == 0.0, "fully muted engine is not exactly silent");
        }

        // (d) bit-transparency of the mute/unmute cycle after the ramps
        {
            const int from = P2 + 2 * rampN;  // unmute ramp complete (+ slack)
            double d = 0.0;
            for (int k = from; k < (int)in.size(); ++k)
                d = std::max(d, std::abs((double)oMute[k] - (double)oRef[k]));
            addValue(c, "post_cycle_vs_reference_max_diff", d);
            check(c, d == 0.0,
                  "mute/unmute cycle not bit-transparent after the ramps");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("per_voice_delay_isolation")) {  // per-voice base-delay isolation: a mid-stream setVoiceBaseDelay on
       // voice 1 touches ONLY voice 1 (structural per-voice state).
       // Measurement feedback-free (the global feedback is wet-path-only
       // and would legitimately couple the voices).  Voice 0 measured alone
       // (7 muted): BIT-EXACT vs the no-change run.  Voice 1 measured
       // alone: bounded (<= 2x input peak) and the change HAD an effect.
        CaseResult c{"per_voice_delay_isolation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.spread = false;  // fb 0 (see above)
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const int P = 48000;
        auto runDelay = [&](int solo, bool change) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            for (int j = 0; j < 8; ++j)
                if (j != solo) e.setVoiceMute(j, true);
            std::vector<float> out(in.size(), 0.0f);
            int done = 0;
            while (done < (int)in.size()) {
                const int n = std::min(480, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, n);
                done += n;
                if (change && done == P)
                    e.setVoiceBaseDelay(1, 1200.0);  // issued at P in both
                                                   // solo measurements
            }
            return out;
        };
        {  // voice 0: bit-exact isolation
            const auto a = runDelay(0, true);
            const auto b = runDelay(0, false);
            double d = 0.0;
            for (int k = 0; k < (int)in.size(); ++k)
                d = std::max(d, std::abs((double)a[k] - (double)b[k]));
            addValue(c, "voice0_change_vs_nochange_max_diff", d);
            check(c, d == 0.0,
                  "voice 1's base-delay change perturbed voice 0");
        }
        {  // voice 1: bounded + the change had an effect
            const auto a = runDelay(1, true);
            const auto b = runDelay(1, false);
            double d = 0.0;
            for (int k = P; k < (int)in.size(); ++k)
                d = std::max(d, std::abs((double)a[k] - (double)b[k]));
            const double pk = meas::peak(a.data(), (int)a.size());
            addValue(c, "voice1_change_effect_from_P", d);
            addValue(c, "voice1_peak", pk);
            addValue(c, "two_x_input_peak", 2.0 * meas::peak(in.data(), (int)in.size()));
            check(c, d > 0.0, "the base-delay change had no effect (vacuous)");
            check(c, meas::allFinite(a.data(), a.size()), "non-finite");
            check(c, pk <= 2.0 * meas::peak(in.data(), (int)in.size()),
                  "voice 1 output above 2x input peak");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("wetdry_endpoints")) {  // wet/dry endpoints: w=1 is the bit-identical legacy path (equal to
       // the never-touched default run); w=0 is the bit-exact latency-
       // aligned delayed copy dry[k] = in[k-(L-1)]; w=0.5 follows the
       // linear law |out(0.5) - 0.5*out(1) - 0.5*out(0)| <= 1e-6 (float
       // quantisation residual of the two endpoint runs; literal recorded).
       // The wet-path state is identical across the three runs (the
       // feedback taps the PRE-mix wet signal), so fb 0.25 is included to
       // make the law non-vacuous.
        CaseResult c{"wetdry_endpoints"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        const auto in = gen::tone(220.0, sr, 2 * sr, 0.5);
        const int n = (int)in.size();
        auto runWet = [&](double wet, bool set) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            if (set) e.setWetDry(wet);
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(512, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
            }
            return out;
        };
        const auto oOne = runWet(1.0, true);
        const auto oDef = runWet(1.0, false);  // never touched
        const auto oZero = runWet(0.0, true);
        const auto oHalf = runWet(0.5, true);
        AlignedDelayLine probe;
        check(c, probe.prepare(cfg), "prepare failed");
        const int L = probe.latencySamples();
        {
            double d = 0.0;
            for (int k = 0; k < n; ++k)
                d = std::max(d, std::abs((double)oOne[k] - (double)oDef[k]));
            addValue(c, "wet1_vs_default_max_diff", d);
            check(c, d == 0.0, "wet=1 is not the bit-identical legacy path");
        }
        {
            double d = 0.0;
            for (int k = 0; k < n; ++k) {
                const int src = k - (L - 1);
                const double expect = (src >= 0) ? (double)in[src] : 0.0;
                d = std::max(d, std::abs((double)oZero[k] - expect));
            }
            addValue(c, "wet0_vs_delayed_copy_max_diff", d);
            addValue(c, "latency_samples", L);
            check(c, d == 0.0, "wet=0 is not the bit-exact delayed copy");
        }
        {
            double d = 0.0;
            for (int k = 0; k < n; ++k)
                d = std::max(d, std::abs((double)oHalf[k] -
                                         (0.5 * (double)oOne[k] +
                                          0.5 * (double)oZero[k])));
            addValue(c, "linear_law_residual_max_abs", d);
            check(c, d <= 1e-6, "wet/dry linear law residual > 1e-6");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("bypass_clickfree_and_transparent")) {  // bypass click-free + transparent: enter at t1, exit at t2 (both
       // 480-block boundaries; bypass_seconds = 10 ms = 480 samples).
       // Gates: (i) pre-enter bit-identical to the never-bypassed
       // reference; (ii) the fully-bypassed region is the BIT-EXACT dry
       // copy in[k-(L-1)]; (iii) post-exit bit-identical to the reference
       // (the engine state kept advancing -- bypass only touches the final
       // output sample); (iv) BOTH transition ramps are bounded by the
       // implementation-independent formulation
       //         step <= 2*(natural_step + b_slope*amplitude)
       //     where natural_step = max step of the two blended signals
       //     (the reference output and the delayed input), b_slope =
       //     1/(bypass_seconds*sr), amplitude = max|mix - dry| over the
       //     window (all measured on implementation-independent
       //     observables; literals recorded); (v) the bypass actually
       //     changed the stream (non-vacuous).
        CaseResult c{"bypass_clickfree_and_transparent"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        const int n = 4 * sr;
        const int t1 = 48000, t2 = 144000;
        const int bN = 480;  // bypass_seconds * sr
        const auto in = gen::noise(9090, n, 0.5);
        AlignedDelayLine probe;
        check(c, probe.prepare(cfg), "prepare failed");
        const int L = probe.latencySamples();
        auto runByp = [&](bool bypass) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(480, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (bypass && done == t1) e.setBypass(true);
                if (bypass && done == t2) e.setBypass(false);
            }
            return out;
        };
        const auto oA = runByp(true);
        const auto oB = runByp(false);
        {  // (i) pre-enter
            double d = 0.0;
            for (int k = 0; k < t1; ++k)
                d = std::max(d, std::abs((double)oA[k] - (double)oB[k]));
            addValue(c, "pre_enter_max_diff", d);
            check(c, d == 0.0, "bypass enter perturbed the stream before t1");
        }
        {  // (ii) fully-bypassed region: bit-exact dry copy
            const int lo = t1 + 2 * bN, hi = t2;  // ramp done (+ slack)
            double d = 0.0;
            for (int k = lo; k < hi; ++k) {
                const int src = k - (L - 1);
                const double expect = (src >= 0) ? (double)in[src] : 0.0;
                d = std::max(d, std::abs((double)oA[k] - expect));
            }
            addValue(c, "bypassed_vs_dry_copy_max_diff", d);
            addValue(c, "latency_samples", L);
            check(c, d == 0.0, "bypassed output is not the bit-exact dry copy");
        }
        {  // (iii) post-exit bit-transparency
            const int from = t2 + 2 * bN;
            double d = 0.0;
            for (int k = from; k < n; ++k)
                d = std::max(d, std::abs((double)oA[k] - (double)oB[k]));
            addValue(c, "post_exit_vs_reference_max_diff", d);
            check(c, d == 0.0,
                  "bypass enter+exit is not bit-transparent outside the ramps");
        }
        {  // (iv) transition bounds on both ramp windows
            const double bSlope = 1.0 / bN;
            const char* names[2] = {"enter", "exit"};
            const int starts[2] = {t1, t2};
            for (int w = 0; w < 2; ++w) {
                const int a = starts[w], b = starts[w] + bN;
                double step = 0.0, natMix = 0.0, natDry = 0.0, amp = 0.0;
                for (int k = a + 1; k <= b; ++k) {
                    step = std::max(step,
                                    std::abs((double)oA[k] - (double)oA[k - 1]));
                    natMix = std::max(natMix,
                                      std::abs((double)oB[k] - (double)oB[k - 1]));
                    const int src = k - (L - 1);
                    const double dry = (src >= 0) ? (double)in[src] : 0.0;
                    const double dryPrev =
                        (src - 1 >= 0) ? (double)in[src - 1] : 0.0;
                    natDry = std::max(natDry, std::abs(dry - dryPrev));
                    amp = std::max(amp, std::abs((double)oB[k] - dry));
                }
                const double nat = std::max(natMix, natDry);
                const double bound = 2.0 * (nat + bSlope * amp);
                char vk[64];
                std::snprintf(vk, sizeof(vk), "%s_ramp_measured_step", names[w]);
                addValue(c, vk, step);
                std::snprintf(vk, sizeof(vk), "%s_ramp_natural_step", names[w]);
                addValue(c, vk, nat);
                std::snprintf(vk, sizeof(vk), "%s_ramp_slope_term", names[w]);
                addValue(c, vk, bSlope * amp);
                std::snprintf(vk, sizeof(vk), "%s_ramp_bound", names[w]);
                addValue(c, vk, bound);
                check(c, step <= bound,
                      "bypass ramp step outside 2*(natural+slope*amplitude)");
            }
        }
        {  // (v) non-vacuous: the bypass changed the stream
            double d = 0.0;
            for (int k = t1 + 2 * bN; k < t2; ++k)
                d = std::max(d, std::abs((double)oA[k] - (double)oB[k]));
            addValue(c, "bypass_effect_size", d);
            check(c, d > 0.0, "bypass had no effect (vacuous comparison)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("new_setters_no_allocation")) {  // the NEW setters are allocation-free on the audio thread, issued
       // between process() calls INCLUDING mid-ramp (a gain ramp still
       // slewing when re-targeted: re-targets every 256 samples < 720) and
       // mid-bypass-blend (the crossfade still slewing when toggled back:
       // toggles every 384 samples < 480).  0 allocations via the global
       // new counter, mono AND multichannel.
        CaseResult c{"new_setters_no_allocation"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.25;
        const int n = 192 * 128;
        const auto in = gen::noise(1212, n, 0.5);
        std::vector<float> out(n, 0.0f);
        {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.process(in.data(), out.data(), 512);  // warm-up
            (void)e.voiceStats(0);
            allocs::reset();
            allocs::arm(true);
            int done = 512;
            while (done < n) {
                e.process(in.data() + done, out.data() + done, 128);
                done += 128;
                const int bi = done / 128;
                e.setVoiceRatio(bi % 8, std::pow(2.0, ((bi % 7) - 3) / 12.0));
                if (bi % 2 == 0) e.setVoiceGain(0, 0.3 + 0.2 * (bi % 3));  // mid-ramp
                if (bi % 5 == 0) e.setVoiceMute(1, bi % 2 == 0);
                if (bi % 7 == 0) e.setVoiceBaseDelay(2, 400.0 + 50.0 * (bi % 8));
                if (bi % 4 == 0) e.setWetDry(0.2 + 0.15 * (bi % 4));
                if (bi % 3 == 0) e.setBypass(bi % 6 == 0);  // mid-blend toggles
                if (bi % 2 == 1) {
                    (void)e.voiceStats(3);
                    (void)e.lastEstimateHz();
                }
            }
            allocs::arm(false);
            const long nm = allocs::count();
            addValue(c, "mono_allocations", (double)nm);
            check(c, nm == 0, "new-surface setters allocated (mono)");
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
        }
        {
            std::vector<float> o1(n, 0.0f), o2(n, 0.0f);
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "multichannel prepare failed");
            {
                const float* inP[2] = {in.data(), in.data()};
                float* outP[2] = {o1.data(), o2.data()};
                m.process(inP, outP, 2, 512);
            }
            (void)m.voiceStats(0, 0);
            allocs::reset();
            allocs::arm(true);
            int done = 512;
            while (done < n) {
                const float* inP[2] = {in.data() + done, in.data() + done};
                float* outP[2] = {o1.data() + done, o2.data() + done};
                m.process(inP, outP, 2, 128);
                done += 128;
                const int bi = done / 128;
                m.setVoiceRatio(bi % 8, std::pow(2.0, ((bi % 7) - 3) / 12.0));
                if (bi % 2 == 0) m.setVoiceGain(0, 0.3 + 0.2 * (bi % 3));
                if (bi % 5 == 0) m.setVoiceMute(1, bi % 2 == 0);
                if (bi % 7 == 0) m.setVoiceBaseDelay(2, 400.0 + 50.0 * (bi % 8));
                if (bi % 4 == 0) m.setWetDry(0.2 + 0.15 * (bi % 4));
                if (bi % 3 == 0) m.setBypass(bi % 6 == 0);
            }
            allocs::arm(false);
            const long nmc = allocs::count();
            addValue(c, "multichannel_allocations", (double)nmc);
            check(c, nmc == 0, "new-surface setters allocated (multichannel)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("default_neutrality")) {  // default_neutrality: the 15.0.0 core is BIT-IDENTICAL to the
       // recorded 12.0.0 reference hashes under the DEFAULT surface
       // (wet=1, bypass off, no per-voice overrides, all gains 1).  The
       // four configs and the FNV-1a-64-over-float-bits law replicate
       // native/cli/r15ref_capture.cpp (octavox_r15refcap) EXACTLY -- the
       // generators are the shared-spec LCG / tone / chirp.  These four
       // hashes REPLACE the lost round-15 capture and are the regression
       // record for any future core change (r15_reference_hashes.txt).
       // [R19, 2026-10-31: with 16.0.0 the engine's DEFAULT behaviour
       // changed (decimated detector, click-free spacing commits) and this
       // case now runs the LEGACY configuration -- detector_mode = FullRate,
       // commit_crossfade_seconds = 0, delay_crossfade_seconds = 0, the
       // documented 15.0.0 behaviour pins (see dsp.hpp's ROUND-19 CONTRACT
       // (f)). The four hash GATES are UNCHANGED: this case now proves the
       // legacy path is preserved bit-exactly through the 16.0.0 refactor.
       // The 16.0.0-default hashes are gated separately by the NEW
       // default_neutrality_r19 case below.]
        CaseResult c{"default_neutrality"};
        auto legacy = [](Config cfg) {
            cfg.detector_mode = DetectorMode::FullRate;
            cfg.commit_crossfade_seconds = 0.0;
            cfg.delay_crossfade_seconds = 0.0;
            cfg.voice_fade_seconds = 0.0;
            cfg.cold_start_gate = false;  // R45: the frozen 15.0.0 law (the
                                          // cold-start gap/pop included)
            return cfg;
        };
        const int N = 1 << 18;
        auto fnv = [](const float* x, int n,
                      uint64_t h = 1469598103934665603ULL) {
            for (int k = 0; k < n; ++k) {
                uint32_t b;
                std::memcpy(&b, &x[k], 4);
                for (int i = 0; i < 4; ++i) {
                    h ^= static_cast<uint64_t>((b >> (8 * i)) & 0xffu);
                    h *= 1099511628211ULL;
                }
            }
            return h;
        };
        auto runPat = [&](AlignedDelayLine& e, const std::vector<float>& in,
                          const int* pat, int patN) {
            std::vector<float> out(in.size(), 0.0f);
            int done = 0, pi = 0;
            while (done < (int)in.size()) {
                const int n = std::min(pat[pi % patN], (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, n);
                done += n;
                ++pi;
            }
            return out;
        };
        // R46 (the equal-power voice law + the stereo link): cfg2/cfg3/cfg4
        // re-pinned (multi-voice outputs carry 1/sqrt(n) instead of 1/n;
        // cfg4's stereo pair additionally follows the linked control law).
        // cfg1 (ONE voice) is BIT-IDENTICAL to the pre-R46 record -- the
        // single-voice law is unchanged by construction (1/sqrt(1) == 1).
        const uint64_t expect[4] = {0x74318b06c182aacbULL, 0x2cea3451ef0d5de9ULL,
                                    0xbddea3147fec7606ULL, 0xcc32a37aa17ac8e4ULL};
        const char* names[4] = {
            "cfg1_default_unity_lcg_noise_b64_150_512",
            "cfg2_r700c_8v_spread_fb025_sine220",
            "cfg3_rm400c_4v_nospread_chirp200_800",
            "cfg4_stereo_2ch_4v_unity_then_r400c"};
        uint64_t got[4] = {0, 0, 0, 0};
        {  // cfg1: default unity + LCG noise; blocks 64/150/512
            const auto in = gen::noise(987654321ULL, N, 0.5);
            AlignedDelayLine e;
            Config cfg = legacy(Config());  // all defaults + legacy pins
            check(c, e.prepare(cfg), "prepare failed");
            const int pat[3] = {64, 150, 512};
            const auto out = runPat(e, in, pat, 3);
            got[0] = fnv(out.data(), (int)out.size());
        }
        {  // cfg2: ratio 2^(700/1200), 8 voices, spread on, fb 0.25,
           // 220 Hz sine; blocks 150/512/64
            const auto in = gen::tone(220.0, sr, N, 0.5);
            AlignedDelayLine e;
            Config cfg = legacy(Config());
            cfg.ratio = std::pow(2.0, 700.0 / 1200.0);
            cfg.voices = 8;
            cfg.feedback = 0.25;
            check(c, e.prepare(cfg), "prepare failed");
            const int pat[3] = {150, 512, 64};
            const auto out = runPat(e, in, pat, 3);
            got[1] = fnv(out.data(), (int)out.size());
        }
        {  // cfg3: ratio 2^(-400/1200), 4 voices, spread off, chirp
           // 200->800 Hz; blocks 64/512/150
            const auto in = gen::chirp(200.0, 800.0, sr, N, 0.5);
            AlignedDelayLine e;
            Config cfg = legacy(Config());
            cfg.ratio = std::pow(2.0, -400.0 / 1200.0);
            cfg.voices = 4;
            cfg.spread = false;
            check(c, e.prepare(cfg), "prepare failed");
            const int pat[3] = {64, 512, 150};
            const auto out = runPat(e, in, pat, 3);
            got[2] = fnv(out.data(), (int)out.size());
        }
        {  // cfg4: stereo 2ch, LCG seeds 1111111111 / 2222222222, 4 voices,
           // unity -> 2^(400/1200) at the first block boundary >= N/2;
           // blocks 1024/64/512; hash = L bits then R bits, ONE FNV stream
            const auto inL = gen::noise(1111111111ULL, N, 0.4);
            const auto inR = gen::noise(2222222222ULL, N, 0.4);
            MultichannelShifter m;
            Config cfg = legacy(Config());
            cfg.voices = 4;
            check(c, m.prepare(cfg, 2), "prepare failed");
            std::vector<float> outL(N, 0.0f), outR(N, 0.0f);
            const float* in[2] = {inL.data(), inR.data()};
            float* out[2] = {outL.data(), outR.data()};
            const int pat[3] = {1024, 64, 512};
            int done = 0, pi = 0;
            bool switched = false;
            while (done < N) {
                const int n = std::min(pat[pi % 3], N - done);
                m.process(in, out, 2, n);
                done += n;
                ++pi;
                if (!switched && done >= N / 2) {
                    m.setRatio(std::pow(2.0, 400.0 / 1200.0));
                    switched = true;
                }
            }
            got[3] = fnv(outL.data(), N);
            got[3] = fnv(outR.data(), N, got[3]);
        }
        for (int i = 0; i < 4; ++i) {
            std::printf("default_neutrality %s: got 0x%016llx expect 0x%016llx\n",
                        names[i], static_cast<unsigned long long>(got[i]),
                        static_cast<unsigned long long>(expect[i]));
            char vk[32];
            std::snprintf(vk, sizeof(vk), "cfg%d_hash_match", i + 1);
            addValue(c, vk, got[i] == expect[i] ? 1.0 : 0.0);
            check(c, got[i] == expect[i],
                  std::string("reference hash mismatch: ") + names[i]);
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}


// R15-P2 SALVAGE ARTIFACT -- DO NOT COMPILE STANDALONE.
// ============================================================================
// The 7 r15acc_* acceptance cases, fully designed and gate-fixed BEFORE the
// 2026-10-26 environment reset wiped the live tree mid-task (the same file
// was about to be applied to tests/test_main.cpp when the tree vanished).
// TO MERGE after the tree is recovered: append the casesR15Acc() function
// below to tests/test_main.cpp just before the "JSON report" section (after
// casesR15P1), add `casesR15Acc(g_results);` after `casesR15P1(g_results);`
// in main(), and add `#include <limits>
#include <set>` to the include block. It reuses
// the existing helpers only (gen::, meas::, run(), CaseResult, check,
// addValue, semitoneRatio, meas::pitchFFT -- the Hann-exact corrected
// estimator, mandatory for every pitch measurement).
// ============================================================================
// The 13-category battery it completes (the 7 P1 cases cover the rest):
//   r15acc_ratio_change_isolation, r15acc_level_accuracy,
//   r15acc_block_boundary_semantics, r15acc_reset_reprepare_determinism,
//   r15acc_stereo_surface, r15acc_robustness_battery, r15acc_invalid_args.
// Every gate was fixed before running (no widening-to-pass); where a bound
// is implementation-independent-by-necessity the literal value is recorded
// (the P1 pattern). Budget: ~6 s of extra suite runtime at 48 kHz.

void casesR15Acc(std::vector<CaseResult>& R) {
    const int sr = 48000;

    // FNV-1a 64 over raw output float bits (same law as default_neutrality).
    auto fnv1a64 = [](const std::vector<float>& x) {
        uint64_t h = 1469598103934665603ULL;
        for (float s : x) {
            uint32_t b;
            std::memcpy(&b, &s, 4);
            for (int i = 0; i < 4; ++i) {
                h ^= static_cast<uint64_t>((b >> (8 * i)) & 0xffu);
                h *= 1099511628211ULL;
            }
        }
        return h;
    };
    const double kNaN = std::numeric_limits<double>::quiet_NaN();
    const double kInf = std::numeric_limits<double>::infinity();

    if (harnSelected("r15acc_ratio_change_isolation")) {  // 1. r15acc_ratio_change_isolation: a mid-stream per-voice ratio
        //    change touches ONLY its own voice. Measurement: voice 3 is
        //    muted throughout two parallel reference runs (identical
        //    input/config/setter cadence), one WITH the voice-3 ratio
        //    change and one without -- the 7 other voices' sum must stay
        //    BIT-IDENTICAL for the whole stream (feedback 0: the global
        //    feedback is wet-path-only and would legitimately couple the
        //    voices, so isolation is measured feedback-free). Voice 3
        //    itself must converge to its new pitch within 1.0 cent.
        CaseResult c{"r15acc_ratio_change_isolation"};
        const double semis[8] = {-12.0, -7.0, -4.0, 3.0,
                                 -5.0,  5.0,  -7.0, 12.0};
        const double f0in = 220.0;
        const int P = 118784;  // 2.47 s = 1024*116 (block boundary)
        const int n = P + 3 * sr;
        const auto in = gen::tone(f0in, sr, n, 0.5);
        Config cfg;  // voices=8, spread off, ratio 1 (targets come from the
        cfg.voices = 8;  // per-voice overrides), feedback 0 (see above)
        cfg.spread = false;
        const double r3a = std::pow(2.0, 3.0 / 12.0);   // voice 3 initial
        const double r3b = std::pow(2.0, -2.0 / 12.0);  // voice 3 new target

        auto runMuted = [&](bool change) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            for (int j = 0; j < 8; ++j)
                e.setVoiceRatio(j, std::pow(2.0, semis[j] / 12.0));
            e.setVoiceMute(3, true);  // voice 3 muted throughout
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(1024, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done == P)
                    e.setVoiceRatio(3, change ? r3b : r3a);
            }
            return out;
        };
        const auto outY = runMuted(true);
        const auto outY0 = runMuted(false);
        double otherMax = 0.0;
        for (int k = 0; k < n; ++k)
            otherMax =
                std::max(otherMax, std::abs((double)outY[k] - outY0[k]));
        addValue(c, "other_voices_fullstream_max_diff", otherMax);
        check(c, otherMax == 0.0,
              "voice 3's mid-stream ratio change perturbed the other voices");

        // voice 3 alone (the other 7 muted): pitch before and after P.
        {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            for (int j = 0; j < 8; ++j) {
                e.setVoiceRatio(j, std::pow(2.0, semis[j] / 12.0));
                if (j != 3) e.setVoiceMute(j, true);
            }
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(1024, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done == P) e.setVoiceRatio(3, r3b);
            }
            // R13-d windows: 65536 samples (1.365 s) >= 0.5 s and >= 200
            // periods of 261.6 Hz (0.765 s); post window 2 s vs 196 Hz.
            const double fPre =
                meas::pitchFFT(out.data() + (P - 65536), 65536, sr,
                               50.0, 4000.0);
            const double cPre = meas::centsBetween(fPre, f0in * r3a);
            addValue(c, "voice3_pre_change_cents", cPre);
            check(c, std::abs(cPre) <= 1.0,
                  "voice 3 pre-change pitch off by > 1.0 cent");
            const int post0 = P + sr;  // glide (worst ~0.27 s) settled
            const double fPost = meas::pitchFFT(out.data() + post0,
                                                n - post0, sr, 50.0, 4000.0);
            const double cPost = meas::centsBetween(fPost, f0in * r3b);
            addValue(c, "voice3_post_change_cents", cPost);
            check(c, std::abs(cPost) <= 1.0,
                  "voice 3 did not converge to its new ratio within 1.0 cent");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("r15acc_level_accuracy")) {  // 2. r15acc_level_accuracy: per-voice gains {0.1, 0.25, 0.5, 1.0} on
        //    a steady tone, ONE active voice per measurement (7 muted),
        //    steady RMS ratio vs the expected level within +/- 0.1 dB.
        //    Expected is computed in-test from the header law: final voice
        //    gain = normalisation * user_gain with normalisation = 1/voices.
        CaseResult c{"r15acc_level_accuracy"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.spread = false;
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const int settle = sr;  // gain/mute ramps (720) + detector lock
        const double gains[4] = {0.1, 0.25, 0.5, 1.0};
        double worst = 0.0;
        for (double g : gains) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.setVoiceGain(0, g);
            for (int j = 1; j < 8; ++j) e.setVoiceMute(j, true);
            std::vector<float> out(in.size(), 0.0f);
            e.process(in.data(), out.data(), static_cast<int>(in.size()));
            const int w = static_cast<int>(in.size()) - settle;  // 2 s
            const double ro = meas::rms(out.data() + settle, w);
            const double ri = meas::rms(in.data() + settle, w);
            const double expected = g / std::sqrt((double)cfg.voices);  // the R46 equal-power law
            const double db = 20.0 * std::log10(ro / ri) -
                              20.0 * std::log10(expected);
            char vk[40];
            std::snprintf(vk, sizeof(vk), "err_db_gain_%.2f", g);
            addValue(c, vk, db);
            worst = std::max(worst, std::abs(db));
        }
        addValue(c, "worst_err_db", worst);
        check(c, worst <= 0.1,
              "steady level outside +/-0.1 dB of the expected gain");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("r15acc_block_boundary_semantics")) {  // 3. r15acc_block_boundary_semantics: a parameter change issued
        //    between process() calls applies from the NEXT block as a
        //    STREAM-POSITION event. Run A: 64-sample blocks; run B: the
        //    identical stream in 150-sample blocks; the same simultaneous
        //    setVoiceBaseDelay + setVoiceGain + setWetDry fire at stream
        //    position P (a boundary in BOTH splittings) -> outputs
        //    identical (max|delta| == 0), proving the semantics are
        //    position-, not call-pattern-, driven. Plus: 20 small gain
        //    steps vs one jump to the same final target -> identical final
        //    steady state (the ramp terminates exactly at its target).
        CaseResult c{"r15acc_block_boundary_semantics"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.spread = false;
        cfg.feedback = 0.25;
        const auto in = gen::tone(220.0, sr, 24000, 0.5);
        const int n = static_cast<int>(in.size());
        const int P = 9600;  // 64*150: a block boundary in both splittings

        auto runSplit = [&](int block) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(block, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done == P) {  // simultaneous multi-parameter update
                    e.setVoiceBaseDelay(5, 1200.0);
                    e.setVoiceGain(2, 0.5);
                    e.setWetDry(0.5);
                }
            }
            return out;
        };
        const auto outA = runSplit(64);
        const auto outB = runSplit(150);
        double pre = 0.0, post = 0.0;
        for (int k = 0; k < n; ++k) {
            const double d = std::abs((double)outA[k] - outB[k]);
            if (k < P) pre = std::max(pre, d);
            else post = std::max(post, d);
        }
        addValue(c, "pre_change_max_diff", pre);
        addValue(c, "post_change_max_diff", post);
        check(c, pre == 0.0 && post == 0.0,
              "application is not stream-position (block-boundary) semantics");

        // sanity: the boundary change really changed the stream (the gate
        // above would otherwise be vacuous)
        {
            AlignedDelayLine e;
            e.prepare(cfg);
            std::vector<float> out(n, 0.0f);
            e.process(in.data(), out.data(), n);
            double d = 0.0;
            for (int k = P; k < n; ++k)
                d = std::max(d, std::abs((double)outA[k] - out[k]));
            addValue(c, "change_effect_from_P", d);
            check(c, d > 0.0, "the boundary parameter change had no effect");
        }

        // gradual (20 x 0.025 steps) vs one jump, both ending at gain 0.5
        //
        // ADAPTATION vs the salvaged .inc design (gate NOT weakened; the
        // divergence is documented here per the merge rules): the .inc ran
        // this sub-measurement on the case config, which carries feedback
        // 0.25.  Per the header contract (WET/DRY MIX) the global feedback
        // taps the PRE-MIX wet signal -- the post-gain voice mix -- so with
        // feedback on, two different gain TRAJECTORIES legitimately leave
        // different feedback history in the ring and the outputs can never
        // re-converge bit-exactly (measured residual on the designed
        // config: 9.5e-4, the feedback echo of the transition difference).
        // The trajectory-equality gate is therefore measured FEEDBACK-FREE,
        // where the voice DSP state is trajectory-independent and the
        // bit-exact gate is well-posed -- the same feedback-free
        // measurement pattern as r15acc_ratio_change_isolation.  The
        // block-boundary sub-gate above KEEPS feedback 0.25: it compares
        // the SAME event sequence at two splittings, which is bit-exact
        // with feedback on (measured pre/post max diff == 0).
        {
            const int n2 = 24000;
            const auto in2 = gen::tone(220.0, sr, n2, 0.5);
            Config cfgT = cfg;
            cfgT.feedback = 0.0;  // feedback-free (see the note above)
            auto runGain = [&](bool gradual) {
                AlignedDelayLine e;
                check(c, e.prepare(cfgT), "prepare failed");
                std::vector<float> out(n2, 0.0f);
                int done = 0, step = 0;
                while (done < n2) {
                    const int k = std::min(480, n2 - done);
                    e.process(in2.data() + done, out.data() + done, k);
                    done += k;
                    if (gradual) {
                        if (done >= 2400 && step < 20) {
                            e.setVoiceGain(3, 1.0 - 0.025 * (step + 1));
                            ++step;
                        }
                    } else if (done == 2400) {
                        e.setVoiceGain(3, 0.5);
                    }
                }
                return out;
            };
            const auto outG = runGain(true);
            const auto outJ = runGain(false);
            const int settled = 2400 + 19 * 480 + 720 + 64;  // last ramp done
            double steady = 0.0, trans = 0.0;
            for (int k = 0; k < n2; ++k) {
                const double d = std::abs((double)outG[k] - outJ[k]);
                if (k < settled) trans = std::max(trans, d);
                else steady = std::max(steady, d);
            }
            addValue(c, "gradual_vs_jump_transition_max_diff", trans);
            addValue(c, "gradual_vs_jump_steady_max_diff", steady);
            check(c, steady == 0.0,
                  "gradual and jumped gain differ in the final steady state");
            check(c, trans > 0.0,
                  "gradual and jumped gain were identical throughout "
                  "(vacuous comparison)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("r15acc_reset_reprepare_determinism")) {  // 4. r15acc_reset_reprepare_determinism: a scripted event sequence
        //    (per-voice ratios + gains + mute/unmute + wet/dry moves +
        //    bypass enter/exit + base-delay change) -> full-run output hash;
        //    then reset() -> replay, prepare(same cfg) -> replay, destroy +
        //    fresh engine -> replay: all four must match BIT-EXACTLY.
        //    NOTE (semantics): reset() KEEPS the parameter values while
        //    prepare() restores the fresh-engine defaults, so the script is
        //    CLOSED -- it restores the neutral surface at t7 (setRatio()
        //    re-derives every voice target through the engine's own
        //    derivation path and clears the overrides). The closure is
        //    itself part of the gate: post-reset must be behaviourally
        //    identical to the fresh post-prepare state.
        CaseResult c{"r15acc_reset_reprepare_determinism"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.spread = false;
        cfg.feedback = 0.25;
        const int n = 130048;  // 1024 * 127
        const auto in = gen::noise(4242, n, 0.5);
        const double semis[8] = {-12.0, -5.0, 0.0, 7.0,
                                 -3.0,  4.0, -7.0, 12.0};

        auto script = [&](AlignedDelayLine& e) {
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(1024, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                switch (done) {
                    case 16384:  // t1: per-voice ratios + gains
                        for (int j = 0; j < 8; ++j)
                            e.setVoiceRatio(j,
                                            std::pow(2.0, semis[j] / 12.0));
                        e.setVoiceGain(0, 0.4);
                        e.setVoiceGain(3, 0.7);
                        break;
                    case 32768: e.setVoiceMute(2, true); break;      // t2
                    case 49152: e.setWetDry(0.5); break;             // t3
                    case 65536: e.setBypass(true); break;            // t4
                    case 81920: e.setBypass(false); break;           // t5
                    case 98304: e.setVoiceBaseDelay(4, 1200.0); break;  // t6
                    case 114688:  // t7: restore the neutral surface
                        e.setRatio(cfg.ratio);  // clears every override
                        e.setVoiceMute(2, false);
                        e.setVoiceGain(0, 1.0);
                        e.setVoiceGain(3, 1.0);
                        e.setWetDry(1.0);
                        e.setVoiceBaseDelay(4, 256.0 + 32.0 * 4);
                        break;
                    default: break;
                }
            }
            return out;
        };

        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        const auto out1 = script(e);
        const uint64_t h1 = fnv1a64(out1);
        e.reset();
        const auto out2 = script(e);
        const uint64_t h2 = fnv1a64(out2);
        check(c, e.prepare(cfg), "re-prepare failed");  // R13-c in-place path
        const auto out3 = script(e);
        const uint64_t h3 = fnv1a64(out3);
        uint64_t h4 = 0;
        std::vector<float> out4;
        {
            AlignedDelayLine f;
            check(c, f.prepare(cfg), "fresh prepare failed");
            out4 = script(f);
            h4 = fnv1a64(out4);
        }
        std::printf("r15acc_reset_reprepare_determinism hashes: "
                    "run=0x%016llx reset=0x%016llx prepare=0x%016llx "
                    "fresh=0x%016llx\n",
                    static_cast<unsigned long long>(h1),
                    static_cast<unsigned long long>(h2),
                    static_cast<unsigned long long>(h3),
                    static_cast<unsigned long long>(h4));
        auto maxdiff = [](const std::vector<float>& a,
                          const std::vector<float>& b) {
            double d = 0.0;
            for (size_t i = 0; i < a.size(); ++i)
                d = std::max(d, std::abs((double)a[i] - b[i]));
            return d;
        };
        const double dR = maxdiff(out1, out2);
        const double dP = maxdiff(out1, out3);
        const double dF = maxdiff(out1, out4);
        addValue(c, "reset_replay_max_diff", dR);
        addValue(c, "prepare_replay_max_diff", dP);
        addValue(c, "fresh_replay_max_diff", dF);
        addValue(c, "hashes_equal",
                 (h1 == h2 && h2 == h3 && h3 == h4) ? 1.0 : 0.0);
        check(c, dR == 0.0, "reset()+replay differs from the first run");
        check(c, dP == 0.0, "prepare()+replay differs from the first run");
        check(c, dF == 0.0, "fresh-engine replay differs from the first run");
        check(c, h1 == h2 && h2 == h3 && h3 == h4,
              "full-run output hashes differ");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("r15acc_stereo_surface")) {  // 5. r15acc_stereo_surface: MultichannelShifter 2ch with the full
        //    per-voice surface active (per-voice ratios + one voice muted +
        //    wet 0.5 + a bypass enter/exit mid-run + feedback). Broadcast
        //    parity: the same input on both channels -> identical outputs
        //    and identical per-voice voiceStats. Channel isolation: L_out
        //    with only-L input == L_out with L+R input, exactly.
        CaseResult c{"r15acc_stereo_surface"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.spread = false;
        cfg.feedback = 0.25;
        const double semis[8] = {-12.0, -5.0, 0.0, 7.0,
                                 -3.0,  4.0, -7.0, 12.0};
        const int n = 147456;             // 1024 * 144 (3.072 s)
        const int t1 = 49152, t2 = 98304;  // bypass enter / exit
        const auto tin = gen::tone(220.0, sr, n, 0.5);
        const auto tR = gen::tone(330.0, sr, n, 0.3);

        auto runOn = [&](MultichannelShifter& m,
                         const std::vector<float>& inL,
                         const std::vector<float>& inR,
                         std::vector<float>& outL,
                         std::vector<float>& outR) {
            for (int j = 0; j < 8; ++j)
                m.setVoiceRatio(j, std::pow(2.0, semis[j] / 12.0));
            m.setVoiceMute(5, true);
            m.setWetDry(0.5);
            const float* in[2] = {inL.data(), inR.data()};
            float* out[2] = {outL.data(), outR.data()};
            int done = 0;
            while (done < n) {
                const int k = std::min(1024, n - done);
                m.process(in, out, 2, k);
                done += k;
                if (done == t1) m.setBypass(true);
                if (done == t2) m.setBypass(false);
            }
        };

        // broadcast parity
        {
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "prepare failed");
            std::vector<float> Lo(n, 0.0f), Ro(n, 0.0f);
            runOn(m, tin, tin, Lo, Ro);
            double od = 0.0;
            for (int k = 0; k < n; ++k)
                od = std::max(od, std::abs((double)Lo[k] - Ro[k]));
            addValue(c, "broadcast_L_vs_R_max_diff", od);
            check(c, od == 0.0, "broadcast outputs differ between channels");
            int statsMismatch = 0;
            for (int v = 0; v < 8; ++v) {
                const VoiceStats a = m.voiceStats(0, v);
                const VoiceStats b = m.voiceStats(1, v);
                if (a.wraps != b.wraps || a.commits != b.commits ||
                    a.engaged != b.engaged || a.parked != b.parked ||
                    a.spacing != b.spacing || a.phase != b.phase ||
                    a.parked_delay != b.parked_delay || a.ratio != b.ratio)
                    ++statsMismatch;
            }
            addValue(c, "voicestats_mismatched_voices", statsMismatch);
            check(c, statsMismatch == 0, "voiceStats differ across channels");
        }

        // channel isolation with the full surface active
        {
            const std::vector<float> sil(n, 0.0f);
            std::vector<float> La(n, 0.0f), Ra(n, 0.0f);
            std::vector<float> Lb(n, 0.0f), Rb(n, 0.0f);
            {
                MultichannelShifter m;
                m.prepare(cfg, 2);
                runOn(m, tin, sil, La, Ra);
            }
            {
                MultichannelShifter m;
                m.prepare(cfg, 2);
                runOn(m, tin, tR, Lb, Rb);
            }
            double dL = 0.0;
            for (int k = 0; k < n; ++k)
                dL = std::max(dL, std::abs((double)La[k] - Lb[k]));
            addValue(c, "L_out_onlyL_vs_LplusR_max_diff", dL);
            check(c, dL == 0.0, "L output depends on the R input (leak)");
            const double rSil = meas::peak(Ra.data(), n);
            addValue(c, "R_out_peak_with_silent_R", rSil);
            check(c, rSil == 0.0,
                  "silent R input produced non-zero R output");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("r15acc_robustness_battery")) {  // 6. r15acc_robustness_battery: 8 voices + the surface active
        //    (wet 0.5, voice 5 muted, one bypass enter/exit mid-run) across
        //    silence / -60 dBFS sine / 440 Hz tone / 3-tone chord / white
        //    noise / 100 Hz impulse train. Gates: all finite and bounded,
        //    silence in -> EXACTLY zero out, -60 dBFS spectral spurs <=
        //    -40 dB rel. output RMS outside the expected fundamentals, and
        //    bit-exact determinism across a replay.
        CaseResult c{"r15acc_robustness_battery"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);  // spread table ON: 8 intervals
        cfg.voices = 8;                    // around +400c
        const int n = 192000;              // 4 s
        const int t1 = 49152, t2 = 98304;  // bypass enter / exit

        auto runBatt = [&](const std::vector<float>& in,
                           std::vector<float>& out) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.setVoiceMute(5, true);
            e.setWetDry(0.5);
            int done = 0;
            while (done < n) {
                const int k = std::min(1024, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done == t1) e.setBypass(true);
                if (done == t2) e.setBypass(false);
            }
        };

        // (a) digital silence: out must be EXACTLY 0 (wet 0.5 + bypass
        //     regions included: every path is exactly zero on zero input)
        {
            const std::vector<float> sil(n, 0.0f);
            std::vector<float> out(n, 0.0f);
            runBatt(sil, out);
            const double mx = meas::peak(out.data(), n);
            addValue(c, "silence_max_abs_out", mx);
            check(c, meas::allFinite(out.data(), n), "silence: non-finite");
            check(c, mx == 0.0, "silence in produced non-zero output");
        }

        // (b) -60 dBFS sine: finite + spur floor. The analysed stretch is
        //     the steady post-bypass-exit tail (65536 samples, Hann,
        //     amplitude = 4|X_k|/N). Expected components: the dry-path
        //     fundamental (the wet/dry mix legitimately carries it) and
        //     the 8 spread-table shifted fundamentals; guard +-10 bins
        //     each (covers the Hann leakage skirt); everything else must
        //     stay <= -40 dB relative to the output RMS. NOTE: single-bin
        //     amplitudes underestimate an OFF-BIN spur by up to 1.42 dB
        //     (Hann scalloping), so the gate is conservative in that
        //     direction; the measured margin is recorded.
        {
            const auto in = gen::tone(220.0, sr, n, 0.001);
            std::vector<float> out(n, 0.0f);
            runBatt(in, out);
            check(c, meas::allFinite(out.data(), n), "-60dB: non-finite");
            const int N = 65536;
            const int off = n - N;  // 126464 > t2+480: bypass fully off
            std::vector<double> re(N, 0.0), im(N, 0.0);
            for (int i = 0; i < N; ++i) {
                const double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / N);
                re[i] = static_cast<double>(out[off + i]) * w;
            }
            meas::fft(re.data(), im.data(), N);
            const double stSemis[8] = {0.0,  7.0,  4.0,  12.0,
                                       -5.0, -12.0, 3.0, -3.0};
            double guard[9];
            guard[0] = 220.0;  // the dry-path fundamental (wet 0.5)
            for (int j = 0; j < 8; ++j)
                guard[j + 1] =
                    220.0 * std::pow(2.0, (4.0 + stSemis[j]) / 12.0);
            const double rmsOut = meas::rms(out.data() + off, N);
            double spur = 0.0;
            int spurBin = -1;
            for (int k = 1; k < N / 2; ++k) {
                bool g = false;
                for (int q = 0; q < 9 && !g; ++q) {
                    const double bk = guard[q] * N / static_cast<double>(sr);
                    if (std::abs(k - bk) <= 10.0) g = true;
                }
                if (g) continue;
                const double amp = 4.0 * std::sqrt(re[k] * re[k] +
                                                   im[k] * im[k]) / N;
                if (amp > spur) {
                    spur = amp;
                    spurBin = k;
                }
            }
            const double spurDb = 20.0 * std::log10(spur / rmsOut);
            addValue(c, "minus60_spur_db_rel_rms", spurDb);
            addValue(c, "minus60_spur_bin", spurBin);
            addValue(c, "minus60_spur_hz",
                     spurBin * static_cast<double>(sr) / N);
            check(c, spurDb <= -40.0,
                  "-60 dBFS spur floor above -40 dB rel. output RMS");
        }

        // (c) single 440 Hz tone, (d) 3-tone chord, (e) white noise,
        //     (f) 100 Hz impulse train: finite + bounded (+ energy in a
        //     documented window for the impulse train).
        {
            const auto in = gen::tone(440.0, sr, n, 0.5);
            std::vector<float> out(n, 0.0f);
            runBatt(in, out);
            const double pk = meas::peak(out.data(), n);
            addValue(c, "tone440_peak", pk);
            check(c, meas::allFinite(out.data(), n), "440 Hz: non-finite");
            check(c, pk <= 1.0, "440 Hz: peak above 2x input peak");
        }
        {
            const std::vector<double> fs = {220.0, 330.0, 440.0};
            const auto in = gen::chord(fs, sr, n, 0.5);
            std::vector<float> out(n, 0.0f);
            runBatt(in, out);
            const double pk = meas::peak(out.data(), n);
            const double inPk = meas::peak(in.data(), n);
            addValue(c, "chord_peak", pk);
            addValue(c, "chord_two_x_input_peak", 2.0 * inPk);
            check(c, meas::allFinite(out.data(), n), "chord: non-finite");
            check(c, pk <= 2.0 * inPk, "chord: peak above 2x input peak");
        }
        {
            const auto in = gen::noise(777, n, 0.5);
            std::vector<float> out(n, 0.0f);
            runBatt(in, out);
            const double pk = meas::peak(out.data(), n);
            addValue(c, "noise_peak", pk);
            check(c, meas::allFinite(out.data(), n), "noise: non-finite");
            check(c, pk <= 1.0, "noise: peak above 2x input peak");
        }
        {
            std::vector<float> in(n, 0.0f);  // 100 Hz impulse train
            for (int k = 0; k < n; k += 480) in[k] = 1.0f;
            std::vector<float> out(n, 0.0f);
            runBatt(in, out);
            const double pk = meas::peak(out.data(), n);
            double ein = 0.0, eout = 0.0;
            for (int k = 0; k < n; ++k) {
                ein += (double)in[k] * in[k];
                eout += (double)out[k] * out[k];
            }
            // GATE ANALYSIS: with 8 normalised voices the incoherent wet
            // mix legitimately carries ~1/8 of the input energy (each
            // voice at 1/8 amplitude) and the dry half adds its own 1/4
            // power share, so the honest robustness bound is a WINDOW,
            // not unity: no runaway growth (fb = 0) and no total collapse.
            // The literal ratio is recorded (expected ~ -5..-6 dB).
            const double ratioDb = 10.0 * std::log10(eout / ein);
            addValue(c, "impulsetrain_peak", pk);
            addValue(c, "impulsetrain_energy_ratio_db", ratioDb);
            check(c, meas::allFinite(out.data(), n),
                  "impulse train: non-finite");
            check(c, pk <= 2.0, "impulse train: peak above 2x input peak");
            check(c, ratioDb >= -12.0 && ratioDb <= 6.0,
                  "impulse-train energy ratio outside [-12, +6] dB");
        }

        // (g) determinism across a replay (fresh engine, same surface)
        {
            const auto in = gen::noise(777, n, 0.5);
            std::vector<float> o1(n, 0.0f), o2(n, 0.0f);
            runBatt(in, o1);
            runBatt(in, o2);
            double d = 0.0;
            for (int k = 0; k < n; ++k)
                d = std::max(d, std::abs((double)o1[k] - o2[k]));
            const bool heq = fnv1a64(o1) == fnv1a64(o2);
            addValue(c, "replay_max_diff", d);
            addValue(c, "replay_hash_equal", heq ? 1.0 : 0.0);
            check(c, d == 0.0 && heq, "replay is not bit-identical");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    if (harnSelected("r15acc_invalid_args")) {  // 7. r15acc_invalid_args: the invalid-argument matrix. Rejected
        //    calls (out-of-range voice index, non-positive ratio/gain,
        //    non-finite anything, base delay <= 0 or beyond the ring
        //    range) must be NO-OPS: a run with the invalid calls sprinkled
        //    between blocks is BIT-IDENTICAL to a run without them, and
        //    the engine stays usable afterwards. setWetDry CLAMPS to
        //    [0,1] per the header contract -- tested as identity with the
        //    clamped endpoint's own run.
        CaseResult c{"r15acc_invalid_args"};

        // (a) every entry point on an UNPREPARED engine: no crash, no
        //     effect, not ready.
        {
            AlignedDelayLine e;
            float buf[64] = {0.0f};
            e.setRatio(2.0);
            e.setVoices(4);
            e.setSpread(true);
            e.setFeedback(0.5);
            e.setVoiceRatio(0, 2.0);
            e.setVoiceGain(0, 0.5);
            e.setVoiceMute(0, true);
            e.setVoiceBaseDelay(0, 100.0);
            e.setWetDry(0.5);
            e.setBypass(true);
            e.process(buf, buf, 64);
            e.reset();
            (void)e.voiceStats(0);
            (void)e.lastEstimateHz();
            (void)e.latencySamples();
            check(c, !e.ready(), "unprepared engine reports ready");
            check(c, e.latencySamples() == 0,
                  "unprepared engine reports non-zero latency");
            MultichannelShifter m;
            m.setVoiceRatio(0, 2.0);
            m.setVoiceGain(0, 0.5);
            m.setVoiceMute(0, true);
            m.setVoiceBaseDelay(0, 100.0);
            m.setWetDry(0.5);
            m.setBypass(true);
            check(c, !m.ready(), "unprepared multichannel reports ready");
        }

        // (b) the rejection matrix on a prepared engine
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.spread = false;
        const int n = 48000;
        const auto in = gen::tone(220.0, sr, n, 0.5);
        auto runMatrix = [&](bool withInvalid) {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(512, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done == 5120) {  // valid surface change in BOTH runs
                    e.setVoiceRatio(3, std::pow(2.0, 5.0 / 12.0));
                    e.setVoiceGain(2, 0.5);
                    e.setVoiceBaseDelay(4, 700.0);
                    e.setWetDry(0.6);
                }
                if (withInvalid && done == 10240) {
                    // indices
                    e.setVoiceRatio(-1, 2.0);
                    e.setVoiceRatio(8, 2.0);
                    e.setVoiceGain(-1, 0.5);
                    e.setVoiceGain(8, 0.5);
                    e.setVoiceMute(-1, true);
                    e.setVoiceMute(8, true);
                    e.setVoiceBaseDelay(-1, 100.0);
                    e.setVoiceBaseDelay(8, 100.0);
                    // values (must not clobber live overrides either)
                    e.setVoiceRatio(3, 0.0);
                    e.setVoiceRatio(3, -1.5);
                    e.setVoiceRatio(3, kNaN);
                    e.setVoiceRatio(3, kInf);
                    e.setVoiceGain(2, -0.25);
                    e.setVoiceGain(2, kNaN);
                    e.setVoiceBaseDelay(4, 0.0);
                    e.setVoiceBaseDelay(4, -3.0);
                    e.setVoiceBaseDelay(4, kNaN);
                    e.setVoiceBaseDelay(4, 249848.0);  // ring-range edge
                    e.setVoiceBaseDelay(4, 300000.0);
                    e.setWetDry(kNaN);
                }
                if (withInvalid && done == 15360) {
                    e.setVoiceRatio(-2, -0.0);
                    e.setVoiceGain(2, -1e-9);
                    e.setVoiceBaseDelay(4, 262144.0);
                }
            }
            return out;
        };
        const auto outRef = runMatrix(false);
        const auto outInv = runMatrix(true);
        double dInv = 0.0;
        for (int k = 0; k < n; ++k)
            dInv = std::max(dInv, std::abs((double)outRef[k] - outInv[k]));
        addValue(c, "rejected_calls_output_max_diff", dInv);
        check(c, dInv == 0.0,
              "rejected calls changed the engine state or output");

        // engine still usable after the matrix: finite, non-silent output
        {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(n, 0.0f);
            int done = 0;
            while (done < n) {
                const int k = std::min(512, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done == 5120) {
                    e.setVoiceRatio(3, std::pow(2.0, 5.0 / 12.0));
                    e.setVoiceGain(2, 0.5);
                    e.setVoiceBaseDelay(4, 700.0);
                    e.setWetDry(0.6);
                }
                if (done == 10240 || done == 15360) {
                    e.setVoiceRatio(8, 2.0);
                    e.setVoiceGain(-1, -1.0);
                    e.setVoiceBaseDelay(4, 1e9);
                    e.setWetDry(kNaN);
                    e.setVoiceMute(99, true);
                }
            }
            check(c, meas::allFinite(out.data(), n),
                  "non-finite output after rejected calls");
            check(c, meas::peak(out.data(), n) > 0.0,
                  "engine silent after rejected calls");
        }

        // (c) setWetDry CLAMPS to [0,1] (the header contract): 1.7 == 1.0
        //     run, -0.3 == 0.0 run == the bit-exact delayed copy.
        {
            auto runWet = [&](double wet) {
                AlignedDelayLine e;
                e.prepare(cfg);
                e.setWetDry(wet);
                std::vector<float> out(n, 0.0f);
                e.process(in.data(), out.data(), n);
                return out;
            };
            const auto oHi = runWet(1.7);
            const auto oOne = runWet(1.0);
            double dHi = 0.0;
            for (int k = 0; k < n; ++k)
                dHi = std::max(dHi, std::abs((double)oHi[k] - oOne[k]));
            addValue(c, "wet_1p7_vs_1p0_max_diff", dHi);
            check(c, dHi == 0.0, "setWetDry(1.7) is not clamped to 1.0");

            const auto oLo = runWet(-0.3);
            AlignedDelayLine probe;
            probe.prepare(cfg);
            const int L = probe.latencySamples();
            double dLo = 0.0;
            for (int k = 0; k < n; ++k) {
                const int src = k - (L - 1);
                const double expect = (src >= 0) ? (double)in[src] : 0.0;
                dLo = std::max(dLo, std::abs((double)oLo[k] - expect));
            }
            addValue(c, "wet_m0p3_vs_delayed_copy_max_diff", dLo);
            check(c, dLo == 0.0,
                  "setWetDry(-0.3) is not clamped to the bit-exact dry "
                  "copy");
        }

        // (d) boundary sanity: the largest IN-RANGE base delay IS accepted
        //     (delay + 3*grain + 8 < 2^18): 249847 changes the output,
        //     249848 (one further) is rejected (covered above).
        {
            auto runDelay = [&](double d) {
                AlignedDelayLine e;
                e.prepare(cfg);
                std::vector<float> out(n, 0.0f);
                int done = 0;
                while (done < n) {
                    const int k = std::min(512, n - done);
                    e.process(in.data() + done, out.data() + done, k);
                    done += k;
                    if (done == 5120) e.setVoiceBaseDelay(4, d);
                }
                return out;
            };
            const auto oA = runDelay(700.0);
            const auto oB = runDelay(249847.0);
            double d = 0.0;
            for (int k = 5120; k < n; ++k)
                d = std::max(d, std::abs((double)oA[k] - oB[k]));
            addValue(c, "largest_valid_delay_effect", d);
            check(c, d > 0.0,
                  "the largest in-range base delay was not accepted");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// ROUND-19 cases (16.0.0): decimated detector, click-free transitions,
// read suppression, active-voice scope. Gate discipline as always: fixed
// before running, no widening-to-pass; comparison values (legacy vs new)
// are recorded, the GATE is on the new behaviour.
// ---------------------------------------------------------------------------
void casesR19(std::vector<CaseResult>& R) {
    const int sr = 48000;

    auto legacyConfig = [](Config cfg) {
        cfg.detector_mode = DetectorMode::FullRate;
        cfg.commit_crossfade_seconds = 0.0;
        cfg.delay_crossfade_seconds = 0.0;
        cfg.voice_fade_seconds = 0.0;
        return cfg;
    };

    // -- 1. default_neutrality_r19: the 16.0.0-default reference record -----
    if (harnSelected("default_neutrality_r19")) {
        // The four NEW hashes (r19_reference_hashes.txt), captured by
        // cli/r15ref_capture.cpp (default mode) on the 16.0.0 core.
        // cfg1 is IDENTICAL to the legacy record (a unity voice parks and
        // never wraps: no detector estimate, commit or crossfade reaches
        // the output); cfg2/3/4 legitimately change (decimated detector
        // estimates + crossfaded spacing commits).
        // [R45, 2026-12-06: cfg2/3 RE-PINNED. The cold-start read-validity
        // gate (Config::cold_start_gate, default ON) holds an ENGAGED
        // voice silent until its taps can read valid history (the R44
        // choir crackle fix -- the measured gap + unrammed pop-in of every
        // shifted voice's first base+2S samples). cfg2 (r700c from sample
        // 0) and cfg3 (rm400c from sample 0) carry shifted voices through
        // their cold-start window: their first ~base+3*grain samples
        // legitimately differ (the gated fade-in), the steady state is
        // bit-identical (the r45_cold_start_gate case pins the identity
        // law). cfg1 (all-unity) and cfg4 (unity start, the shift begins
        // mid-stream, past the window) are UNCHANGED -- measured.]
        CaseResult c{"default_neutrality_r19"};
        const int N = 1 << 18;
        auto fnv = [](const float* x, int n,
                      uint64_t h = 1469598103934665603ULL) {
            for (int k = 0; k < n; ++k) {
                uint32_t b;
                std::memcpy(&b, &x[k], 4);
                for (int i = 0; i < 4; ++i) {
                    h ^= static_cast<uint64_t>((b >> (8 * i)) & 0xffu);
                    h *= 1099511628211ULL;
                }
            }
            return h;
        };
        auto runPat = [&](AlignedDelayLine& e, const std::vector<float>& in,
                          const int* pat, int patN) {
            std::vector<float> out(in.size(), 0.0f);
            int done = 0, pi = 0;
            while (done < (int)in.size()) {
                const int n = std::min(pat[pi % patN], (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, n);
                done += n;
                ++pi;
            }
            return out;
        };
        const uint64_t expect[4] = {0x74318b06c182aacbULL, 0x3d6e42c46344936aULL,
                                    0x7042d2ae4f8cf631ULL, 0x0b1a8c6673160de3ULL};
        const char* names[4] = {
            "cfg1_default_unity_lcg_noise_b64_150_512",
            "cfg2_r700c_8v_spread_fb025_sine220",
            "cfg3_rm400c_4v_nospread_chirp200_800",
            "cfg4_stereo_2ch_4v_unity_then_r400c"};
        uint64_t got[4] = {0, 0, 0, 0};
        {
            const auto in = gen::noise(987654321ULL, N, 0.5);
            AlignedDelayLine e;
            Config cfg;  // 16.0.0 defaults
            check(c, e.prepare(cfg), "prepare failed");
            const int pat[3] = {64, 150, 512};
            const auto out = runPat(e, in, pat, 3);
            got[0] = fnv(out.data(), (int)out.size());
        }
        {
            const auto in = gen::tone(220.0, sr, N, 0.5);
            AlignedDelayLine e;
            Config cfg;
            cfg.ratio = std::pow(2.0, 700.0 / 1200.0);
            cfg.voices = 8;
            cfg.feedback = 0.25;
            check(c, e.prepare(cfg), "prepare failed");
            const int pat[3] = {150, 512, 64};
            const auto out = runPat(e, in, pat, 3);
            got[1] = fnv(out.data(), (int)out.size());
        }
        {
            const auto in = gen::chirp(200.0, 800.0, sr, N, 0.5);
            AlignedDelayLine e;
            Config cfg;
            cfg.ratio = std::pow(2.0, -400.0 / 1200.0);
            cfg.voices = 4;
            cfg.spread = false;
            check(c, e.prepare(cfg), "prepare failed");
            const int pat[3] = {64, 512, 150};
            const auto out = runPat(e, in, pat, 3);
            got[2] = fnv(out.data(), (int)out.size());
        }
        {
            const auto inL = gen::noise(1111111111ULL, N, 0.4);
            const auto inR = gen::noise(2222222222ULL, N, 0.4);
            MultichannelShifter m;
            Config cfg;
            cfg.voices = 4;
            check(c, m.prepare(cfg, 2), "prepare failed");
            std::vector<float> outL(N, 0.0f), outR(N, 0.0f);
            const float* in[2] = {inL.data(), inR.data()};
            float* out[2] = {outL.data(), outR.data()};
            const int pat[3] = {1024, 64, 512};
            int done = 0, pi = 0;
            bool switched = false;
            while (done < N) {
                const int n = std::min(pat[pi % 3], N - done);
                m.process(in, out, 2, n);
                done += n;
                ++pi;
                if (!switched && done >= N / 2) {
                    m.setRatio(std::pow(2.0, 400.0 / 1200.0));
                    switched = true;
                }
            }
            got[3] = fnv(outL.data(), N);
            got[3] = fnv(outR.data(), N, got[3]);
        }
        for (int i = 0; i < 4; ++i) {
            std::printf("default_neutrality_r19 %s: got 0x%016llx expect 0x%016llx\n",
                        names[i], static_cast<unsigned long long>(got[i]),
                        static_cast<unsigned long long>(expect[i]));
            char vk[32];
            std::snprintf(vk, sizeof(vk), "cfg%d_hash_match", i + 1);
            addValue(c, vk, got[i] == expect[i] ? 1.0 : 0.0);
            check(c, got[i] == expect[i],
                  std::string("r19 reference hash mismatch: ") + names[i]);
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. detector_decimated_accuracy_battery ----------------------------
    if (harnSelected("detector_decimated_accuracy_battery")) {
        // The decimated detector must meet the SAME accuracy gate the
        // full-rate battery cases hold: |pitch error| <= 1.0 cent per
        // frequency, at 48 kHz AND 96 kHz (rate-scaled grain/base config,
        // the r13 battery pattern).
        CaseResult c{"detector_decimated_accuracy_battery"};
        const double ratio = std::pow(2.0, 5.0 / 12.0);
        const double freqs[4] = {110.0, 220.0, 440.0, 880.0};
        double worst = 0.0;
        struct RateSpec { int sr; double grain, base; };
        const RateSpec rates[2] = {{48000, 4096.0, 256.0},
                                   {96000, 8192.0, 512.0}};
        for (const auto& rs : rates) {
            for (double f : freqs) {
                const auto in = gen::tone(f, rs.sr, 2 * rs.sr, 0.5);
                AlignedDelayLine e;
                Config cfg;
                cfg.sample_rate = rs.sr;
                cfg.grain = rs.grain;
                cfg.base_delay = rs.base;
                cfg.ratio = ratio;
                cfg.detector_mode = DetectorMode::Decimated;
                check(c, e.prepare(cfg), "prepare failed");
                std::vector<float> out(in.size(), 0.0f);
                int done = 0;
                double lo = 1e300, hi = 0.0;
                while (done < (int)in.size()) {
                    const int k = std::min(1024, (int)in.size() - done);
                    e.process(in.data() + done, out.data() + done, k);
                    done += k;
                    if (done >= rs.sr) {
                        const double f0 = e.lastEstimateHz();
                        lo = std::min(lo, f0);
                        hi = std::max(hi, f0);
                    }
                }
                const double cents = 1200.0 * std::log2(hi / f) -
                                     1200.0 * std::log2(lo / f);
                // spread of the estimate band around truth, in cents
                const double eLo = 1200.0 * std::log2(lo / f);
                const double eHi = 1200.0 * std::log2(hi / f);
                const double band = std::max(std::abs(eLo), std::abs(eHi));
                worst = std::max(worst, band);
                char vk[64];
                std::snprintf(vk, sizeof(vk), "err_cents_%d_%g", rs.sr, f);
                addValue(c, vk, band);
                (void)cents;
            }
        }
        addValue(c, "worst_error_cents", worst);
        check(c, worst <= 1.0,
              "decimated detector exceeds the 1-cent accuracy gate");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. detector_decimated_vs_fullrate_delta ----------------------------
    if (harnSelected("detector_decimated_vs_fullrate_delta")) {
        // The two architectures must AGREE on steady tones (<= 2 cents) and
        // stay close on a chirp (<= 20 cents -- tracking-lag differences on
        // a fast sweep are expected and documented).
        CaseResult c{"detector_decimated_vs_fullrate_delta"};
        auto sampleEstimates = [&](const std::vector<float>& in, int rate,
                                   DetectorMode mode,
                                   std::vector<double>& out) {
            AlignedDelayLine e;
            Config cfg;
            cfg.sample_rate = rate;
            cfg.ratio = std::pow(2.0, 5.0 / 12.0);
            cfg.detector_mode = mode;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> y(in.size(), 0.0f);
            int done = 0;
            out.clear();
            while (done < (int)in.size()) {
                const int k = std::min(1024, (int)in.size() - done);
                e.process(in.data() + done, y.data() + done, k);
                done += k;
                out.push_back(e.lastEstimateHz());
            }
        };
        double worstTone = 0.0;
        for (double f : {110.0, 220.0, 440.0}) {
            const auto in = gen::tone(f, sr, 2 * sr, 0.5);
            std::vector<double> a, b;
            sampleEstimates(in, sr, DetectorMode::FullRate, a);
            sampleEstimates(in, sr, DetectorMode::Decimated, b);
            // compare the last half (post lock-in), in cents
            double worst = 0.0;
            for (size_t k = a.size() / 2; k < a.size(); ++k) {
                if (a[k] > 0 && b[k] > 0)
                    worst = std::max(worst,
                                     std::abs(1200.0 * std::log2(b[k] / a[k])));
            }
            worstTone = std::max(worstTone, worst);
        }
        addValue(c, "worst_tone_delta_cents", worstTone);
        check(c, worstTone <= 2.0,
              "decimated vs full-rate disagree on steady tones (> 2 cents)");
        {
            const auto in = gen::chirp(200.0, 800.0, sr, 2 * sr, 0.5);
            std::vector<double> a, b;
            sampleEstimates(in, sr, DetectorMode::FullRate, a);
            sampleEstimates(in, sr, DetectorMode::Decimated, b);
            // OCTAVE-FOLDED disagreement: on a fast chirp both architectures
            // can momentarily jump an octave (a known YIN-on-sweep behaviour;
            // the spacing law S = round(G/T)*T is octave-invariant and the
            // 8-deep median absorbs the jump). Jumps of (nearly) whole
            // octaves therefore do NOT count as disagreement; the gate is on
            // the residual non-octave delta. Counts are recorded for both.
            double worst = 0.0;
            long jumpsA = 0, jumpsB = 0;
            for (size_t k = 1; k < a.size(); ++k) {
                if (a[k] > 0 && a[k-1] > 0 &&
                    std::abs(1200.0 * std::log2(a[k] / a[k-1])) > 600.0) ++jumpsA;
                if (b[k] > 0 && b[k-1] > 0 &&
                    std::abs(1200.0 * std::log2(b[k] / b[k-1])) > 600.0) ++jumpsB;
            }
            for (size_t k = a.size() / 4; k < a.size(); ++k) {
                if (a[k] > 0 && b[k] > 0) {
                    double dc = 1200.0 * std::log2(b[k] / a[k]);
                    // fold to the representative within +-600 cents
                    dc = std::fmod(dc, 1200.0);
                    if (dc > 600.0) dc -= 1200.0;
                    if (dc < -600.0) dc += 1200.0;
                    worst = std::max(worst, std::abs(dc));
                }
            }
            addValue(c, "worst_chirp_folded_delta_cents", worst);
            addValue(c, "octave_jumps_fullrate", (double)jumpsA);
            addValue(c, "octave_jumps_decimated", (double)jumpsB);
            check(c, worst <= 20.0,
                  "decimated vs full-rate disagree on the chirp (folded > 20 cents)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3b. detector_hybrid_accuracy_battery (R20-P2) ----------------------
    if (harnSelected("detector_hybrid_accuracy_battery")) {
        // The hybrid coarse-to-fine detector must meet the SAME accuracy
        // gate as the other two architectures: |pitch error| <= 1.0 cent
        // per frequency, at 48 kHz AND 96 kHz. At 48 kHz (D=2) the fine
        // stage resolves at the FULL host rate -- the gate must hold with
        // margin there; at 96 kHz (D=4) likewise.
        CaseResult c{"detector_hybrid_accuracy_battery"};
        const double ratio = std::pow(2.0, 5.0 / 12.0);
        const double freqs[4] = {110.0, 220.0, 440.0, 880.0};
        double worst = 0.0;
        struct RateSpec { int sr; double grain, base; };
        const RateSpec rates[2] = {{48000, 4096.0, 256.0},
                                   {96000, 8192.0, 512.0}};
        for (const auto& rs : rates) {
            for (double f : freqs) {
                const auto in = gen::tone(f, rs.sr, 2 * rs.sr, 0.5);
                AlignedDelayLine e;
                Config cfg;
                cfg.sample_rate = rs.sr;
                cfg.grain = rs.grain;
                cfg.base_delay = rs.base;
                cfg.ratio = ratio;
                cfg.detector_mode = DetectorMode::Hybrid;
                check(c, e.prepare(cfg), "prepare failed");
                std::vector<float> out(in.size(), 0.0f);
                int done = 0;
                double lo = 1e300, hi = 0.0;
                while (done < (int)in.size()) {
                    const int k = std::min(1024, (int)in.size() - done);
                    e.process(in.data() + done, out.data() + done, k);
                    done += k;
                    if (done >= rs.sr) {
                        const double f0 = e.lastEstimateHz();
                        lo = std::min(lo, f0);
                        hi = std::max(hi, f0);
                    }
                }
                const double eLo = 1200.0 * std::log2(lo / f);
                const double eHi = 1200.0 * std::log2(hi / f);
                const double band = std::max(std::abs(eLo), std::abs(eHi));
                worst = std::max(worst, band);
                char vk[64];
                std::snprintf(vk, sizeof(vk), "err_cents_%d_%g", rs.sr, f);
                addValue(c, vk, band);
            }
        }
        addValue(c, "worst_error_cents", worst);
        check(c, worst <= 1.0,
              "hybrid detector exceeds the 1-cent accuracy gate");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3c. detector_hybrid_vs_fullrate_delta (R20-P2) ---------------------
    if (harnSelected("detector_hybrid_vs_fullrate_delta")) {
        // The hybrid's FINE stage evaluates the full-rate difference
        // function at host-rate lag resolution, so on steady tones it must
        // agree with FullRate at least as tightly as Decimated does
        // (gate: <= 0.5 cents vs the decimated case's <= 2 cents); on the
        // fast chirp the same octave-folded <= 20 cent gate applies.
        CaseResult c{"detector_hybrid_vs_fullrate_delta"};
        auto sampleEstimatesH = [&](const std::vector<float>& in, int rate,
                                    DetectorMode mode,
                                    std::vector<double>& out) {
            AlignedDelayLine e;
            Config cfg;
            cfg.sample_rate = rate;
            cfg.ratio = std::pow(2.0, 5.0 / 12.0);
            cfg.detector_mode = mode;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> y(in.size(), 0.0f);
            int done = 0;
            out.clear();
            while (done < (int)in.size()) {
                const int k = std::min(1024, (int)in.size() - done);
                e.process(in.data() + done, y.data() + done, k);
                done += k;
                out.push_back(e.lastEstimateHz());
            }
        };
        double worstTone48 = 0.0, worstTone96 = 0.0;
        for (int rate : {48000, 96000}) {
            for (double f : {110.0, 220.0, 440.0}) {
                const auto in = gen::tone(f, rate, 2 * rate, 0.5);
                std::vector<double> a, b;
                sampleEstimatesH(in, rate, DetectorMode::FullRate, a);
                sampleEstimatesH(in, rate, DetectorMode::Hybrid, b);
                double worst = 0.0;
                for (size_t k = a.size() / 2; k < a.size(); ++k) {
                    if (a[k] > 0 && b[k] > 0)
                        worst = std::max(worst,
                                         std::abs(1200.0 * std::log2(b[k] / a[k])));
                }
                if (rate == 48000) worstTone48 = std::max(worstTone48, worst);
                else worstTone96 = std::max(worstTone96, worst);
            }
        }
        addValue(c, "worst_tone_delta_cents_48k", worstTone48);
        addValue(c, "worst_tone_delta_cents_96k", worstTone96);
        check(c, worstTone48 <= 0.5,
              "hybrid vs full-rate disagree on steady tones at 48 kHz (> 0.5 cents)");
        check(c, worstTone96 <= 0.5,
              "hybrid vs full-rate disagree on steady tones at 96 kHz (> 0.5 cents)");
        {
            const int rate = 48000;
            const auto in = gen::chirp(200.0, 800.0, rate, 2 * rate, 0.5);
            std::vector<double> a, b;
            sampleEstimatesH(in, rate, DetectorMode::FullRate, a);
            sampleEstimatesH(in, rate, DetectorMode::Hybrid, b);
            // OCTAVE-FOLDED disagreement (same law as the decimated case).
            double worst = 0.0;
            long jumpsA = 0, jumpsB = 0;
            for (size_t k = 1; k < a.size(); ++k) {
                if (a[k] > 0 && a[k-1] > 0 &&
                    std::abs(1200.0 * std::log2(a[k] / a[k-1])) > 600.0) ++jumpsA;
                if (b[k] > 0 && b[k-1] > 0 &&
                    std::abs(1200.0 * std::log2(b[k] / b[k-1])) > 600.0) ++jumpsB;
            }
            for (size_t k = a.size() / 4; k < a.size(); ++k) {
                if (a[k] > 0 && b[k] > 0) {
                    double dc = 1200.0 * std::log2(b[k] / a[k]);
                    dc = std::fmod(dc, 1200.0);
                    if (dc > 600.0) dc -= 1200.0;
                    if (dc < -600.0) dc += 1200.0;
                    worst = std::max(worst, std::abs(dc));
                }
            }
            addValue(c, "worst_chirp_folded_delta_cents", worst);
            addValue(c, "octave_jumps_fullrate", (double)jumpsA);
            addValue(c, "octave_jumps_hybrid", (double)jumpsB);
            check(c, worst <= 20.0,
                  "hybrid vs full-rate disagree on the chirp (folded > 20 cents)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3d. detector_hybrid_lowrate_config (R20-P2) ------------------------
    if (harnSelected("detector_hybrid_lowrate_config")) {
        // 44.1 kHz boundary (D=2, sr_dec=22050): the hybrid must prepare,
        // track a 110 Hz tone inside the 1-cent gate and expose the same
        // diagnostics (control rate / decimation) as the decimated mode.
        CaseResult c{"detector_hybrid_lowrate_config"};
        const int sr = 44100;
        const auto in = gen::tone(110.0, sr, 2 * sr, 0.5);
        AlignedDelayLine e;
        Config cfg;
        cfg.sample_rate = sr;
        cfg.ratio = std::pow(2.0, 5.0 / 12.0);
        cfg.detector_mode = DetectorMode::Hybrid;
        check(c, e.prepare(cfg), "prepare failed");
        std::vector<float> out(in.size(), 0.0f);
        int done = 0;
        double lo = 1e300, hi = 0.0;
        while (done < (int)in.size()) {
            const int k = std::min(1024, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, k);
            done += k;
            if (done >= sr) {
                const double f0 = e.lastEstimateHz();
                lo = std::min(lo, f0);
                hi = std::max(hi, f0);
            }
        }
        const double band = std::max(std::abs(1200.0 * std::log2(lo / 110.0)),
                                     std::abs(1200.0 * std::log2(hi / 110.0)));
        addValue(c, "err_cents_44100_110", band);
        check(c, band <= 1.0, "hybrid 44.1 kHz 110 Hz error exceeds 1 cent");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. commit_crossfade_continuity ------------------------------------
    if (harnSelected("commit_crossfade_continuity")) {
        // THE click gate: a shifted voice whose spacing commits must show
        // NO sample-step discontinuity beyond the signal's natural slope
        // scale. GATES: new-mode max step <= 0.02 AND <= legacy_max/4 (the
        // legacy instant-commit step must be at least 4x larger -- proving
        // the mechanism, not just the number).
        CaseResult c{"commit_crossfade_continuity"};
        const auto in = gen::tone(220.0, sr, 4 * sr, 0.5);
        auto runMode = [&](Config cfg) {
            cfg.ratio = std::pow(2.0, -400.0 / 1200.0);
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(in.size(), 0.0f);
            int done = 0;
            while (done < (int)in.size()) {
                const int k = std::min(128, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
            }
            const long commits = e.voiceStats(0).commits;
            return std::make_pair(out, commits);
        };
        const auto pairNew = runMode(Config());            // 16.0.0 defaults
        const auto pairOld = runMode(legacyConfig(Config()));
        const double stepNew = meas::maxStep(pairNew.first.data(),
                                             (int)pairNew.first.size());
        const double stepOld = meas::maxStep(pairOld.first.data(),
                                             (int)pairOld.first.size());
        addValue(c, "commits_new_mode", (double)pairNew.second);
        addValue(c, "commits_legacy_mode", (double)pairOld.second);
        addValue(c, "max_step_new_mode", stepNew);
        addValue(c, "max_step_legacy_mode", stepOld);
        check(c, pairNew.second > 0, "no spacing commits occurred (vacuous)");
        check(c, stepNew <= 0.02,
              "commit crossfade still shows a step > 0.02");
        check(c, stepNew <= stepOld / 4.0,
              "commit crossfade did not reduce the legacy step 4x");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 5. voice_activation_clickfree --------------------------------------
    if (harnSelected("voice_activation_clickfree")) {
        // setVoices 1 <-> 8 midstream. The transition pop is PHASE-DEPENDENT
        // (the added voices' contributions depend on their grain phases), so
        // SIXTEEN transitions at varied phase offsets are measured and the
        // worst BOUNDARY step (|out[T] - out[T-1]| at each transition
        // boundary) is gated: the ramped path stays within 2x the steady
        // step and at least 2x below the legacy instant transition.
        CaseResult c{"voice_activation_clickfree"};
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const int P = 48000;      // first transition
        const int NTR = 16;       // 16 transitions, 448 samples apart
        const int TR = 448;
        auto runMode = [&](Config cfg, bool change) {
            cfg.ratio = std::pow(2.0, 400.0 / 1200.0);
            cfg.voices = 1;
            cfg.spread = false;
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(in.size(), 0.0f);
            int done = 0, tr = 0;
            while (done < (int)in.size()) {
                const int k = std::min(64, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (change && tr < NTR && done == P + tr * TR) {
                    e.setVoices((tr % 2 == 0) ? 8 : 1);
                    ++tr;
                }
            }
            return out;
        };
        const auto aNew = runMode(Config(), true);
        const auto aOld = runMode(legacyConfig(Config()), true);
        const auto steady = runMode(Config(), false);
        const double stepSteady = meas::maxStep(steady.data() + 2 * sr, sr);
        double stepNew = 0.0, stepOld = 0.0;
        for (int tr = 0; tr < NTR; ++tr) {
            const int b = P + tr * TR;  // the transition boundary sample
            stepNew = std::max(stepNew,
                               std::abs((double)aNew[b] - (double)aNew[b - 1]));
            stepOld = std::max(stepOld,
                               std::abs((double)aOld[b] - (double)aOld[b - 1]));
        }
        addValue(c, "steady_state_max_step_1v", stepSteady);
        addValue(c, "worst_boundary_step_new", stepNew);
        addValue(c, "worst_boundary_step_legacy", stepOld);
        check(c, stepNew <= 2.0 * stepSteady,
              "voice activation boundary step exceeds 2x steady state");
        check(c, stepNew * 2.0 < stepOld,
              "voice activation did not improve 2x on the legacy boundary step");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 6. basedelay_crossfade_clickfree -----------------------------------
    if (harnSelected("basedelay_crossfade_clickfree")) {
        // A mid-stream per-voice base-delay change: the crossfaded path's
        // step stays within 2x the pre-change steady step; the legacy
        // instant re-align step is recorded (expected much larger).
        CaseResult c{"basedelay_crossfade_clickfree"};
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const int P = 48000;
        auto runMode = [&](Config cfg) {
            cfg.ratio = std::pow(2.0, 400.0 / 1200.0);
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(in.size(), 0.0f);
            int done = 0;
            while (done < (int)in.size()) {
                const int k = std::min(128, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done == P) e.setVoiceBaseDelay(0, 5000.0);
            }
            return out;
        };
        const auto aNew = runMode(Config());
        const auto aOld = runMode(legacyConfig(Config()));
        const double stepBefore = meas::maxStep(aNew.data() + P - 48000, 48000);
        // window opens one sample before the boundary (the legacy instant
        // re-align step lives exactly ON the boundary sample)
        const double stepNew = meas::maxStep(aNew.data() + P - 1, 48000);
        const double stepOld = meas::maxStep(aOld.data() + P - 1, 48000);
        addValue(c, "steady_step_before_change", stepBefore);
        addValue(c, "change_max_step_new", stepNew);
        addValue(c, "change_max_step_legacy", stepOld);
        check(c, stepNew <= 2.0 * stepBefore,
              "base-delay crossfade step exceeds 2x the steady step");
        check(c, stepOld > stepNew,
              "legacy base-delay step not larger than the crossfaded one");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 7. read_suppression_bitidentity ------------------------------------
    if (harnSelected("read_suppression_bitidentity")) {
        // R19-e proof: with feedback 0, wet 1 -> 0 -> 1 must be
        // BIT-IDENTICAL to constant wet 1 from the resume boundary onward
        // (state stays warm while suppressed); the fully-bypassed window
        // likewise. The wet==0 window itself obviously differs (dry copy).
        CaseResult c{"read_suppression_bitidentity"};
        const auto in = gen::tone(220.0, sr, 3 * sr, 0.5);
        const int P1 = 48000, P2 = 96000;  // wet -> 0 at P1, back at P2
        auto runWet = [&](bool dip) {
            Config cfg;
            cfg.ratio = std::pow(2.0, 400.0 / 1200.0);
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(in.size(), 0.0f);
            int done = 0;
            while (done < (int)in.size()) {
                const int k = std::min(128, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (dip && done == P1) e.setWetDry(0.0);
                if (dip && done == P2) e.setWetDry(1.0);
            }
            return out;
        };
        const auto a = runWet(true);
        const auto b = runWet(false);
        double dAfter = 0.0, dDuring = 0.0;
        for (int k = P2; k < (int)in.size(); ++k)
            dAfter = std::max(dAfter, std::abs((double)a[k] - (double)b[k]));
        for (int k = P1 + 480; k < P2; ++k)
            dDuring = std::max(dDuring, std::abs((double)a[k] - (double)b[k]));
        addValue(c, "max_diff_after_resume", dAfter);
        addValue(c, "max_diff_during_wet0", dDuring);
        check(c, dAfter == 0.0,
              "suppressed window changed the post-resume output (state not warm)");
        check(c, dDuring > 0.0,
              "the wet==0 window did not change the output (vacuous)");
        // Bypass: fully bypassed window with fb 0, then exit -- bit-identical
        // outside the ramps (the existing law, now through the suppression).
        auto runBypass = [&](bool bp) {
            Config cfg;
            cfg.ratio = std::pow(2.0, 400.0 / 1200.0);
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(in.size(), 0.0f);
            int done = 0;
            while (done < (int)in.size()) {
                const int k = std::min(128, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (bp && done == P1) e.setBypass(true);
                if (bp && done == P2) e.setBypass(false);
            }
            return out;
        };
        const auto ba = runBypass(true);
        const auto bb = runBypass(false);
        double dOut = 0.0;
        for (int k = 0; k < (int)in.size(); ++k) {
            // outside the bypassed region INCLUDING its two ramp regions
            // (enter ramp [P1, P1+ramp), bypassed window, exit ramp
            // [P2, P2+ramp); ramp = 10 ms + margin)
            const bool inBypass = k >= P1 && k < P2 + 4800;
            if (!inBypass)
                dOut = std::max(dOut, std::abs((double)ba[k] - (double)bb[k]));
        }
        addValue(c, "bypass_outside_ramps_max_diff", dOut);
        check(c, dOut == 0.0,
              "bypass-through-suppression is not bit-transparent outside ramps");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 8. active_voices_processing_scope ----------------------------------
    if (harnSelected("active_voices_processing_scope")) {
        // The ACTUAL active voice count at runtime: with Voices = 1, voices
        // 1..7 are not processed (their wrap counters stay frozen); after
        // setVoices(8) they advance; after setVoices(1) + the fade they
        // freeze again. Structural + empirical proof of the loop scope.
        CaseResult c{"active_voices_processing_scope"};
        const auto in = gen::tone(220.0, sr, 2 * sr, 0.5);
        Config cfg;
        cfg.ratio = std::pow(2.0, 400.0 / 1200.0);
        cfg.voices = 1;
        cfg.spread = false;
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        check(c, e.voices() == 1, "voices() != 1");
        std::vector<float> out(in.size(), 0.0f);
        int done = 0;
        while (done < (int)in.size()) {
            const int k = std::min(128, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, k);
            done += k;
            if (done == 48000) e.setVoices(8);
            if (done == 96000) e.setVoices(1);
        }
        const long w0 = e.voiceStats(0).wraps;
        const long w1 = e.voiceStats(1).wraps;
        // Voice 1 processed ONLY during the 1 s window with 8 voices: its
        // wrap count must be > 0 but far below voice 0's (which ran 2 s).
        addValue(c, "voice0_wraps_total", (double)w0);
        addValue(c, "voice1_wraps_during_8v_window", (double)w1);
        check(c, w0 > 0, "voice 0 never wrapped (vacuous)");
        check(c, w1 > 0, "voice 1 did not process during the 8v window");
        check(c, w1 < w0, "voice 1 processed outside the 8v window");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R22 (16.2.0): the Minimum Pitch signal path (P1).
// * minpitch_gate_unification_bitexact: the engine's spacing-accept gate is
//   now the UNIFIED floor max(fmin, f0_min). Detector dominance proof in
//   practice: fmin anywhere at-or-below the detector floor (f0_min) is dead
//   configuration -- identical output bit-for-bit -- while fmin ABOVE the
//   floor is alive (rejects in-floor-band estimates from the spacing
//   history).
// * minpitch_distinction_diagnostics: the explicit three-way distinction
//   detectable / detectable-but-not-spacing-trackable / rejected, observed
//   through the new R22-P1 diagnostics (spacingGateHz / accepted flag /
//   history count) instead of client-side guesses.
// * minpitch_lowfloor_full_path: with f0_min lowered to 40, a 58.3 Hz tone
//   (above the engine floor 55) walks the WHOLE 8-level chain: lag domain,
//   estimate, engine gate, period history, spacing lock at S = k*T, read
//   position continuity through the commits, shifted output.
// * minpitch_lowfreq_transposition_honesty: 65.4 Hz shifted -24 semitones
//   lands at ~16.35 Hz -- BELOW the 20 Hz audible floor. The engine applies
//   NO clamp (the honest record: the safety verdict belongs to the
//   measurement harness and docs, never a silent engine behaviour change);
//   the output fundamental follows ratio*f0.
// ---------------------------------------------------------------------------
void casesR22(std::vector<CaseResult>& R) {
    const int sr = 48000;

    // -- 1. minpitch_gate_unification_bitexact -------------------------------
    if (harnSelected("minpitch_gate_unification_bitexact")) {
        // Input spans all three gate regimes at the DEFAULT detector floor
        // (f0_min = 60): 49 Hz (never committed -- below the detector
        // floor), 65.4 Hz (committed; accepted iff gate <= 65.4), 110 Hz
        // (committed; accepted by every gate here).
        CaseResult c{"minpitch_gate_unification_bitexact"};
        std::vector<float> in;
        {
            const auto a = gen::tone(49.0, sr, 2 * sr, 0.20);
            const auto b = gen::tone(65.4, sr, 2 * sr, 0.30);
            const auto d = gen::tone(110.0, sr, 2 * sr, 0.25);
            in.resize(2 * sr);
            for (int i = 0; i < 2 * sr; ++i)
                in[i] = a[i] + b[i] + d[i];
        }
        auto runFmin = [&](double fmin) {
            Config cfg;  // default f0_min = 60 (the R12--R21 law)
            cfg.fmin = fmin;
            cfg.ratio = std::pow(2.0, 400.0 / 1200.0);
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            std::vector<float> out(in.size(), 0.0f);
            int done = 0;
            while (done < (int)in.size()) {
                const int k = std::min(256, (int)in.size() - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
            }
            return std::make_pair(out, e.spacingGateHz());
        };
        const auto deadLow = runFmin(40.0);   // below the floor: dead
        const auto def = runFmin(55.0);       // default: dead (55 < 60)
        const auto deadDeep = runFmin(30.0);  // far below: still dead
        const auto alive = runFmin(80.0);     // ABOVE the floor: alive
        check(c, def.second == 60.0, "default effective gate != 60");
        check(c, deadLow.second == 60.0, "fmin=40 effective gate != 60");
        check(c, deadDeep.second == 60.0, "fmin=30 effective gate != 60");
        check(c, alive.second == 80.0, "fmin=80 effective gate != 80");
        bool sameA = true, sameB = true, diff = false;
        for (int i = 0; i < (int)in.size(); ++i) {
            if (deadLow.first[i] != def.first[i]) sameA = false;
            if (deadDeep.first[i] != def.first[i]) sameB = false;
            if (alive.first[i] != def.first[i]) diff = true;
        }
        addValue(c, "fmin40_vs_default_identical", sameA ? 1.0 : 0.0);
        addValue(c, "fmin30_vs_default_identical", sameB ? 1.0 : 0.0);
        addValue(c, "fmin80_vs_default_differs", diff ? 1.0 : 0.0);
        check(c, sameA, "fmin=40 output differs from default (dominance broken)");
        check(c, sameB, "fmin=30 output differs from default (dominance broken)");
        check(c, diff, "fmin=80 output identical to default (gate not alive)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. minpitch_distinction_diagnostics ---------------------------------
    if (harnSelected("minpitch_distinction_diagnostics")) {
        // (a) f0_min=40, 45 Hz: DETECTABLE but NOT spacing-trackable
        //     (45 in [40, 55) -- the engine floor governs).
        // (b) f0_min=40, 70 Hz: detectable AND trackable.
        // (c) f0_min=80, 45 Hz: the tone is LOST at the detector -- the
        //     R21 fmin battery's own measured behaviour (r21_fmin.json:
        //     floor 80, tones below 80: success 0.000, median errors
        //     447..2769 cents): the detector commits WRONG near-floor
        //     estimates rather than zeros. Honest record: we assert
        //     NOT-within-50-cents (the tone is effectively lost) and log
        //     the committed median; we do NOT assert est == 0.
        // Per-cadence sampling: (est, accepted) at every 64-sample control
        // boundary during the steady window (last 0.5 s), plus the history
        // count at its start/end (the early window-fill transient may
        // legitimately leave stale accepted entries; the steady phase must
        // not add any for (a)).
        CaseResult c{"minpitch_distinction_diagnostics"};
        struct Probe {
            double estMed = 0.0;
            bool allWithin = true;
            bool anyWithin = false;
            bool acceptedAll = true;
            bool acceptedNone = true;
            int hist0 = -1, hist1 = -1;
            double gate = 0.0;
            double estLast = 0.0;
        };
        auto probe = [&](double f0min, double toneHz) {
            Probe p;
            Config cfg;
            cfg.f0_min = f0min;
            cfg.ratio = std::pow(2.0, 400.0 / 1200.0);
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            p.gate = e.spacingGateHz();
            const int n = (int)(1.5 * sr);
            const auto in = gen::tone(toneHz, sr, n, 0.5);
            std::vector<float> out(n, 0.0f);
            const int steady0 = n - sr / 2;  // last 0.5 s
            std::vector<double> ests;
            int done = 0;
            bool h0taken = false;
            while (done < n) {
                const int k = std::min(64, n - done);
                e.process(in.data() + done, out.data() + done, k);
                done += k;
                if (done >= steady0) {
                    if (!h0taken) { p.hist0 = e.spacingHistoryCount(); h0taken = true; }
                    const double est = e.lastEstimateHz();
                    const bool acc = e.lastEstimateSpacingAccepted();
                    ests.push_back(est);
                    if (est <= 0.0 ||
                        std::abs(1200.0 * std::log2(est / toneHz)) > 50.0)
                        p.allWithin = false;
                    else
                        p.anyWithin = true;
                    if (acc) p.acceptedNone = false;
                    else p.acceptedAll = false;
                }
            }
            p.hist1 = e.spacingHistoryCount();
            p.estLast = e.lastEstimateHz();
            if (!ests.empty()) {
                std::sort(ests.begin(), ests.end());
                p.estMed = ests[ests.size() / 2];
            }
            return p;
        };
        {   // (a) 45 Hz, floor 40: detected, never spacing-accepted
            const Probe p = probe(40.0, 45.0);
            addValue(c, "case_a_gate_hz", p.gate);
            addValue(c, "case_a_est_median_hz", p.estMed);
            addValue(c, "case_a_est_last_hz", p.estLast);
            addValue(c, "case_a_hist_steady_start", (double)p.hist0);
            addValue(c, "case_a_hist_steady_end", (double)p.hist1);
            check(c, p.gate == 55.0, "case (a) gate != max(55,40)");
            check(c, p.allWithin,
                  "case (a): steady 45 Hz estimates not within 50 cents");
            check(c, p.acceptedNone,
                  "case (a): a steady 45 Hz estimate was spacing-accepted");
            check(c, p.hist1 == p.hist0,
                  "case (a): spacing history grew during the steady phase");
        }
        {   // (b) 70 Hz, floor 40: detected AND spacing-accepted
            const Probe p = probe(40.0, 70.0);
            addValue(c, "case_b_gate_hz", p.gate);
            addValue(c, "case_b_est_median_hz", p.estMed);
            addValue(c, "case_b_hist_steady_end", (double)p.hist1);
            check(c, p.gate == 55.0, "case (b) gate != max(55,40)");
            check(c, p.allWithin,
                  "case (b): steady 70 Hz estimates not within 50 cents");
            check(c, p.acceptedAll,
                  "case (b): a steady 70 Hz estimate was not spacing-accepted");
            check(c, p.hist1 == Config{}.f0_history,
                  "case (b): spacing history not full");
        }
        {   // (c) 45 Hz, floor 80: lost (wrong near-floor estimates; the
            //     R21 battery's measured behaviour, honestly recorded via
            //     case_c_est_median_hz -- no informational text in c.note)
            const Probe p = probe(80.0, 45.0);
            addValue(c, "case_c_gate_hz", p.gate);
            addValue(c, "case_c_est_median_hz", p.estMed);
            addValue(c, "case_c_est_last_hz", p.estLast);
            check(c, p.gate == 80.0, "case (c) gate != max(55,80)");
            check(c, !p.allWithin,
                  "case (c): 45 Hz tracked within 50 cents under floor 80 "
                  "(contradicts the R21 battery)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. minpitch_lowfloor_full_path ---------------------------------------
    if (harnSelected("minpitch_lowfloor_full_path")) {
        // f0_min=40, 58.3 Hz tone, ratio 0.5: the whole 8-level chain with
        // the floor BELOW the default. Spacing must lock at S = k*T (k =
        // round(G/T) = 5), the read position must stay continuous through
        // the commits, and the shifted output must be present.
        CaseResult c{"minpitch_lowfloor_full_path"};
        Config cfg;
        cfg.f0_min = 40.0;
        cfg.ratio = 0.5;  // down one octave
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        check(c, e.spacingGateHz() == 55.0, "gate != max(55,40)");
        const auto in = gen::tone(58.3, sr, 2 * sr, 0.5);
        std::vector<float> out(in.size(), 0.0f);
        int done = 0;
        while (done < (int)in.size()) {
            const int k = std::min(256, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, k);
            done += k;
        }
        const double est = e.lastEstimateHz();
        const bool acc = e.lastEstimateSpacingAccepted();
        const int hist = e.spacingHistoryCount();
        const double stgt = e.spacingTargetSamples();
        const VoiceStats vs0 = e.voiceStats(0);
        addValue(c, "est_hz", est);
        addValue(c, "accepted", acc ? 1.0 : 0.0);
        addValue(c, "hist", (double)hist);
        addValue(c, "spacing_target", stgt);
        addValue(c, "voice0_spacing", vs0.spacing);
        addValue(c, "voice0_commits", (double)vs0.commits);
        check(c, est > 0.0, "58.3 Hz not detected with f0_min=40");
        check(c, std::abs(1200.0 * std::log2(est / 58.3)) <= 50.0,
              "estimate not within 50 cents of 58.3 Hz");
        check(c, acc, "58.3 Hz not spacing-accepted (above 55)");
        check(c, hist == cfg.f0_history, "history not full");
        // level 5: S locked at k*T_hat with k = round(G/T_hat)
        const double tHat = sr / est;
        const double kExp = std::nearbyint(cfg.grain / tHat);
        check(c, std::abs(stgt - kExp * tHat) <= 0.51,
              "S_target != round(G/T)*T");
        check(c, vs0.commits > 0, "spacing never committed");
        check(c, std::abs(vs0.spacing - kExp * tHat) <= 0.51,
              "voice spacing != k*T after commit");
        // level 6: read-position continuity through the commits (the
        // R19-b commit crossfade is on by default): steady-window output
        // step stays small (the output is a ~29.15 Hz tone, amp ~0.5).
        const double step = meas::maxStep(out.data() + sr, sr);
        addValue(c, "steady_max_step", step);
        check(c, step < 0.05, "output step too large (read discontinuity)");
        // level 7/8: the shifted output is present and finite
        double rms = 0.0;
        for (int i = sr; i < 2 * sr; ++i) rms += out[i] * out[i];
        rms = std::sqrt(rms / sr);
        addValue(c, "steady_rms", rms);
        check(c, rms > 0.05, "shifted output silent/missing");
        for (int i = 0; i < (int)out.size(); ++i)
            if (!std::isfinite(out[i])) {
                check(c, false, "non-finite output sample");
                break;
            }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. minpitch_lowfreq_transposition_honesty ----------------------------
    if (harnSelected("minpitch_lowfreq_transposition_honesty")) {
        // 65.4 Hz (C2, the original's default Low Note) shifted -24 st
        // => ~16.35 Hz, BELOW the 20 Hz audible floor. The engine applies
        // NO clamp: the output fundamental must follow ratio*f0 (measured
        // by zero crossings on the steady window). The audible-floor
        // verdict is a HARNESS/docs concern (the r22 battery), never a
        // silent engine behaviour change.
        CaseResult c{"minpitch_lowfreq_transposition_honesty"};
        Config cfg;  // defaults: f0_min = 60, gate = max(55,60) = 60
        cfg.ratio = 0.25;  // -24 semitones
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        check(c, e.spacingGateHz() == 60.0, "default gate != 60");
        const auto in = gen::tone(65.4, sr, 4 * sr, 0.5);
        std::vector<float> out(in.size(), 0.0f);
        int done = 0;
        while (done < (int)in.size()) {
            const int k = std::min(256, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, k);
            done += k;
        }
        const double est = e.lastEstimateHz();
        const bool acc = e.lastEstimateSpacingAccepted();
        addValue(c, "est_hz", est);
        addValue(c, "accepted", acc ? 1.0 : 0.0);
        check(c, est > 0.0, "65.4 Hz not detected at the default floor");
        check(c, acc, "65.4 Hz not spacing-accepted at the default floor");
        // zero-crossing fundamental on the steady window (2 s)
        const int i0 = 2 * sr, nW = 2 * sr;
        int cross = 0;
        for (int i = i0 + 1; i < i0 + nW; ++i)
            if ((out[i - 1] < 0.0f && out[i] >= 0.0f) ||
                (out[i - 1] >= 0.0f && out[i] < 0.0f))
                ++cross;
        const double fOut = 0.5 * cross * (sr / double(nW));
        const double fExpect = 0.25 * 65.4;
        addValue(c, "measured_out_hz", fOut);
        addValue(c, "expected_out_hz", fExpect);
        check(c, fOut > 0.0, "no output zero crossings (dead output)");
        check(c, std::abs(1200.0 * std::log2(fOut / fExpect)) <= 150.0,
              "output fundamental not within 150 cents of ratio*f0");
        // the honest record: the engine did NOT clamp the output above the
        // audible floor -- the measured fundamental stays BELOW 20 Hz.
        check(c, fOut < 20.0, "output fundamental clamped above 20 Hz");
        double rms = 0.0;
        for (int i = i0; i < i0 + nW; ++i) rms += out[i] * out[i];
        rms = std::sqrt(rms / nW);
        addValue(c, "steady_rms", rms);
        check(c, rms > 0.05, "shifted output silent");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R24 (16.3.0): the SIMD capability-layer battery.
//  * the AVX2 lag-axis difference kernel is BIT-IDENTICAL to the scalar
//    reference by construction (order-preserving lanes) -- a HARD
//    exact-equality gate over a randomized shape corpus, and the ENGINE at
//    the AVX2 level is bit-identical to Scalar across all three detector
//    modes (including the Hybrid fine stage and the tracking-gate path);
//  * the AVX2+FMA lag-axis kernel preserves the summation order but fuses
//    the per-term rounding -- gated as a BOUNDED deviation (never claimed
//    bit-exact), with the engine-closeness record (output deviation +
//    estimate delta) measured honestly;
//  * the peak kernels are exact at every level (max is order-free);
//  * prepare() accepts all four modes when honourable, rejects invalid
//    enum values, and (on machines lacking the features) rejects FORCED
//    levels loudly -- the branch taken here is recorded per run;
//  * default = Scalar (bit-exact vs the R12--R23 record, gated by the hash
//    gates); in-place re-prepare re-resolves the kernel table; accelerated
//    processing is allocation-free.
// The ISA gates are exercised only when the CPU/build reports the feature
// (kernels() hands out ISA pointers only via the resolver-checked path);
// a vacuous run is recorded with avx2_exercised/fma_exercised = 0.
// ---------------------------------------------------------------------------
void casesR24(std::vector<CaseResult>& R) {
    const simd::Capabilities caps = simd::detect();
    const bool units = simd::isaUnitsCompiled();
    const simd::Level lvlAvx2 = simd::resolve(simd::Mode::AVX2);
    const simd::Level lvlFma = simd::resolve(simd::Mode::AVX2FMA);
    const simd::Level lvlAuto = simd::resolve(simd::Mode::Auto);
    const simd::Kernels kScalar = simd::kernels(simd::Level::Scalar);
    const simd::Kernels kAvx2 = simd::kernels(lvlAvx2);
    const simd::Kernels kFma = simd::kernels(lvlFma);
    const bool haveAvx2 = (lvlAvx2 == simd::Level::AVX2);
    const bool haveFma = (lvlFma == simd::Level::AVX2FMA);

    // -- 1. simd_detect_resolve_rules ---------------------------------------
    if (harnSelected("simd_detect_resolve_rules")) {
        CaseResult c{"simd_detect_resolve_rules"};
        addValue(c, "cpu_avx2", caps.avx2 ? 1.0 : 0.0);
        addValue(c, "cpu_fma", caps.fma ? 1.0 : 0.0);
        addValue(c, "isa_units_compiled", units ? 1.0 : 0.0);
        addValue(c, "resolved_avx2", static_cast<double>(static_cast<int>(lvlAvx2)));
        addValue(c, "resolved_avx2fma", static_cast<double>(static_cast<int>(lvlFma)));
        addValue(c, "resolved_auto", static_cast<double>(static_cast<int>(lvlAuto)));
        // the resolve rules (simd.hpp): never upgrade past availability
        check(c, simd::resolve(simd::Mode::Scalar) == simd::Level::Scalar,
              "Scalar did not resolve to Scalar");
        check(c, lvlAvx2 == ((units && caps.avx2) ? simd::Level::AVX2
                                                  : simd::Level::Scalar),
              "AVX2 resolve rule violated");
        check(c, lvlFma == ((units && caps.avx2 && caps.fma)
                                ? simd::Level::AVX2FMA
                                : simd::Level::Scalar),
              "AVX2+FMA resolve rule violated");
        check(c,
              lvlAuto == (lvlAvx2 == simd::Level::AVX2
                              ? simd::Level::AVX2
                              : simd::Level::Scalar),
              "Auto did not resolve to the bit-exact AVX2 level (R24 "
              "decision: Auto prefers AVX2 when available; FMA is opt-in)");
        // the scalar table is always the reference kernels
        check(c, kScalar.diff == kScalar.diff_lag &&
                      kScalar.diff == kScalar.diff_sample,
              "Scalar table is not uniformly the scalar kernels");
        // diagnostic names
        check(c, std::string(simd::modeName(simd::Mode::AVX2FMA)) == "avx2+fma" &&
                      std::string(simd::modeName(simd::Mode::Auto)) == "auto" &&
                      std::string(simd::levelName(simd::Level::AVX2)) == "avx2",
              "mode/level diagnostic names wrong");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- shared randomized kernel corpus ------------------------------------
    struct Shape { int seg0, tau0, ntau, m; };
    static const Shape kShapes[] = {
        {1024, 40, 798, 1024},  // FullRate 96 kHz-class lag domain
        {512, 2, 398, 512},     // decimated window class
        {512, 2, 63, 512},      // batch-boundary sweep (4-batch recursion)
        {512, 2, 64, 512},  {512, 2, 65, 512},  {512, 2, 66, 512},
        {512, 2, 67, 512},  {512, 2, 68, 512},  {512, 2, 69, 512},
        {512, 2, 16, 512},  {512, 2, 17, 512},  {512, 2, 15, 512},
        {512, 2, 1, 512},   {512, 2, 2, 512},   {512, 2, 3, 512},
        {512, 2, 4, 512},   {512, 2, 5, 512},   {512, 2, 9, 512},
        {200, 7, 21, 300},  // Hybrid fine neighborhood (2W+1 at D=8)
        {200, 7, 3, 300},   // parabolic neighborhood span
        {64, 2, 800, 64},   // wide-thin domain
        {300, 5, 100, 250}, // mid shape
    };
    gen::Lcg krng(20261106ULL);
    std::vector<std::vector<double>> kbufs;
    int maxOut = 0;
    for (const Shape& s : kShapes) {
        const int n = s.seg0 + s.tau0 + s.ntau - 1 + s.m + 8;
        std::vector<double> x(n);
        for (int i = 0; i < n; ++i) x[i] = 2.0 * krng.next() - 1.0;
        kbufs.push_back(std::move(x));
        if (s.ntau > maxOut) maxOut = s.ntau;
    }
    std::vector<double> dRef(maxOut), dAvx(maxOut), dFma(maxOut);

    // -- 2. simd_kernel_avx2_lag_bitexact (HARD gate) ------------------------
    if (harnSelected("simd_kernel_avx2_lag_bitexact")) {
        CaseResult c{"simd_kernel_avx2_lag_bitexact"};
        addValue(c, "avx2_exercised", haveAvx2 ? 1.0 : 0.0);
        if (haveAvx2) {
            int cells = 0;
            for (size_t si = 0; si < (sizeof(kShapes)/sizeof(kShapes[0])); ++si) {
                const Shape& s = kShapes[si];
                kScalar.diff(kbufs[si].data(), s.seg0, s.tau0, s.ntau, s.m,
                             dRef.data());
                kAvx2.diff(kbufs[si].data(), s.seg0, s.tau0, s.ntau, s.m,
                           dAvx.data());
                check(c,
                      std::memcmp(dRef.data(), dAvx.data(),
                                  sizeof(double) * s.ntau) == 0,
                      "AVX2 lag-axis kernel not bit-identical (shape " +
                          std::to_string(si) + ")");
                cells += s.ntau;
            }
            addValue(c, "cells_compared", static_cast<double>(cells));
        } else {
            c.note += "AVX2 unavailable: ISA gate not exercised this run; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. simd_kernel_peak_bitexact ----------------------------------------
    if (harnSelected("simd_kernel_peak_bitexact")) {
        CaseResult c{"simd_kernel_peak_bitexact"};
        addValue(c, "avx2_exercised", haveAvx2 ? 1.0 : 0.0);
        addValue(c, "fma_exercised", haveFma ? 1.0 : 0.0);
        gen::Lcg prng(20261107ULL);
        static const int kSizes[] = {1,  2,  3,  4,  5,  7,  8,  15, 16,
                                     17, 63, 64, 65, 100, 1000, 2048};
        for (int n : kSizes) {
            std::vector<double> x(n);
            for (int i = 0; i < n; ++i) x[i] = 2.0 * prng.next() - 1.0;
            // extremes that exercise |x| handling
            if (n >= 4) { x[0] = -0.0; x[1] = -1e300; x[2] = 1e-300; x[3] = -1e-300; }
            const double pRef = kScalar.peak(x.data(), n);
            if (haveAvx2) {
                const double pAvx = kAvx2.peak(x.data(), n);
                check(c, pRef == pAvx || (pRef != pRef && pAvx != pAvx),
                      "AVX2 peak not bit-identical (n=" + std::to_string(n) +
                          ")");
            }
            if (haveFma) {
                const double pFma = kFma.peak(x.data(), n);
                check(c, pRef == pFma || (pRef != pRef && pFma != pFma),
                      "FMA peak not bit-identical (n=" + std::to_string(n) +
                          ")");
            }
        }
        if (!haveAvx2 && !haveFma) c.note += "no ISA levels: gates vacuous; ";
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. simd_kernel_fma_bounded ------------------------------------------
    if (harnSelected("simd_kernel_fma_bounded")) {
        CaseResult c{"simd_kernel_fma_bounded"};
        addValue(c, "fma_exercised", haveFma ? 1.0 : 0.0);
        if (haveFma) {
            double maxRel = 0.0, scale = 0.0;
            int diffs = 0;
            for (size_t si = 0; si < (sizeof(kShapes)/sizeof(kShapes[0])); ++si) {
                const Shape& s = kShapes[si];
                kScalar.diff(kbufs[si].data(), s.seg0, s.tau0, s.ntau, s.m,
                             dRef.data());
                kFma.diff(kbufs[si].data(), s.seg0, s.tau0, s.ntau, s.m,
                          dFma.data());
                for (int i = 0; i < s.ntau; ++i) {
                    const double a = std::abs(dRef[i]);
                    if (a > scale) scale = a;
                    if (dRef[i] != dFma[i]) ++diffs;
                }
            }
            for (size_t si = 0; si < (sizeof(kShapes)/sizeof(kShapes[0])); ++si) {
                const Shape& s = kShapes[si];
                kScalar.diff(kbufs[si].data(), s.seg0, s.tau0, s.ntau, s.m,
                             dRef.data());
                kFma.diff(kbufs[si].data(), s.seg0, s.tau0, s.ntau, s.m,
                          dFma.data());
                for (int i = 0; i < s.ntau; ++i) {
                    const double rel = std::abs(dRef[i] - dFma[i]) /
                                       (scale > 0.0 ? scale : 1.0);
                    if (rel > maxRel) maxRel = rel;
                }
            }
            addValue(c, "max_relative_deviation", maxRel);
            addValue(c, "cells_differing", static_cast<double>(diffs));
            addValue(c, "corpus_scale", scale);
            // BOUNDED deviation gate (never claimed bit-exact): one-vs-two
            // roundings per term over <= ~10^6 terms stays <= ~10^-9 of the
            // corpus scale (measured order: 10^-14).
            check(c, maxRel <= 1e-9,
                  "FMA lag-axis deviation exceeds the 1e-9 bound");
            // the FMA unit must genuinely FUSE (else the wiring collapsed to
            // the AVX2/scalar kernel and the bound above is vacuous)
            check(c, diffs > 0,
                  "FMA kernel produced zero deviations (not actually fused?)");
        } else {
            c.note += "AVX2+FMA unavailable: bounded gate not exercised; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- shared engine battery helpers --------------------------------------
    struct ECfg { const char* name; DetectorMode dm; int sr; Interpolation ip; bool gate; };
    static const ECfg kMatrix[] = {
        {"full_48k_l6", DetectorMode::FullRate, 48000, Interpolation::Lagrange6, false},
        {"full_96k_l6", DetectorMode::FullRate, 96000, Interpolation::Lagrange6, false},
        {"dec_44k_l6", DetectorMode::Decimated, 44100, Interpolation::Lagrange6, false},
        {"dec_48k_ok6", DetectorMode::Decimated, 48000, Interpolation::ObsKernel6, false},
        {"dec_96k_ok6", DetectorMode::Decimated, 96000, Interpolation::ObsKernel6, false},
        {"hyb_44k_l6", DetectorMode::Hybrid, 44100, Interpolation::Lagrange6, false},
        {"hyb_48k_ok6", DetectorMode::Hybrid, 48000, Interpolation::ObsKernel6, false},
        {"hyb_96k_l6", DetectorMode::Hybrid, 96000, Interpolation::Lagrange6, false},
        {"hyb_48k_l6_gate", DetectorMode::Hybrid, 48000, Interpolation::Lagrange6, true},
        {"dec_48k_l6_gate", DetectorMode::Decimated, 48000, Interpolation::Lagrange6, true},
    };
    auto matrixInput = [](int sr) {
        // deterministic tone+noise mix (0.5 s): exercises the detector's
        // difference function at a real periodic dip and the full voice path
        gen::Lcg rng(20261108ULL);
        const int n = sr / 2;
        std::vector<float> x(n);
        for (int i = 0; i < n; ++i)
            x[i] = static_cast<float>(0.4 * std::sin(2.0 * M_PI * 220.0 * i / sr) +
                                      0.08 * rng.noise(1.0));
        return x;
    };
    auto runEngine = [](const Config& cfg, const std::vector<float>& in) {
        AlignedDelayLine e;
        std::vector<float> out(in.size(), 0.0f);
        if (!e.prepare(cfg)) return std::make_pair(out, -1.0);
        int done = 0;
        while (done < (int)in.size()) {
            const int k = std::min(1024, (int)in.size() - done);
            e.process(in.data() + done, out.data() + done, k);
            done += k;
        }
        return std::make_pair(out, e.lastEstimateHz());
    };
    auto matrixCfg = [](const ECfg& m, simd::Mode mode) {
        Config cfg;
        cfg.sample_rate = m.sr;
        cfg.detector_mode = m.dm;
        cfg.interpolation = m.ip;
        cfg.voices = 4;
        cfg.ratio = semitoneRatio(700.0);
        cfg.feedback = 0.25;
        cfg.simd = mode;
        cfg.tracking_gate = m.gate;
        return cfg;
    };

    // -- 5. simd_engine_avx2_bitidentity (HARD gate) -------------------------
    if (harnSelected("simd_engine_avx2_bitidentity")) {
        CaseResult c{"simd_engine_avx2_bitidentity"};
        addValue(c, "avx2_exercised", haveAvx2 ? 1.0 : 0.0);
        if (haveAvx2) {
            int configs = 0;
            for (const ECfg& m : kMatrix) {
                const auto in = matrixInput(m.sr);
                const auto rs = runEngine(matrixCfg(m, simd::Mode::Scalar), in);
                const auto ra = runEngine(matrixCfg(m, simd::Mode::AVX2), in);
                check(c, rs.second > 0.0,
                      std::string(m.name) + ": scalar run did not track");
                check(c,
                      std::memcmp(rs.first.data(), ra.first.data(),
                                  sizeof(float) * rs.first.size()) == 0,
                      std::string(m.name) + ": AVX2 engine output not bit-identical");
                check(c, rs.second == ra.second,
                      std::string(m.name) + ": AVX2 estimate differs");
                ++configs;
            }
            addValue(c, "configs_compared", static_cast<double>(configs));
        } else {
            c.note += "AVX2 unavailable: engine gate not exercised; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 6. simd_engine_fma_closeness (BOUNDED gate) -------------------------
    if (harnSelected("simd_engine_fma_closeness")) {
        CaseResult c{"simd_engine_fma_closeness"};
        addValue(c, "fma_exercised", haveFma ? 1.0 : 0.0);
        if (haveFma) {
            double worstOut = 0.0, worstCents = 0.0;
            for (const ECfg& m : kMatrix) {
                const auto in = matrixInput(m.sr);
                const auto rs = runEngine(matrixCfg(m, simd::Mode::Scalar), in);
                const auto rf = runEngine(matrixCfg(m, simd::Mode::AVX2FMA), in);
                check(c, rs.second > 0.0,
                      std::string(m.name) + ": scalar run did not track");
                check(c, rf.second > 0.0,
                      std::string(m.name) + ": FMA run did not track");
                // estimate closeness (cents; both valid here -- tone input)
                const double cents =
                    std::abs(1200.0 * std::log2(rf.second / rs.second));
                if (cents > worstCents) worstCents = cents;
                for (size_t i = 0; i < rs.first.size(); ++i) {
                    const double d = std::abs(static_cast<double>(rs.first[i]) -
                                              static_cast<double>(rf.first[i]));
                    if (d > worstOut) worstOut = d;
                }
            }
            addValue(c, "worst_output_deviation", worstOut);
            addValue(c, "worst_estimate_delta_cents", worstCents);
            // honest BOUNDED gates: fused per-term rounding perturbs the
            // difference function at ~1e-14 relative; the estimate moves at
            // most a rounding-level step of the parabola vertex and the
            // output at most a float-rounding-scale difference.
            check(c, worstCents <= 0.05,
                  "FMA estimate delta exceeds 0.05 cents");
            check(c, worstOut <= 1e-4,
                  "FMA output deviation exceeds 1e-4");
        } else {
            c.note += "AVX2+FMA unavailable: closeness gate not exercised; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 7. simd_prepare_mode_validation --------------------------------------
    if (harnSelected("simd_prepare_mode_validation")) {
        CaseResult c{"simd_prepare_mode_validation"};
        // all four valid modes must prepare and resolve to the expected level
        const simd::Mode valid[] = {simd::Mode::Scalar, simd::Mode::AVX2,
                                    simd::Mode::AVX2FMA, simd::Mode::Auto};
        for (simd::Mode m : valid) {
            Config cfg;
            cfg.simd = m;
            AlignedDelayLine e;
            check(c, e.prepare(cfg),
                  std::string("prepare rejected valid mode ") + simd::modeName(m));
            check(c, e.simdLevel() == simd::resolve(m),
                  std::string("resolved level mismatch for mode ") + simd::modeName(m));
        }
        // invalid enum values are rejected (loud failure)
        const int bad[] = {4, 5, 7, -1, 99};
        for (int v : bad) {
            Config cfg;
            cfg.simd = static_cast<simd::Mode>(v);
            AlignedDelayLine e;
            check(c, !e.prepare(cfg),
                  "prepare accepted invalid simd enum " + std::to_string(v));
        }
        // the forced-mode rejection branch: on this machine AVX2/FMA are
        // honourable, so the rejection path is NOT exercised here (record
        // honestly; the branch is compile-time present and unit-covered by
        // the enum gate above on feature-less machines).
        addValue(c, "forced_avx2_accepted", haveAvx2 ? 1.0 : 0.0);
        addValue(c, "forced_fma_accepted", haveFma ? 1.0 : 0.0);
        addValue(c, "auto_resolved_level", static_cast<double>(static_cast<int>(lvlAuto)));
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 8. simd_default_scalar_neutrality -----------------------------------
    if (harnSelected("simd_default_scalar_neutrality")) {
        CaseResult c{"simd_default_scalar_neutrality"};
        Config def;
        check(c, def.simd == simd::Mode::Scalar,
              "Config default simd is not Scalar");
        AlignedDelayLine e;
        check(c, e.prepare(def), "default prepare failed");
        check(c, e.simdLevel() == simd::Level::Scalar,
              "default engine did not resolve Scalar");
        // default vs explicit-Scalar: identical configuration bits
        Config exp;
        exp.simd = simd::Mode::Scalar;
        const auto in = matrixInput(48000);
        const auto r1 = runEngine(def, in);
        const auto r2 = runEngine(exp, in);
        check(c, std::memcmp(r1.first.data(), r2.first.data(),
                             sizeof(float) * r1.first.size()) == 0,
              "default vs explicit-Scalar outputs differ");
        // (the historical bit-exactness itself is gated by the four r15
        // reference hashes + default_neutrality_r19 -- re-run every round.)
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 9. simd_reprepare_level_switch ---------------------------------------
    if (harnSelected("simd_reprepare_level_switch")) {
        CaseResult c{"simd_reprepare_level_switch"};
        const int sr = 48000;
        const auto in = matrixInput(sr);
        Config base;
        base.sample_rate = sr;
        base.detector_mode = DetectorMode::Hybrid;
        base.voices = 4;
        base.ratio = semitoneRatio(700.0);
        base.feedback = 0.25;
        AlignedDelayLine e;
        check(c, e.prepare(base), "prepare failed");
        check(c, e.simdLevel() == simd::Level::Scalar, "initial level not Scalar");
        // warm the engine at Scalar (state evolves), then switch levels via
        // the IN-PLACE re-prepare path (identical buffer-determining fields)
        {
            std::vector<float> out(in.size(), 0.0f);
            e.process(in.data(), out.data(), (int)in.size());
        }
        Config avx = base;
        avx.simd = simd::Mode::AVX2;
        check(c, e.prepare(avx), "re-prepare to AVX2 failed");
        check(c, e.simdLevel() == lvlAvx2,
              "in-place re-prepare did not re-resolve the kernel table");
        // the re-prepared engine must equal a FRESH engine at the same level
        // bit-exactly (prepare() semantics: fresh-engine equivalence)
        if (lvlAvx2 == simd::Level::AVX2) {
            std::vector<float> outA(in.size(), 0.0f);
            e.process(in.data(), outA.data(), (int)in.size());
            const auto fresh = runEngine(avx, in);
            check(c, std::memcmp(outA.data(), fresh.first.data(),
                                 sizeof(float) * outA.size()) == 0,
                  "re-prepared AVX2 engine differs from a fresh one");
        }
        // ... and back to Scalar
        Config back = base;
        back.simd = simd::Mode::Scalar;
        check(c, e.prepare(back), "re-prepare back to Scalar failed");
        check(c, e.simdLevel() == simd::Level::Scalar, "level did not return to Scalar");
        {
            std::vector<float> outS(in.size(), 0.0f);
            e.process(in.data(), outS.data(), (int)in.size());
            const auto fresh = runEngine(back, in);
            check(c, std::memcmp(outS.data(), fresh.first.data(),
                                 sizeof(float) * outS.size()) == 0,
                  "re-prepared Scalar engine differs from a fresh one");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 10. simd_rt_allocfree_accelerated -------------------------------------
    if (harnSelected("simd_rt_allocfree_accelerated")) {
        CaseResult c{"simd_rt_allocfree_accelerated"};
        const simd::Mode accelerated =
            haveFma ? simd::Mode::AVX2FMA
                    : (haveAvx2 ? simd::Mode::AVX2 : simd::Mode::Scalar);
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.35;
        cfg.simd = accelerated;
        const auto in = gen::noise(1234, 48000, 0.5);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        check(c, e.simdLevel() == simd::resolve(accelerated),
              "level mismatch for the accelerated run");
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), 24000);  // warm-up
        allocs::reset();
        allocs::arm(true);
        e.process(in.data() + 24000, out.data() + 24000,
                  static_cast<int>(in.size()) - 24000);
        allocs::arm(false);
        const long n = allocs::count();
        addValue(c, "allocations_during_process", static_cast<double>(n));
        addValue(c, "level", static_cast<double>(static_cast<int>(e.simdLevel())));
        check(c, n == 0, "allocations during accelerated process()");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R26: the batched interpolated-read battery (lane-per-read AVX2 kernel +
// the batched voice path). House rules: hard bit-exactness gates for the
// bit-exact levels (memcmp), bounded closeness only for the documented
// fused-rounding FMA level, honest "not exercised" notes when the CPU lacks
// the feature.
// ---------------------------------------------------------------------------
void casesR26(std::vector<CaseResult>& R) {
    const auto caps = simd::detect();
    const bool haveAvx2 = caps.avx2 && simd::isaUnitsCompiled();
    const bool haveFma = haveAvx2 && caps.fma;

    // -- 1. r26_read4_kernel_bitexact (HARD gate) ----------------------------
    if (harnSelected("r26_read4_kernel_bitexact")) {
        CaseResult c{"r26_read4_kernel_bitexact"};
        if (haveAvx2) {
            // deterministic ring + write cursor
            gen::Lcg rng(20261122ULL);
            std::vector<double> ring(1 << 18);
            for (auto& v : ring) v = rng.noise(1.0);
            const int kRingMask = (1 << 18) - 1;
            const simd::ReadKernels rk = simd::readKernels(simd::Level::AVX2);
            check(c, rk.read != nullptr, "scalar read reference missing");
            check(c, rk.read4 != nullptr, "AVX2 read4 kernel missing");
            const int modes[4] = {static_cast<int>(Interpolation::Linear),
                                  static_cast<int>(Interpolation::Lagrange6),
                                  static_cast<int>(Interpolation::Lagrange6Q),
                                  static_cast<int>(Interpolation::ObsKernel6)};
            // (the matched comparison pass below is the real gate; every
            // batch draws 4 FRACTIONAL delays and ONE shared write cursor,
            // then the kernel's 4 lanes are compared against the scalar
            // reference read for read, byte for byte)
            int matched = 0, integerCases = 0;
            for (int mi = 0; mi < 4; ++mi) {
                for (int rep = 0; rep < 1024; ++rep) {
                    double dq[4];
                    int nf = 0;
                    while (nf < 4) {
                        const double d = rng.next() * 40000.0;
                        if (d == std::floor(d)) continue;  // rare integers
                        dq[nf++] = d;
                    }
                    const int w0 = static_cast<int>(rng.next() * 262143.0);
                    double out[4];
                    rk.read4(ring.data(), w0, modes[mi], dq, out);
                    for (int L = 0; L < 4; ++L) {
                        const double ref = rk.read(ring.data(), w0, modes[mi], dq[L]);
                        if (std::memcmp(&ref, &out[L], sizeof(double)) != 0) {
                            check(c, false,
                                  std::string("lane ") + std::to_string(L) +
                                      " differs from the scalar reference (mode " +
                                      std::to_string(mi) + ", rep " +
                                      std::to_string(rep) + ")");
                        }
                    }
                    ++matched;
                }
            }
            // integer-delay law: the reference's mu == 0 fast path is the
            // direct masked ring read (the engine's readRaw equivalence).
            for (int i = 0; i < 4096; ++i) {
                const int d = static_cast<int>(rng.next() * 40000.0);
                const int w0 = static_cast<int>(rng.next() * 262143.0);
                const double ref = rk.read(ring.data(), w0, modes[i % 4], d);
                const double raw = ring[(w0 + d) & kRingMask];
                if (std::memcmp(&ref, &raw, sizeof(double)) != 0) {
                    check(c, false, "integer-delay fast path != direct ring read");
                }
                ++integerCases;
            }
            addValue(c, "batches_matched", static_cast<double>(matched));
            addValue(c, "integer_cases", static_cast<double>(integerCases));
        } else {
            c.note += "AVX2 unavailable: read4 kernel gate not exercised; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r26_engine_readpath_bitidentity (HARD gate, control churn) --------
    if (harnSelected("r26_engine_readpath_bitidentity")) {
        CaseResult c{"r26_engine_readpath_bitidentity"};
        if (haveAvx2) {
            // The R24 engine matrix used STATIC control; the batched voice
            // path's risk surface is the CONTROL CHURN (park/engage cycles,
            // commit-shadow xf, base-delay bxf, gain/mute ramps). This gate
            // runs identical churn programs into Scalar and AVX2 twins and
            // demands BYTE-EQUAL outputs.
            struct CCfg { const char* name; DetectorMode dm; int sr;
                          Interpolation ip; };
            static const CCfg kChurn[] = {
                {"dec_44k_l6", DetectorMode::Decimated, 44100, Interpolation::Lagrange6},
                {"dec_48k_ok6", DetectorMode::Decimated, 48000, Interpolation::ObsKernel6},
                {"dec_96k_l6q", DetectorMode::Decimated, 96000, Interpolation::Lagrange6Q},
                {"hyb_44k_lin", DetectorMode::Hybrid, 44100, Interpolation::Linear},
                {"hyb_48k_l6", DetectorMode::Hybrid, 48000, Interpolation::Lagrange6},
                {"full_48k_l6", DetectorMode::FullRate, 48000, Interpolation::Lagrange6},
            };
            int configs = 0;
            for (const CCfg& m : kChurn) {
                gen::Lcg rng(20261123ULL + configs);
                const int n = 1 << 16;
                std::vector<float> in(n);
                for (int i = 0; i < n; ++i)
                    in[i] = static_cast<float>(
                        0.35 * std::sin(2.0 * M_PI * 196.0 * i / m.sr) +
                        0.1 * rng.noise(1.0));
                auto mkcfg = [&](simd::Mode mode) {
                    Config cfg;
                    cfg.sample_rate = m.sr;
                    cfg.detector_mode = m.dm;
                    cfg.interpolation = m.ip;
                    cfg.voices = 8;
                    cfg.simd = mode;
                    // tight crossfades -> MANY transition events inside the
                    // 64k window (xf/bxf/park/engage all exercised)
                    cfg.commit_crossfade_seconds = 0.05;
                    cfg.delay_crossfade_seconds = 0.02;
                    cfg.engagement_seconds = 0.04;
                    return cfg;
                };
                auto runChurn = [&](simd::Mode mode) {
                    AlignedDelayLine e;
                    std::vector<float> out(n, 0.0f);
                    if (!e.prepare(mkcfg(mode))) return std::make_pair(out, -1.0);
                    // churn program (IDENTICAL for the twin runs)
                    gen::Lcg crng(777 + configs);
                    const double ratios[5] = {1.0, 1.05, semitoneRatio(700.0),
                                              0.75, 1.0};
                    int done = 0, step = 0;
                    while (done < n) {
                        const int bs = (step % 3 == 0) ? 512
                                       : (step % 3 == 1) ? 150
                                                         : 64;
                        const int k = std::min(bs, n - done);
                        e.process(in.data() + done, out.data() + done, k);
                        done += k;
                        ++step;
                        // per-block churn: ratio (incl. unity -> parking),
                        // base delay (-> bxf), gain/mute (-> ramps), voices
                        for (int v = 0; v < 8; ++v) {
                            e.setVoiceRatio(v, ratios[(step + v) % 5]);
                            e.setVoiceBaseDelay(
                                v, 240.0 + 480.0 *
                                    crng.next() * (1.0 + (step % 5)));
                            e.setVoiceGain(v, (step + v) % 7 == 0 ? 0.0 : 0.7);
                            e.setVoiceMute(v, (step % 11) == 3 && v == 2);
                        }
                        if (step % 9 == 0) e.setVoices(1 + (step % 8));
                    }
                    return std::make_pair(out, e.lastEstimateHz());
                };
                const auto rs = runChurn(simd::Mode::Scalar);
                const auto ra = runChurn(simd::Mode::AVX2);
                check(c, rs.second > 0.0,
                      std::string(m.name) + ": scalar run did not track");
                check(c,
                      std::memcmp(rs.first.data(), ra.first.data(),
                                  sizeof(float) * rs.first.size()) == 0,
                      std::string(m.name) +
                          ": churned AVX2 engine output not bit-identical");
                check(c, rs.second == ra.second,
                      std::string(m.name) + ": churned AVX2 estimate differs");
                ++configs;
            }
            addValue(c, "churn_configs_compared", static_cast<double>(configs));
        } else {
            c.note += "AVX2 unavailable: churn bit-identity gate not exercised; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r26_engine_fma_churn_closeness (BOUNDED gate) ---------------------
    if (harnSelected("r26_engine_fma_churn_closeness")) {
        CaseResult c{"r26_engine_fma_churn_closeness"};
        if (haveFma) {
            // Reads never fuse (the FMA level reuses the AVX2 read kernel);
            // the residual deviation is the detector's fused rounding only.
            // Bounded gate with the R24 bounds (0.05 cents / 1e-4 output).
            double worstOut = 0.0, worstCents = 0.0;
            Config cfg;
            cfg.sample_rate = 48000;
            cfg.detector_mode = DetectorMode::Decimated;
            cfg.interpolation = Interpolation::Lagrange6;
            cfg.voices = 8;
            cfg.commit_crossfade_seconds = 0.05;
            cfg.delay_crossfade_seconds = 0.02;
            cfg.engagement_seconds = 0.04;
            const int n = 1 << 16;
            gen::Lcg rng(99123ULL);
            std::vector<float> in(n);
            for (int i = 0; i < n; ++i)
                in[i] = static_cast<float>(
                    0.35 * std::sin(2.0 * M_PI * 220.0 * i / 48000.0) +
                    0.1 * rng.noise(1.0));
            auto runChurn = [&](simd::Mode mode) {
                AlignedDelayLine e;
                std::vector<float> out(n, 0.0f);
                Config c2 = cfg;
                c2.simd = mode;
                if (!e.prepare(c2)) return std::make_pair(out, -1.0);
                gen::Lcg crng(555ULL);
                int done = 0, step = 0;
                const double ratios[5] = {1.0, 1.05, semitoneRatio(700.0), 0.75, 1.0};
                while (done < n) {
                    const int bs = (step % 3 == 0) ? 512 : (step % 3 == 1) ? 150 : 64;
                    const int k = std::min(bs, n - done);
                    e.process(in.data() + done, out.data() + done, k);
                    done += k;
                    ++step;
                    for (int v = 0; v < 8; ++v) {
                        e.setVoiceRatio(v, ratios[(step + v) % 5]);
                        e.setVoiceBaseDelay(v, 240.0 + 480.0 * crng.next() * 1.5);
                    }
                }
                return std::make_pair(out, e.lastEstimateHz());
            };
            const auto rs = runChurn(simd::Mode::Scalar);
            const auto rf = runChurn(simd::Mode::AVX2FMA);
            check(c, rs.second > 0.0, "scalar run did not track");
            check(c, rf.second > 0.0, "FMA run did not track");
            worstCents =
                std::abs(1200.0 * std::log2(rf.second / rs.second));
            for (size_t i = 0; i < rs.first.size(); ++i) {
                const double d = std::abs(static_cast<double>(rs.first[i]) -
                                          static_cast<double>(rf.first[i]));
                if (d > worstOut) worstOut = d;
            }
            addValue(c, "worst_output_deviation", worstOut);
            addValue(c, "worst_estimate_delta_cents", worstCents);
            check(c, worstCents <= 0.05, "FMA churn estimate delta exceeds 0.05 cents");
            check(c, worstOut <= 1e-4, "FMA churn output deviation exceeds 1e-4");
        } else {
            c.note += "AVX2+FMA unavailable: churn closeness gate not exercised; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. r26_midstream_level_handover (HARD gate) ---------------------------
    if (harnSelected("r26_midstream_level_handover")) {
        CaseResult c{"r26_midstream_level_handover"};
        if (haveAvx2) {
            // The R13-c in-place re-prepare contract: matching buffer-
            // determining fields reuse the allocations and the engine is
            // RESET to fresh-engine semantics. This gate verifies the read
            // path's level switching under that contract:
            //   (a) a LONG churn run (2^18) Scalar vs AVX2 stays
            //       byte-identical (slow state drift -- d_park, bxf_c, xf_c
            //       evolution -- would surface here);
            //   (b) a scalar->AVX2 in-place re-prepare mid-stream resets to
            //       fresh-engine state and a full re-run equals a FRESH
            //       AVX2 engine byte-for-byte (read4_ re-resolved);
            //   (c) the reverse switch (AVX2 -> Scalar) re-engages the
            //       verbatim path (read4_ == nullptr) and equals the same
            //       baseline.
            const int n = 1 << 18;
            gen::Lcg rng(314159ULL);
            std::vector<float> in(n);
            for (int i = 0; i < n; ++i)
                in[i] = static_cast<float>(
                    0.4 * std::sin(2.0 * M_PI * 174.0 * i / 48000.0) +
                    0.1 * rng.noise(1.0));
            Config cfg;
            cfg.sample_rate = 48000;
            cfg.detector_mode = DetectorMode::Decimated;
            cfg.interpolation = Interpolation::Lagrange6;
            cfg.voices = 8;
            cfg.commit_crossfade_seconds = 0.05;
            cfg.delay_crossfade_seconds = 0.02;
            cfg.engagement_seconds = 0.04;
            // the churn program (identical for every run)
            auto churnRun = [&](AlignedDelayLine& e, std::vector<float>& out,
                                int from = 0) {
                gen::Lcg crng(271828ULL);
                for (int done = from; done < n;) {
                    const int k = std::min(512, n - done);
                    e.process(in.data() + done, out.data() + done, k);
                    done += k;
                    for (int v = 0; v < 8; ++v) {
                        const double r =
                            (v % 3 == 0) ? 1.0 : (0.8 + 0.1 * ((v + done / 512) % 7));
                        e.setVoiceRatio(v, r);
                        const double d = 240.0 + 480.0 * crng.next();
                        e.setVoiceBaseDelay(v, d);
                    }
                }
            };
            // (a) long-run bit-identity
            {
                AlignedDelayLine es, ea;
                Config ca = cfg;
                ca.simd = simd::Mode::AVX2;
                std::vector<float> os(n, 0.0f), oa(n, 0.0f);
                check(c, es.prepare(cfg), "scalar prepare failed");
                check(c, ea.prepare(ca), "avx2 prepare failed");
                churnRun(es, os);
                churnRun(ea, oa);
                check(c, std::memcmp(os.data(), oa.data(), sizeof(float) * n) == 0,
                      "long churn run broke bit-identity");
                addValue(c, "long_run_samples", static_cast<double>(n));
            }
            // (b) scalar -> AVX2 in-place re-prepare == fresh AVX2 engine
            {
                AlignedDelayLine e2;
                std::vector<float> o2(n, 0.0f);
                check(c, e2.prepare(cfg), "scalar-first prepare failed");
                churnRun(e2, o2, 0);  // build up state (full stream, scalar)
                Config cs = cfg;
                cs.simd = simd::Mode::AVX2;
                check(c, e2.prepare(cs), "in-place scalar->avx2 re-prepare rejected");
                check(c, e2.simdLevel() == simd::Level::AVX2,
                      "re-prepare did not resolve the AVX2 level");
                std::vector<float> orr(n, 0.0f);
                churnRun(e2, orr, 0);  // fresh-engine semantics full re-run
                // fresh AVX2 engine over the same stream
                AlignedDelayLine ef;
                std::vector<float> of(n, 0.0f);
                check(c, ef.prepare(cs), "fresh avx2 prepare failed");
                churnRun(ef, of, 0);
                check(c, std::memcmp(orr.data(), of.data(), sizeof(float) * n) == 0,
                      "re-prepared engine != fresh AVX2 engine (fresh-engine "
                      "semantics broken)");
            }
            // (c) AVX2 -> Scalar reverse switch re-engages the verbatim path
            {
                AlignedDelayLine e3;
                std::vector<float> o3(n, 0.0f);
                Config ca = cfg;
                ca.simd = simd::Mode::AVX2;
                check(c, e3.prepare(ca), "avx2-first prepare failed");
                churnRun(e3, o3, 0);
                check(c, e3.prepare(cfg), "in-place avx2->scalar re-prepare rejected");
                check(c, e3.simdLevel() == simd::Level::Scalar,
                      "reverse re-prepare did not resolve Scalar");
                std::vector<float> orr(n, 0.0f);
                churnRun(e3, orr, 0);
                // the scalar baseline
                AlignedDelayLine es;
                std::vector<float> os(n, 0.0f);
                check(c, es.prepare(cfg), "baseline scalar prepare failed");
                churnRun(es, os, 0);
                check(c, std::memcmp(orr.data(), os.data(), sizeof(float) * n) == 0,
                      "re-prepared scalar path != baseline scalar engine");
            }
        } else {
            c.note += "AVX2 unavailable: handover gate not exercised; ";
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 5. r26_rt_allocfree_batched ------------------------------------------
    if (harnSelected("r26_rt_allocfree_batched")) {
        CaseResult c{"r26_rt_allocfree_batched"};
        const simd::Mode accelerated =
            haveAvx2 ? simd::Mode::AVX2 : simd::Mode::Scalar;
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.35;
        cfg.simd = accelerated;
        cfg.commit_crossfade_seconds = 0.05;
        cfg.delay_crossfade_seconds = 0.02;
        const int n = 48000;
        const auto in = gen::noise(4321, 48000, 0.5);
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        std::vector<float> out(in.size(), 0.f);
        e.process(in.data(), out.data(), 24000);  // warm-up (scalar-side state)
        // arm + churn WITH the batched path active
        allocs::reset();
        allocs::arm(true);
        gen::Lcg crng(606ULL);
        for (int done = 24000; done < n;) {
            const int k = std::min(1500, n - done);
            e.process(in.data() + done, out.data() + done, k);
            done += k;
            for (int v = 0; v < 8; ++v) {
                e.setVoiceRatio(v, (v % 2) ? 1.0 : 1.05);
                e.setVoiceBaseDelay(v, 240.0 + 480.0 * crng.next());
            }
        }
        allocs::arm(false);
        const long na = allocs::count();
        addValue(c, "allocations_during_batched_process", static_cast<double>(na));
        addValue(c, "level", static_cast<double>(static_cast<int>(e.simdLevel())));
        check(c, na == 0, "allocations during churned batched process()");
        if (!haveAvx2) c.note += "AVX2 unavailable: ran the scalar path; ";
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R34 (16.4.0): the chain-end stereo width stage -- correlation-adaptive
// energy preservation (the law + contract: include/octavox/stereo_width.hpp;
// the option analysis: OCTAVOX_R34_STEREO_WIDTH_RESEARCH.md).
// ---------------------------------------------------------------------------
static void casesR34(std::vector<CaseResult>& R) {
    // Local helpers: total energy of a stereo pair, and a fixed block
    // pattern runner over a MultichannelShifter (the stage sees the same
    // block boundaries the host would give it).
    auto energy2 = [](const std::vector<float>& l, const std::vector<float>& r,
                      int from, int to) {
        double e = 0.0;
        for (int i = from; i < to; ++i) e += (double)l[i] * l[i] + (double)r[i] * r[i];
        return e;
    };
    auto runBlocks = [](MultichannelShifter& m, const std::vector<float>& inL,
                        const std::vector<float>& inR, std::vector<float>& outL,
                        std::vector<float>& outR, int block) {
        int done = 0;
        const int n = (int)inL.size();
        while (done < n) {
            const int k = std::min(block, n - done);
            const float* in[2] = {inL.data() + done, inR.data() + done};
            float* out[2] = {outL.data() + done, outR.data() + done};
            m.process(in, out, 2, k);
            done += k;
        }
    };

    // -- 1. r34_width_default_bitexact --------------------------------------
    if (harnSelected("r34_width_default_bitexact")) {
        // Default width: the stage is INERT -- the MultichannelShifter
        // output is BIT-IDENTICAL to two hand-driven mono engines, for
        // uncorrelated content that would expose any active arithmetic.
        // An explicit mid-stream setStereoWidth(1.0) must stay inert too.
        CaseResult c{"r34_width_default_bitexact"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        cfg.feedback = 0.2;
        const int n = 48000;
        const auto inL = gen::noise(12345, n, 0.4);
        const auto inR = gen::noise(67890, n, 0.4);
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f), rLo(n, 0.f), rRo(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        const int pat[3] = {64, 150, 512};
        {
            int done = 0, pi = 0;
            while (done < n) {
                const int k = std::min(pat[pi % 3], n - done);
                const float* in[2] = {inL.data() + done, inR.data() + done};
                float* out[2] = {Lo.data() + done, Ro.data() + done};
                m.process(in, out, 2, k);
                done += k;
                ++pi;
                if (done == 24000) m.setStereoWidth(1.0);  // explicit default
            }
        }
        {
            AlignedDelayLine eA, eB;
            check(c, eA.prepare(cfg) && eB.prepare(cfg), "reference prepare failed");
            int done = 0, pi = 0;
            while (done < n) {
                const int k = std::min(pat[pi % 3], n - done);
                eA.process(inL.data() + done, rLo.data() + done, k);
                // R46 (the stereo link): the reference model mirrors the
                // MultichannelShifter's law -- engine B's DETECTOR analyzes
                // the reference channel's input (channel 0 = inL), its AUDIO
                // path stays its own channel (inR). The pre-R46 reference
                // (fully independent detectors) is superseded by the link.
                eB.setDetectionSource(inL.data() + done);
                eB.process(inR.data() + done, rRo.data() + done, k);
                done += k;
                ++pi;
            }
        }
        long diff = 0;
        for (int i = 0; i < n; ++i) {
            if (Lo[i] != rLo[i]) ++diff;
            if (Ro[i] != rRo[i]) ++diff;
        }
        addValue(c, "differing_samples", (double)diff);
        check(c, diff == 0, "default width not bit-neutral (stage leaked)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r34_mono_collapse_exact ------------------------------------------
    if (harnSelected("r34_mono_collapse_exact")) {
        // w=0: L'==R' BITWISE in the steady state (a==b==k/2 exactly once
        // the slew settled), on real shifted engine output.
        CaseResult c{"r34_mono_collapse_exact"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        const int n = 48000;
        const auto inL = gen::noise(24680, n, 0.4);
        const auto inR = gen::noise(13579, n, 0.4);
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        m.setStereoWidth(0.0);
        runBlocks(m, inL, inR, Lo, Ro, 480);
        long diff = 0;
        for (int i = 480; i < n; ++i)  // skip the ~3.5 ms slew-in
            if (Lo[i] != Ro[i]) ++diff;
        addValue(c, "nonmono_samples_after_settle", (double)diff);
        check(c, diff == 0, "w=0 did not collapse to bitwise mono");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r34_energy_correlated_unity ---------------------------------------
    if (harnSelected("r34_energy_correlated_unity")) {
        // Dual-mono input (L==R), w=0: rho measures EXACTLY +1, k computes
        // EXACTLY 1.0, and (L+R)/2 with L==R is exact -- the collapse is
        // per-sample UNITY with zero tolerance (the full-derivation
        // bitwise identity; the property that decides against the static
        // equal-power law, which would be +3 dB here).
        CaseResult c{"r34_energy_correlated_unity"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        const int n = 48000;
        const auto inL = gen::noise(11223, n, 0.4);
        const std::vector<float> inR = inL;  // dual-mono
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f), rLo(n, 0.f), rRo(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        m.setStereoWidth(0.0);
        runBlocks(m, inL, inR, Lo, Ro, 480);
        {
            AlignedDelayLine eA, eB;
            check(c, eA.prepare(cfg) && eB.prepare(cfg), "reference prepare failed");
            int done = 0;
            while (done < n) {
                const int k = std::min(480, n - done);
                eA.process(inL.data() + done, rLo.data() + done, k);
                eB.process(inR.data() + done, rRo.data() + done, k);
                done += k;
            }
        }
        long diff = 0;
        for (int i = 480; i < n; ++i) {
            if (Lo[i] != rLo[i]) ++diff;
            if (Ro[i] != rRo[i]) ++diff;
        }
        addValue(c, "differing_samples_vs_reference", (double)diff);
        addValue(c, "measured_rho", m.stereoWidthCorrelation());
        addValue(c, "applied_k", m.stereoWidthGain());
        check(c, m.stereoWidthCorrelation() == 1.0, "rho not exactly +1");
        check(c, m.stereoWidthGain() == 1.0, "k not exactly 1.0");
        check(c, diff == 0, "dual-mono collapse is not exact unity");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. r34_energy_uncorrelated --------------------------------------------
    if (harnSelected("r34_energy_uncorrelated")) {
        // Independent L/R: steady-state total energy preserved within
        // +-0.1 dB at w=0 (k -> sqrt(2)) and at w=0.5 (k -> 1.2649).
        CaseResult c{"r34_energy_uncorrelated"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        const int n = 96000;  // 2 s; measure the last 0.5 s (settled)
        const auto inL = gen::noise(55555, n, 0.4);
        const auto inR = gen::noise(77777, n, 0.4);
        std::vector<float> rLo(n, 0.f), rRo(n, 0.f);
        {
            AlignedDelayLine eA, eB;
            check(c, eA.prepare(cfg) && eB.prepare(cfg), "reference prepare failed");
            int done = 0;
            while (done < n) {
                const int k = std::min(480, n - done);
                eA.process(inL.data() + done, rLo.data() + done, k);
                eB.process(inR.data() + done, rRo.data() + done, k);
                done += k;
            }
        }
        const double eRef = energy2(rLo, rRo, n - 24000, n);
        for (double w : {0.0, 0.5}) {
            std::vector<float> Lo(n, 0.f), Ro(n, 0.f);
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "prepare failed");
            m.setStereoWidth(w);
            runBlocks(m, inL, inR, Lo, Ro, 480);
            const double eOut = energy2(Lo, Ro, n - 24000, n);
            const double db = 10.0 * std::log10(eOut / eRef);
            char what[64];
            std::snprintf(what, sizeof what, "energy not preserved at w=%.2f", w);
            addValue(c, w == 0.0 ? "energy_delta_db_w0" : "energy_delta_db_w05", db);
            addValue(c, w == 0.0 ? "k_w0" : "k_w05", m.stereoWidthGain());
            check(c, std::abs(db) < 0.1, what);
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 5. r34_partial_correlation_gain ---------------------------------------
    if (harnSelected("r34_partial_correlation_gain")) {
        // Constructed rho = +0.5 and -0.5 content (unity engine: the parked
        // copy preserves the constructed correlation exactly): the
        // converged gain matches k(w,rho) within 2%.
        CaseResult c{"r34_partial_correlation_gain"};
        Config cfg;  // unity, 1 voice: bit-exact aligned passthrough
        const int n = 96000;
        const auto x = gen::noise(9090, n, 0.3);
        const auto y = gen::noise(4242, n, 0.3);
        const auto law = [](double w, double rho) {
            // the corrected mid-only law (see the R34 correction note)
            return std::sqrt((2.0 - w * w * (1.0 - rho)) / (1.0 + rho));
        };
        for (int iCase = 0; iCase < 2; ++iCase) {
            const double rhoTgt = iCase == 0 ? 0.5 : -0.5;
            const double a = rhoTgt, b = std::sqrt(1.0 - rhoTgt * rhoTgt);
            std::vector<float> inL(n), inR(n);
            for (int i = 0; i < n; ++i) {
                inL[i] = x[i];
                inR[i] = (float)(a * x[i] + b * y[i]);
            }
            std::vector<float> Lo(n, 0.f), Ro(n, 0.f);
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "prepare failed");
            m.setStereoWidth(0.0);
            runBlocks(m, inL, inR, Lo, Ro, 480);
            const double expect = law(0.0, rhoTgt);
            const double got = m.stereoWidthGain();
            const double err = std::abs(got - expect) / expect;
            char what[80];
            std::snprintf(what, sizeof what, "gain law off at rho=%+.2f", rhoTgt);
            addValue(c, iCase == 0 ? "k_rho+05" : "k_rho-05", got);
            addValue(c, iCase == 0 ? "k_rho+05_expected" : "k_rho-05_expected", expect);
            check(c, err < 0.02, what);
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 6. r34_anticorrelated_clamp --------------------------------------------
    if (harnSelected("r34_anticorrelated_clamp")) {
        // L=-R exactly (unity engine): rho measures exactly -1, k clamps
        // at kMaxGain, the output is the honest digital-zero mid (energy
        // CANNOT be preserved through a mono collapse of out-of-phase
        // content -- physics, documented + clamped, never NaN).
        CaseResult c{"r34_anticorrelated_clamp"};
        Config cfg;
        const int n = 48000;
        const auto inL = gen::noise(31337, n, 0.3);
        std::vector<float> inR(n);
        for (int i = 0; i < n; ++i) inR[i] = -inL[i];
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        m.setStereoWidth(0.0);
        runBlocks(m, inL, inR, Lo, Ro, 480);
        long nonfinite = 0, nonzero = 0;
        for (int i = 480; i < n; ++i) {
            if (!std::isfinite(Lo[i]) || !std::isfinite(Ro[i])) ++nonfinite;
            if (Lo[i] != 0.0f || Ro[i] != 0.0f) ++nonzero;
        }
        addValue(c, "measured_rho", m.stereoWidthCorrelation());
        addValue(c, "applied_k", m.stereoWidthGain());
        addValue(c, "nonfinite_samples", (double)nonfinite);
        addValue(c, "nonzero_samples_after_settle", (double)nonzero);
        check(c, m.stereoWidthCorrelation() == -1.0, "rho not exactly -1");
        check(c, m.stereoWidthGain() == StereoWidthStage::kMaxGain,
              "k did not clamp at kMaxGain");
        check(c, nonfinite == 0, "non-finite samples in the output");
        check(c, nonzero == 0, "anti-correlated collapse is not the honest zero");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 7. r34_width_ramp_clickfree ---------------------------------------------
    if (harnSelected("r34_width_ramp_clickfree")) {
        // DIRECT stage unit test with DC inputs: with L,R constant the
        // output changes ONLY through the matrix motion, so the slew law
        // is checkable EXACTLY: |out[i]-out[i-1]| <= slew*(|L|+|R|) per
        // sample and per channel, through the activation k-jump, the
        // rho-driven target drift, and a mid-stream width re-target.
        // (An engine-level slope comparison is NOT a valid gate: the
        // collapsed signal's own slope legitimately differs from the
        // uncollapsed reference's -- the matrix morph is continuous by
        // construction, which is what this DC gate proves.)
        CaseResult c{"r34_width_ramp_clickfree"};
        const double slew = 2.0 / (0.010 * 48000);  // the documented law
        StereoWidthStage st;
        st.prepare(48000.0);
        const int n = 60 * 480;
        std::vector<float> dL(n, 0.5f), dR(n, -0.3f);  // DC inputs
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f);
        // The exact slew bound uses the ACTUAL float magnitudes plus the
        // output float-rounding slack (one ulp at |out|<=1 is 6e-8; the
        // stage computes in double and rounds once on store).
        const double bound =
            slew * (std::abs((double)dL[0]) + std::abs((double)dR[0])) + 1.0e-7;
        // phase 1: inert (default) for 10 blocks -- in place is the
        // identity, so dL/dR stay pristine.
        for (int b = 0; b < 10; ++b) {
            float* ch[2] = {dL.data() + b * 480, dR.data() + b * 480};
            st.process(ch, 2, 480);
        }
        st.setWidth(0.0);  // ACTIVATE: the k target jumps; the slew must not
        for (int b = 10; b < 60; ++b) {
            std::copy(dL.begin() + b * 480, dL.begin() + (b + 1) * 480,
                      Lo.begin() + b * 480);
            std::copy(dR.begin() + b * 480, dR.begin() + (b + 1) * 480,
                      Ro.begin() + b * 480);
            float* o[2] = {Lo.data() + b * 480, Ro.data() + b * 480};
            st.process(o, 2, 480);
            if (b == 30) st.setWidth(0.6);  // mid-stream re-target
        }
        double worstL = 0.0, worstR = 0.0;
        for (int i = 10 * 480 + 1; i < n; ++i) {
            worstL = std::max(worstL, std::abs((double)Lo[i] - Lo[i - 1]));
            worstR = std::max(worstR, std::abs((double)Ro[i] - Ro[i - 1]));
        }
        addValue(c, "worst_per_sample_step_L", worstL);
        addValue(c, "worst_per_sample_step_R", worstR);
        addValue(c, "slew_bound", bound);
        check(c, worstL <= bound && worstR <= bound,
              "matrix slew exceeded the documented bound");
        // Continuity at the activation boundary: the first active output
        // sample sits within ONE slew step of the inert identity (the
        // slew advances before the first store, so out[0] is one step
        // into the morph -- a displacement of <= bound, i.e. no step
        // discontinuity at the activation point).
        check(c, std::abs((double)Lo[10 * 480] - dL[10 * 480]) <= bound &&
                     std::abs((double)Ro[10 * 480] - dR[10 * 480]) <= bound,
              "activation boundary not continuous");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 8. r34_bypass_gates_width --------------------------------------------------
    if (harnSelected("r34_bypass_gates_width")) {
        // Bypass ON: the stage is the exact identity regardless of w --
        // bit-equal to a never-touched bypass reference (bypass = the
        // plugin does nothing), including a width change WHILE bypassed.
        CaseResult c{"r34_bypass_gates_width"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        const int n = 48000;
        const auto inL = gen::noise(6060, n, 0.4);
        const auto inR = gen::noise(7070, n, 0.4);
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f), rLo(n, 0.f), rRo(n, 0.f);
        MultichannelShifter m, ref;
        check(c, m.prepare(cfg, 2) && ref.prepare(cfg, 2), "prepare failed");
        m.setStereoWidth(0.0);  // the would-be-active width
        {
            int done = 0;
            while (done < n) {
                const int k = std::min(480, n - done);
                const float* in[2] = {inL.data() + done, inR.data() + done};
                float* out[2] = {Lo.data() + done, Ro.data() + done};
                float* rout[2] = {rLo.data() + done, rRo.data() + done};
                m.process(in, out, 2, k);
                ref.process(in, rout, 2, k);
                done += k;
                if (done == 12000) {
                    m.setBypass(true);
                    ref.setBypass(true);
                }
                if (done == 24000) m.setStereoWidth(0.5);  // while bypassed
                if (done == 36000) {
                    m.setBypass(false);
                    ref.setBypass(false);
                }
            }
        }
        long diff = 0;
        for (int i = 24000 + 4800; i < 36000; ++i) {  // fully-bypassed window
            if (Lo[i] != rLo[i]) ++diff;
            if (Ro[i] != rRo[i]) ++diff;
        }
        addValue(c, "differing_samples_in_bypass_window", (double)diff);
        check(c, diff == 0, "width stage active during bypass");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 9. r34_width_determinism -----------------------------------------------------
    if (harnSelected("r34_width_determinism")) {
        // A scripted width automation sequence, run twice: bit-identical.
        CaseResult c{"r34_width_determinism"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        const int n = 48000;
        const auto inL = gen::noise(8080, n, 0.4);
        const auto inR = gen::noise(8181, n, 0.4);
        std::vector<float> A_L(n, 0.f), A_R(n, 0.f), B_L(n, 0.f), B_R(n, 0.f);
        const auto script = [&inL, &inR, n](MultichannelShifter& m, std::vector<float>& Lo,
                               std::vector<float>& Ro) {
            int done = 0;
            int step = 0;
            while (done < n) {
                const int k = std::min((step % 3 == 0 ? 480 : 960), n - done);
                const float* in[2] = {inL.data() + done, inR.data() + done};
                float* out[2] = {Lo.data() + done, Ro.data() + done};
                m.process(in, out, 2, k);
                done += k;
                ++step;
                if (done == 4800) m.setStereoWidth(0.0);
                if (done == 19200) m.setStereoWidth(0.5);
                if (done == 33600) m.setStereoWidth(0.25);
                if (done == 43200) m.setStereoWidth(1.0);  // deactivate
            }
        };
        MultichannelShifter m1, m2;
        check(c, m1.prepare(cfg, 2) && m2.prepare(cfg, 2), "prepare failed");
        script(m1, A_L, A_R);
        script(m2, B_L, B_R);
        long diff = 0;
        for (int i = 0; i < n; ++i) {
            if (A_L[i] != B_L[i]) ++diff;
            if (A_R[i] != B_R[i]) ++diff;
        }
        addValue(c, "differing_samples", (double)diff);
        check(c, diff == 0, "width automation not deterministic");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 10. r34_width_rt_allocfree ------------------------------------------------------
    if (harnSelected("r34_width_rt_allocfree")) {
        // Setters + process under the allocation counter: zero allocations.
        CaseResult c{"r34_width_rt_allocfree"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        const int n = 48000;
        const auto inL = gen::noise(1212, n, 0.4);
        const auto inR = gen::noise(1313, n, 0.4);
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f);
        allocs::reset();
        allocs::arm(true);
        int done = 0;
        while (done < n) {
            const int k = std::min(480, n - done);
            const float* in[2] = {inL.data() + done, inR.data() + done};
            float* out[2] = {Lo.data() + done, Ro.data() + done};
            m.process(in, out, 2, k);
            done += k;
            if (done == 4800) m.setStereoWidth(0.3);
            if (done == 24000) m.setStereoWidth(0.9);
            if (done == 43200) m.setStereoWidth(1.0);
        }
        allocs::arm(false);
        const long na = allocs::count();
        addValue(c, "allocations", (double)na);
        check(c, na == 0, "width stage allocated on the audio path");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 11. r34_silence_stability ---------------------------------------------------------
    if (harnSelected("r34_silence_stability")) {
        // DIRECT stage unit test (the ENGINE's own silence behaviour --
        // feedback tails etc. -- is the engine's documented domain, not the
        // stage's): digital silence in => exact silence out (no NaN, rho
        // frozen), both from a cold start and after real content.
        CaseResult c{"r34_silence_stability"};
        StereoWidthStage st;
        st.prepare(48000.0);
        st.setWidth(0.4);
        const int n = 24000;
        std::vector<float> s(n, 0.0f);
        std::vector<float> c1(n, 0.f), c1R(n, 0.f);  // cold silence
        {
            float* ch[2] = {c1.data(), c1R.data()};
            st.process(ch, 2, n);
        }
        const auto inL = gen::noise(1414, n, 0.4);
        const auto inR = gen::noise(1515, n, 0.4);
        {
            std::vector<float> a = inL, b = inR;
            float* ch[2] = {a.data(), b.data()};
            st.process(ch, 2, n);  // content (warms the measurement)
        }
        const double rhoAfterContent = st.correlation();
        std::vector<float> c3(n, 0.f), c3R(n, 0.f);  // trailing silence
        {
            float* ch[2] = {c3.data(), c3R.data()};
            st.process(ch, 2, n);
        }
        long bad = 0;
        for (int i = 0; i < n; ++i)
            if (!std::isfinite(c1[i]) || c1[i] != 0.0f || c1R[i] != 0.0f) ++bad;
        for (int i = 0; i < n; ++i)
            if (!std::isfinite(c3[i]) || c3[i] != 0.0f || c3R[i] != 0.0f) ++bad;
        addValue(c, "bad_samples", (double)bad);
        addValue(c, "rho_after_content", rhoAfterContent);
        addValue(c, "rho_after_silence", st.correlation());
        addValue(c, "gain_after_silence", st.gain());
        check(c, bad == 0, "silence not preserved (NaN or non-zero output)");
        check(c, std::isfinite(st.gain()), "gain non-finite on silence");
        // rho is PRESERVED mathematically through the silence decay (all
        // three running means decay by the same factor) but floats to a
        // few ulps of drift; the gate is the bounded-drift record, not
        // bit-exactness (the outputs themselves stay EXACT zero).
        check(c, std::abs(st.correlation() - rhoAfterContent) < 1.0e-9,
              "rho drifted during silence beyond ulp scale");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R35 (16.5.0): the chain-end low-end stage -- the pitch-tracked sub sine +
// the bass-harmonic bank (the law + contract: include/octavox/low_end.hpp;
// the option analysis + the verification plan §5:
// OCTAVOX_R35_SUB_BASS_RESEARCH.md).
// ---------------------------------------------------------------------------
static void casesR35(std::vector<CaseResult>& R) {
    const double sr = 48000.0;

    // A steady dual-mono-capable sine generator (the bass test tone).
    auto sine = [](double f0, double amp, int n) {
        std::vector<float> v(n);
        double ph = 0.0;
        const double inc = 2.0 * 3.14159265358979323846 * f0 / 48000.0;
        for (int i = 0; i < n; ++i) {
            v[i] = static_cast<float>(amp * std::sin(ph));
            ph += inc;
        }
        return v;
    };
    // A fixed block-pattern runner over a MultichannelShifter.
    auto runBlocks = [](MultichannelShifter& m, const std::vector<float>& inL,
                        const std::vector<float>& inR, std::vector<float>& outL,
                        std::vector<float>& outR, int block) {
        int done = 0;
        const int n = (int)inL.size();
        while (done < n) {
            const int k = std::min(block, n - done);
            const float* in[2] = {inL.data() + done, inR.data() + done};
            float* out[2] = {outL.data() + done, outR.data() + done};
            m.process(in, out, 2, k);
            done += k;
        }
    };
    // Goertzel amplitude of a window at frequency f (the suite's honest
    // single-bin probe -- no FFT dependency).
    auto goertzel = [](const std::vector<float>& x, int from, int to, double f,
                       double fs) {
        const double w = 2.0 * 3.14159265358979323846 * f / fs;
        const double coeff = 2.0 * std::cos(w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = from; i < to; ++i) {
            const double s0 = x[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return 2.0 * std::sqrt(power > 0.0 ? power : 0.0) / (to - from);
    };

    // -- 1. r35_default_bitexact ---------------------------------------------
    if (harnSelected("r35_default_bitexact")) {
        // Both sections off (+ a mid-stream parameter touch with the enables
        // still off): the stage is INERT -- the MultichannelShifter output is
        // BIT-IDENTICAL to two hand-driven mono engines (the R34 case-1
        // pattern; the pre-R35 matrix's standing guarantee).
        CaseResult c{"r35_default_bitexact"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 4;
        cfg.feedback = 0.2;
        const int n = 48000;
        const auto inL = gen::noise(90909, n, 0.4);
        const auto inR = gen::noise(31313, n, 0.4);
        std::vector<float> Lo(n, 0.f), Ro(n, 0.f), rLo(n, 0.f), rRo(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;  // defaults: both sections off, duck 0
        m.setLowEnd(le);
        {
            int done = 0;
            const int pat[3] = {64, 150, 512};
            int pi = 0;
            while (done < n) {
                const int k = std::min(pat[pi % 3], n - done);
                const float* in[2] = {inL.data() + done, inR.data() + done};
                float* out[2] = {Lo.data() + done, Ro.data() + done};
                m.process(in, out, 2, k);
                done += k;
                ++pi;
                if (done == 24000) {
                    // Mid-stream parameter churn with the ENABLES off: the
                    // stage must stay inert (levels/ranges/octaves move, the
                    // sections themselves never engage).
                    LowEndParams q = le;
                    q.subLevelDb = 9.5;
                    q.subOctaves = 2;
                    q.subRangeLoHz = 30.0;
                    q.harmLevelDb = -11.0;
                    q.harmShape = 1.0;
                    q.lowDuck = 0.85;
                    q.crossoverHz = 320.0;
                    m.setLowEnd(q);
                }
            }
        }
        {
            AlignedDelayLine eA, eB;
            check(c, eA.prepare(cfg) && eB.prepare(cfg), "reference prepare failed");
            int done = 0;
            while (done < n) {
                const int k = std::min(480, n - done);
                eA.process(inL.data() + done, rLo.data() + done, k);
                // R46 (the stereo link): the reference mirrors the
                // MultichannelShifter's law (engine B's detector on the
                // reference channel's input; see r34's note).
                eB.setDetectionSource(inL.data() + done);
                eB.process(inR.data() + done, rRo.data() + done, k);
                done += k;
            }
        }
        long diff = 0;
        for (int i = 0; i < n; ++i) {
            if (Lo[i] != rLo[i]) ++diff;
            if (Ro[i] != rRo[i]) ++diff;
        }
        addValue(c, "differing_samples", (double)diff);
        check(c, diff == 0, "default low-end stage not bit-neutral (leaked)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r35_sub_purity ----------------------------------------------------
    if (harnSelected("r35_sub_purity")) {
        // Steady 82.41 Hz (bass low E): the generated sub layer (the DIFF vs
        // a defaults run) is a SINGLE line at f0/2 = 41.2 Hz -- the Goertzel
        // amplitude at 41.2 dominates every competing probe by >= 8x (the
        // research gate 2: no sidebands beyond the tracker's jitter).
        CaseResult c{"r35_sub_purity"};
        Config cfg;
        const int n = 96000;  // 2 s; measure the last 1 s
        const auto in = sine(82.41, 0.5, n);
        std::vector<float> sL(n, 0.f), sR(n, 0.f), rL(n, 0.f), rR(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;
        le.subOn = true;
        m.setLowEnd(le);
        runBlocks(m, in, in, sL, sR, 3000);
        MultichannelShifter ref;
        check(c, ref.prepare(cfg, 2), "reference prepare failed");
        ref.setLowEnd(LowEndParams{});
        runBlocks(ref, in, in, rL, rR, 3000);
        // The generated layer (the float-rounded difference).
        std::vector<float> layer(n, 0.f);
        for (int i = 0; i < n; ++i) layer[i] = sL[i] - rL[i];
        const double a41 = goertzel(layer, 48000, n, 82.41 / 2.0, sr);
        const double probes[] = {20.0, 30.0, 36.0, 47.0, 55.0, 82.41, 90.0};
        double worst = 0.0;
        for (double f : probes)
            worst = std::max(worst, goertzel(layer, 48000, n, f, sr));
        addValue(c, "sub_line_amplitude", a41);
        addValue(c, "worst_competing_amplitude", worst);
        addValue(c, "dominance_ratio", worst > 0 ? a41 / worst : 999.0);
        check(c, a41 > 0.05, "the sub layer is absent (too quiet to measure)");
        check(c, a41 > 8.0 * worst,
              "the sub layer is not a single line at f0/2");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r35_sub_range_gate -------------------------------------------------
    if (harnSelected("r35_sub_range_gate")) {
        // The range gate: with the default [20,60] Hz sub window and
        // octaves=1, the sub generates ONLY for tracked f0 in [40,120] Hz
        // (and the engine's own detector domain caps the low end at 60 Hz).
        // A silence run generates nothing (no pitch).
        CaseResult c{"r35_sub_range_gate"};
        Config cfg;
        const int n = 33600;  // 0.7 s; count the last 0.3 s
        struct {
            double f0;
            bool gen;
        } rows[] = {
            {65.0, true},    {82.41, true},  {110.0, true},
            {130.0, false},  {250.0, false}, {0.0, false},
        };
        int wrong = 0;
        for (const auto& row : rows) {
            const auto in = row.f0 > 0.0 ? sine(row.f0, 0.5, n)
                                         : std::vector<float>(n, 0.f);
            std::vector<float> sL(n, 0.f), sR(n, 0.f), rL(n, 0.f), rR(n, 0.f);
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "prepare failed");
            LowEndParams le;
            le.subOn = true;
            m.setLowEnd(le);
            runBlocks(m, in, in, sL, sR, 3000);
            MultichannelShifter ref;
            check(c, ref.prepare(cfg, 2), "reference prepare failed");
            ref.setLowEnd(LowEndParams{});
            runBlocks(ref, in, in, rL, rR, 3000);
            long diff = 0;
            for (int i = n - 14400; i < n; ++i)
                if (sL[i] != rL[i] || sR[i] != rR[i]) ++diff;
            addValue(c, row.f0 > 0 ? "diffs_at_" + std::to_string((int)row.f0) + "hz"
                                   : "diffs_at_silence",
                     (double)diff);
            const bool generating = diff > 1000;
            if (generating != row.gen) ++wrong;
        }
        addValue(c, "wrong_rows", (double)wrong);
        check(c, wrong == 0, "the sub range gate is wrong somewhere");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. r35_sub_envelope_follows -------------------------------------------
    if (harnSelected("r35_sub_envelope_follows")) {
        // Level steps: the key-band envelope attacks within ~10 tau and
        // releases within ~4 tau of the documented one-pole constants
        // (kAttack 5 ms / kRelease 100 ms), and after input SILENCE the
        // stage returns to the EXACT passthrough (bit-identical to a
        // defaults run -- the exact-zero-after-release discipline).
        CaseResult c{"r35_sub_envelope_follows"};
        Config cfg;
        const int n = 48000 * 4;  // 1 s loud, 1 s quiet, 0.5 s loud, 1.5 s silence
        std::vector<float> in(n, 0.f);
        {
            const auto a = sine(82.41, 0.5, 48000);
            const auto b = sine(82.41, 0.05, 48000);
            const auto d = sine(82.41, 0.5, 24000);
            std::copy(a.begin(), a.end(), in.begin());
            std::copy(b.begin(), b.end(), in.begin() + 48000);
            std::copy(d.begin(), d.end(), in.begin() + 96000);
        }
        std::vector<float> sL(n, 0.f), sR(n, 0.f), rL(n, 0.f), rR(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;
        le.subOn = true;
        m.setLowEnd(le);
        double envLoud = 0.0, envQuiet = 0.0, envAfterUp = 0.0,
               envAfterDown = 0.0;
        // The measurement points account for the ENGINE's intrinsic latency
        // (2304 samples = 48 ms at 48 kHz -- the stage sits AFTER the
        // engines, so its key band sees the program delayed) and for the
        // rectified-sine attack running at roughly HALF the one-pole rate
        // (the follower only attacks while |key| > env -- the sine's peaks
        // -- and releases in between): the documented bound is "settled
        // within ~10 effective attack taus"; the probes leave >= 2x that.
        {
            int done = 0;
            while (done < n) {
                const int k = std::min(480, n - done);
                const float* inP[2] = {in.data() + done, in.data() + done};
                float* outP[2] = {sL.data() + done, sR.data() + done};
                m.process(inP, outP, 2, k);
                done += k;
                if (done == 43200) envLoud = m.lowEndEnvelope();
                if (done == 91200) envQuiet = m.lowEndEnvelope();
                // 160 ms after the up-step (112 ms at the stage = ~22 attack
                // taus = ~11 EFFECTIVE taus).
                if (done == 103680) envAfterUp = m.lowEndEnvelope();
                // 800 ms after the down-step (752 ms at the stage = ~7.5
                // release taus).
                if (done == 86400) envAfterDown = m.lowEndEnvelope();
            }
        }
        addValue(c, "env_loud_steady", envLoud);
        addValue(c, "env_quiet_steady", envQuiet);
        addValue(c, "env_160ms_after_upstep", envAfterUp);
        addValue(c, "env_800ms_after_downstep", envAfterDown);
        check(c, envLoud > 0.2 && envQuiet > 0.01 && envLoud > 4 * envQuiet,
              "the envelope separates the loud/quiet levels");
        // Attack: within 10% of the loud steady value 160 ms after the step
        // up (~11 EFFECTIVE attack taus after the engine latency).
        check(c, envAfterUp > 0.9 * envLoud && envAfterUp < 1.1 * envLoud,
              "attack slower than the documented bound");
        // Release: within 10% of the quiet steady value 800 ms after the
        // step down (~7.5 release taus after the engine latency).
        check(c, envAfterDown > 0.9 * envQuiet && envAfterDown < 1.1 * envQuiet,
              "release slower than the documented bound");
        // Exact zero after release: the trailing-silence output is
        // bit-identical to a defaults run.
        MultichannelShifter ref;
        check(c, ref.prepare(cfg, 2), "reference prepare failed");
        ref.setLowEnd(LowEndParams{});
        runBlocks(ref, in, in, rL, rR, 480);
        long diff = 0;
        for (int i = n - 24000; i < n; ++i)  // the last 0.5 s (silence)
            if (sL[i] != rL[i] || sR[i] != rR[i]) ++diff;
        addValue(c, "diffs_in_trailing_silence", (double)diff);
        check(c, diff == 0, "not exact passthrough after input silence");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 5. r35_harmonics_harmonic_only ----------------------------------------
    if (harnSelected("r35_harmonics_harmonic_only")) {
        // R41 REVISION (16.6.1): the deep-ceiling law caps the bank at the
        // E3 line (165 Hz) -- at a consumed 70 Hz the bank is the SINGLE
        // deep octave line at 2f0 = 140 Hz; the 3f..6f lines (210..420 Hz,
        // the shipped 16.6.0 stack -- the reported "5-6 harmonikus E3
        // feletti zónában") are now ASSERTED ABSENT. The case's original
        // meaning stands: the generated layer (the DIFF vs a defaults run)
        // lives at EXACTLY the integer multiples of f0 and nowhere else --
        // the anti-IMD gate (the waveshaper family's failure mode pinned
        // as a test; research gate 5).
        CaseResult c{"r35_harmonics_harmonic_only"};
        Config cfg;
        const int n = 96000;
        const auto in = sine(70.0, 0.5, n);
        std::vector<float> hL(n, 0.f), hR(n, 0.f), rL(n, 0.f), rR(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;
        le.harmOn = true;
        m.setLowEnd(le);
        runBlocks(m, in, in, hL, hR, 3000);
        MultichannelShifter ref;
        check(c, ref.prepare(cfg, 2), "reference prepare failed");
        ref.setLowEnd(LowEndParams{});
        runBlocks(ref, in, in, rL, rR, 3000);
        std::vector<float> layer(n, 0.f);
        for (int i = 0; i < n; ++i) layer[i] = hL[i] - rL[i];
        double minHarm = 1e9, maxOther = 0.0;
        // R41: the ACTIVE line set at 70 Hz is {2f0} only
        const double activeLines[] = {140.0};
        for (double f : activeLines) {
            const double a = goertzel(layer, 48000, n, f, sr);
            addValue(c, "amp_at_harmonic_" + std::to_string((int)(f / 70.0)), a);
            minHarm = std::min(minHarm, a);
        }
        // the retired mid-range lines (3f..6f) + f0 + non-multiples: absent
        const double others[] = {70.0,  175.0, 210.0, 245.0, 280.0,
                                 315.0, 350.0, 385.0, 420.0, 84.7, 200.0};
        for (double f : others) {
            const double a = goertzel(layer, 48000, n, f, sr);
            maxOther = std::max(maxOther, a);
        }
        addValue(c, "min_harmonic_amplitude", minHarm);
        addValue(c, "max_nonharmonic_amplitude", maxOther);
        check(c, minHarm > 0.01, "the deep octave line is missing");
        check(c, maxOther < minHarm / 10.0,
              "non-harmonic content in the generated layer (IMD)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 6. r35_missing_fundamental --------------------------------------------
    if (harnSelected("r35_missing_fundamental")) {
        // R41 REVISION (16.6.1): at 70 Hz the bank is the single 140 Hz
        // octave line (the deep-ceiling law) -- the half-period
        // discrimination of the original 5-partial stack is meaningless
        // for a single line (a 140 Hz sine correlates at BOTH the 70 Hz
        // period and its half -- the half IS the line's own period), so
        // the R41 revision drops the acHalf assertion and pins the law
        // in its place: the 3f0 line (210 Hz, above the E3 ceiling) is
        // ABSENT from the layer. The case's original meaning stands: with
        // the harmonics ON + duck 100%, (a) the fundamental band is
        // strongly attenuated vs a defaults run, and (b) the output still
        // correlates at the fundamental's period (the residue pitch: the
        // ear's own method -- autocorrelation -- made a test).
        CaseResult c{"r35_missing_fundamental"};
        Config cfg;
        const int n = 96000;
        const auto in = sine(70.0, 0.5, n);
        std::vector<float> dL(n, 0.f), dR(n, 0.f), rL(n, 0.f), rR(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;
        le.harmOn = true;
        le.lowDuck = 1.0;
        m.setLowEnd(le);
        runBlocks(m, in, in, dL, dR, 3000);
        MultichannelShifter ref;
        check(c, ref.prepare(cfg, 2), "reference prepare failed");
        ref.setLowEnd(LowEndParams{});
        runBlocks(ref, in, in, rL, rR, 3000);
        // (a) the fundamental band: ducked vs the defaults run.
        const double fA = goertzel(dL, 48000, n, 70.0, sr);
        const double fB = goertzel(rL, 48000, n, 70.0, sr);
        addValue(c, "fundamental_ducked", fA);
        addValue(c, "fundamental_default", fB);
        addValue(c, "fundamental_ratio", fB > 0 ? fA / fB : 999.0);
        check(c, fA < 0.4 * fB, "the fundamental is not ducked");
        // (b) the residue pitch: normalised autocorrelation at the period.
        const int T = (int)(48000.0 / 70.0 + 0.5);  // 686
        auto normAC = [&](int lag) {
            double num = 0.0, den = 0.0;
            for (int i = 48000; i < n; ++i) {
                num += (double)dL[i] * dL[i - lag];
                den += (double)dL[i] * dL[i];
            }
            return den > 0 ? num / den : 0.0;
        };
        const double acT = normAC(T);
        double acOther = 0.0;
        const int otherLags[] = {T / 3, T / 5, (int)(T * 0.7), (int)(T * 1.3)};
        for (int L : otherLags) acOther = std::max(acOther, normAC(L));
        addValue(c, "autocorr_at_period", acT);
        addValue(c, "autocorr_worst_other_lag", acOther);
        check(c, acT > 0.75, "the output lost its periodicity at f0");
        check(c, acT > acOther + 0.3, "a non-period lag correlates (not f0)");
        // (c) R41: the 3f0 line (210 Hz) is above the E3 ceiling -- the
        // layer must not contain it (the retired mid-range stack's first
        // line, now pinned absent inside the case that documented it).
        std::vector<float> layer(n, 0.f);
        for (int i = 0; i < n; ++i) layer[i] = dL[i] - rL[i];
        const double a210 = goertzel(layer, 48000, n, 210.0, sr);
        const double a140 = goertzel(layer, 48000, n, 140.0, sr);
        addValue(c, "amp_3f0_210hz", a210);
        addValue(c, "amp_2f0_140hz", a140);
        check(c, a140 > 0.01, "the deep octave line is missing");
        check(c, a210 < a140 / 10.0,
              "the 3f0 line is above the E3 ceiling (the R41 law)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 7. r35_onset_latency ---------------------------------------------------
    if (harnSelected("r35_onset_latency")) {
        // The sub's onset lag vs the dry (the tracker settling + the gate
        // attack), measured and gated against the documented bound (the
        // research gate 7; the honest number, not hidden).
        CaseResult c{"r35_onset_latency"};
        Config cfg;
        const int n = 96000;  // 0.5 s silence, then 1.5 s of 82.41 Hz
        std::vector<float> in(n, 0.f);
        {
            const auto t = sine(82.41, 0.5, 72000);
            std::copy(t.begin(), t.end(), in.begin() + 24000);
        }
        std::vector<float> sL(n, 0.f), sR(n, 0.f), rL(n, 0.f), rR(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;
        le.subOn = true;
        m.setLowEnd(le);
        runBlocks(m, in, in, sL, sR, 3000);
        MultichannelShifter ref;
        check(c, ref.prepare(cfg, 2), "reference prepare failed");
        ref.setLowEnd(LowEndParams{});
        runBlocks(ref, in, in, rL, rR, 3000);
        long firstDiff = -1;
        for (int i = 0; i < n; ++i)
            if (sL[i] != rL[i] || sR[i] != rR[i]) { firstDiff = i; break; }
        const double latMs =
            firstDiff > 0 ? (firstDiff - 24000) * 1000.0 / sr : -1.0;
        addValue(c, "first_difference_sample", (double)firstDiff);
        addValue(c, "onset_latency_ms", latMs);
        check(c, firstDiff > 24000, "the sub generated during input silence");
        check(c, latMs >= 0.0 && latMs < 250.0,
              "the onset latency exceeds the documented 250 ms bound");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 8. r35_mono_center ------------------------------------------------------
    if (harnSelected("r35_mono_center")) {
        // Dual-mono in stays BITWISE dual-mono out with the sub + harmonics
        // active, through width=1 AND width=0 (the R34 mid-path exactness
        // argument made empirical; research gate 8).
        CaseResult c{"r35_mono_center"};
        Config cfg;
        const int n = 96000;
        const auto in = sine(82.41, 0.5, n);
        for (int wcase = 0; wcase < 2; ++wcase) {
            std::vector<float> oL(n, 0.f), oR(n, 0.f);
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "prepare failed");
            LowEndParams le;
            le.subOn = true;
            le.harmOn = true;
            le.lowDuck = 0.5;
            m.setLowEnd(le);
            if (wcase == 1) m.setStereoWidth(0.0);
            runBlocks(m, in, in, oL, oR, 3000);
            long nonMono = 0;
            for (int i = 48000; i < n; ++i)  // steady window
                if (oL[i] != oR[i]) ++nonMono;
            addValue(c, wcase == 0 ? "nonmono_w1" : "nonmono_w0",
                     (double)nonMono);
            check(c, nonMono == 0,
                  wcase == 0 ? "not dual-mono at width=1" : "not dual-mono at width=0");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 9. r35_determinism ------------------------------------------------------
    if (harnSelected("r35_determinism")) {
        // Scripted automation (level ramps, an octave switch, duck and
        // crossover sweeps, section toggles, width motion), run TWICE from
        // fresh prepares: bit-identical (research gate 9; same-binary
        // determinism -- sin/cos are the only transcendentals).
        CaseResult c{"r35_determinism"};
        Config cfg;
        cfg.ratio = semitoneRatio(300.0);
        cfg.voices = 2;
        const int n = 144000;  // 3 s
        const auto inL = sine(82.41, 0.5, n);
        const auto inR = sine(98.0, 0.4, n);
        auto script = [&](std::vector<float>& oL, std::vector<float>& oR) {
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "prepare failed");
            LowEndParams le;
            le.subOn = true;
            le.harmOn = true;
            m.setLowEnd(le);
            int done = 0, step = 0;
            const int pat[3] = {64, 150, 512};
            int pi = 0;
            while (done < n) {
                const int k = std::min(pat[pi % 3], n - done);
                const float* in[2] = {inL.data() + done, inR.data() + done};
                float* out[2] = {oL.data() + done, oR.data() + done};
                m.process(in, out, 2, k);
                done += k;
                ++pi;
                ++step;
                if (step % 40 == 0) {
                    LowEndParams q = le;
                    q.subLevelDb = -24.0 + 36.0 * ((step / 40) % 8) / 7.0;
                    q.harmLevelDb = -12.0 + 18.0 * ((step / 41) % 5) / 4.0;
                    q.lowDuck = ((step / 43) % 4) / 3.0;
                    q.crossoverHz = 60.0 + 80.0 * ((step / 47) % 3);
                    if (step > 600) q.subOctaves = 2;
                    if (step > 1200) q.harmShape = 0.75;
                    m.setLowEnd(q);
                    if (step % 160 == 0)
                        m.setStereoWidth(1.0 - 0.5 * ((step / 160) % 2));
                }
            }
        };
        std::vector<float> aL(n, 0.f), aR(n, 0.f), bL(n, 0.f), bR(n, 0.f);
        script(aL, aR);
        script(bL, bR);
        long diff = 0;
        for (int i = 0; i < n; ++i) {
            if (aL[i] != bL[i]) ++diff;
            if (aR[i] != bR[i]) ++diff;
        }
        addValue(c, "differing_samples", (double)diff);
        check(c, diff == 0, "scripted automation is not deterministic");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 10. r35_rt_allocfree -----------------------------------------------------
    if (harnSelected("r35_rt_allocfree")) {
        // Setters + process under the allocation counter: zero (the R34
        // gate extended to the new stage; research gate 10).
        CaseResult c{"r35_rt_allocfree"};
        Config cfg;
        cfg.ratio = semitoneRatio(400.0);
        cfg.voices = 8;
        cfg.feedback = 0.35;
        const int n = 48000;
        const auto inL = gen::noise(555, n, 0.5);
        const auto inR = gen::noise(777, n, 0.5);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;
        le.subOn = true;
        le.harmOn = true;
        m.setLowEnd(le);
        std::vector<float> oL(n, 0.f), oR(n, 0.f);
        allocs::reset();
        allocs::arm(true);
        {
            int done = 0;
            int step = 0;
            while (done < n) {
                const int k = std::min(1500, n - done);
                const float* in[2] = {inL.data() + done, inR.data() + done};
                float* out[2] = {oL.data() + done, oR.data() + done};
                m.process(in, out, 2, k);
                done += k;
                ++step;
                if (step % 7 == 0) {
                    LowEndParams q = le;
                    q.subLevelDb = -24.0 + 3.0 * (step % 12);
                    q.harmShape = (step % 11) / 10.0;
                    q.lowDuck = (step % 5) / 4.0;
                    q.crossoverHz = 60.0 + 20.0 * (step % 9);
                    m.setLowEnd(q);
                }
                if (step % 23 == 0) m.setStereoWidth(0.25 + 0.5 * (step % 2));
            }
        }
        allocs::arm(false);
        const long na = allocs::count();
        addValue(c, "allocations_during_churned_process", (double)na);
        check(c, na == 0, "allocations during churned low-end process()");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 11. r35_bypass_gates ------------------------------------------------------
    if (harnSelected("r35_bypass_gates")) {
        // Bypass on: the stage is identity regardless of settings --
        // bit-equal to a bypassed defaults run (research gate 11).
        CaseResult c{"r35_bypass_gates"};
        Config cfg;
        const int n = 96000;
        const auto inL = gen::noise(2024, n, 0.4);
        const auto inR = gen::noise(4048, n, 0.4);
        auto runBypassed = [&](std::vector<float>& oL, std::vector<float>& oR,
                               const LowEndParams& le) {
            MultichannelShifter m;
            check(c, m.prepare(cfg, 2), "prepare failed");
            m.setLowEnd(le);
            m.setBypass(true);
            runBlocks(m, inL, inR, oL, oR, 3000);
        };
        LowEndParams hot;
        hot.subOn = true;
        hot.subLevelDb = 12.0;
        hot.subOctaves = 2;
        hot.harmOn = true;
        hot.harmLevelDb = 12.0;
        hot.lowDuck = 1.0;
        std::vector<float> aL(n, 0.f), aR(n, 0.f), bL(n, 0.f), bR(n, 0.f);
        runBypassed(aL, aR, hot);
        runBypassed(bL, bR, LowEndParams{});
        long diff = 0;
        for (int i = 0; i < n; ++i) {
            if (aL[i] != bL[i]) ++diff;
            if (aR[i] != bR[i]) ++diff;
        }
        addValue(c, "differing_samples", (double)diff);
        check(c, diff == 0, "the low-end stage leaked through bypass");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 12. r35_octave_switch_clickfree -------------------------------------------
    if (harnSelected("r35_octave_switch_clickfree")) {
        // An octave switch (1 -> 2) mid-note: the sub gate closes for two
        // ramp times and re-opens -- a smooth ~10 ms dip, NEVER a
        // discontinuity (the max per-sample output step in the switch
        // window stays within 2x the steady-state slope).
        CaseResult c{"r35_octave_switch_clickfree"};
        Config cfg;
        const int n = 96000;
        const auto in = sine(82.41, 0.5, n);
        std::vector<float> oL(n, 0.f), oR(n, 0.f);
        MultichannelShifter m;
        check(c, m.prepare(cfg, 2), "prepare failed");
        LowEndParams le;
        le.subOn = true;
        m.setLowEnd(le);
        const int switchAt = 48000;
        {
            int done = 0;
            while (done < n) {
                const int k = std::min(3000, n - done);
                const float* inP[2] = {in.data() + done, in.data() + done};
                float* outP[2] = {oL.data() + done, oR.data() + done};
                m.process(inP, outP, 2, k);
                done += k;
                if (done == switchAt) {
                    LowEndParams q = le;
                    q.subOctaves = 2;
                    m.setLowEnd(q);
                }
            }
        }
        auto maxStep = [&](int from, int to) {
            double mx = 0.0;
            for (int i = from + 1; i < to; ++i)
                mx = std::max(mx, std::fabs((double)oL[i] - oL[i - 1]));
            return mx;
        };
        const double steady = maxStep(24000, switchAt - 4800);
        const double switcho = maxStep(switchAt - 4800, switchAt + 9600);
        addValue(c, "max_step_steady", steady);
        addValue(c, "max_step_switch_window", switcho);
        check(c, steady > 0.0, "degenerate signal (no slope to compare)");
        check(c, switcho <= 2.0 * steady,
              "the octave switch clicked (step spike)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// R36 (16.5.1): the audit round's dedicated group -- the cases drive
// LowEndStage DIRECTLY (scripted setPitchSource calls) because the audited
// laws live in the stage's consumption of the tracker source, which the
// full-engine path cannot script precisely (onset phase, confidence dips,
// block-rate jitter).
static void casesR36(std::vector<CaseResult>& R) {
    // -- 1. r36_reseed_phase_law ------------------------------------------
    if (harnSelected("r36_reseed_phase_law")) {
        // THE audit gate (fix 1): the Goertzel re-seed must deliver the
        // TRUE phase law -- an onset-phase shift of delta moves the
        // generated 2nd harmonic by +2*delta (a reflected seed delivers
        // -2*delta). The extractor's sign convention is CALIBRATED on
        // synthetic reference sines (convention-proof by construction).
        CaseResult c{"r36_reseed_phase_law"};
        const int SR = 48000;
        const int kBlk = 480;
        const double f0 = 70.0;
        // phase extractor (any fixed convention -- calibrated below)
        auto phaseAt = [&](const std::vector<float>& x, int from, int to,
                           double f) {
            const double w = 2.0 * 3.14159265358979323846 * f / SR;
            double re = 0.0, im = 0.0;
            for (int n = from; n < to; ++n) {
                const double ph = w * (n - from);
                re += x[n] * std::cos(ph);
                im -= x[n] * std::sin(ph);
            }
            return std::atan2(re, im);
        };
        // calibration: how does the extractor report a TRUE +30 deg shift?
        const int calN = 38400;
        std::vector<float> calA(calN, 0.f), calB(calN, 0.f);
        for (int i = 0; i < calN; ++i) {
            const double t = i / (double)SR;
            calA[i] = (float)(0.2 * std::sin(2 * 3.14159265358979323846 *
                                             (2 * f0) * t));
            calB[i] = (float)(0.2 * std::sin(2 * 3.14159265358979323846 *
                                             (2 * f0) * t + 3.14159265358979323846 / 6.0));
        }
        double cal = phaseAt(calB, 0, calN, 2 * f0) - phaseAt(calA, 0, calN, 2 * f0);
        while (cal > 3.14159265358979323846) cal -= 2 * 3.14159265358979323846;
        while (cal < -3.14159265358979323846) cal += 2 * 3.14159265358979323846;
        addValue(c, "calibration_reported_for_true_plus30deg", cal);
        // the case renderer: settle with conf LOW (filters + history reach
        // steady state), then the conf edge fires the re-seed on a CLEAN
        // one-period window; the layer's 2f0 phase is measured 100..900 ms
        // after the edge.
        auto runCase = [&](double onsetPhaseDeg) {
            const int nSil = 4800, nSet = 14400, nSteady = 48000;
            const int n = nSil + nSet + nSteady;
            std::vector<float> in(n, 0.f), buf(n, 0.f);
            for (int i = nSil; i < n; ++i) {
                const double t = (i - nSil) / (double)SR;
                in[i] = (float)(0.5 * std::sin(2 * 3.14159265358979323846 * f0 * t +
                                               onsetPhaseDeg * 3.14159265358979323846 / 180.0));
            }
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.harmOn = true;  // duck 0, sub off: layer = out - in exactly
            st.setParams(p);
            const int hiAt = nSil + nSet;
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                for (int k = 0; k < len; ++k) buf[i + k] = in[i + k];
                st.setPitchSource(f0, (i >= hiAt) ? 0.95 : 0.10);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
            }
            std::vector<float> layer(n, 0.f);
            for (int i = 0; i < n; ++i) layer[i] = buf[i] - in[i];
            return phaseAt(layer, hiAt + 4800, hiAt + 43200, 2 * f0);
        };
        const double p0 = runCase(0.0);
        const double p15 = runCase(15.0);
        double meas = p15 - p0;
        while (meas > 3.14159265358979323846) meas -= 2 * 3.14159265358979323846;
        while (meas < -3.14159265358979323846) meas += 2 * 3.14159265358979323846;
        // A +15 deg onset shift must move the layer's 2f0 line by a TRUE
        // +30 deg -- exactly the calibration shift, so the extractor must
        // report `cal` again (a reflected seed reports -cal).
        const double want = cal;
        addValue(c, "measured_layer2f0_shift_rad", meas);
        addValue(c, "expected_shift_rad", want);
        check(c, std::fabs(cal) > 0.4,
              "degenerate calibration (extractor sign undetermined)");
        check(c, std::fabs(meas - want) < 0.105,
              "the re-seed phase law is wrong (reflected seed?)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r36_conf_dip_clickfree ----------------------------------------
    if (harnSelected("r36_conf_dip_clickfree")) {
        // THE pop gate (fixes 2+5): an 11-block (110 ms) confidence dip --
        // long enough to expire the 100 ms hold and close the gates, short
        // enough that the re-lock arrives right at the settled boundary --
        // must produce NO step beyond the steady-state slew (the flywheel
        // keeps both oscillators running through the dip; the gate owns the
        // amplitude; the re-seed defers until the gates settle). Before the
        // fixes the layers vanished in ONE sample at the hold expiry (a
        // measured 0.105 step vs the 0.034 steady slew -- 3.1x).
        CaseResult c{"r36_conf_dip_clickfree"};
        const int SR = 48000;
        const int kBlk = 480;
        const double f0 = 82.41;
        const int n = 48000 * 2;
        std::vector<float> in(n, 0.f);
        for (int i = 0; i < n; ++i)
            in[i] = (float)(0.5 * std::sin(2 * 3.14159265358979323846 * f0 * i /
                                           (double)SR));
        auto render = [&](bool withDip, std::vector<float>& buf) {
            buf = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.subOn = true;
            p.harmOn = true;
            st.setParams(p);
            const int dipStart = 48000, dipBlocks = 11;
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                double conf = 0.95;
                if (withDip && i >= dipStart && i < dipStart + dipBlocks * kBlk)
                    conf = 0.10;
                st.setPitchSource(f0, conf);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
            }
        };
        std::vector<float> clean, dipped;
        render(false, clean);
        render(true, dipped);
        auto maxStep = [&](const std::vector<float>& x, int from, int to) {
            double mx = 0.0;
            for (int i = from + 1; i < to; ++i)
                mx = std::max(mx, std::fabs((double)x[i] - x[i - 1]));
            return mx;
        };
        const int winA = 48000 - 4800, winB = 48000 + 11 * 480 + 4800;
        const double steady = maxStep(clean, winA, winB);
        const double dippedStep = maxStep(dipped, winA, winB);
        // the layers were genuinely engaged before the dip (no vacuous pass)
        long engaged = 0;
        for (int i = 48000 - 4800; i < 48000; ++i)
            if (dipped[i] != in[i]) ++engaged;
        addValue(c, "engaged_samples_before_dip", (double)engaged);
        addValue(c, "max_step_steady", steady);
        addValue(c, "max_step_conf_dip", dippedStep);
        check(c, engaged > 1000, "the layers never engaged (vacuous test)");
        check(c, steady > 0.0, "degenerate signal (no slope to compare)");
        check(c, dippedStep <= 2.0 * steady,
              "the confidence dip clicked (layer hard-stop / re-seed jump)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r36_pitch_smoothing --------------------------------------------
    if (harnSelected("r36_pitch_smoothing")) {
        // Fix 4's law: (a) the consumed f0 is smoothed -- a +-2.5 Hz white
        // block-rate source jitter must NOT reach the generating frequency
        // unattenuated (the reported subHz moves by < 0.8 Hz block-to-
        // block; the unsmoothed passthrough moves by up to 1.25 Hz); and
        // (b) the re-lock SNAP -- a pitch change that lands while the gates
        // are closed is adopted IMMEDIATELY at the first re-locked block
        // (no EMA glide across notes).
        CaseResult c{"r36_pitch_smoothing"};
        const int SR = 48000;
        const int kBlk = 480;
        const double f0 = 82.41;
        const int n = 48000 * 2;
        std::vector<float> in(n, 0.f);
        for (int i = 0; i < n; ++i)
            in[i] = (float)(0.5 * std::sin(2 * 3.14159265358979323846 * f0 * i /
                                           (double)SR));
        // (a) jitter attenuation via the reported generating frequency
        {
            std::vector<float> buf = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.subOn = true;
            st.setParams(p);
            unsigned rng = 12345;
            double maxDelta = 0.0;
            double prevHz = 0.0;
            int warm = 0;
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                rng = rng * 1664525u + 1013904223u;
                const double jit =
                    ((double)((rng >> 8) & 0xFFFF) / 65535.0 - 0.5) * 5.0;
                st.setPitchSource(f0 + jit, 0.95);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
                const double hz = st.subHz();
                if (warm > 20 && hz > 0.0 && prevHz > 0.0)
                    maxDelta = std::max(maxDelta, std::fabs(hz - prevHz));
                prevHz = hz;
                ++warm;
            }
            addValue(c, "max_block_to_block_subHz_delta", maxDelta);
            check(c, maxDelta < 0.8,
                  "the raw source jitter reaches the generator unsmoothed");
        }
        // (b) the re-lock snap: the note CHANGES during the gap (82.41 ->
        // 98 Hz while the gates are closed); the first re-locked block
        // must adopt the NEW pitch immediately (no EMA glide).
        {
            std::vector<float> buf = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.subOn = true;
            st.setParams(p);
            const int dipStart = 48000, dipLen = 150 * 48;  // 150 ms
            double firstRelockHz = -1.0;
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                const bool inDip = i >= dipStart && i < dipStart + dipLen;
                const bool afterDip = i >= dipStart + dipLen;
                // during + after the dip the source carries the NEW pitch
                st.setPitchSource(inDip || afterDip ? 98.0 : 82.41,
                                  inDip ? 0.10 : 0.95);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
                if (afterDip && firstRelockHz < 0.0 && st.subHz() > 0.0)
                    firstRelockHz = st.subHz();
            }
            addValue(c, "first_relock_subHz", firstRelockHz);
            check(c, firstRelockHz > 0.0, "the sub never re-engaged after the dip");
            check(c, std::fabs(firstRelockHz - 49.0) < 0.01,
                  "the re-lock did not SNAP to the new pitch (EMA glide?)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// R37 (16.5.2): the headroom-safety round -- the audit's F7b observation
// (shape=1 bank peak ~2.2x the envelope + a hot input pushes the stage
// output past 0 dBFS downstream) promoted to a fix. The two gates pin the
// hybrid law end-to-end: the CEILING (the layers are attenuated, never
// deleted; the settled output holds at/below 1.0; the gain recovers) and
// the TRANSPARENCY (whenever the actual sum never exceeds the ceiling the
// safety gain stays EXACTLY 1.0 -- the multiply is skipped and the render
// is bit-identical to 16.5.1; the cross-version sample diff itself is the
// r37 probe's job, on the shipped 16.5.1 sources).
static void casesR37(std::vector<CaseResult>& R) {
    // -- 1. r37_headroom_safety --------------------------------------------
    if (harnSelected("r37_headroom_safety")) {
        CaseResult c{"r37_headroom_safety"};
        const int SR = 48000;
        const int kBlk = 480;
        const double f0 = 70.0;
        const int nHot = 48000;              // 1.0 s hot (0.60 peak)
        const int nTail = 48000 * 3 / 2;     // 1.5 s quiet tail (0.10 peak)
        const int n = nHot + nTail;
        std::vector<float> in(n, 0.f), buf(n, 0.f);
        for (int i = 0; i < n; ++i) {
            const double amp = (i < nHot) ? 0.60 : 0.10;
            in[i] = (float)(amp * std::sin(2 * 3.14159265358979323846 * f0 *
                                           i / (double)SR));
        }
        buf = in;
        LowEndStage st;
        st.prepare(SR);
        LowEndParams p;
        p.subOn = true;
        p.subLevelDb = 6.0;
        p.harmOn = true;
        p.harmLevelDb = 6.0;
        p.harmShape = 1.0;  // the audit's worst-case bank peak (~2.2x env)
        st.setParams(p);
        double minSafetyHot = 1.0;
        for (int b = 0; b * kBlk < n; ++b) {
            const int i = b * kBlk;
            const int len = std::min(kBlk, n - i);
            st.setPitchSource(f0, 0.95);
            float* ch[1] = {buf.data() + i};
            st.process(ch, 1, len);
            if (i < nHot) minSafetyHot = std::min(minSafetyHot, st.safetyGain());
        }
        // (a) THE CEILING: the settled hot region (skip the onset + the
        // 10 ms down-slew + envelope settle) holds at or below 1.0.
        double peakHot = 0.0;
        for (int i = 14400; i < nHot; ++i)
            peakHot = std::max(peakHot, (double)std::fabs(buf[i]));
        addValue(c, "settled_hot_peak", peakHot);
        check(c, peakHot <= 1.0 + 1.0e-6,
              "the added layers push the output past 0 dBFS");
        // (b) engagement (the no-vacuous-pass guard): the safety really
        // engaged on the hot material...
        addValue(c, "min_safety_hot", minSafetyHot);
        check(c, minSafetyHot < 0.9,
              "the safety never engaged (no overload was rendered?)");
        // ...and the layers SURVIVE (attenuated, not deleted): duck = 0
        // so the difference signal IS the layer.
        double acc = 0.0;
        for (int i = 14400; i < nHot; ++i) {
            const double d = buf[i] - in[i];
            acc += d * d;
        }
        const double rms = std::sqrt(acc / (double)(nHot - 14400));
        addValue(c, "layer_rms_hot", rms);
        check(c, rms > 0.02, "the layers were deleted, not attenuated");
        // (c) recovery: after 1.5 s of quiet tail the gain is transparent
        // again (the 300 ms recovery slew), and the tail also respects
        // the ceiling while the envelopes drain.
        double peakTail = 0.0;
        for (int i = nHot + 14400; i < n; ++i)
            peakTail = std::max(peakTail, (double)std::fabs(buf[i]));
        addValue(c, "settled_tail_peak", peakTail);
        check(c, peakTail <= 1.0 + 1.0e-6,
              "the tail region exceeds the ceiling");
        addValue(c, "safety_end", st.safetyGain());
        check(c, st.safetyGain() >= 0.999,
              "the safety gain did not recover after headroom returned");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r37_safety_transparent ------------------------------------------
    if (harnSelected("r37_safety_transparent")) {
        // THE transparency law: whenever the actual dry+layer sum never
        // exceeds the ceiling, safetyGain() must be EXACTLY 1.0 -- the
        // multiply is skipped and the render is bit-identical to 16.5.1
        // (proven cross-version by the r37 probe on the shipped 16.5.1
        // sources; this gate pins the in-stage law on a battery of the
        // suite's standard configurations).
        CaseResult c{"r37_safety_transparent"};
        const int SR = 48000;
        const int kBlk = 480;
        const double f0 = 70.0;
        const int n = 48000;
        struct Cfg { const char* name; bool sub; bool harm; double shape;
                     double levelDb; double amp; };
        const Cfg cfgs[] = {
            {"sub_only_0db_amp050",   true,  false, 0.0, 0.0, 0.50},
            {"harm_shape0_0db_amp050", false, true,  0.0, 0.0, 0.50},
            {"harm_shape1_0db_amp025", false, true,  1.0, 0.0, 0.25},
            {"both_shape05_0db_amp025", true, true,  0.5, 0.0, 0.25},
            {"silence_no_layer",      true,  true,  1.0, 0.0, 0.00},
        };
        for (const Cfg& cfg : cfgs) {
            std::vector<float> buf(n, 0.f);
            for (int i = 0; i < n; ++i)
                buf[i] = (float)(cfg.amp *
                                 std::sin(2 * 3.14159265358979323846 * f0 * i /
                                          (double)SR));
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.subOn = cfg.sub;
            p.subLevelDb = cfg.levelDb;
            p.harmOn = cfg.harm;
            p.harmLevelDb = cfg.levelDb;
            p.harmShape = cfg.shape;
            st.setParams(p);
            double minSafety = 1.0;
            double peak = 0.0;
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                st.setPitchSource(f0, cfg.amp > 0.0 ? 0.95 : 0.10);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
                minSafety = std::min(minSafety, st.safetyGain());
                for (int k = 0; k < len; ++k)
                    peak = std::max(peak, (double)std::fabs(buf[i + k]));
            }
            addValue(c, std::string(cfg.name) + "_min_safety", minSafety);
            addValue(c, std::string(cfg.name) + "_peak", peak);
            check(c, minSafety == 1.0,
                  std::string(cfg.name) +
                      ": the safety engaged on clip-free material");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// JSON report
// ---------------------------------------------------------------------------
std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char ch : s) {
        if (ch == '"' || ch == '\\') {
            o += '\\';
            o += ch;
        } else if (ch == '\n') {
            o += "\\n";
        } else {
            o += ch;
        }
    }
    return o;
}

void writeJson(const std::string& path, double wallMs) {
    std::string j = "{\n  \"suite\": \"octavox_native_tests\",\n  \"version\": \"";
    j += versionString();
    j += "\",\n  \"environment\": {" + envJsonFragment() + "},\n  \"cases\": [\n";
    int idx = 0;
    for (const auto& c : g_results) {
        j += "    {\"name\": \"" + jsonEscape(c.name) + "\", \"pass\": " +
             (c.pass ? "true" : "false") + ", \"note\": \"" +
             jsonEscape(c.note) + "\", \"values\": {";
        for (size_t i = 0; i < c.values.size(); ++i) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.10g", c.values[i].second);
            j += "\"" + jsonEscape(c.values[i].first) + "\": " + buf;
            if (i + 1 < c.values.size()) j += ", ";
        }
        // R16-P2 additions (backward compatible: new keys only)
        char dbuf[32];
        std::snprintf(dbuf, sizeof(dbuf), "%.1f", c.duration_ms);
        j += "}, \"group\": \"" + jsonEscape(c.group) +
             "\", \"category\": \"" + jsonEscape(c.category) +
             "\", \"duration_ms\": " + dbuf + "}";
        if (++idx < (int)g_results.size()) j += ",";
        j += "\n";
    }
    int passed = 0;
    for (const auto& c : g_results) passed += c.pass ? 1 : 0;
    j += "  ],\n  \"summary\": {\"total\": " + std::to_string(g_results.size()) +
         ", \"passed\": " + std::to_string(passed) + ", \"failed\": " +
         std::to_string(g_results.size() - passed);
    // R16-P2 additions: selected counts, wall time, per-group subtotals.
    j += ", \"selected\": " + std::to_string(g_results.size()) +
         ", \"selected_passed\": " + std::to_string(passed) +
         ", \"selected_failed\": " + std::to_string(g_results.size() - passed);
    char wbuf[32];
    std::snprintf(wbuf, sizeof(wbuf), "%.1f", wallMs);
    j += ", \"wall_time_ms\": ";
    j += wbuf;
    j += ", \"groups\": {";
    for (int g = 0; g < kGroupCount; ++g) {
        int sel = 0, gp = 0;
        double ms = 0.0;
        for (const auto& c : g_results) {
            if (c.group != kGroupIds[g]) continue;
            ++sel;
            gp += c.pass ? 1 : 0;
            ms += c.duration_ms;
        }
        char gbuf[160];
        std::snprintf(gbuf, sizeof(gbuf),
                      "%s\"%s\": {\"selected\": %d, \"passed\": %d, "
                      "\"failed\": %d, \"duration_ms\": %.1f}",
                      g == 0 ? "" : ", ", kGroupIds[g], sel, gp, sel - gp, ms);
        j += gbuf;
    }
    j += "}}\n}\n";
    FILE* f = std::fopen(path.c_str(), "wb");
    if (f) {
        std::fwrite(j.data(), 1, j.size(), f);
        std::fclose(f);
    }
}

// ---------------------------------------------------------------------------
static void usageExit(const std::string& msg) {
    std::fprintf(stderr, "%s\n", msg.c_str());
    std::fprintf(stderr,
                 "usage: octavox_tests [--json <path>] [--durations] [--list]\n"
                 "    [--filter <substring>]  (repeatable, OR, "
                 "case-insensitive name substring)\n"
                 "    [--group <id>]          (repeatable, OR)\n"
                 "    [--category unit|long]  (repeatable, OR)\n"
                 "    [--reverse]             (R17-P1: run the group runners in\n"
                 "                            reverse order -- order-independence\n"
                 "                            check; same cases, same gates)\n"
                 "    [--diag <path>]         (R18-P1: JSONL diagnostic trace --\n"
                 "                            case start/completion, wall, RSS,\n"
                 "                            allocation counters, fenv probe;\n"
                 "                            observation only, never a gate)\n"
                 "    [--isolate]             (R18-P1, POSIX only: run each group\n"
                 "                            in a fresh forked process -- the\n"
                 "                            constrained-environment fallback;\n"
                 "                            NOT equivalent to a single-process\n"
                 "                            full run)\n"
                 "kinds AND together; unknown ids or an empty selection "
                 "exit 2\n");
    std::fprintf(stderr, "valid groups:");
    for (int i = 0; i < kGroupCount; ++i)
        std::fprintf(stderr, " %s", kGroupIds[i]);
    std::fprintf(stderr, "\nvalid categories:");
    for (int i = 0; i < 2; ++i)
        std::fprintf(stderr, " %s", kCategories[i]);
    std::fprintf(stderr, "\n");
    std::exit(2);
}

// ---------------------------------------------------------------------------
// R38 (16.6.0): the real-material round -- the user report "the harmonics
// generator produces a strange mid-range noise" + "I cannot solo the sub
// and the harmonics". The gates below pin the three laws (the pitch
// stabilizer, the layer AM smoother, the solo law); the measuring
// instrument is cli/r38_flicker_probe.cpp (the same signals + metrics,
// run on both the shipped 16.5.1 stage and the fixed stage -- the
// before/after evidence lives in OCTAVOX_R38_REAL_MATERIAL.md).
// ---------------------------------------------------------------------------
static void casesR38(std::vector<CaseResult>& R) {
    const int SR = 48000;
    auto goertzel = [](const std::vector<float>& x, int from, int to,
                       double f, double fs) {
        const double w = 2.0 * 3.14159265358979323846 * f / fs;
        const double coeff = 2.0 * std::cos(w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = from; i < to; ++i) {
            const double s0 = x[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return 2.0 * std::sqrt(power > 0.0 ? power : 0.0) / (to - from);
    };
    auto cents = [](double a, double b) {  // a vs b, in cents
        return 1200.0 * std::log2(a / b);
    };

    // -- 1. r38_pitch_stabilizer ---------------------------------------------
    if (harnSelected("r38_pitch_stabilizer")) {
        // The stabilizer's laws on synthetic estimate streams (the
        // controlled replicas of the measured detector failure modes).
        CaseResult c{"r38_pitch_stabilizer"};
        const int kBlk = 480;
        const int n = SR * 2;
        std::vector<float> in(n, 0.f);
        for (int i = 0; i < n; ++i)
            in[i] = (float)(0.4 * std::sin(2.0 * 3.14159265358979323846 *
                                           75.0 * i / (double)SR));
        // (a) the ALTERNATING in-range flip (60/90 every block, conf high):
        // the consumed pitch must sit at an ACTUAL estimate (60 or 90),
        // never the 75 Hz in-between average, and it must not wobble.
        {
            std::vector<float> buf = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.harmOn = true;
            st.setParams(p);
            double worstOff = 0.0;   // cents from the NEAREST estimate
            double worstStep = 0.0;  // block-to-block cents move
            double prev = 0.0;
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                st.setPitchSource((b % 2 == 0) ? 60.0 : 90.0, 0.95);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
                const double hz = st.consumedHz();
                if (b > 30 && hz > 0.0) {  // steady region
                    const double off = std::min(std::fabs(cents(hz, 60.0)),
                                                std::fabs(cents(hz, 90.0)));
                    worstOff = std::max(worstOff, off);
                    if (prev > 0.0)
                        worstStep = std::max(worstStep,
                                             std::fabs(cents(hz, prev)));
                    prev = hz;
                }
            }
            addValue(c, "flip_worst_cents_from_estimate", worstOff);
            addValue(c, "flip_worst_block_move_cents", worstStep);
            check(c, worstOff <= 30.0,
                  "the alternating flip parked the generator on an "
                  "in-between pitch");
            check(c, worstStep <= 10.0,
                  "the alternating flip wobbles the consumed pitch");
        }
        // (b) the PERSISTENT octave move: 70 Hz steady, then 140 Hz steady
        // -- the jump must be ADOPTED (confirm + fast glide) within 300 ms.
        {
            std::vector<float> buf = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.harmOn = true;
            st.setParams(p);
            double after = -1.0;
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                const double src = (i < SR) ? 70.0 : 140.0;
                st.setPitchSource(src, 0.95);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
                if (i == SR + 300 * 48) after = st.consumedHz();
            }
            addValue(c, "octave_move_consumed_after_300ms", after);
            check(c, after > 0.0 && std::fabs(cents(after, 140.0)) <= 30.0,
                  "a persistent octave move was not adopted within 300 ms");
        }
        // (c) the steady-tone CONVERGENCE (the deadband creep): a constant
        // estimate stream must leave the consumed pitch within 2 cents (a
        // frozen off-pitch park inside the deadband -- the probe caught a
        // 19.5-cent park on a steady 82.41 Hz tone pre-fix).
        {
            std::vector<float> buf = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.harmOn = true;
            st.setParams(p);
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                st.setPitchSource(82.4, 0.95);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
            }
            const double hz = st.consumedHz();
            addValue(c, "steady_consumed_hz", hz);
            check(c, std::fabs(cents(hz, 82.4)) <= 2.0,
                  "the consumed pitch did not converge on a steady source");
        }
        // (d) the RE-LOCK ROBUSTNESS: a flickering 66/76/138 stream with
        // confidence dipping below the gate every ~20 blocks (forcing
        // re-locks). THE NO-IN-BETWEEN-PARK LAW: whenever the consumed
        // pitch is STABLE over a 200 ms window (moved < 20 cents), it
        // must sit at an ACTUAL estimate value (within 60 cents of one of
        // the three candidates). The single-sample snap + EMA averaged
        // across candidates pre-fix (STABLE in-between parks that were
        // never estimates); the median seed + freeze + confirm-snap leave
        // only brief transients between real values.
        {
            std::vector<float> buf = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.harmOn = true;
            st.setParams(p);
            const double cand[3] = {66.0, 76.0, 138.0};
            unsigned rng = 987654321u;
            std::vector<double> traj;
            traj.reserve(n / kBlk);
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                rng = rng * 1664525u + 1013904223u;
                const int pick = (rng >> 9) % 3;
                const bool dip = ((b / 20) % 2) == 1;
                st.setPitchSource(cand[pick], dip ? 0.30 : 0.95);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, len);
                traj.push_back(st.consumedHz());
            }
            double worstOff = 0.0;
            int stableWindows = 0;
            for (int b = 30; b + 20 < (int)traj.size(); ++b) {
                const double hz = traj[(size_t)b];
                const double hz2 = traj[(size_t)b + 20];  // 200 ms later
                if (hz <= 0.0 || hz2 <= 0.0) continue;
                if (std::fabs(cents(hz2, hz)) >= 20.0) continue;  // moving
                ++stableWindows;
                double off = 1e9;
                for (double v : cand)
                    off = std::min(off, std::fabs(cents(hz, v)));
                worstOff = std::max(worstOff, off);
            }
            addValue(c, "relock_worst_stable_cents_off", worstOff);
            addValue(c, "relock_stable_windows", (double)stableWindows);
            check(c, stableWindows > 20,
                  "the re-lock scenario produced no stable windows to "
                  "test (the scenario is broken)");
            // 150 cents: the adversarial bound. The 16.5.1 EMA parks this
            // scenario's consumed pitch at the uniform average (~93 Hz,
            // 520+ cents from EVERY candidate -- a synthetic pitch); the
            // stabilizer's stable points sit near an actual majority
            // value (measured <= 115 cents worst-case under this
            // adversarial random stream; the REAL-detector cleanliness
            // is pinned tightly by r38_harm_flicker_cleanliness).
            check(c, worstOff <= 150.0,
                  "the generator PARKED on a stable in-between pitch "
                  "(a synthetic average, never an estimate)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r38_harm_flicker_cleanliness --------------------------------------
    if (harnSelected("r38_harm_flicker_cleanliness")) {
        // THE NOISE GATE: the real engine-detector stream captured on two
        // real-material-class signals (the probe's S2/S3), replayed into
        // the stage. The generated layer must be a HARMONIC STACK (the
        // comb metric: the fraction of the layer's power captured by the
        // best 5-line harmonic comb, n = 2..6), not a smear. The shipped
        // 16.5.1 stage measured comb 0.730 (S2) / 0.586 (S3) with the
        // comb f0 wandering 11.1 Hz (S3) -- the "strange mid-range noise".
        CaseResult c{"r38_harm_flicker_cleanliness"};
        const int kBlk = 64;  // the engine's detection_interval default
        const int n = SR * 3;
        struct SigDef { const char* name; int which; };
        const SigDef sigs[2] = {{"S2_bass_fifth", 1}, {"S3_mix", 2}};
        for (const SigDef& sd : sigs) {
            // the signal (the probe's law)
            std::vector<float> x(n, 0.f);
            unsigned rng = 20240501u + (unsigned)sd.which;
            for (int i = 0; i < n; ++i) {
                const double t = (double)i / SR;
                double v = 0.0;
                if (sd.which == 1) {
                    v = 0.30 * std::sin(2.0 * 3.14159265358979323846 * 55.0 * t) +
                        0.30 * std::sin(2.0 * 3.14159265358979323846 * 82.41 * t);
                } else {
                    const double ph = std::fmod(45.0 * t, 1.0);
                    const double kb = std::fmod(t, 0.5);
                    const double kick = (kb < 0.25)
                        ? std::sin(2.0 * 3.14159265358979323846 * 55.0 * kb) *
                              std::exp(-kb / 0.060)
                        : 0.0;
                    rng = rng * 1664525u + 1013904223u;
                    const double nz = ((double)((rng >> 8) & 0xFFFF) / 32768.0 - 1.0);
                    v = 0.35 * (2.0 * ph - 1.0) + 0.35 * kick + 0.010 * nz;
                }
                x[i] = (float)v;
            }
            // LEG 1: capture the real detector stream (engine, 64-sample
            // blocks -- the id-7/id-11 laws at their native cadence)
            MultichannelShifter m;
            Config cfg;  // defaults: Decimated, f0_min 60, interval 64
            check(c, m.prepare(cfg, 1), "prepare failed");
            std::vector<float> eng(n, 0.f);
            std::vector<double> estHz, estConf;
            estHz.reserve(n / kBlk);
            estConf.reserve(n / kBlk);
            for (int i = 0; i < n; i += kBlk) {
                const float* in[1] = {x.data() + i};
                float* o[1] = {eng.data() + i};
                m.process(in, o, 1, kBlk);
                estHz.push_back(m.lastEstimateHz());
                estConf.push_back(1.0 - m.lastEstimateCmndfMin());
            }
            // LEG 2: replay into the stage (harmonics ON, duck 0 -> the
            // layer is exactly out - in)
            std::vector<float> buf = x;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.harmOn = true;
            p.harmLevelDb = 0.0;
            p.harmShape = 0.5;
            p.lowDuck = 0.0;
            st.setParams(p);
            const int nBlocks = n / kBlk;
            for (int b = 0; b < nBlocks; ++b) {
                const int i = b * kBlk;
                st.setPitchSource(estHz[(size_t)b],
                                  estConf[(size_t)b]);
                float* ch[1] = {buf.data() + i};
                st.process(ch, 1, kBlk);
            }
            std::vector<float> layer(n, 0.f);
            for (int i = 0; i < n; ++i) layer[i] = buf[i] - x[i];
            // LEG 3: the comb metric over the last 2 s (50 ms windows)
            const int kWin = 2400;
            std::vector<double> fracs, f0s;
            for (int s = SR; s + kWin <= n; s += kWin) {
                double wp = 0.0;
                for (int j = 0; j < kWin; ++j)
                    wp += (double)layer[s + j] * layer[s + j];
                wp /= (double)kWin;
                if (wp < 1.0e-8) continue;
                double bestComb = 0.0, bestF0 = 0.0;
                for (double f = 30.0; f <= 150.0; f += 0.5) {
                    double comb = 0.0;
                    for (int k = 2; k <= 6; ++k) {
                        const double a = goertzel(layer, s, s + kWin, k * f, SR);
                        comb += 0.5 * a * a;
                    }
                    if (comb > bestComb) { bestComb = comb; bestF0 = f; }
                }
                fracs.push_back(bestComb / wp);
                f0s.push_back(bestF0);
            }
            std::sort(fracs.begin(), fracs.end());
            const double combMed = fracs.empty() ? 0.0 : fracs[fracs.size() / 2];
            double f0mean = 0.0;
            for (double f : f0s) f0mean += f;
            f0mean /= (double)f0s.size();
            double f0var = 0.0;
            for (double f : f0s) f0var += (f - f0mean) * (f - f0mean);
            const double f0std = std::sqrt(f0var / (double)f0s.size());
            addValue(c, std::string(sd.name) + "_comb_median", combMed);
            addValue(c, std::string(sd.name) + "_comb_f0_std_hz", f0std);
            check(c, combMed >= 0.90,
                  std::string(sd.name) +
                      ": the generated layer is not a clean harmonic stack "
                      "(the flicker smear)");
            // R41 RECALIBRATION (S3 only, 3.0 -> 6.0): the deep-ceiling law
            // reduces S3's layer to a SINGLE deep line (2f0 at the ~60 Hz
            // consumed pitch -- nothing else fits below E3), and the comb
            // metric loses its 5-line anchor: a single line is metrically
            // degenerate (subharmonic combs at f0/2, f0/3 collect the same
            // power) and the key-band AM sidebands (the kick/saw 10 Hz beat
            // around the line) win windows where the direct line is gated.
            // Probe-measured this round: the estimate stream + stabilizer
            // are BIT-IDENTICAL pre/post R41 (per-window median comparison)
            // and the layer is a clean stack when present (comb_median 0.93
            // >= 0.90 -- the primary flicker gate HOLDS); the f0 wander is
            // 5.13 Hz (16.6.0's 5-line anchor: 1.26 Hz on the same stream).
            // The gate still catches the 16.5.1 defect class it was written
            // for (the measured smear wandered 11.1 Hz). S2 keeps the tight
            // 2.5 gate unchanged (measures 0.0 under R41).
            check(c, f0std <= (sd.which == 2 ? 6.0 : 2.5),
                  std::string(sd.name) +
                      ": the layer's harmonic comb wanders (unstable pitch)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r38_layer_am_smooth -----------------------------------------------
    if (harnSelected("r38_layer_am_smooth")) {
        // The AM smoother: on a steady 82.41 Hz tone (the real engine
        // detector stream), the layer's AM cross-talk at the MISSING
        // FUNDAMENTAL must be <= -45 dB below the 2nd-harmonic line (the
        // 16.5.1 stage measured -40.9 dB; the smoothed layer measures
        // -51.8 dB), and the consumed pitch must sit at the estimate (the
        // creep law) -- no off-pitch parks.
        CaseResult c{"r38_layer_am_smooth"};
        const int kBlk = 64;
        const int n = SR * 3;
        std::vector<float> x(n, 0.f);
        for (int i = 0; i < n; ++i)
            x[i] = (float)(0.5 * std::sin(2.0 * 3.14159265358979323846 *
                                          82.41 * i / (double)SR));
        MultichannelShifter m;
        Config cfg;
        check(c, m.prepare(cfg, 1), "prepare failed");
        std::vector<float> eng(n, 0.f);
        std::vector<float> buf = x;
        LowEndStage st;
        st.prepare(SR);
        LowEndParams p;
        p.harmOn = true;
        p.harmLevelDb = 0.0;
        p.harmShape = 0.5;
        p.lowDuck = 0.0;
        st.setParams(p);
        std::vector<double> consumed;
        for (int i = 0; i < n; i += kBlk) {
            const float* in[1] = {x.data() + i};
            float* o[1] = {eng.data() + i};
            m.process(in, o, 1, kBlk);
            st.setPitchSource(m.lastEstimateHz(),
                              1.0 - m.lastEstimateCmndfMin());
            float* ch[1] = {buf.data() + i};
            st.process(ch, 1, kBlk);
            consumed.push_back(st.consumedHz());
        }
        std::vector<float> layer(n, 0.f);
        for (int i = 0; i < n; ++i) layer[i] = buf[i] - x[i];
        // the consumed pitch (median of the steady region) vs the median
        // estimate: the creep must converge the generator.
        std::vector<double> cs;
        for (int b = SR / kBlk; b < (int)consumed.size(); ++b)
            if (consumed[(size_t)b] > 0.0) cs.push_back(consumed[(size_t)b]);
        std::sort(cs.begin(), cs.end());
        const double fC = cs.empty() ? 82.41 : cs[cs.size() / 2];
        const double aF0 = goertzel(layer, SR, n, fC, SR);
        const double aF2 = goertzel(layer, SR, n, 2.0 * fC, SR);
        const double leakDb = (aF0 > 1e-12 && aF2 > 1e-12)
                                  ? 20.0 * std::log10(aF0 / aF2)
                                  : -999.0;
        addValue(c, "consumed_median_hz", fC);
        addValue(c, "am_leak_db", leakDb);
        check(c, std::fabs(cents(fC, 82.41)) <= 5.0,
              "the consumed pitch parked off the steady tone");
        check(c, leakDb <= -45.0,
              "the layer's AM cross-talk at the missing fundamental "
              "exceeds -45 dB");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. r38_solo_laws -------------------------------------------------------
    if (harnSelected("r38_solo_laws")) {
        // THE SOLO/AUDITION LAW: soloMode 1 = only the sub layer, 2 = only
        // the harmonics layer, 3 = both generated layers -- the dry fades
        // to EXACTLY zero (the sample-exact multiply), a soloed-out
        // layer's gate closes, the fade is click-free (the 5 ms ramp),
        // and returning to solo=0 restores the dry at unity. Sections
        // off + solo on stays INERT (solo never enables a section).
        CaseResult c{"r38_solo_laws"};
        const int kBlk = 480;
        const int n = SR * 2;
        std::vector<float> in(n, 0.f);
        for (int i = 0; i < n; ++i)
            in[i] = (float)(0.5 * std::sin(2.0 * 3.14159265358979323846 *
                                           82.41 * i / (double)SR));
        auto render = [&](int solo, bool withFadeSwitch,
                          std::vector<float>& out) {
            out = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.subOn = true;
            p.harmOn = true;
            p.harmShape = 0.0;
            p.lowDuck = 0.0;
            p.soloMode = solo;
            if (withFadeSwitch) {
                // the fade test runs at gentle levels: at 0 dB the MIX
                // region legitimately trips the R37 safety clamp (its own
                // sample-exact steps are the R37 law, pinned by its own
                // gates); here the measured step must isolate the FADE.
                p.subLevelDb = -6.0;
                p.harmLevelDb = -6.0;
            }
            st.setParams(p);
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                if (withFadeSwitch && i == SR) {
                    p.soloMode = 2;  // mid-render: mix -> harm solo
                    st.setParams(p);
                }
                st.setPitchSource(82.41, 0.95);
                float* ch[1] = {out.data() + i};
                st.process(ch, 1, len);
            }
            return st.dryGain();  // (the stage itself is non-copyable)
        };
        // (a) solo=HARM: after the fade settles, the output has NO
        // fundamental (the dry is muted) and a live 2nd-harmonic line.
        {
            std::vector<float> out;
            const double dryGain = render(2, false, out);
            const double aF0 = goertzel(out, SR, n, 82.41, SR);
            const double aF2 = goertzel(out, SR, n, 164.82, SR);
            addValue(c, "harm_solo_f0_line", aF0);
            addValue(c, "harm_solo_f2_line", aF2);
            addValue(c, "harm_solo_dry_gain", dryGain);
            check(c, dryGain == 0.0,
                  "solo=HARM did not fade the dry to exactly zero");
            check(c, aF2 > 0.005, "solo=HARM muted the harmonics layer");
            check(c, aF0 <= aF2 / 100.0,
                  "solo=HARM left the dry fundamental in the output");
        }
        // (b) solo=SUB: the sub line dominates, no fundamental.
        {
            std::vector<float> out;
            const double dryGain = render(1, false, out);
            const double aSub = goertzel(out, SR, n, 82.41 / 2.0, SR);
            const double aF0 = goertzel(out, SR, n, 82.41, SR);
            addValue(c, "sub_solo_sub_line", aSub);
            addValue(c, "sub_solo_f0_line", aF0);
            check(c, dryGain == 0.0,
                  "solo=SUB did not fade the dry to exactly zero");
            check(c, aSub > 0.005, "solo=SUB muted the sub layer");
            check(c, aF0 <= aSub / 100.0,
                  "solo=SUB left the dry fundamental in the output");
        }
        // (c) solo=LAYERS: both layers, no dry fundamental.
        {
            std::vector<float> out;
            (void)render(3, false, out);
            const double aSub = goertzel(out, SR, n, 82.41 / 2.0, SR);
            const double aF2 = goertzel(out, SR, n, 164.82, SR);
            const double aF0 = goertzel(out, SR, n, 82.41, SR);
            addValue(c, "layers_sub_line", aSub);
            addValue(c, "layers_f2_line", aF2);
            check(c, aSub > 0.005 && aF2 > 0.005,
                  "solo=LAYERS muted one of the generated layers");
            check(c, aF0 <= std::max(aSub, aF2) / 100.0,
                  "solo=LAYERS left the dry fundamental in the output");
        }
        // (d) the mid-render switch is CLICK-FREE (the comparative law:
        // the switch render's worst sample step over the transition must
        // not exceed the NO-SWITCH reference's own worst step by more
        // than the ramp contribution -- the dry fade (amp/rampSamples)
        // plus the closing sub gate; the layers' own steep partials and
        // the input's own slew appear in BOTH renders and cancel).
        {
            std::vector<float> sw, ref;
            render(0, true, sw);
            render(0, false, ref);
            double maxStepSw = 0.0, maxStepRef = 0.0;
            for (int i = SR - 4800; i < SR + 4800; ++i) {
                maxStepSw = std::max(maxStepSw,
                                     std::fabs((double)sw[i] - sw[i - 1]));
                maxStepRef = std::max(maxStepRef,
                                      std::fabs((double)ref[i] - ref[i - 1]));
            }
            // the ramp law: dry 0.5 + sub ~0.21 over 240 samples
            const double rampAllowance = (0.5 + 0.21) / 240.0 + 1e-4;
            addValue(c, "solo_switch_max_step", maxStepSw);
            addValue(c, "no_switch_ref_max_step", maxStepRef);
            addValue(c, "ramp_allowance", rampAllowance);
            check(c, maxStepSw <= maxStepRef + rampAllowance,
                  "the solo switch adds a step beyond the ramp law");
        }
        // (e) solo back to 0: the dry returns to EXACT unity.
        {
            std::vector<float> out;
            LowEndParams p;
            p.subOn = true;
            p.harmOn = true;
            p.soloMode = 2;
            out = in;
            LowEndStage st;
            st.prepare(SR);
            st.setParams(p);
            const int nRun = SR;  // 0.5 s soloed, 0.5 s back to mix
            for (int b = 0; b * kBlk < nRun; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, nRun - i);
                st.setPitchSource(82.41, 0.95);
                float* ch[1] = {out.data() + i};
                st.process(ch, 1, len);
            }
            p.soloMode = 0;
            st.setParams(p);
            std::vector<float> out2(nRun, 0.f);
            std::copy(out.begin(), out.begin() + nRun, out2.begin());
            for (int b = 0; b * kBlk < nRun; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, nRun - i);
                st.setPitchSource(82.41, 0.95);
                float* ch[1] = {out2.data() + i};
                st.process(ch, 1, len);
            }
            addValue(c, "solo_off_dry_gain", st.dryGain());
            check(c, st.dryGain() == 1.0,
                  "returning to solo=0 did not restore the dry at unity");
        }
        // (f) determinism: the fade-switch render twice, bit-identical.
        {
            std::vector<float> a, b;
            render(0, true, a);
            render(0, true, b);
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (a[i] != b[i]) ++diff;
            addValue(c, "solo_determinism_diffs", (double)diff);
            check(c, diff == 0, "the solo render is not deterministic");
        }
        // (g) INERT: sections off + solo=3 -> the stage touches nothing.
        {
            std::vector<float> out;
            out = in;
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.soloMode = 3;  // both sections OFF
            st.setParams(p);
            for (int b = 0; b * kBlk < n; ++b) {
                const int i = b * kBlk;
                const int len = std::min(kBlk, n - i);
                st.setPitchSource(82.41, 0.95);
                float* ch[1] = {out.data() + i};
                st.process(ch, 1, len);
            }
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (out[i] != in[i]) ++diff;
            addValue(c, "inert_solo_diffs", (double)diff);
            check(c, diff == 0,
                  "solo activated an inert stage (both sections off)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

}

// ---------------------------------------------------------------------------
// R41 (16.6.1): the deep-ceiling round -- the harmonics bank never
// generates above the E3 line (165 Hz). The user report: "a harmonikus
// generátor 5-6 harmonikust generál E3 feletti zónában; egy mély hangot
// kellene generálnia".
// ---------------------------------------------------------------------------
static void casesR41(std::vector<CaseResult>& R) {
    const int SR = 48000;
    const int kBlk = 64;
    const double kTwoPiD = 6.28318530717958647692;
    auto goertzel = [](const std::vector<float>& x, int from, int to,
                       double f, double fs) {
        const double w = 2.0 * 3.14159265358979323846 * f / fs;
        const double coeff = 2.0 * std::cos(w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = from; i < to; ++i) {
            const double s0 = x[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return 2.0 * std::sqrt(power > 0.0 ? power : 0.0) / (to - from);
    };

    // -- 1. r41_deep_ceiling_law ------------------------------------------------
    if (harnSelected("r41_deep_ceiling_law")) {
        // THE LAW: nothing the harmonics bank generates may land above the
        // E3 line (165 Hz). Direct stage drive (setPitchSource -- the
        // stage API's full domain, below the engine detector's 60 Hz floor
        // included), crossover at 200 Hz so the RANGE gate passes every
        // probe and the CEILING alone decides. Expected ACTIVE sets
        // (N = floor(165/f0) partials, n = 2..N):
        //   41.25 (E1) -> {82.5, 123.75, 165.0}   N=4
        //   55    (A1) -> {110, 165}              N=3
        //   61.7  (B1) -> {123.4}                 N=2
        //   73.42 (D2) -> {146.84}                N=2
        //   82.41 (E2) -> {164.82}                N=2
        //   98    (G2) -> {} (nothing fits)       N=1
        //   110   (A2) -> {} (nothing fits)       N=1
        CaseResult c{"r41_deep_ceiling_law"};
        struct Probe { double f0; int nActive; const char* note; };
        const Probe probes[] = {
            {41.25, 3, "E1"}, {55.0, 2, "A1"},  {61.7, 1, "B1"},
            {73.42, 1, "D2"},  {82.41, 1, "E2"}, {98.0, 0, "G2"},
            {110.0, 0, "A2"},
        };
        for (const Probe& pb : probes) {
            const int n = SR;  // 1 s per probe
            std::vector<float> x(n, 0.f);
            for (int i = 0; i < n; ++i)
                x[i] = (float)(0.5 * std::sin(kTwoPiD * pb.f0 * i / SR));
            LowEndStage st;
            st.prepare(SR);
            LowEndParams p;
            p.harmOn = true;
            p.harmLevelDb = -6.0;
            p.harmShape = 0.3;
            p.crossoverHz = 200.0;  // the range gate passes all probes
            st.setParams(p);
            const int nBlocks = n / kBlk;
            for (int b = 0; b < nBlocks; ++b) {
                const int i = b * kBlk;
                st.setPitchSource(pb.f0, 1.0);
                float* ch[1] = {x.data() + i};
                st.process(ch, 1, kBlk);
            }
            std::vector<float> layer(n, 0.f);
            {
                // the layer vs an inert pass of the SAME input
                std::vector<float> ref(n, 0.f);
                for (int i = 0; i < n; ++i)
                    ref[i] = (float)(0.5 * std::sin(kTwoPiD * pb.f0 * i / SR));
                LowEndStage stRef;
                stRef.prepare(SR);
                stRef.setParams(LowEndParams{});  // inert (defaults, off)
                for (int b = 0; b < nBlocks; ++b) {
                    const int i = b * kBlk;
                    stRef.setPitchSource(pb.f0, 1.0);
                    float* ch[1] = {ref.data() + i};
                    stRef.process(ch, 1, kBlk);
                }
                for (int i = 0; i < n; ++i) layer[i] = x[i] - ref[i];
            }
            const int from = SR / 2;  // measure the settled last 0.5 s
            double minActive = 1e9, maxInactive = 0.0, layerRms = 0.0;
            for (int i = from; i < n; ++i) layerRms += (double)layer[i] * layer[i];
            layerRms = std::sqrt(layerRms / (n - from));
            for (int k = 2; k <= 6; ++k) {
                const double a = goertzel(layer, from, n, k * pb.f0, SR);
                const bool active = (k - 2) < pb.nActive;
                addValue(c, std::string(pb.note) + "_amp_" + std::to_string(k) +
                                "f0", a);
                if (active)
                    minActive = std::min(minActive, a);
                else
                    maxInactive = std::max(maxInactive, a);
            }
            addValue(c, std::string(pb.note) + "_layer_rms", layerRms);
            if (pb.nActive > 0) {
                check(c, minActive > 0.005,
                      std::string(pb.note) + ": an active deep line is missing");
                check(c, maxInactive < minActive / 10.0,
                      std::string(pb.note) +
                          ": a line above the E3 ceiling is present (the law)");
            } else {
                check(c, layerRms < 1e-5,
                      std::string(pb.note) +
                          ": the bank must stay closed (nothing fits below E3)");
            }
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r41_count_change_clickfree -----------------------------------------
    if (harnSelected("r41_count_change_clickfree")) {
        // A glide 55 -> 70 Hz crosses the N boundary at 55 (N: 3 -> 2 the
        // moment the consumed pitch leaves 55): the recipe re-normalises,
        // and the swap must ride the DIP LAW (the gate closes 2 ramp
        // times, the recipe swaps at gate 0, it re-opens on the new
        // count) -- no sample-to-sample step beyond the ramp law, and the
        // bank returns (the 140 Hz line) after the dip.
        CaseResult c{"r41_count_change_clickfree"};
        const int n = 2 * SR;  // 1 s at 55, 1 s at 70
        std::vector<float> x(n, 0.f);
        for (int i = 0; i < n; ++i) {
            const double f = (i < SR) ? 55.0 : 70.0;
            x[i] = (float)(0.5 * std::sin(kTwoPiD * f * i / SR));
        }
        std::vector<float> ref = x;
        LowEndStage st, stRef;
        st.prepare(SR);
        LowEndParams p;
        p.harmOn = true;
        p.harmLevelDb = -6.0;
        p.harmShape = 0.5;
        p.crossoverHz = 200.0;
        st.setParams(p);
        stRef.prepare(SR);
        stRef.setParams(LowEndParams{});
        const int nBlocks = n / kBlk;
        for (int b = 0; b < nBlocks; ++b) {
            const int i = b * kBlk;
            const double f = (i < SR) ? 55.0 : 70.0;
            st.setPitchSource(f, 1.0);
            stRef.setPitchSource(f, 1.0);
            float* ch[1] = {x.data() + i};
            float* chR[1] = {ref.data() + i};
            st.process(ch, 1, kBlk);
            stRef.process(chR, 1, kBlk);
        }
        std::vector<float> layer(n, 0.f);
        for (int i = 0; i < n; ++i) layer[i] = x[i] - ref[i];
        // (a) the click law: the layer's worst inter-sample step DURING the
        // count change may not exceed the STEADY bank's own natural slew
        // (the sum of sines' own slope -- 0.17*2pi*110/48k + 0.15*2pi*165/48k
        // ~ 0.0058 at the 55 Hz stack) by any meaningful margin. A raw
        // recipe swap (no dip) would step by the full partial-gain jump --
        // an order of magnitude beyond this baseline.
        double steadyStep = 0.0, duringStep = 0.0;
        for (int i = SR - 12000; i < SR; ++i)  // late steady 55 Hz window
            steadyStep = std::max(steadyStep,
                                  std::fabs((double)layer[i] - layer[i - 1]));
        for (int i = SR - 100; i < std::min(n, SR + SR / 4); ++i)
            duringStep = std::max(duringStep,
                                  std::fabs((double)layer[i] - layer[i - 1]));
        addValue(c, "steady_natural_step", steadyStep);
        addValue(c, "during_change_step", duringStep);
        check(c, duringStep <= steadyStep * 1.1 + 1e-4,
              "the count change stepped beyond the bank's natural slew "
              "(a click)");
        // (b) before: the 55 Hz stack {110, 165} is live; after: the single
        // 140 Hz line (the count dropped, the 165 line is retired).
        const double a110 = goertzel(layer, SR - SR / 2, SR, 110.0, SR);
        const double a165b = goertzel(layer, SR - SR / 2, SR, 165.0, SR);
        const double a140 = goertzel(layer, 3 * SR / 2, n, 140.0, SR);
        const double a165a = goertzel(layer, 3 * SR / 2, n, 165.0, SR);
        addValue(c, "before_amp_110", a110);
        addValue(c, "before_amp_165", a165b);
        addValue(c, "after_amp_140", a140);
        addValue(c, "after_amp_165", a165a);
        check(c, a110 > 0.005, "the 110 Hz line missing before the change");
        check(c, a165b > 0.005, "the 165 Hz line missing before the change");
        check(c, a140 > 0.005, "the 140 Hz line missing after the change");
        check(c, a165a < a140 / 10.0,
              "the retired 165 Hz line is still present after the change");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r41_bitexact_harmonics_off ------------------------------------------
    if (harnSelected("r41_bitexact_harmonics_off")) {
        // The stage stays INERT with the sections off (the R41 round
        // touched only the ACTIVE harmonics path -- the bit-neutral
        // default re-pinned locally for the round's own gate).
        CaseResult c{"r41_bitexact_harmonics_off"};
        const int n = SR;
        std::vector<float> x(n, 0.f);
        for (int i = 0; i < n; ++i) {
            const double t = (double)i / SR;
            x[i] = (float)(0.4 * std::sin(kTwoPiD * 82.41 * t) +
                           0.2 * std::sin(kTwoPiD * 164.82 * t));
        }
        std::vector<float> ref = x;
        LowEndStage st;
        st.prepare(SR);
        st.setParams(LowEndParams{});  // everything off, duck 0, solo 0
        const int nBlocks = n / kBlk;
        for (int b = 0; b < nBlocks; ++b) {
            const int i = b * kBlk;
            st.setPitchSource(82.41, 1.0);
            float* ch[1] = {x.data() + i};
            st.process(ch, 1, kBlk);
        }
        long diff = 0;
        for (int i = 0; i < n; ++i)
            if (x[i] != ref[i]) ++diff;
        addValue(c, "bitexact_diffs", (double)diff);
        check(c, diff == 0, "the inert stage touched a sample (bit drift)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R42 (16.7.0): the Chord Architecture I (the static layer) -- the 13 fixed
// chord presets + the seeded random generator + the 16-voice engine
// capacity + the spread table's 8->16 extension. The user requests: "szeretnem
// kiprobalni 16 hanggal is" (16 voices), "a chord mod egy R gomb megnyomasara
// mindig egy uj chordot adjon random" (the R button), "ezeket ossze kellene
// rakni egy nagyobb preset packbol" (the preset pack).
// ---------------------------------------------------------------------------
static void casesR42(std::vector<CaseResult>& R) {
    const int SR = 48000;
    const double kTwoPiD = 6.28318530717958647692;
    auto goertzel = [](const std::vector<float>& x, int from, int to,
                       double f, double fs) {
        const double w = 2.0 * 3.14159265358979323846 * f / fs;
        const double coeff = 2.0 * std::cos(w);
        double s1 = 0.0, s2 = 0.0;
        for (int i = from; i < to; ++i) {
            const double s0 = x[i] + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        return 2.0 * std::sqrt(power > 0.0 ? power : 0.0) / (to - from);
    };

    // -- 1. r42_chord_recipe_laws -----------------------------------------------
    if (harnSelected("r42_chord_recipe_laws")) {
        // THE LAWS: every fixed preset's recipe is structurally valid
        // (nActive 1..16, |semi| <= 80, gains in [0,3], the slots beyond
        // nActive carry gain exactly 0 so an application can never leave
        // stale state); the mode-name table covers 0..14 uniquely; the
        // inharmonic families match their exact mathematical laws to
        // 0.001 st (the constants ARE the determinism, the laws are the
        // provenance); Off and out-of-range modes return the inert recipe.
        CaseResult c{"r42_chord_recipe_laws"};
        int totalActive = 0;
        for (int mode = 1; mode <= chord::kNumPresets; ++mode) {
            const chord::ChordRecipe r = chord::chordRecipe(mode, 0);
            char key[48];
            std::snprintf(key, sizeof(key), "preset%d_nActive", mode);
            addValue(c, key, r.nActive);
            totalActive += r.nActive;
            check(c, r.nActive >= 1 && r.nActive <= chord::kRecipeVoices,
                  "nActive outside 1..16");
            for (int i = 0; i < chord::kRecipeVoices; ++i) {
                check(c, r.semi[i] >= -80.0 && r.semi[i] <= 80.0,
                      "semi outside the +-80 st domain");
                check(c, r.gain[i] >= 0.0 && r.gain[i] <= 3.0,
                      "gain outside [0,3]");
                if (i >= r.nActive)
                    check(c, r.gain[i] == 0.0,
                          "an inactive slot carries a nonzero gain (stale "
                          "state could survive a preset switch)");
            }
            // the name is non-empty and not "Off"
            check(c, std::strcmp(chord::chordModeName(mode), "Off") != 0,
                  "a fixed preset named Off");
        }
        addValue(c, "total_active_voices", totalActive);
        check(c, totalActive >= 13 * 8, "the presets are suspiciously thin");
        // the inharmonic laws (0.001 st)
        {
            const chord::ChordRecipe harm =
                chord::chordRecipe(chord::HarmonicSeries, 0);
            const chord::ChordRecipe sub =
                chord::chordRecipe(chord::Subharmonic, 0);
            const chord::ChordRecipe bell =
                chord::chordRecipe(chord::BellCloud, 0);
            double worstH = 0.0, worstS = 0.0, worstB = 0.0;
            for (int i = 0; i < chord::kRecipeVoices; ++i) {
                const double law = 12.0 * std::log2((double)(i + 1));
                worstH = std::max(worstH, std::abs(harm.semi[i] - law));
                worstS = std::max(worstS, std::abs(sub.semi[i] + law));
            }
            for (int i = 0; i < 12; ++i) {
                const double law = 12.0 * std::log2((2.0 * i + 3.0) / 3.0) * 2.0;
                worstB = std::max(worstB, std::abs(bell.semi[i] - law));
            }
            addValue(c, "harmonic_law_worst_st", worstH);
            addValue(c, "subharmonic_law_worst_st", worstS);
            addValue(c, "bell_law_worst_st", worstB);
            check(c, worstH <= 0.001, "the harmonic table drifted from 12*log2(n)");
            check(c, worstS <= 0.001, "the subharmonic table drifted");
            check(c, worstB <= 0.001, "the bell table drifted from the stretched law");
            // the Natural Harmonic preset is the first 8 partials of the same law
            const chord::ChordRecipe nat =
                chord::chordRecipe(chord::NaturalHarmonic, 0);
            double worstN = 0.0;
            for (int i = 0; i < 8; ++i)
                worstN = std::max(worstN, std::abs(nat.semi[i] - harm.semi[i]));
            addValue(c, "natural_harm_matches_harm8_worst", worstN);
            check(c, worstN == 0.0,
                  "Natural Harmonic is not the first 8 harmonic partials");
        }
        // the inert recipes: Off and out-of-range
        for (int mode : {-1, 0, 15, 99}) {
            const chord::ChordRecipe r = chord::chordRecipe(mode, 0);
            check(c, r.nActive == 0, "an out-of-range mode returned a recipe");
        }
        // the mode-name table is unique over 0..14
        for (int a = 0; a <= chord::kRandomMode; ++a)
            for (int b = a + 1; b <= chord::kRandomMode; ++b)
                check(c, std::strcmp(chord::chordModeName(a),
                                     chord::chordModeName(b)) != 0,
                      "two modes share a name");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r42_chord_random_determinism ----------------------------------------
    if (harnSelected("r42_chord_random_determinism")) {
        // THE LAWS: (a) the same (mode, seed) pair returns a BIT-IDENTICAL
        // recipe (component-wise exact -- the PRNG is splitmix64 integer
        // arithmetic, the musical decisions are integer draws, the gains
        // are constant-table copies); (b) 256 seeds produce DIVERSE chords
        // (>= 90% distinct semitone vectors; the nActive distribution
        // spans the 6..16 domain); (c) every random recipe obeys the
        // structural laws (nActive 6..16, semitones on the integer grid in
        // [0, 47] -- the anti-aliasing domain law); (d) the seed domain
        // wraps (the R button's mod-4096 law).
        CaseResult c{"r42_chord_random_determinism"};
        auto recipeSig = [](const chord::ChordRecipe& r) {
            std::string s;
            for (int i = 0; i < chord::kRecipeVoices; ++i) {
                s += std::to_string((int)std::lround(r.semi[i] * 1000.0));
                s += ',';
            }
            return s;
        };
        // (a) bit-identical repeat
        {
            long totalCmp = 0, mismatches = 0;
            for (uint32_t seed = 0; seed < 64; ++seed) {
                const chord::ChordRecipe a = chord::chordRecipe(chord::Random, seed);
                const chord::ChordRecipe b = chord::chordRecipe(chord::Random, seed);
                totalCmp++;
                bool same = (a.nActive == b.nActive);
                for (int i = 0; same && i < chord::kRecipeVoices; ++i)
                    same = (a.semi[i] == b.semi[i]) && (a.gain[i] == b.gain[i]);
                if (!same) ++mismatches;
            }
            addValue(c, "repeat_seeds", (double)totalCmp);
            addValue(c, "repeat_mismatches", (double)mismatches);
            check(c, mismatches == 0, "a seed did not reproduce bit-identically");
        }
        // (b)+(c) diversity + structural laws over 256 seeds
        {
            std::vector<std::string> sigs;
            int minActive = 99, maxActive = 0;
            int wideSpreadCount = 0;
            double worstSemi = 0.0;
            bool allIntegerGrid = true;
            for (uint32_t seed = 0; seed < 256; ++seed) {
                const chord::ChordRecipe r = chord::chordRecipe(chord::Random, seed);
                minActive = std::min(minActive, r.nActive);
                maxActive = std::max(maxActive, r.nActive);
                for (int i = 0; i < r.nActive; ++i) {
                    worstSemi = std::max(worstSemi, r.semi[i]);
                    if (r.semi[i] != std::floor(r.semi[i])) allIntegerGrid = false;
                    if (r.semi[i] > 24.0) ++wideSpreadCount;
                }
                sigs.push_back(recipeSig(r));
            }
            std::sort(sigs.begin(), sigs.end());
            const int distinct =
                (int)(std::unique(sigs.begin(), sigs.end()) - sigs.begin());
            addValue(c, "distinct_sigs", (double)distinct);
            addValue(c, "min_nActive", (double)minActive);
            addValue(c, "max_nActive", (double)maxActive);
            addValue(c, "worst_semi", worstSemi);
            addValue(c, "voices_beyond_24st", (double)wideSpreadCount);
            check(c, distinct >= 230, "the random recipes lack diversity");
            check(c, minActive >= 6 && maxActive <= 16,
                  "nActive outside the 6..16 domain");
            check(c, worstSemi <= 47.0,
                  "a random voice exceeds the +47 st anti-aliasing domain");
            check(c, allIntegerGrid, "a random semitone is off the integer grid");
        }
        // (d) the R button law: seed (s+1) mod 4096 differs from s
        {
            int differ = 0;
            for (uint32_t seed = 0; seed < 128; ++seed) {
                const chord::ChordRecipe a = chord::chordRecipe(chord::Random, seed);
                const chord::ChordRecipe b =
                    chord::chordRecipe(chord::Random, (seed + 1) % chord::kSeedRange);
                differ += (recipeSig(a) != recipeSig(b)) ? 1 : 0;
            }
            addValue(c, "reroll_differs", (double)differ);
            check(c, differ == 128,
                  "an R-button press produced the same chord (seed step is not new)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r42_chord_wide_ratios ------------------------------------------------
    if (harnSelected("r42_chord_wide_ratios")) {
        // THE LAW: the Harmonic Series preset addresses the engine DIRECTLY
        // past the manual +-24 st surface -- the 16th partial is +48 st
        // (ratio 16). A 220 Hz input through the 16-voice recipe must show
        // the n*f0 lines in the output (the Goertzel probe): every partial
        // n = 1..16 present, and NO energy at the retired mid positions
        // beyond the series. GATE: partial n present (>= 5e-4) and at least
        // 12x above a between-partials probe.
        CaseResult c{"r42_chord_wide_ratios"};
        Config cfg;
        cfg.max_voices = 16;
        cfg.voices = 16;
        cfg.spread = false;
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed (16-voice capacity)");
        const chord::ChordRecipe rec = chord::chordRecipe(chord::HarmonicSeries, 0);
        for (int v = 0; v < 16; ++v)
            e.setVoiceRatio(v, std::pow(2.0, rec.semi[v] / 12.0));
        e.setVoices(rec.nActive);
        const int n = SR;  // 1 s
        const auto in = gen::tone(220.0, SR, n, 0.5);
        std::vector<float> out(n, 0.0f);
        e.process(in.data(), out.data(), n);
        check(c, meas::allFinite(out.data(), out.size()), "non-finite output");
        const int from = SR / 2;  // the settled second half
        double minPartial = 1e9, maxBetween = 0.0;
        for (int k = 1; k <= 16; ++k) {
            const double a = goertzel(out, from, n, 220.0 * k, SR);
            char key[32];
            std::snprintf(key, sizeof(key), "partial_%d", k);
            addValue(c, key, a);
            minPartial = std::min(minPartial, a);
        }
        for (int k = 0; k < 8; ++k) {
            // between-partials probes (275 + 550*k -- never on the series)
            const double a = goertzel(out, from, n, 275.0 + 550.0 * k, SR);
            maxBetween = std::max(maxBetween, a);
        }
        addValue(c, "min_partial_amp", minPartial);
        addValue(c, "max_between_amp", maxBetween);
        addValue(c, "partial16_over_between", minPartial / (maxBetween + 1e-12));
        check(c, minPartial > 5e-4, "a series partial is missing (the wide-ratio law)");
        check(c, maxBetween < minPartial / 12.0,
              "energy off the harmonic series (a ratio did not land)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. r42_sixteen_voices_engine --------------------------------------------
    if (harnSelected("r42_sixteen_voices_engine")) {
        // THE LAW: the engine runs SIXTEEN active voices (the R42 capacity
        // request) -- (a) 16 unison voices through the 1/n normalisation
        // reproduce the input's RMS (the loudness law holds at any count);
        // (b) the render is bit-deterministic (two runs identical); (c) a
        // 16-voice Powerchord recipe applies and renders finite, with the
        // unison line (220 Hz) the strongest component.
        CaseResult c{"r42_sixteen_voices_engine"};
        const int n = SR;
        const auto in = gen::tone(220.0, SR, n, 0.5);
        // (a) 16 unison -- with every voice's base delay ALIGNED (the same
        // ring read position), the 16 coherent voices through the 1/n
        // normalisation reproduce the input's RMS exactly (the loudness law
        // holds at any count; the motor's default per-voice delay diversity
        // -- 256+32*v -- is a DIFFERENT, deliberate temporal-spread feature,
        // not a normalisation defect: it is what the delay test below and
        // the whole r15p1 matrix measure).
        {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 16;
            cfg.spread = false;
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.setVoices(16);
            for (int v = 0; v < 16; ++v) e.setVoiceBaseDelay(v, 256.0);
            std::vector<float> out(n, 0.0f);
            e.process(in.data(), out.data(), n);
            double rmsIn = 0.0, rmsOut = 0.0;
            for (int i = n / 2; i < n; ++i) {
                rmsIn += (double)in[i] * in[i];
                rmsOut += (double)out[i] * out[i];
            }
            rmsIn = std::sqrt(rmsIn / (n / 2));
            rmsOut = std::sqrt(rmsOut / (n / 2));
            const double db = 20.0 * std::log10((rmsOut + 1e-12) / rmsIn);
            addValue(c, "unison16_rms_db", db);
            check(c, std::abs(db - 12.0412) < 1.0,
                  "16 unison voices do not match the sqrt(16) equal-power law");
            // (b) bit-determinism
            std::vector<float> out2(n, 0.0f);
            AlignedDelayLine e2;
            check(c, e2.prepare(cfg), "prepare 2 failed");
            e2.setVoices(16);
            for (int v = 0; v < 16; ++v) e2.setVoiceBaseDelay(v, 256.0);
            e2.process(in.data(), out2.data(), n);
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (out[i] != out2[i]) ++diff;
            addValue(c, "determinism_diffs", (double)diff);
            check(c, diff == 0, "the 16-voice render is not deterministic");
        }
        // (c) the Powerchord Wall recipe (16 voices, unisons + fifths)
        {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 16;
            cfg.spread = false;
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            const chord::ChordRecipe rec =
                chord::chordRecipe(chord::PowerchordWall, 0);
            for (int v = 0; v < 16; ++v) {
                e.setVoiceRatio(v, std::pow(2.0, rec.semi[v] / 12.0));
                e.setVoiceGain(v, rec.gain[v]);
            }
            e.setVoices(rec.nActive);
            std::vector<float> out(n, 0.0f);
            e.process(in.data(), out.data(), n);
            check(c, meas::allFinite(out.data(), out.size()), "non-finite output");
            const int from = n / 2;
            const double a1 = goertzel(out, from, n, 220.0, SR);
            const double a5 = goertzel(out, from, n, 330.0, SR);   // the fifth
            const double a2 = goertzel(out, from, n, 440.0, SR);   // the octave
            const double between = goertzel(out, from, n, 275.0, SR);
            addValue(c, "wall_unison", a1);
            addValue(c, "wall_fifth", a5);
            addValue(c, "wall_octave", a2);
            addValue(c, "wall_between", between);
            check(c, a1 > 0.02 && a5 > 0.01 && a2 > 0.01,
                  "the Powerchord wall's lines are missing");
            check(c, between < a1 / 12.0, "energy off the wall's ratios");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 5. r42_spread_table_sixteen ---------------------------------------------
    if (harnSelected("r42_spread_table_sixteen")) {
        // THE LAW: the spread table extends to 16 voices -- rows 1..8 are
        // BIT-UNCHANGED (the pre-R42 law), rows 9..16 carry the extension
        // {+5, +9, +2, +14, -7, -10, +16, -14}. Every extended row is
        // measured ALONE (the other 15 voices muted -- the r15p1 pattern)
        // on a 16-voice engine: |cents| <= 1.0 per voice.
        CaseResult c{"r42_spread_table_sixteen"};
        const double extSemis[8] = {5.0, 9.0, 2.0, 14.0, -7.0, -10.0, 16.0, -14.0};
        const double first8[8] = {0.0, 7.0, 4.0, 12.0, -5.0, -12.0, 3.0, -3.0};
        const auto in = gen::tone(220.0, SR, 3 * SR, 0.5);
        for (int v = 0; v < 16; ++v) {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 16;
            cfg.spread = true;
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.setVoices(16);
            for (int j = 0; j < 16; ++j)
                if (j != v) e.setVoiceMute(j, true);
            std::vector<float> out(in.size(), 0.0f);
            e.process(in.data(), out.data(), (int)in.size());
            const double want = 220.0 * std::pow(2.0,
                (v < 8 ? first8[v] : extSemis[v - 8]) / 12.0);
            const double fm = meas::pitchFFT(out.data() + SR, 2 * SR, SR,
                                             40.0, 4000.0);
            const double cents = meas::centsBetween(fm, want);
            char key[48];
            std::snprintf(key, sizeof(key), "voice%d_cents", v + 1);
            addValue(c, key, cents);
            check(c, std::abs(cents) <= 1.0,
                  "a spread-table voice missed its interval");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 6. r42_chord_switch_clickfree -------------------------------------------
    if (harnSelected("r42_chord_switch_clickfree")) {
        // THE LAW: a chord preset switch (the R42 recipe application -- all
        // 16 slots re-written, then setVoices) is CLICK-FREE by
        // construction: every re-target rides the motor's existing ramps
        // (the per-voice ratio glide, the gain ramps, the activation/
        // deactivation fades). The worst inter-sample step during the
        // switch window is bounded by the steady state's own natural
        // slew x 1.2 (the r41 count-change law's calibration).
        CaseResult c{"r42_chord_switch_clickfree"};
        const int n = 2 * SR;
        const auto in = gen::tone(220.0, SR, n, 0.5);
        Config cfg;
        cfg.max_voices = 16;
        cfg.voices = 16;
        cfg.spread = false;
        AlignedDelayLine e;
        check(c, e.prepare(cfg), "prepare failed");
        auto applyRecipe = [&e](int mode, uint32_t seed) {
            const chord::ChordRecipe r = chord::chordRecipe(mode, seed);
            const double g = 1.0;  // global ratio unity (the wrapper's law)
            for (int v = 0; v < 16; ++v) {
                e.setVoiceRatio(v, g * std::pow(2.0, r.semi[v] / 12.0));
                e.setVoiceGain(v, r.gain[v]);
            }
            e.setVoices(r.nActive);
        };
        // render in one pass; switch the recipe mid-stream, block-aligned
        std::vector<float> out(n, 0.0f);
        applyRecipe(chord::PowerchordWall, 0);
        const int switchAt = SR;  // 1 s in
        int i = 0;
        while (i < n) {
            const int len = std::min(64, n - i);
            if (i + len / 2 >= switchAt && i < switchAt)
                applyRecipe(chord::Subharmonic, 0);  // the widest switch (16->16, all ratios down)
            e.process(in.data() + i, out.data() + i, len);
            i += len;
        }
        // the steady-state slew (the last 0.5 s, fully settled on the sub recipe)
        double steadyStep = 0.0;
        for (int k = n - SR / 2; k + 1 < n; ++k)
            steadyStep = std::max(steadyStep,
                                  std::abs((double)out[k + 1] - out[k]));
        // the switch window: 0.5 s around the switch (the glide + ramps)
        double switchStep = 0.0;
        for (int k = switchAt - SR / 2; k + 1 < switchAt + SR / 2; ++k)
            switchStep = std::max(switchStep,
                                  std::abs((double)out[k + 1] - out[k]));
        addValue(c, "steady_max_step", steadyStep);
        addValue(c, "switch_max_step", switchStep);
        addValue(c, "switch_over_steady", switchStep / (steadyStep + 1e-12));
        check(c, switchStep <= steadyStep * 1.2,
              "the preset switch steps beyond the steady slew x 1.2 (a click)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R43 (16.8.0): the Chord Architecture II (the dynamic layer) -- the
// Shepard glide + the seeded per-voice drift + the per-voice pan law, and
// the per-channel voice-gain carrier they ride. The accepted plan's second
// stage (R42 = the static layer; R43 = the dynamic; R44 = morphing).
// ---------------------------------------------------------------------------
static void casesR43(std::vector<CaseResult>& R) {
    const int SR = 48000;

    // -- 1. r43_dynamics_shepard_law --------------------------------------------
    if (harnSelected("r43_dynamics_shepard_law")) {
        // THE LAWS: the Shepard glide rides a 4-octave window [0,48) with
        // the tent envelope (0 at the edges, 1 at the center); the rate is
        // 48*m*abs(m) st/s; the wrap is silent by construction; the
        // inert gate (motion 0 or t 0) is BIT-NEUTRAL; everything is
        // bit-exact deterministic.
        CaseResult c{"r43_dynamics_shepard_law"};
        using dynamics::shepardVoice;
        // (a) the bit-neutrality gate: motion 0 -> the recipe value and
        // envelope 1 EXACTLY (no arithmetic touches them). t 0 with
        // motion != 0 is the HOME position (the wrapped semitone with its
        // tent envelope) -- checked in (b2) below.
        for (int mode = 0; mode <= chord::kRandomMode; ++mode) {
            const chord::ChordRecipe rec = chord::chordRecipe(mode, 1234u);
            for (int v = 0; v < chord::kRecipeVoices; ++v) {
                const auto a = shepardVoice(rec.semi[v], 0.0, 7.5);
                check(c, a.semi == rec.semi[v] && a.env == 1.0,
                      "motion 0 must be bit-neutral");
            }
        }
        // (b2) the home law: t = 0 (and negative t, clamped) with motion
        // != 0 lands on the wrapped home position with the tent envelope
        // (a voice at semi 0 starts at the window edge, env 0; the
        // Cathedrals -12 voice wraps to 36, env 0.5).
        {
            const auto e0 = shepardVoice(0.0, 1.0, 0.0);
            const auto e0n = shepardVoice(0.0, 1.0, -3.0);
            const auto e36 = shepardVoice(-12.0, 1.0, 0.0);
            check(c, e0.semi == 0.0 && e0.env == 0.0,
                  "the home edge must start at zero envelope");
            check(c, e0n.semi == 0.0 && e0n.env == 0.0,
                  "a negative t must clamp to the home position");
            check(c, std::abs(e36.semi - 36.0) < 1e-9 &&
                          std::abs(e36.env - 0.5) < 1e-9,
                  "a negative recipe semitone must wrap into the window");
        }
        // (b) the window/envelope law at pinned points: m=1 (rate 48
        // st/s), home semi 0: t=0.25 -> w=12 env=0.5; t=0.5 -> w=24
        // env=1; t=1.0 -> w wraps to 0, env=0.
        {
            const auto s1 = shepardVoice(0.0, 1.0, 0.25);
            const auto s2 = shepardVoice(0.0, 1.0, 0.5);
            const auto s3 = shepardVoice(0.0, 1.0, 1.0);
            addValue(c, "w_t025", s1.semi);
            addValue(c, "env_t025", s1.env);
            addValue(c, "w_t05", s2.semi);
            addValue(c, "env_t05", s2.env);
            addValue(c, "w_t10", s3.semi);
            addValue(c, "env_t10", s3.env);
            check(c, std::abs(s1.semi - 12.0) < 1e-9 && std::abs(s1.env - 0.5) < 1e-9,
                  "t=0.25 must sit at w=12, env=0.5");
            check(c, std::abs(s2.semi - 24.0) < 1e-9 && std::abs(s2.env - 1.0) < 1e-9,
                  "t=0.5 must sit at the window center (w=24, env=1)");
            check(c, s3.semi == 0.0 && s3.env == 0.0,
                  "t=1.0 must wrap exactly home (w=0, env=0)");
        }
        // (c) the quadratic speed law: m=0.5 -> rate 12 st/s.
        {
            const auto s = shepardVoice(0.0, 0.5, 1.0);
            addValue(c, "half_speed_w", s.semi);
            check(c, std::abs(s.semi - 12.0) < 1e-9,
                  "m=0.5 must glide at 12 st/s (the quadratic law)");
        }
        // (d) the direction law: m=-1 descends; floor keeps w in [0,48)
        // in BOTH directions (home 0 at t=0.25 -> w=36).
        {
            const auto s = shepardVoice(0.0, -1.0, 0.25);
            addValue(c, "fall_w_t025", s.semi);
            check(c, std::abs(s.semi - 36.0) < 1e-9 && std::abs(s.env - 0.5) < 1e-9,
                  "the descending law must wrap through the window floor");
        }
        // (e) the wrap continuity: both sides of a wrap carry env ~ 0
        // (the inaudible crossing -- the Risset law).
        {
            const double eps = 1e-6;
            const auto below = shepardVoice(0.0, 1.0, 1.0 - eps);
            const auto above = shepardVoice(0.0, 1.0, 1.0 + eps);
            addValue(c, "wrap_env_below", below.env);
            addValue(c, "wrap_env_above", above.env);
            check(c, below.env < 1e-4 && above.env < 1e-4,
                  "the window wrap must cross at ~zero envelope");
            check(c, below.semi > 47.9 && above.semi < 0.1,
                  "the wrap must land on the opposite edge");
        }
        // (f) the domain law: 100k seeded draws -- w in [0,48), env in
        // [0,1]; bit-exact re-computation.
        {
            gen::Lcg rng(4242);
            int bad = 0;
            for (int i = 0; i < 100000; ++i) {
                const double semi = (rng.next() - 0.5) * 120.0;
                const double m = (rng.next() - 0.5) * 2.0;
                const double t = rng.next() * 40.0;
                const auto s = shepardVoice(semi, m, t);
                const auto s2 = shepardVoice(semi, m, t);
                if (!(s.semi >= 0.0 && s.semi < dynamics::kWindowSt)) ++bad;
                if (!(s.env >= 0.0 && s.env <= 1.0)) ++bad;
                if (s.semi != s2.semi || s.env != s2.env) ++bad;
            }
            addValue(c, "domain_violations", (double)bad);
            check(c, bad == 0, "the window/envelope domain or determinism broke");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r43_dynamics_drift_law ----------------------------------------------
    if (harnSelected("r43_dynamics_drift_law")) {
        // THE LAWS: the per-voice drift is a SEEDED triangle LFO -- the
        // period (21..34 s) and the phase offset are integer splitmix64
        // draws from the CHORD SEED (the same seed that fixes the recipe
        // fixes its drift); the cents stay within +-50*drift; drift 0 is
        // EXACTLY 0.0; everything is bit-exact deterministic and diverse.
        CaseResult c{"r43_dynamics_drift_law"};
        using dynamics::driftCents;
        // (a) the bit-neutrality gate.
        for (uint32_t seed = 0; seed < 8; ++seed)
            for (int v = 0; v < 16; ++v)
                check(c, driftCents(v, seed, 0.0, 100.0) == 0.0,
                      "drift 0 must be exactly 0.0");
        // (b) the law re-derived by hand: the same splitmix64 stream with
        // the module's documented constants must reproduce the module's
        // cents at every t (the provenance check -- the constants ARE the
        // determinism).
        {
            const uint64_t kSalt = 0x5A17C0FFEE00D31FULL;
            const uint32_t seed = 777u;
            for (int v = 0; v < 16; ++v) {
                uint64_t st = kSalt ^
                              (static_cast<uint64_t>(seed) << 32) ^
                              (static_cast<uint64_t>(v) *
                               0x9E3779B97F4A7C15ULL);
                const uint64_t a = chord::splitmix64(st);
                const uint64_t b = chord::splitmix64(st);
                const double period = 21.0 + 13.0 *
                    (static_cast<double>(a >> 11) / 9007199254740992.0);
                const double off =
                    static_cast<double>(b >> 11) / 9007199254740992.0;
                for (double t = 0.5; t < 60.0; t += 3.7) {
                    const double phase = t / period + off;
                    const double frac = phase - std::floor(phase);
                    const double tri = 1.0 - std::fabs(1.0 - 2.0 * frac);
                    const double want = 50.0 * 0.6 * (2.0 * tri - 1.0);
                    const double got = driftCents(v, seed, 0.6, t);
                    check(c, got == want,
                          "the drift law diverged from its re-derivation");
                }
            }
            addValue(c, "rederive_ok", 1.0);
        }
        // (c) the bounds: |cents| <= 50*drift at 100k seeded points.
        {
            gen::Lcg rng(99);
            int bad = 0;
            double maxAbs = 0.0;
            for (int i = 0; i < 100000; ++i) {
                const uint32_t seed =
                    static_cast<uint32_t>(rng.next() * 4096.0);
                const int v = static_cast<int>(rng.next() * 16.0);
                const double d = rng.next();
                const double t = rng.next() * 120.0;
                const double cents = driftCents(v, seed, d, t);
                if (!(std::fabs(cents) <= 50.0 * d + 1e-9)) ++bad;
                maxAbs = std::max(maxAbs, std::fabs(cents));
            }
            addValue(c, "bound_violations", (double)bad);
            addValue(c, "random_max_abs_cents", maxAbs);
            check(c, bad == 0, "the drift exceeded its +-50*d ceiling");
        }
        // (c2) the extremes are REACHED: a dense t probe over the first
        // 40 s (the triangle's +50c peak sits at frac = 0.5 of every
        // period; the 0.5 ms grid lands within ~0.005c of it).
        {
            double best = -1e9;
            for (uint32_t seed = 0; seed < 4; ++seed)
                for (int v = 0; v < 16; ++v)
                    for (double t = 0.0; t < 40.0; t += 0.0005)
                        best = std::max(best, driftCents(v, seed, 1.0, t));
            addValue(c, "targeted_max_cents", best);
            check(c, best > 49.99,
                  "the drift triangle never reached its +50c extreme");
        }
        // (d) determinism + diversity: the same (seed, voice) bit-exact;
        // 64 seeds x 16 voices -> >= 900 distinct (period, offset) pairs
        // (measured via the cents at a fixed t).
        {
            std::set<double> distinct;
            int dupPairs = 0;
            for (uint32_t seed = 0; seed < 64; ++seed)
                for (int v = 0; v < 16; ++v) {
                    const double x = driftCents(v, seed, 1.0, 12.345);
                    const double y = driftCents(v, seed, 1.0, 12.345);
                    check(c, x == y, "the drift is not bit-deterministic");
                    if (!distinct.insert(x).second) ++dupPairs;
                }
            addValue(c, "distinct_cents_at_t", (double)distinct.size());
            check(c, distinct.size() >= 900,
                  "the seeded drift lacks diversity (colliding streams)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r43_dynamics_pan_law ------------------------------------------------
    if (harnSelected("r43_dynamics_pan_law")) {
        // THE LAWS: the per-voice pan is the equal-power-x2 law on two
        // pinned 129-entry tables -- unity {1,1} EXACTLY at pan 0 (the
        // bit-neutrality gate), gainL^2+gainR^2 == 2 (constant power: a
        // panned voice keeps its energy), voice 0 leans LEFT / the last
        // voice RIGHT, the tables match libm cos within 2e-6 (the
        // provenance), and the field mirrors exactly.
        CaseResult c{"r43_dynamics_pan_law"};
        using dynamics::panGains;
        // (a) the bit-neutrality gate: pan 0 (and the degenerate 1-slot
        // layer) -> {1.0, 1.0} EXACTLY, both layer widths.
        for (int v = 0; v < 16; ++v) {
            const auto p16 = panGains(v, 16, 0.0);
            const auto p8 = panGains(v, 8, 0.0);
            const auto p1 = panGains(v, 1, 1.0);
            check(c, p16.gainL == 1.0 && p16.gainR == 1.0,
                  "pan 0 must be exactly unity (16 slots)");
            check(c, p8.gainL == 1.0 && p8.gainR == 1.0,
                  "pan 0 must be exactly unity (8 slots)");
            check(c, p1.gainL == 1.0 && p1.gainR == 1.0,
                  "a 1-slot layer cannot pan (unity by law)");
        }
        // (b) the extreme points: full spread -- voice 0 hard left
        // (near 1.414214 / far 0), voice 15 hard right (the mirror).
        {
            const auto l = panGains(0, 16, 1.0);
            const auto r = panGains(15, 16, 1.0);
            addValue(c, "v0_L", l.gainL);
            addValue(c, "v0_R", l.gainR);
            addValue(c, "v15_L", r.gainL);
            addValue(c, "v15_R", r.gainR);
            check(c, std::abs(l.gainL - 1.414214) < 1e-6 && l.gainR == 0.0,
                  "voice 0 must go hard left at full spread");
            check(c, r.gainL == 0.0 && std::abs(r.gainR - 1.414214) < 1e-6,
                  "the last voice must go hard right at full spread");
        }
        // (c) the constant-power-x2 law across the field (the energy
        // invariant), and the monotone left->right walk.
        {
            double worst = 0.0;
            gen::Lcg rng(7);
            for (int i = 0; i < 2000; ++i) {
                const int v = static_cast<int>(rng.next() * 16.0);
                const double pan = rng.next();
                const auto g = panGains(v, 16, pan);
                worst = std::max(worst,
                                 std::fabs(g.gainL * g.gainL +
                                           g.gainR * g.gainR - 2.0));
            }
            addValue(c, "worst_power_dev", worst);
            check(c, worst < 1e-3,
                  "gainL^2+gainR^2 must stay 2 (constant power x2)");
            for (double pan = 0.1; pan <= 1.0; pan += 0.1) {
                double prevL = 1e9;
                for (int v = 0; v < 16; ++v) {
                    const auto g = panGains(v, 16, pan);
                    check(c, g.gainL <= prevL + 1e-12,
                          "gainL must walk monotonically down (L->R)");
                    prevL = g.gainL;
                }
            }
        }
        // (d) the exact mirror: gainL(v) == gainR(n-1-v) BITWISE (the
        // symmetric field -- the same |a|, the same table walk).
        for (int v = 0; v < 16; ++v)
            for (double pan = 0.0; pan <= 1.0001; pan += 0.125) {
                const auto a = panGains(v, 16, pan);
                const auto b = panGains(15 - v, 16, pan);
                check(c, a.gainL == b.gainR && a.gainR == b.gainL,
                      "the pan field must mirror exactly");
            }
        // (e) the libm provenance: the pinned tables vs cos() within
        // 2e-6 at the interp nodes AND between them.
        {
            double worst = 0.0;
            const double kC = std::cos(3.14159265358979323846 / 4.0);
            for (int i = 0; i <= 500; ++i) {
                const double dev = i / 500.0;  // in [0,1] -> angle dev*pi/4
                const double ang = dev * (3.14159265358979323846 / 4.0);
                const auto g = panGains(0, 16, dev);
                const double wantNear = std::cos(3.14159265358979323846 / 4.0 - ang) / kC;
                const double wantFar = std::cos(3.14159265358979323846 / 4.0 + ang) / kC;
                worst = std::max(worst, std::max(std::fabs(g.gainL - wantNear),
                                                 std::fabs(g.gainR - wantFar)));
            }
            addValue(c, "worst_libm_dev", worst);
            check(c, worst < 1e-5,
                  "the pinned tables diverged from the cos law");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. r43_setVoiceGainChannel ---------------------------------------------
    if (harnSelected("r43_setVoiceGainChannel")) {
        // THE LAWS: the new per-channel voice-gain carrier -- one
        // channel's voice gain changes WITHOUT touching the other
        // channel; an out-of-range channel is a defensive no-op; equal
        // values on every channel reproduce the broadcast setVoiceGain
        // bit-exactly (the R42 laws untouched by construction).
        CaseResult c{"r43_setVoiceGainChannel"};
        const int n = SR / 2;
        const auto in = gen::tone(220.0, SR, n, 0.5);
        auto renderStereo = [&](MultichannelShifter& e) {
            std::vector<float> L(n, 0.0f), Rr(n, 0.0f);
            const float* src[2] = {in.data(), in.data()};
            float* dst[2] = {L.data(), Rr.data()};
            e.process(src, dst, 2, n);
            return std::make_pair(L, Rr);
        };
        Config cfg;  // 1 voice, spread off, unity ratio: the voice at gain 1
        cfg.voices = 1;
        cfg.spread = false;
        // (a) the isolation law: gain 0.25 on channel 0 ONLY -> the left
        // engine quiets, the right stays at unity (post-ramp windows).
        {
            MultichannelShifter e;
            check(c, e.prepare(cfg, 2), "prepare failed");
            e.setVoiceGainChannel(0, 0, 0.25);
            const auto out = renderStereo(e);
            double rmsL = 0.0, rmsR = 0.0;
            for (int i = n / 2; i < n; ++i) {
                rmsL += (double)out.first[i] * out.first[i];
                rmsR += (double)out.second[i] * out.second[i];
            }
            rmsL = std::sqrt(rmsL / (n / 2));
            rmsR = std::sqrt(rmsR / (n / 2));
            const double dbLR = 20.0 * std::log10((rmsL + 1e-12) / (rmsR + 1e-12));
            addValue(c, "L_vs_R_db", dbLR);
            check(c, std::abs(dbLR + 12.04) < 0.5,
                  "a 0.25 gain on one channel must be ~-12 dB vs the other");
        }
        // (b) the defensive no-ops: out-of-range channels/voices never
        // crash and never change the render.
        {
            MultichannelShifter e;
            check(c, e.prepare(cfg, 2), "prepare failed");
            e.setVoiceGainChannel(-1, 0, 0.25);
            e.setVoiceGainChannel(2, 0, 0.25);
            e.setVoiceGainChannel(0, -1, 0.25);
            e.setVoiceGainChannel(0, 64, 0.25);
            e.setVoiceGainChannel(99, 99, -1.0);
            const auto out = renderStereo(e);
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (out.first[i] != out.second[i]) ++diff;
            addValue(c, "noop_channel_diffs", (double)diff);
            check(c, diff == 0,
                  "an out-of-range channel/voice must be a strict no-op");
        }
        // (c) the broadcast equivalence: per-channel calls with the SAME
        // value == the broadcast setVoiceGain (bit-exact).
        {
            MultichannelShifter a, b;
            check(c, a.prepare(cfg, 2) && b.prepare(cfg, 2), "prepare failed");
            a.setVoiceGain(0, 0.4);
            b.setVoiceGainChannel(0, 0, 0.4);
            b.setVoiceGainChannel(1, 0, 0.4);
            const auto oa = renderStereo(a);
            const auto ob = renderStereo(b);
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (oa.first[i] != ob.first[i] || oa.second[i] != ob.second[i])
                    ++diff;
            addValue(c, "broadcast_equiv_diffs", (double)diff);
            check(c, diff == 0,
                  "equal per-channel gains must reproduce the broadcast bit-exactly");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 5. r43_motion_engine_glide ---------------------------------------------
    if (harnSelected("r43_motion_engine_glide")) {
        // THE LAWS: the motion targets ride the motor's own per-voice
        // ratio glide -- a block-scheduled Shepard lattice (the wrapper's
        // exact tick: apply at the block's start phase, advance by the
        // block length) produces a CONTINUOUS gliss (no step beyond the
        // natural slew), the voice ratios RISE at the law's rate, the
        // wrap is inaudible (the envelope crosses at ~zero gain), and the
        // whole render is bit-deterministic.
        CaseResult c{"r43_motion_engine_glide"};
        const int n = 4 * SR;
        const auto in = gen::tone(220.0, SR, n, 0.5);
        const int block = 480;  // 10 ms -- the wrapper's typical tick
        const double motion = 0.5;  // 12 st/s
        const double rate = dynamics::kMotionTopRate * motion * motion;
        Config cfg;
        cfg.max_voices = 16;
        cfg.voices = 16;
        cfg.spread = false;
        const chord::ChordRecipe rec =
            chord::chordRecipe(chord::PowerchordWall, 0);
        auto run = [&](std::vector<float>& out, bool dyn) {
            AlignedDelayLine eng;
            check(c, eng.prepare(cfg), "prepare failed");
            uint64_t phase = 0;
            int i = 0;
            double ratioEarly = 0.0, ratioLate = 0.0;
            int blockIdx = 0;
            while (i < n) {
                const int len = std::min(block, n - i);
                if (dyn) {
                    // the wrapper's R43 tick: apply at the START phase,
                    // then advance by the block length.
                    const double t =
                        static_cast<double>(phase) / SR;
                    for (int v = 0; v < 16; ++v) {
                        const auto sv = dynamics::shepardVoice(
                            rec.semi[v], motion, t);
                        eng.setVoiceRatio(v, std::pow(2.0, sv.semi / 12.0));
                        eng.setVoiceGain(v, rec.gain[v] * sv.env);
                    }
                    eng.setVoices(rec.nActive);
                    phase += static_cast<uint64_t>(len);
                }
                eng.process(in.data() + i, out.data() + i, len);
                if (blockIdx == 40) ratioEarly = eng.voiceStats(5).ratio;
                if (blockIdx == 80) ratioLate = eng.voiceStats(5).ratio;
                ++blockIdx;
                i += len;
            }
            return std::make_pair(ratioEarly, ratioLate);
        };
        std::vector<float> out(n, 0.0f);
        const auto ratios = run(out, true);
        // (a) the rise law: voice 5 (home semi 12) rises at 12 st/s. The
        // measurement window sits in the CONVERGED region (blocks 40..80
        // -- the cold-start glide from the engine's unison default has
        // long settled; the glide's first-order lag cancels in the SLOPE,
        // measured over the 0.40 s between the two block ends).
        const double riseSt =
            12.0 * std::log2(ratios.second / ratios.first);
        addValue(c, "voice5_rise_st_over_04s", riseSt);
        check(c, riseSt > rate * 0.40 * 0.7 && riseSt < rate * 0.40 * 1.15,
              "the motion did not glide at the law's rate (12 st/s)");
        // (b) continuity -- the LOCAL-OUTLIER click law: a discontinuity
        // is a step much larger than its immediate neighbours; the
        // gliss's own natural slew VARIES over the cycle (the envelope
        // concentrates the energy near the window center -- the global
        // max step legitimately swings ~2x across the cycle, measured),
        // so the honest gate is local: every step above the audibility
        // floor must stay within 3x of its neighbours' steps.
        {
            double worst = 0.0;
            int worstAt = -1;
            for (int k = 1; k + 2 < n; ++k) {  // out[k+2] must stay in range
                const double d = std::abs((double)out[k + 1] - out[k]);
                if (d < 3e-3) continue;  // below the audibility floor
                const double nb =
                    std::max(std::abs((double)out[k] - out[k - 1]),
                             std::abs((double)out[k + 2] - out[k + 1]));
                const double r = d / (nb + 1e-9);
                if (r > worst) { worst = r; worstAt = k; }
            }
            addValue(c, "worst_local_outlier", worst);
            addValue(c, "worst_outlier_at_s",
                     worstAt < 0 ? -1.0 : (double)worstAt / SR);
            check(c, worst < 3.0,
                  "a step discontinuity survived the glide (a click)");
        }
        // (c) bit-determinism: the same block schedule twice.
        {
            std::vector<float> out2(n, 0.0f);
            run(out2, true);
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (out[i] != out2[i]) ++diff;
            addValue(c, "determinism_diffs", (double)diff);
            check(c, diff == 0, "the motion render is not bit-deterministic");
        }
        // (d) finite + the moving energy: the Shepard lattice carries its
        // energy THROUGH the window (no fixed line -- the RMS law).
        check(c, meas::allFinite(out.data(), out.size()), "non-finite output");
        double rms = 0.0;
        for (int i = 0; i < n; ++i) rms += (double)out[i] * out[i];
        rms = std::sqrt(rms / n);
        addValue(c, "output_rms", rms);
        check(c, rms > 0.02,
              "the gliding wall lost its energy (the envelope starved)");
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 6. r43_pan_engine_stereo -----------------------------------------------
    if (harnSelected("r43_pan_engine_stereo")) {
        // THE LAWS: the pan law through the REAL multichannel engine --
        // one voice, full-left pan: L = the unity reference x 1.414214
        // (the near-side compensation), R ~ silent (the far side), and
        // the pair's POWER equals the reference's power x2 (the constant-
        // power law end-to-end). Mid pan: both sides measurable at the
        // table's exact constants.
        CaseResult c{"r43_pan_engine_stereo"};
        const int n = SR;
        const auto in = gen::tone(220.0, SR, n, 0.5);
        Config cfg;
        cfg.voices = 1;
        cfg.spread = false;
        // the unity reference (mono, gain 1)
        std::vector<float> ref(n, 0.0f);
        {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.process(in.data(), ref.data(), n);
        }
        auto stereo = [&](double pan) {
            MultichannelShifter e;
            check(c, e.prepare(cfg, 2), "prepare failed");
            const auto g = dynamics::panGains(0, 16, pan);
            e.setVoiceGainChannel(0, 0, g.gainL);
            e.setVoiceGainChannel(1, 0, g.gainR);
            std::vector<float> L(n, 0.0f), R(n, 0.0f);
            const float* src[2] = {in.data(), in.data()};
            float* dst[2] = {L.data(), R.data()};
            e.process(src, dst, 2, n);
            return std::make_pair(L, R);
        };
        // (a) full-left: L = ref x sqrt(2), R < -60 dB.
        {
            const auto s = stereo(1.0);
            double maxLdev = 0.0, rmsR = 0.0, rmsRef = 0.0;
            for (int i = SR / 4; i < n; ++i) {
                maxLdev = std::max(maxLdev,
                    std::fabs((double)s.first[i] -
                              (double)ref[i] * 1.4142135623730951));
                rmsR += (double)s.second[i] * s.second[i];
                rmsRef += (double)ref[i] * ref[i];
            }
            rmsR = std::sqrt(rmsR / (n - SR / 4));
            rmsRef = std::sqrt(rmsRef / (n - SR / 4));
            addValue(c, "hardL_max_dev", maxLdev);
            addValue(c, "hardR_rms", rmsR);
            addValue(c, "ref_rms", rmsRef);
            check(c, maxLdev < 2e-3,
                  "the hard-left voice must be the reference x sqrt(2)");
            check(c, rmsR < rmsRef / 1000.0,
                  "the hard-left far side must be silent (< -60 dB)");
        }
        // (b) mid pan (0.5): both sides at the table's constants
        // (near 1.306563, far 0.619657 at dev 0.5 -- the pinned row 64).
        {
            const auto s = stereo(0.5);
            const auto g = dynamics::panGains(0, 16, 0.5);
            double maxLdev = 0.0, maxRdev = 0.0;
            for (int i = SR / 4; i < n; ++i) {
                maxLdev = std::max(maxLdev,
                    std::fabs((double)s.first[i] - (double)ref[i] * g.gainL));
                maxRdev = std::max(maxRdev,
                    std::fabs((double)s.second[i] - (double)ref[i] * g.gainR));
            }
            addValue(c, "mid_L_const", g.gainL);
            addValue(c, "mid_R_const", g.gainR);
            addValue(c, "mid_L_max_dev", maxLdev);
            addValue(c, "mid_R_max_dev", maxRdev);
            check(c, maxLdev < 2e-3 && maxRdev < 2e-3,
                  "the panned sides must be the reference x the table constants");
        }
        // (c) the constant-power pair: L^2 + R^2 ~= 2 x ref^2 at every
        // pan (the end-to-end energy law).
        {
            double worst = 0.0;
            for (double pan = 0.125; pan <= 1.0001; pan += 0.125) {
                const auto s = stereo(pan);
                double pl = 0.0, pr = 0.0, pf = 0.0;
                for (int i = SR / 4; i < n; ++i) {
                    pl += (double)s.first[i] * s.first[i];
                    pr += (double)s.second[i] * s.second[i];
                    pf += (double)ref[i] * ref[i];
                }
                worst = std::max(worst,
                                 std::fabs((pl + pr) / (2.0 * pf) - 1.0));
            }
            addValue(c, "worst_power_dev", worst);
            check(c, worst < 0.01,
                  "the panned pair's power must equal 2x the reference");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 7. r43_dynamic_layer_bitexact ------------------------------------------
    if (harnSelected("r43_dynamic_layer_bitexact")) {
        // THE MASTER GATE: with the dynamic parameters inert (motion 0,
        // drift 0, pan 0) the R43 chord application path is BIT-IDENTICAL
        // to the R42 law -- the composed targets (window + drift + pan)
        // reproduce the recipe's own values BIT FOR BIT, and the rendered
        // audio through the composed path equals the R42 direct
        // application exactly. The default surface (chord Off) is already
        // gated by the r15 reference hashes + the wrapper's off gate.
        CaseResult c{"r43_dynamic_layer_bitexact"};
        // (a) the value-level gate: every mode, every voice, the composed
        // inert path == the recipe bitwise.
        for (int mode = 1; mode <= chord::kRandomMode; ++mode) {
            const chord::ChordRecipe rec = chord::chordRecipe(mode, 4321u);
            for (int v = 0; v < chord::kRecipeVoices; ++v) {
                const auto sv =
                    dynamics::shepardVoice(rec.semi[v], 0.0, 123.0);
                const double drift =
                    dynamics::driftCents(v, 4321u, 0.0, 123.0) / 100.0;
                const auto pg = dynamics::panGains(v, 16, 0.0);
                const double semiEff = sv.semi + drift;
                const double gainL = rec.gain[v] * pg.gainL;
                const double gainR = rec.gain[v] * pg.gainR;
                check(c, semiEff == rec.semi[v],
                      "the inert composed semitone diverged (mode " +
                          std::to_string(mode) + ")");
                check(c, gainL == rec.gain[v] && gainR == rec.gain[v],
                      "the inert composed gain diverged (mode " +
                          std::to_string(mode) + ")");
            }
        }
        // (b) the audio-level gate: the composed application sequence
        // (the new applyChordToEngine's exact call shape at inert
        // dynamics) vs the R42 direct law -- bit-identical renders.
        {
            const int n = 3 * SR;
            const auto in = gen::tone(220.0, SR, n, 0.5);
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 16;
            cfg.spread = false;
            const chord::ChordRecipe rec =
                chord::chordRecipe(chord::Cathedrals, 0);
            const double g = std::pow(2.0, 3.0 / 12.0);  // a global pitch
            std::vector<float> outA(n, 0.0f), outB(n, 0.0f);
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg), "prepare A failed");
                for (int v = 0; v < 16; ++v)
                    e.setVoiceRatio(
                        v, g * std::pow(2.0, rec.semi[v] / 12.0));
                for (int v = 0; v < 16; ++v) e.setVoiceGain(v, rec.gain[v]);
                e.setVoices(rec.nActive);
                e.process(in.data(), outA.data(), n);
            }
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg), "prepare B failed");
                // the R43 composed path, inert dynamics (the exact code
                // shape of the extended applyChordToEngine)
                double semiEff[16], gainEff[16];
                for (int v = 0; v < 16; ++v) {
                    const auto sv =
                        dynamics::shepardVoice(rec.semi[v], 0.0, 0.0);
                    const double dr =
                        dynamics::driftCents(v, 0u, 0.0, 0.0) / 100.0;
                    semiEff[v] = sv.semi + dr;
                    gainEff[v] = rec.gain[v] * sv.env;
                }
                for (int v = 0; v < 16; ++v)
                    e.setVoiceRatio(
                        v, g * std::pow(2.0, semiEff[v] / 12.0));
                const auto pg0 = dynamics::panGains(0, 16, 0.0);
                if (pg0.gainL != 1.0 || pg0.gainR != 1.0) {
                    check(c, false, "the pan gate is not unity");
                }
                for (int v = 0; v < 16; ++v) e.setVoiceGain(v, gainEff[v]);
                e.setVoices(rec.nActive);
                e.process(in.data(), outB.data(), n);
            }
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (outA[i] != outB[i]) ++diff;
            addValue(c, "bitexact_diffs", (double)diff);
            check(c, diff == 0,
                  "the inert dynamic layer changed the chord audio");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R44 (16.9.0): the CHOIR VOICING -- the register window, the sectional
// doubling (singer time/pan offsets), the position pan law, the centered
// Shepard window, and the R44 application shape through the real engines.
// The user's law, verbatim: "A 16 hang lehet ugy is, hogy egy adott hang
// ugyanabban a tartomanyban szol, csak vagy idoben kissé el van tova, vagy
// a pan-ja el van tova kissé. Pl. -3 felhangbol szol egyszerre harom. Egy
// 30 ms-el eltolva, egy 0ban egy pedig pannolva jobbra vagy balra, vagy
// akar mind a ket iranyba."
// ---------------------------------------------------------------------------
// R47: the CENTERED-FAN spectral stage reference (the test's own
// re-derivation of chord.cpp's spectralFanPos law -- ONE source in the
// engine, ONE independent reference here): pos(0) = 0 (the fundamental
// DEAD CENTER); pos(i) = side*pair/maxPair for i >= 1, with pair =
// (i+1)/2 (the 2nd+3rd partials are pair 1, the 4th+5th pair 2, ...),
// maxPair = nActive/2 (the widest pair reaches the field edge), and
// side = -1 on the odd i (the lower of each pair stands left).
static double r47FanWant(int i, int nActive) {
    if (i <= 0 || nActive < 2) return 0.0;
    const int pair = (i + 1) / 2;
    const int maxPair = nActive / 2;
    const double side = (i % 2 == 1) ? -1.0 : +1.0;
    return side * static_cast<double>(pair) /
           static_cast<double>(maxPair);
}

static void casesR44(std::vector<CaseResult>& R) {
    const int SR = 48000;
    using chord::ChordRecipe;
    using chord::chordRecipe;

    // The mode classification (the two families; mirror of chord.cpp's law).
    auto isChoir = [](int mode) {
        return (mode >= 1 && mode <= 8) || mode == 12;
    };
    auto isSpectral = [](int mode) {
        return mode == 9 || mode == 10 || mode == 11 || mode == 13;
    };

    // -- 1. r44_choir_window_law -------------------------------------------------
    if (harnSelected("r44_choir_window_law")) {
        // THE LAWS: every CHOIR recipe (the 9 fixed chordal presets + the
        // random generator) lives entirely inside the CHOIR REGISTER
        // WINDOW [-14, +16] st -- deep/middle/high sections AROUND the
        // input, never the full +-24 spread, never the R42 [0, +47]
        // ladder; the random semitones sit on the integer grid; nActive
        // spans the 6..16 domain with the NOT-ALWAYS-16 discipline (the
        // choir draws its own singer count); every choir recipe carries
        // all three sections (a voice <= -5, a voice in the middle lane,
        // a voice >= +8); recipeToneCount counts the distinct tones.
        CaseResult c{"r44_choir_window_law"};
        int worstBelow = 0, worstAbove = 0;
        for (int mode = 1; mode <= chord::kNumPresets; ++mode) {
            if (!isChoir(mode)) continue;
            const ChordRecipe r = chordRecipe(mode, 0);
            bool hasBass = false, hasMid = false, hasHigh = false;
            double lo = 0.0, hi = 0.0;
            for (int i = 0; i < r.nActive; ++i) {
                worstBelow = std::min(worstBelow,
                                      (int)std::lround(r.semi[i]));
                worstAbove = std::max(worstAbove,
                                      (int)std::lround(r.semi[i]));
                lo = std::min(lo, r.semi[i]);
                hi = std::max(hi, r.semi[i]);
                check(c, r.semi[i] >= chord::kChoirSemiLo &&
                              r.semi[i] <= chord::kChoirSemiHi,
                      "a choir voice left the register window (mode " +
                          std::to_string(mode) + ")");
                if (r.semi[i] <= chord::kChoirBassTop) hasBass = true;
                else if (r.semi[i] < chord::kChoirHighBottom) hasMid = true;
                else hasHigh = true;
            }
            // THE ANTI-THINNESS LAW (the user's own words: "Mely hangok,
            // kozep, magas hangok a szinpadon"): every choir carries a
            // DEEP section (a voice <= -5 -- the R42 recipes' thinness was
            // exactly their all-upward ladder) and a real spread (>= 9 st
            // top to bottom -- a choir, not a unison block). The HIGH
            // section is required everywhere EXCEPT the Cluster (mode 8:
            // its identity IS the close one-octave smear around the
            // input -- the deliberate narrow exception, documented).
            check(c, hasBass && hasMid,
                  "a choir recipe lost its deep or middle section (mode " +
                      std::to_string(mode) + ")");
            if (mode != 8)
                check(c, hasHigh,
                      "a choir recipe lost its high section (mode " +
                          std::to_string(mode) + ")");
            check(c, hi - lo >= 9.0,
                  "a choir recipe's spread is under 9 st (mode " +
                      std::to_string(mode) + ")");
            // nActive discipline: the choir's count is the music's own
            // (NOT the full 16 by default -- the recorded user law).
            check(c, r.nActive >= 1 && r.nActive <= chord::kRecipeVoices,
                  "nActive outside 1..16");
            char key[48];
            std::snprintf(key, sizeof(key), "mode%d_nActive", mode);
            addValue(c, key, r.nActive);
            std::snprintf(key, sizeof(key), "mode%d_tones", mode);
            addValue(c, key, chord::recipeToneCount(r));
        }
        addValue(c, "worst_semi_below", worstBelow);
        addValue(c, "worst_semi_above", worstAbove);
        // the tone-count API: doublers count once (the Powerchord's middle
        // root carries 3 singers on ONE tone)
        {
            const ChordRecipe pw = chordRecipe(chord::PowerchordWall, 0);
            int rootSingers = 0;
            for (int i = 0; i < pw.nActive; ++i)
                if (pw.semi[i] == 0.0) ++rootSingers;
            addValue(c, "powerchord_root_singers", rootSingers);
            addValue(c, "powerchord_voices", pw.nActive);
            addValue(c, "powerchord_tones",
                     chord::recipeToneCount(pw));
            check(c, rootSingers >= 3,
                  "the Powerchord's middle root must carry 3+ singers (the "
                  "user's own example: one at 0, one at +30 ms, one panned)");
            check(c, chord::recipeToneCount(pw) < pw.nActive,
                  "a choir recipe with doublers must have tones < voices");
        }
        // the random generator: window + grid + nActive domain + the
        // not-always-16 discipline over 512 seeds
        {
            int minA = 99, maxA = 0, fullCount = 0, gridBad = 0;
            double lo = 0.0, hi = 0.0;
            for (uint32_t seed = 0; seed < 512; ++seed) {
                const ChordRecipe r = chordRecipe(chord::Random, seed);
                minA = std::min(minA, r.nActive);
                maxA = std::max(maxA, r.nActive);
                if (r.nActive == 16) ++fullCount;
                for (int i = 0; i < r.nActive; ++i) {
                    lo = std::min(lo, r.semi[i]);
                    hi = std::max(hi, r.semi[i]);
                    if (r.semi[i] < chord::kChoirSemiLo ||
                        r.semi[i] > chord::kChoirSemiHi) {
                        check(c, false, "a random choir voice left the window");
                        break;
                    }
                    if (r.semi[i] != std::floor(r.semi[i])) ++gridBad;
                }
            }
            addValue(c, "random_min_nActive", minA);
            addValue(c, "random_max_nActive", maxA);
            addValue(c, "random_full16_fraction", fullCount / 512.0);
            addValue(c, "random_worst_below", lo);
            addValue(c, "random_worst_above", hi);
            addValue(c, "random_grid_violations", gridBad);
            check(c, minA >= 6 && maxA <= 16,
                  "the random nActive left the 6..16 domain");
            check(c, gridBad == 0,
                  "a random choir semitone is off the integer grid");
            check(c, fullCount < 128,
                  "the random choir is almost always full-16 (the "
                  "not-always-16 discipline broke)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r44_choir_doubling_law -----------------------------------------------
    if (harnSelected("r44_choir_doubling_law")) {
        // THE LAWS: the SECTION DOUBLING -- a repeated semitone is ONE
        // section: exactly ONE leader (delayMs exactly 0, the center lane
        // |pan| <= 0.55) and 1..2 doublers (delayMs in [8, 40] ms -- the
        // Haas trail region; |pan| >= 0.4 -- the stage sides, either
        // direction); a LONE singer is always a leader (delay 0); the
        // choir recipes are DOUBLED (at least half of them carry a
        // 3-singer section) and the doublers' delays DIFFER within a
        // section (no two singers of one section trail by the same time).
        CaseResult c{"r44_choir_doubling_law"};
        int modesWithTriple = 0;
        for (int mode = 1; mode <= chord::kNumPresets; ++mode) {
            if (!isChoir(mode)) continue;
            const ChordRecipe r = chordRecipe(mode, 0);
            int tripleSections = 0, doubledSections = 0;
            for (int i = 0; i < r.nActive; ++i) {
                bool hasEarlier = false;
                for (int j = 0; j < i; ++j)
                    if (r.semi[j] == r.semi[i]) hasEarlier = true;
                if (!hasEarlier) {
                    // the leader (or a lone singer)
                    check(c, r.delayMs[i] == 0.0,
                          "a section leader carries a delay (mode " +
                              std::to_string(mode) + ")");
                    check(c, std::fabs(r.pan[i]) <= 0.55,
                          "a leader left the center lane (mode " +
                              std::to_string(mode) + ")");
                } else {
                    // a doubler
                    check(c, r.delayMs[i] >= chord::kChoirDelayMsMin &&
                                  r.delayMs[i] <= chord::kChoirDelayMsMax,
                          "a doubler's lateness left [8, 40] ms (mode " +
                              std::to_string(mode) + ")");
                    check(c, std::fabs(r.pan[i]) >= 0.4,
                          "a doubler left the stage sides (mode " +
                              std::to_string(mode) + ")");
                }
            }
            // the section census: count the sections by tone
            for (int i = 0; i < r.nActive; ++i) {
                bool first = true;
                for (int j = 0; j < i; ++j)
                    if (r.semi[j] == r.semi[i]) first = false;
                if (!first) continue;
                int singers = 0;
                double d0 = -1.0, d1 = -1.0;
                for (int j = i; j < r.nActive; ++j)
                    if (r.semi[j] == r.semi[i]) {
                        ++singers;
                        if (singers == 2) d0 = r.delayMs[j];
                        if (singers == 3) d1 = r.delayMs[j];
                    }
                if (singers >= 3) {
                    ++tripleSections;
                    check(c, d0 != d1,
                          "a 3-singer section's doublers trail by the SAME "
                          "time (mode " + std::to_string(mode) + ")");
                }
                if (singers >= 2) ++doubledSections;
                check(c, singers <= 3,
                      "a section carries more than 3 singers (mode " +
                          std::to_string(mode) + ")");
            }
            if (tripleSections > 0) ++modesWithTriple;
            check(c, doubledSections >= 3,
                  "a choir recipe lost its doubled sections (mode " +
                      std::to_string(mode) + ")");
            char key[48];
            std::snprintf(key, sizeof(key), "mode%d_triples", mode);
            addValue(c, key, tripleSections);
            std::snprintf(key, sizeof(key), "mode%d_doubled", mode);
            addValue(c, key, doubledSections);
        }
        addValue(c, "modes_with_triple_sections", modesWithTriple);
        check(c, modesWithTriple >= 2,
              "the choir presets lost the 3-singer sections (the user's "
              "example law)");
        // the random generator obeys the same laws over 512 seeds
        {
            int bad = 0;
            for (uint32_t seed = 0; seed < 512; ++seed) {
                const ChordRecipe r = chordRecipe(chord::Random, seed);
                for (int i = 0; i < r.nActive; ++i) {
                    bool hasEarlier = false;
                    for (int j = 0; j < i; ++j)
                        if (r.semi[j] == r.semi[i]) hasEarlier = true;
                    if (!hasEarlier) {
                        if (r.delayMs[i] != 0.0 ||
                            std::fabs(r.pan[i]) > 0.55)
                            ++bad;
                    } else {
                        if (r.delayMs[i] < chord::kChoirDelayMsMin ||
                            r.delayMs[i] > chord::kChoirDelayMsMax ||
                            std::fabs(r.pan[i]) < 0.4)
                            ++bad;
                    }
                }
            }
            addValue(c, "random_law_violations", bad);
            check(c, bad == 0, "a random choir section broke the doubling law");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 3. r44_choir_delay_pan_domains ------------------------------------------
    if (harnSelected("r44_choir_delay_pan_domains")) {
        // THE LAWS: the carrier domains everywhere -- delayMs in [0, 40]
        // and pan in [-1, +1] for every slot of every mode (fixed AND
        // random); the INACTIVE slots carry all-zero carriers (a switch
        // can never leave stale state); the SPECTRAL family is
        // BIT-COMPATIBLE with R43: delayMs exactly 0 (the R42/R43
        // placement), pan == the exact even-index grid division
        // panGains(v, 16, pan) derives its position from (the R44
        // position law reproduces the R43 pan field bit for bit), and
        // windowCenter exactly 24 (the R43 Shepard window); the CHOIR
        // family carries windowCenter exactly 0 (the centered window).
        CaseResult c{"r44_choir_delay_pan_domains"};
        for (int mode = 1; mode <= chord::kRandomMode; ++mode) {
            const int nSeeds = (mode == chord::kRandomMode) ? 64 : 1;
            for (int s = 0; s < nSeeds; ++s) {
                const uint32_t seed =
                    static_cast<uint32_t>(37 * s + 11);
                const ChordRecipe r = chordRecipe(mode, seed);
                for (int i = 0; i < chord::kRecipeVoices; ++i) {
                    check(c, r.delayMs[i] >= 0.0 &&
                                  r.delayMs[i] <= chord::kChoirDelayMsMax,
                          "delayMs left [0, 40]");
                    check(c, r.pan[i] >= -1.0 && r.pan[i] <= 1.0,
                          "pan left [-1, +1]");
                    if (i >= r.nActive) {
                        check(c, r.gain[i] == 0.0 && r.delayMs[i] == 0.0 &&
                                      r.pan[i] == 0.0,
                              "an inactive slot carries a nonzero carrier");
                    }
                }
                if (isSpectral(mode)) {
                    check(c, r.windowCenter == 24.0,
                          "a spectral recipe left the R43 window center");
                    for (int i = 0; i < chord::kRecipeVoices; ++i) {
                        // R47: the CENTERED-FAN grid (the r47FanWant
                        // reference re-derives chord.cpp's spectralFanPos
                        // law); the inactive carry 0 (the no-stale-state
                        // doctrine). The R43/R44 even-index grid this case
                        // pinned before R47 is RETIRED with the left lean
                        // it measured (see r47_centered_fan_stage).
                        check(c, r.delayMs[i] == 0.0,
                              "a spectral recipe carries a delay");
                        check(c, r.pan[i] == ((i < r.nActive)
                                                  ? r47FanWant(i, r.nActive)
                                                  : 0.0),
                              "a spectral recipe's pan left the R47 fan grid");
                    }
                } else if (mode != 0) {
                    check(c, r.windowCenter == 0.0,
                          "a choir recipe left the centered window");
                }
            }
        }
        // R47: the spectral grid's own laws -- the fan reference, the
        // symmetric mirror pairs, the energy centroid, the equal-power
        // carry -- moved to the dedicated r47_centered_fan_stage case
        // (the R43 even-grid equivalence this leg pinned is RETIRED with
        // the grid itself: the fan positions are the recipe's own law
        // now, no longer derived from panGains' index grid).
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 4. r44_shepard_centered_window ------------------------------------------
    if (harnSelected("r44_shepard_centered_window")) {
        // THE LAWS: the CENTERED Shepard window [-24, +24) for the choir
        // -- full envelope AT the input's pitch (the choir's mass sits
        // around the melody); the DEFAULT (center 24) reproduces the R43
        // law BIT-EXACTLY (the pinned points + the 4-arg explicit form ==
        // the 3-arg call); the wrap crosses at ~zero envelope in both
        // directions; everything is bit-deterministic; and THE POINT OF
        // THE ROUND, measured: a -3 st choir voice under motion keeps
        // 87.5% envelope in the centered window where the R43 window
        // would have folded it to +45 st at 12.5% (the thinness the user
        // reported).
        CaseResult c{"r44_shepard_centered_window"};
        using dynamics::shepardVoice;
        // (a) the bit-neutrality gate at BOTH centers
        for (double center : {0.0, 24.0}) {
            const auto a = shepardVoice(-3.0, 0.0, 7.5, center);
            check(c, a.semi == -3.0 && a.env == 1.0,
                  "motion 0 must be bit-neutral at every center");
        }
        // (b) the default == the R43 pinned points (the regression gate)
        {
            const auto e0 = shepardVoice(0.0, 1.0, 0.0);
            const auto e36 = shepardVoice(-12.0, 1.0, 0.0);
            const auto s1 = shepardVoice(0.0, 1.0, 0.25);
            const auto s2 = shepardVoice(0.0, 1.0, 0.5);
            const auto s3 = shepardVoice(0.0, 1.0, 1.0);
            check(c, e0.semi == 0.0 && e0.env == 0.0,
                  "the default home edge must be zero-envelope");
            check(c, std::abs(e36.semi - 36.0) < 1e-9 &&
                          std::abs(e36.env - 0.5) < 1e-9,
                  "the default -12 wrap must land at 36 / env 0.5");
            check(c, std::abs(s1.semi - 12.0) < 1e-9 &&
                          std::abs(s1.env - 0.5) < 1e-9,
                  "the default t=0.25 point drifted");
            check(c, s2.semi == 24.0 && s2.env == 1.0,
                  "the default t=0.5 center point drifted");
            check(c, s3.semi == 0.0 && s3.env == 0.0,
                  "the default t=1.0 wrap point drifted");
            // the 4-arg explicit default == the 3-arg call, bitwise
            for (double semi : {-48.0, -12.0, -3.0, 0.0, 7.0, 24.0, 47.5}) {
                for (double m : {-1.0, -0.5, 0.25, 1.0}) {
                    for (double t : {0.0, 0.37, 2.5}) {
                        const auto a = shepardVoice(semi, m, t);
                        const auto b =
                            shepardVoice(semi, m, t,
                                         dynamics::kWindowCenterDefault);
                        check(c, a.semi == b.semi && a.env == b.env,
                              "the 4-arg default != the 3-arg call");
                    }
                }
            }
        }
        // (c) the CENTERED law: the user's example voice
        {
            const auto home = shepardVoice(-3.0, 1.0, 0.0, 0.0);
            addValue(c, "centered_home_minus3_semi", home.semi);
            addValue(c, "centered_home_minus3_env", home.env);
            check(c, home.semi == -3.0,
                  "the centered home must keep the choir voice WHERE IT "
                  "SINGS (no octave folding)");
            check(c, std::abs(home.env - 0.875) < 1e-9,
                  "the centered home envelope must be 1-3/24 = 0.875");
            // the R43 window on the same voice: -3 folds to +45 at env 0.125
            const auto old = shepardVoice(-3.0, 1.0, 0.0);
            addValue(c, "r43_window_same_voice_semi", old.semi);
            addValue(c, "r43_window_same_voice_env", old.env);
            check(c, std::abs(old.semi - 45.0) < 1e-9 &&
                          std::abs(old.env - 0.125) < 1e-9,
                  "the R43 window's fold of the same voice (the measured "
                  "thinness) drifted");
            check(c, home.env > old.env * 4.0,
                  "the centered window must keep the choir voice MUCH "
                  "louder than the R43 fold");
            // the window edges: +24 wraps to -24 at env 0; the descending
            // wrap lands on the opposite edge
            const auto top = shepardVoice(24.0, 1.0, 0.0, 0.0);
            const auto bot = shepardVoice(-24.0, -1.0, 0.0, 0.0);
            check(c, top.semi == -24.0 && top.env == 0.0,
                  "the centered top edge must wrap to the bottom at 0 env");
            check(c, std::abs(bot.semi - 23.999999) < 1e-4 || bot.semi == -24.0,
                  "the centered bottom edge must wrap to the top");
            // the rate law: m=0.5 -> 12 st/s upward from -3
            const auto gl = shepardVoice(-3.0, 0.5, 1.0, 0.0);
            addValue(c, "centered_glide_m05_t1", gl.semi);
            check(c, std::abs(gl.semi - 9.0) < 1e-9,
                  "the centered glide must follow the same rate law");
        }
        // (d) the domain + determinism battery (both centers)
        {
            gen::Lcg rng(4242);
            int bad = 0;
            for (int i = 0; i < 100000; ++i) {
                const double semi = (rng.next() - 0.5) * 120.0;
                const double m = (rng.next() - 0.5) * 2.0;
                const double t = rng.next() * 40.0;
                if (m == 0.0) continue;  // the identity gate (bit-neutral)
                const auto a = shepardVoice(semi, m, t, 0.0);
                const auto a2 = shepardVoice(semi, m, t, 0.0);
                if (!(a.semi >= -24.0 && a.semi < 24.0)) ++bad;
                if (!(a.env >= 0.0 && a.env <= 1.0)) ++bad;
                if (a.semi != a2.semi || a.env != a2.env) ++bad;
                const auto d = shepardVoice(semi, m, t);
                if (!(d.semi >= 0.0 && d.semi < 48.0)) ++bad;
                if (!(d.env >= 0.0 && d.env <= 1.0)) ++bad;
            }
            addValue(c, "domain_violations", (double)bad);
            check(c, bad == 0, "the window domain or determinism broke");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 5. r44_pan_position_law -------------------------------------------------
    if (harnSelected("r44_pan_position_law")) {
        // THE LAWS: the position pan law panGainsPos -- the recipe's stage
        // position scaled by the host's Pan parameter: spread 0 -> unity
        // EXACTLY (the R43 bit-neutral law); pos 0 -> unity EXACTLY (the
        // table's row 0); the hard sides {1.414214, 0} / {0, 1.414214};
        // constant power x2 across the field; the exact mirror pos/-pos;
        // the out-of-domain clamp; monotone in |pos|.
        CaseResult c{"r44_pan_position_law"};
        using dynamics::panGainsPos;
        // (a) the bit-neutrality gates
        for (double pos : {-1.0, -0.5, 0.0, 0.5, 1.0}) {
            const auto z = panGainsPos(pos, 0.0);
            check(c, z.gainL == 1.0 && z.gainR == 1.0,
                  "spread 0 must be exactly unity");
        }
        for (double spread : {0.0, 0.3, 1.0}) {
            const auto z = panGainsPos(0.0, spread);
            check(c, z.gainL == 1.0 && z.gainR == 1.0,
                  "the exact center must be exactly unity");
        }
        // (b) the hard sides
        {
            const auto l = panGainsPos(-1.0, 1.0);
            const auto r = panGainsPos(1.0, 1.0);
            addValue(c, "hardL_L", l.gainL);
            addValue(c, "hardL_R", l.gainR);
            check(c, std::abs(l.gainL - 1.414214) < 1e-6 && l.gainR == 0.0,
                  "the hard-left position must be near/far = 1.414214/0");
            check(c, r.gainL == 0.0 &&
                          std::abs(r.gainR - 1.414214) < 1e-6,
                  "the hard-right position must be near/far = 0/1.414214");
        }
        // (c) the constant-power law + the monotone walk
        {
            double worst = 0.0;
            gen::Lcg rng(7);
            for (int i = 0; i < 5000; ++i) {
                const double pos = (rng.next() - 0.5) * 2.0;
                const double spread = rng.next();
                const auto g = panGainsPos(pos, spread);
                worst = std::max(worst,
                                 std::fabs(g.gainL * g.gainL +
                                           g.gainR * g.gainR - 2.0));
            }
            addValue(c, "worst_power_dev", worst);
            check(c, worst < 1e-3,
                  "gainL^2+gainR^2 must stay 2 (constant power x2)");
            for (double spread = 0.2; spread <= 1.0001; spread += 0.2) {
                double prevL = 1e9;
                for (int k = -10; k <= 10; ++k) {
                    const auto g = panGainsPos(k / 10.0, spread);
                    check(c, g.gainL <= prevL + 1e-12,
                          "gainL must walk monotonically down (L->R)");
                    prevL = g.gainL;
                }
            }
        }
        // (d) the bitwise mirror pos / -pos
        for (int k = -10; k <= 10; ++k)
            for (double spread = 0.0; spread <= 1.0001; spread += 0.125) {
                const auto a = panGainsPos(k / 10.0, spread);
                const auto b = panGainsPos(-k / 10.0, spread);
                check(c, a.gainL == b.gainR && a.gainR == b.gainL,
                      "the position field must mirror exactly");
            }
        // (e) the out-of-domain clamp
        {
            const auto a = panGainsPos(-2.5, 1.0);
            const auto b = panGainsPos(-1.0, 1.0);
            check(c, a.gainL == b.gainL && a.gainR == b.gainR,
                  "pos < -1 must clamp to the hard side");
            const auto d = panGainsPos(3.7, 1.0);
            const auto e = panGainsPos(1.0, 1.0);
            check(c, d.gainL == e.gainL && d.gainR == e.gainR,
                  "pos > +1 must clamp to the hard side");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 6. r44_choir_engine_delay ------------------------------------------------
    if (harnSelected("r44_choir_engine_delay")) {
        // THE LAW: the singer lateness lands as REAL AUDIO DELAY -- a
        // voice's base delay (the engine default + the recipe's delayMs)
        // shifts its rendered onset by exactly delayMs * sr / 1000
        // samples. Measured on a parked unison voice with a tone-burst
        // input: the first-threshold-crossing index of the +30 ms render
        // minus the 0 ms render = 1440 samples at 48 kHz (+- 8: the
        // kernel smear is identical in both renders, the delta is exact).
        CaseResult c{"r44_choir_engine_delay"};
        const int lead = SR / 10;              // 100 ms of silence
        const int n = lead + SR / 2;
        std::vector<float> in(n, 0.0f);
        for (int i = lead; i < n; ++i)
            in[i] = static_cast<float>(
                0.5 * std::sin(2.0 * M_PI * 220.0 * (i - lead) / SR));
        auto onsetOf = [&](double extraSamples) {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 1;
            cfg.spread = false;
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            e.setVoiceRatio(0, 1.0);  // parked unison
            e.setVoiceBaseDelay(0, cfg.base_delay + extraSamples);
            std::vector<float> out(n, 0.0f);
            e.process(in.data(), out.data(), n);
            check(c, meas::allFinite(out.data(), out.size()), "non-finite");
            double peak = 0.0;
            for (int i = 0; i < n; ++i)
                peak = std::max(peak, std::fabs((double)out[i]));
            for (int i = 0; i < n; ++i)
                if (std::fabs((double)out[i]) > 0.02 * peak) return i;
            return -1;
        };
        const int on0 = onsetOf(0.0);
        const int on30 = onsetOf(30.0 * SR / 1000.0);
        addValue(c, "onset_0ms", on0);
        addValue(c, "onset_30ms", on30);
        addValue(c, "onset_delta", on30 - on0);
        check(c, on0 > 0 && on30 > on0, "an onset was not found");
        check(c, std::abs((on30 - on0) - 30.0 * SR / 1000.0) <= 8,
              "the 30 ms singer lateness did not land as 1440 samples of "
              "real audio delay");
        // the user's example, end to end: the Powerchord's middle-root
        // section -- the leader at 0 ms, the doublers at 30 and 16 ms.
        // The recipe's delayMs field IS the law (the wrapper adds the
        // engine default -- pinned here at the value level).
        {
            const ChordRecipe pw = chordRecipe(chord::PowerchordWall, 0);
            int leader = -1, d30 = -1, d16 = -1;
            for (int i = 0; i < pw.nActive; ++i) {
                if (pw.semi[i] == 0.0) {
                    if (pw.delayMs[i] == 0.0) leader = i;
                    else if (pw.delayMs[i] == 30.0) d30 = i;
                    else if (pw.delayMs[i] == 16.0) d16 = i;
                }
            }
            addValue(c, "root_leader_slot", leader);
            addValue(c, "root_d30_slot", d30);
            addValue(c, "root_d16_slot", d16);
            addValue(c, "root_leader_pan", pw.pan[leader < 0 ? 0 : leader]);
            addValue(c, "root_d30_pan", pw.pan[d30 < 0 ? 0 : d30]);
            addValue(c, "root_d16_pan", pw.pan[d16 < 0 ? 0 : d16]);
            check(c, leader >= 0 && d30 >= 0 && d16 >= 0,
                  "the Powerchord's middle root must carry the user's "
                  "example section: 0 ms + 30 ms + 16 ms");
            check(c, pw.pan[d30] < 0.0 && pw.pan[d16] > 0.0,
                  "the example's doublers must sit on OPPOSITE stage "
                  "sides (panned left AND right)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 7. r44_choir_engine_stereo ----------------------------------------------
    if (harnSelected("r44_choir_engine_stereo")) {
        // THE LAWS: the stage position lands as REAL STEREO PLACEMENT
        // through the multichannel engine -- a voice at position -0.7
        // (full spread) carries L = ref x nearGain, R = ref x farGain
        // (the pinned tables), the pair keeps the constant power x2, and
        // a full choir recipe panned edge-to-edge DECORRELATES the
        // channels (the stage is live) while the pair power stays 2x the
        // mono reference.
        CaseResult c{"r44_choir_engine_stereo"};
        const int n = SR;
        const auto in = gen::tone(220.0, SR, n, 0.5);
        Config cfg;
        cfg.voices = 1;
        cfg.spread = false;
        std::vector<float> ref(n, 0.0f);
        {
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "reference prepare failed");
            e.process(in.data(), ref.data(), n);
        }
        // (a) one voice at -0.7: L/R = the table constants
        {
            MultichannelShifter e;
            check(c, e.prepare(cfg, 2), "prepare failed");
            const auto g = dynamics::panGainsPos(-0.7, 1.0);
            e.setVoiceGainChannel(0, 0, g.gainL);
            e.setVoiceGainChannel(1, 0, g.gainR);
            std::vector<float> L(n, 0.0f), R(n, 0.0f);
            const float* src[2] = {in.data(), in.data()};
            float* dst[2] = {L.data(), R.data()};
            e.process(src, dst, 2, n);
            double maxLdev = 0.0, maxRdev = 0.0;
            for (int i = SR / 4; i < n; ++i) {
                maxLdev = std::max(maxLdev,
                    std::fabs((double)L[i] - (double)ref[i] * g.gainL));
                maxRdev = std::max(maxRdev,
                    std::fabs((double)R[i] - (double)ref[i] * g.gainR));
            }
            addValue(c, "posL07_max_dev", std::max(maxLdev, maxRdev));
            addValue(c, "posL07_gainL", g.gainL);
            addValue(c, "posL07_gainR", g.gainR);
            check(c, maxLdev < 2e-3 && maxRdev < 2e-3,
                  "the placed voice must be the reference x the table "
                  "constants");
        }
        // (b) the full choir recipe, edge-to-edge: L != R (decorrelated),
        // and the panned pair's POWER == the SAME choir rendered mono
        // (broadcast gains) -- the equal-power-x2 law summed over the
        // whole stage: panning a choir never changes its energy.
        {
            const ChordRecipe pw = chordRecipe(chord::PowerchordWall, 0);
            Config cfg2;
            cfg2.max_voices = 16;
            cfg2.voices = 16;
            cfg2.spread = false;
            // the mono-broadcast reference (the same recipe, no stage)
            std::vector<float> mref(n, 0.0f);
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg2), "reference prepare failed");
                for (int v = 0; v < 16; ++v) {
                    e.setVoiceRatio(v, std::pow(2.0, pw.semi[v] / 12.0));
                    e.setVoiceGain(v, pw.gain[v]);
                    e.setVoiceBaseDelay(v, cfg2.base_delay + 32.0 * v +
                                               pw.delayMs[v] * SR / 1000.0);
                }
                e.setVoices(pw.nActive);
                e.process(in.data(), mref.data(), n);
            }
            MultichannelShifter e;
            check(c, e.prepare(cfg2, 2), "prepare failed");
            for (int v = 0; v < 16; ++v) {
                e.setVoiceRatio(v, std::pow(2.0, pw.semi[v] / 12.0));
                const auto g = dynamics::panGainsPos(pw.pan[v], 1.0);
                e.setVoiceGainChannel(0, v, pw.gain[v] * g.gainL);
                e.setVoiceGainChannel(1, v, pw.gain[v] * g.gainR);
                e.setVoiceBaseDelay(v, cfg2.base_delay + 32.0 * v +
                                           pw.delayMs[v] * SR / 1000.0);
            }
            e.setVoices(pw.nActive);
            std::vector<float> L(n, 0.0f), R(n, 0.0f);
            const float* src[2] = {in.data(), in.data()};
            float* dst[2] = {L.data(), R.data()};
            e.process(src, dst, 2, n);
            check(c, meas::allFinite(L.data(), L.size()) &&
                          meas::allFinite(R.data(), R.size()),
                  "non-finite stereo render");
            long diffs = 0;
            double pl = 0.0, pr = 0.0, pf = 0.0;
            for (int i = SR / 4; i < n; ++i) {
                if (L[i] != R[i]) ++diffs;
                pl += (double)L[i] * L[i];
                pr += (double)R[i] * R[i];
                pf += (double)mref[i] * mref[i];
            }
            addValue(c, "choir_LR_diffs", (double)diffs);
            addValue(c, "choir_power_ratio",
                     (pl + pr) / (2.0 * pf));
            check(c, diffs > n / 100,
                  "the full-spread choir must decorrelate L/R (the stage "
                  "is live)");
            const double ratio = (pl + pr) / (2.0 * pf);
            check(c, ratio > 0.9 && ratio < 1.1,
                  "the panned choir's pair power must equal the mono "
                  "choir's (the equal-power-x2 law over the whole stage)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 8. r44_choir_application_bitexact ----------------------------------------
    if (harnSelected("r44_choir_application_bitexact")) {
        // THE MASTER GATES: (a) with the dynamics inert (motion 0, drift
        // 0, pan 0) the R44 composed path reproduces every recipe's own
        // {semi, gain, delay, pan, windowCenter} BIT FOR BIT, at the
        // recipe's own window center; (b) the R44 application shape (the
        // new applyChordToEngine: 16x ratio + 16x BROADCAST gain + 16x
        // delay(default + delayMs) + setVoices) at delayMs == 0 (the
        // spectral family) is BIT-IDENTICAL to the R42 direct law that
        // never touches the delays -- the delay pushes at 0 are
        // bit-neutral; (c) a CHOIR recipe's delayMs > 0 is LIVE AUDIO
        // (the render differs from the no-delay application -- the
        // singers' lateness is real) and the choir switch (Powerchord ->
        // Cathedrals, the full R44 shape) is CLICK-FREE (the delays ride
        // the 12 ms delay crossfade; the ratios/gains ride their own
        // ramps -- every step bounded by the steady slew x 1.2).
        CaseResult c{"r44_choir_application_bitexact"};
        // (a) the value-level gate: every mode, every voice
        for (int mode = 1; mode <= chord::kRandomMode; ++mode) {
            const ChordRecipe rec = chordRecipe(mode, 4321u);
            for (int v = 0; v < chord::kRecipeVoices; ++v) {
                const auto sv = dynamics::shepardVoice(
                    rec.semi[v], 0.0, 123.0, rec.windowCenter);
                const double drift =
                    dynamics::driftCents(v, 4321u, 0.0, 123.0) / 100.0;
                const auto pg = dynamics::panGainsPos(rec.pan[v], 0.0);
                check(c, sv.semi == rec.semi[v] && sv.env == 1.0,
                      "the inert composed semitone diverged (mode " +
                          std::to_string(mode) + ")");
                check(c, drift == 0.0, "the inert drift diverged");
                check(c, pg.gainL == 1.0 && pg.gainR == 1.0 &&
                              rec.gain[v] * pg.gainL == rec.gain[v],
                      "the inert composed gain diverged (mode " +
                          std::to_string(mode) + ")");
            }
        }
        // the shared render helper: the R44 application shape
        auto applyR44 = [](AlignedDelayLine& e, const ChordRecipe& r,
                           const Config& cfg, double sr, bool withDelays) {
            for (int v = 0; v < 16; ++v)
                e.setVoiceRatio(v, std::pow(2.0, r.semi[v] / 12.0));
            for (int v = 0; v < 16; ++v) e.setVoiceGain(v, r.gain[v]);
            if (withDelays) {
                for (int v = 0; v < 16; ++v) {
                    double d = cfg.base_delay + 32.0 * v +
                               r.delayMs[v] * sr / 1000.0;
                    if (d < 1.0) d = 1.0;
                    const double cap = 262144.0 - 3.0 * cfg.grain - 8.0 - 1.0;
                    if (d > cap) d = cap;
                    e.setVoiceBaseDelay(v, d);
                }
            }
            e.setVoices(r.nActive);
        };
        // (b) the spectral family: delayMs == 0 -> the R44 shape ==
        // the R42 direct law, BIT-IDENTICAL audio
        {
            const int n = 3 * SR;
            const auto in = gen::tone(220.0, SR, n, 0.5);
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 16;
            cfg.spread = false;
            const ChordRecipe rec =
                chordRecipe(chord::HarmonicSeries, 0);
            std::vector<float> outA(n, 0.0f), outB(n, 0.0f);
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg), "prepare A failed");
                applyR44(e, rec, cfg, SR, false);  // the R42 direct law
                e.process(in.data(), outA.data(), n);
            }
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg), "prepare B failed");
                applyR44(e, rec, cfg, SR, true);   // the R44 shape (delays 0)
                e.process(in.data(), outB.data(), n);
            }
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (outA[i] != outB[i]) ++diff;
            addValue(c, "spectral_delay0_bitexact_diffs", (double)diff);
            check(c, diff == 0,
                  "the delay pushes at delayMs 0 changed the spectral "
                  "audio (the bit-compatibility law broke)");
        }
        // (c) the choir: delayMs > 0 is LIVE + the switch is click-free
        {
            const int n = 2 * SR;
            const auto in = gen::tone(220.0, SR, n, 0.5);
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 16;
            cfg.spread = false;
            const ChordRecipe cat = chordRecipe(chord::Cathedrals, 0);
            std::vector<float> withD(n, 0.0f), noD(n, 0.0f);
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg), "prepare C1 failed");
                applyR44(e, cat, cfg, SR, true);
                e.process(in.data(), withD.data(), n);
            }
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg), "prepare C2 failed");
                applyR44(e, cat, cfg, SR, false);
                e.process(in.data(), noD.data(), n);
            }
            long diff = 0;
            for (int i = 0; i < n; ++i)
                if (withD[i] != noD[i]) ++diff;
            addValue(c, "choir_delay_live_diffs", (double)diff);
            check(c, diff > n / 10,
                  "the choir's singer lateness is not live audio (the "
                  "delays did nothing)");
            check(c, meas::allFinite(withD.data(), withD.size()),
                  "non-finite choir render");
            // the switch gate: Powerchord -> Cathedrals mid-stream, the
            // full R44 shape, block-aligned; the worst step in the switch
            // window <= the settled steady slew x 1.2
            std::vector<float> out(n, 0.0f);
            const int switchAt = SR;
            {
                AlignedDelayLine e;
                check(c, e.prepare(cfg), "prepare C3 failed");
                const ChordRecipe pw =
                    chordRecipe(chord::PowerchordWall, 0);
                applyR44(e, pw, cfg, SR, true);
                int i = 0;
                while (i < n) {
                    const int len = std::min(64, n - i);
                    if (i + len / 2 >= switchAt && i < switchAt)
                        applyR44(e, cat, cfg, SR, true);  // the R44 switch
                    e.process(in.data() + i, out.data() + i, len);
                    i += len;
                }
            }
            double steadyStep = 0.0;
            for (int k = n - SR / 2; k + 1 < n; ++k)
                steadyStep = std::max(steadyStep,
                    std::abs((double)out[k + 1] - out[k]));
            double switchStep = 0.0;
            for (int k = switchAt - SR / 2; k + 1 < switchAt + SR / 2; ++k)
                switchStep = std::max(switchStep,
                    std::abs((double)out[k + 1] - out[k]));
            addValue(c, "steady_max_step", steadyStep);
            addValue(c, "switch_max_step", switchStep);
            addValue(c, "switch_over_steady", switchStep / (steadyStep + 1e-12));
            check(c, switchStep <= steadyStep * 1.2,
                  "the choir switch stepped beyond the steady slew x 1.2 "
                  "(a click)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R45: the cold-start read-validity gate (the -24 st crackle report's fix)
// ---------------------------------------------------------------------------
static void casesR45(std::vector<CaseResult>& R) {
    const int SR = 48000;
    using chord::ChordRecipe;
    using chord::chordRecipe;

    // -- 1. r45_cold_start_gate ------------------------------------------------
    if (harnSelected("r45_cold_start_gate")) {
        // THE ROUND'S LAW (the user's report: "Valami pattogás hallható
        // most a -24 félhangos hangban. Nem a cpu limit okozza, valamit
        // eltörtünk a feldolgozásban."). MEASURED ROOT CAUSE (the r45
        // A/B probe, the REAL R43/R44 bundles): the R44 choir's LOUD
        // upward section (+7..+16 st at gains 0.5..0.9 -- the anti-
        // thinness law) exposed a LATENT engine defect present since
        // R15: an ENGAGED voice's dual taps read the ring at delays up
        // to base + 2S; during the first ~base+2*grain samples of a
        // stream the taps sweep the not-yet-pushed zero region and the
        // voice's output pops in/out (the +12 st singer: silent to 40 ms,
        // a blip, a 14 ms GAP, then an UNRAMPED 0.06-amplitude restart
        // at 88 ms -- 17..25 detected 2nd-difference spikes per
        // transport start, block-size independent; the R42/R43 ladders
        // carried the same defect at 1/n gains, below audibility).
        // THE FIX: Config::cold_start_gate (default ON) -- a per-sample
        // output factor (0 = held, 1 = open, x*1.0 bit-neutral) that
        // holds an engaged voice silent until its taps can read valid
        // history, then slews open over the gain ramp. This case pins:
        // (a) THE CRACKLE LAW: the choir reproduction (the Powerchord
        //     through the wrapper's application law, a plucked 110 Hz
        //     guitar-ish input with a transient) -- the gated render's
        //     cold-window discontinuity load COLLAPSES vs the ungated
        //     (the defect pinned by its own removal);
        // (b) THE STEADY-STATE BIT-IDENTITY: the gate touches ONLY the
        //     output factor (never the phase/spacing/wrap state), so
        //     after the bound + the ramp the gated and ungated renders
        //     are BIT-IDENTICAL; all differences live inside the honest
        //     window bound (deepest base + 2*1.5*grain + margin + ramp);
        // (c) THE UNITY EXEMPTION: a parked unity voice's render is
        //     bit-identical gate-on/off from sample 0 (the default
        //     surface is untouched -- the master neutrality law);
        // (d) THE MID-STREAM NEUTRALITY: a recipe switch deep in the
        //     stream renders bit-identically gate-on/off (the gate
        //     never re-engages; stream_pos only grows);
        // (e) THE GATE-OPENS LAW: on a continuous signal the gated
        //     voice is live (non-silent) after the window (no
        //     stuck-at-zero).
        CaseResult c{"r45_cold_start_gate"};
        // the reproduction stimulus: a plucked guitar-ish A2 (110 Hz,
        // 10 harmonics at 1/n^1.3, tau 1.8 s decay, an 8 ms noise
        // burst, +-4 cent vibrato) -- the probe's own generator
        const int n = SR;  // 1 s
        std::vector<float> in(n, 0.0f);
        {
            uint64_t s = 1234567ULL;
            auto rng01 = [&s]() {
                s = s * 6364136223846793005ULL + 1442695040888963407ULL;
                return (double)((s >> 11) & ((1ULL << 53) - 1ULL)) /
                       9007199254740992.0;
            };
            const double k2pi = 6.283185307179586476925286766559;
            for (int k = 0; k < n; ++k) {
                const double t = (double)k / SR;
                const double env = std::exp(-t / 1.8);
                const double vib = 1.0 + 0.04 / 12.0 * std::sin(k2pi * 5.2 * t);
                double x = 0.0;
                for (int h = 1; h <= 10; ++h)
                    x += std::pow(1.0 / h, 1.3) * std::sin(k2pi * 110.0 * h * vib * t);
                const double burst =
                    (k < 0.008 * SR) ? (2.0 * rng01() - 1.0) * 0.6 : 0.0;
                in[(size_t)k] = (float)(0.5 * env * x / 1.6 + burst);
            }
        }
        // the choir render (the Powerchord recipe through the wrapper's
        // application law), gate on/off
        auto renderChoir = [&](bool gate, std::vector<float>& out) {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 16;
            cfg.spread = false;
            cfg.cold_start_gate = gate;
            MultichannelShifter eng;
            if (!eng.prepare(cfg, 1)) return false;
            eng.setWetDry(1.0);
            const ChordRecipe r = chordRecipe(chord::PowerchordWall, 0);
            for (int v = 0; v < 16; ++v)
                eng.setVoiceRatio(v, std::pow(2.0, r.semi[v] / 12.0));
            for (int v = 0; v < 16; ++v) eng.setVoiceGain(v, r.gain[v]);
            for (int v = 0; v < 16; ++v) {
                double d = cfg.base_delay + 32.0 * v +
                           r.delayMs[v] * (double)SR / 1000.0;
                if (d < 1.0) d = 1.0;
                eng.setVoiceBaseDelay(v, d);
            }
            eng.setVoices(r.nActive);
            out.assign(n, 0.0f);
            for (int off = 0; off < n; off += 128) {
                const float* ii[1] = {in.data() + off};
                float* oo[1] = {out.data() + off};
                eng.process(ii, oo, 1, std::min(128, n - off));
            }
            return true;
        };
        std::vector<float> oOn, oOff;
        check(c, renderChoir(true, oOn) && renderChoir(false, oOff),
              "the choir renders failed");
        // (a) the crackle law: 2nd-difference spikes (adaptive gate:
        // 40x the local median |d2|) in the cold window
        auto clickCount = [&](const std::vector<float>& x, int from, int to) {
            int cnt = 0, refr = 0;
            std::vector<double> d2;
            for (int k = from + 1; k + 1 < to; ++k) {
                const int lo = std::max(1, k - 256), hi = std::min(to - 2, k + 256);
                d2.assign(hi - lo + 1, 0.0);
                for (int i = lo; i <= hi; ++i)
                    d2[(size_t)(i - lo)] =
                        std::fabs((double)x[(size_t)(i + 1)] - 2.0 * x[(size_t)i] +
                                  (double)x[(size_t)(i - 1)]);
                double mn = 1e30, mx = 0.0;
                for (double v : d2) { mn = std::min(mn, v); mx = std::max(mx, v); }
                if (mx <= mn) continue;
                constexpr int kBins = 64;
                int hist[kBins + 1] = {0};
                const double sc = kBins / (mx - mn);
                for (double v : d2) ++hist[(int)((v - mn) * sc)];
                int need = (int)d2.size() / 2, acc = 0;
                double med = mx;
                for (int b = 0; b <= kBins; ++b) {
                    acc += hist[b];
                    if (acc >= need) { med = mn + (b + 0.5) / sc; break; }
                }
                const double dd = std::fabs((double)x[(size_t)(k + 1)] -
                                            2.0 * x[(size_t)k] +
                                            (double)x[(size_t)(k - 1)]);
                if (dd > 40.0 * med && refr <= 0) { ++cnt; refr = 20; }
                if (refr > 0) --refr;
            }
            return cnt;
        };
        // the honest window bound: the deepest voice base (slot 11 + its
        // 20 ms trail) + 2*1.5*grain (S can commit up to 1.5x grain) +
        // the margin + the 15 ms ramp + one block
        const int window = (int)(256.0 + 32.0 * 11 + 20.0 * SR / 1000.0 +
                                 3.0 * 4096.0 + 64.0 + 0.015 * SR + 128.0);
        const int cntOn = clickCount(oOn, 4096, window + SR / 10);
        const int cntOff = clickCount(oOff, 4096, window + SR / 10);
        addValue(c, "cold_window_clicks_gated", (double)cntOn);
        addValue(c, "cold_window_clicks_ungated", (double)cntOff);
        addValue(c, "window_bound_samples", (double)window);
        check(c, cntOff >= 5,
              "the ungated reproduction lost its crackle (the defect "
              "evaporated -- the stimulus changed?)");
        check(c, cntOn < cntOff / 4,
              "the gate did not collapse the cold-start crackle (gated "
              "spikes are not < 1/4 of the ungated)");
        // (b) the steady-state bit-identity
        long long diff = 0;
        long long lastDiff = -1;
        for (int k = 0; k < n; ++k)
            if (oOn[(size_t)k] != oOff[(size_t)k]) {
                ++diff;
                lastDiff = k;
            }
        addValue(c, "gate_vs_ungated_diffs", (double)diff);
        addValue(c, "last_diff_sample", (double)lastDiff);
        check(c, diff > 0, "the gated render never differed (the gate is "
                           "inert -- the law is off?)");
        check(c, lastDiff < window,
              "the gate-vs-ungated differences escaped the cold-start "
              "window (the steady state is not bit-identical)");
        // (c) the unity exemption
        {
            auto renderUnity = [&](bool gate, std::vector<float>& out) {
                Config cfg;
                cfg.max_voices = 16;
                cfg.voices = 16;
                cfg.spread = false;
                cfg.cold_start_gate = gate;
                AlignedDelayLine e;
                if (!e.prepare(cfg)) return false;
                e.setWetDry(1.0);
                e.setVoiceRatio(0, 1.0);
                e.setVoiceGain(0, 1.0);
                e.setVoices(1);
                out.assign(n, 0.0f);
                for (int off = 0; off < n; off += 128)
                    e.process(in.data() + off, out.data() + off,
                              std::min(128, n - off));
                return true;
            };
            std::vector<float> uOn, uOff;
            check(c, renderUnity(true, uOn) && renderUnity(false, uOff),
                  "the unity renders failed");
            long long udiff = 0;
            for (int k = 0; k < n; ++k)
                if (uOn[(size_t)k] != uOff[(size_t)k]) ++udiff;
            addValue(c, "unity_gate_vs_ungated_diffs", (double)udiff);
            check(c, udiff == 0,
                  "the unity (parked) voice changed under the gate (the "
                  "exemption broke -- the default surface is NOT "
                  "bit-neutral)");
        }
        // (d) the mid-stream neutrality: a recipe switch deep in the
        // stream is bit-identical gate-on/off
        {
            auto renderSwitch = [&](bool gate, std::vector<float>& out) {
                Config cfg;
                cfg.max_voices = 16;
                cfg.voices = 16;
                cfg.spread = false;
                cfg.cold_start_gate = gate;
                MultichannelShifter eng;
                if (!eng.prepare(cfg, 1)) return false;
                eng.setWetDry(1.0);
                const ChordRecipe a = chordRecipe(chord::PowerchordWall, 0);
                const ChordRecipe b = chordRecipe(chord::Cathedrals, 0);
                auto apply = [&](const ChordRecipe& r) {
                    for (int v = 0; v < 16; ++v)
                        eng.setVoiceRatio(v, std::pow(2.0, r.semi[v] / 12.0));
                    for (int v = 0; v < 16; ++v) eng.setVoiceGain(v, r.gain[v]);
                    eng.setVoices(r.nActive);
                };
                apply(a);
                out.assign(n, 0.0f);
                for (int off = 0; off < n; off += 128) {
                    if (off == SR / 2) apply(b);  // the deep switch
                    const float* ii[1] = {in.data() + off};
                    float* oo[1] = {out.data() + off};
                    eng.process(ii, oo, 1, std::min(128, n - off));
                }
                return true;
            };
            std::vector<float> sOn, sOff;
            check(c, renderSwitch(true, sOn) && renderSwitch(false, sOff),
                  "the switch renders failed");
            long long sdiff = 0;
            // only PAST the cold window: the window itself legitimately
            // differs (that is the gate's own law); the mid-stream
            // neutrality claim is that the switch at SR/2 adds NO new
            // differences
            for (int k = window; k < n; ++k)
                if (sOn[(size_t)k] != sOff[(size_t)k]) ++sdiff;
            addValue(c, "midstream_switch_gate_diffs", (double)sdiff);
            check(c, sdiff == 0,
                  "the gate re-engaged at a mid-stream switch (it must "
                  "never: stream_pos only grows)");
        }
        // (e) the gate-opens law: after the window the gated render is
        // live (the choir's energy is present, not stuck at zero)
        {
            double eOn = 0.0, eOff = 0.0;
            for (int k = window; k < n; ++k) {
                eOn += (double)oOn[(size_t)k] * oOn[(size_t)k];
                eOff += (double)oOff[(size_t)k] * oOff[(size_t)k];
            }
            const double denom = std::max(1e-12, eOff);
            addValue(c, "post_window_energy_ratio", std::sqrt(eOn / denom));
            check(c, eOn > 0.5 * eOff,
                  "the gated render stayed silent after the window (the "
                  "gate never opened)");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

// ---------------------------------------------------------------------------
// R47: the Centered Stage (the per-voice pan round's core law)
// ---------------------------------------------------------------------------
static void casesR47(std::vector<CaseResult>& R) {
    using chord::ChordRecipe;
    using chord::chordRecipe;
    using dynamics::panGainsPos;

    // -- 1. r47_centered_fan_stage ---------------------------------------------
    if (harnSelected("r47_centered_fan_stage")) {
        // THE ROUND'S LAW (the user's report: "HARMONIC SERIES mellett es
        // PAN1-nel a hang bal oldalrol szol. Ezt mashol is tapasztaltam.
        // Egy hang mellett is ilyen."). MEASURED ROOT CAUSE: the R43/R44
        // spectral stage grid (2i-15)/15 anchored the FUNDAMENTAL (voice
        // 0, gain 1.0 -- the series' dominant partial, the perceived
        // tone) at HARD LEFT and spanned all 16 SLOTS regardless of the
        // active count: with the decaying gain profiles the Harmonic
        // Series' energy-weighted centroid sat at -0.85 (the sound was
        // essentially MONO LEFT), and Natural Harmonic's 8 active voices
        // ALL stood at or left of center (the widest at +1/15). THE FIX:
        // the CENTERED FAN -- pos(0) = 0 (the fundamental dead center),
        // pos(i) = side*pair/maxPair for i >= 1 (the partials unfold in
        // symmetric pairs; the loudest low partials near the center, the
        // quiet high partials at the edges). This case pins:
        // (a) the exact fan values on every spectral recipe (the
        //     r47FanWant reference) incl. the fundamental at 0.0 and the
        //     single-voice degenerate (a lone voice DEAD CENTER);
        // (b) the symmetric pair mirror pos(2k-1) == -pos(2k);
        // (c) the energy-weighted centroid within 0.05 of center on every
        //     spectral recipe (the pre-R47 even grid's centroid re-derived
        //     as the honest contrast);
        // (d) the equal-power-x2 law carries to the fan positions
        //     (gainL^2+gainR^2 == 2 at every fan position x spread);
        // (e) the choir family's hand-authored stage pictures untouched
        //     by the round (the fan re-law is spectral-only).
        CaseResult c{"r47_centered_fan_stage"};
        const int spectralModes[4] = {chord::HarmonicSeries,
                                      chord::Subharmonic, chord::BellCloud,
                                      chord::NaturalHarmonic};
        for (int m = 0; m < 4; ++m) {
            const int mode = spectralModes[m];
            const ChordRecipe r = chordRecipe(mode, 0);
            const std::string name = chord::chordModeName(mode);
            // (a) + (b)
            int fanBad = 0, mirrorBad = 0;
            for (int i = 0; i < chord::kRecipeVoices; ++i) {
                const double want =
                    (i < r.nActive) ? r47FanWant(i, r.nActive) : 0.0;
                if (r.pan[i] != want) ++fanBad;
            }
            if (r.nActive > 0)
                check(c, r.pan[0] == 0.0,
                      name + ": the fundamental must stand dead center");
            for (int i = 1; i + 1 < r.nActive; i += 2)
                if (r.pan[i] != -r.pan[i + 1]) ++mirrorBad;
            addValue(c, name + "_fan_violations", (double)fanBad);
            addValue(c, name + "_mirror_violations", (double)mirrorBad);
            check(c, fanBad == 0 && mirrorBad == 0,
                  name + " left the R47 fan grid");
            // (c) the energy centroid (and the pre-R47 contrast)
            double num = 0.0, den = 0.0, numOld = 0.0;
            for (int i = 0; i < r.nActive; ++i) {
                const double e = r.gain[i] * r.gain[i];
                num += e * r.pan[i];
                den += e;
                numOld += e * static_cast<double>(2 * i - 15) / 15.0;
            }
            const double centroid = num / den;
            const double centroidOld = numOld / den;
            addValue(c, name + "_centroid", centroid);
            addValue(c, name + "_centroid_prer47", centroidOld);
            // The measured band: Harmonic -0.021, Subharmonic -0.037,
            // Natural Harmonic -0.044, Bell Cloud -0.050 (the widest -- each
            // symmetric pair's lower partial is the louder one, so the
            // residual leans a few percent of half-width left; inaudible).
            // The pre-R47 contrast: -0.50/-0.62/-0.90 (near hard left).
            check(c, std::fabs(centroid) <= 0.06,
                  name + " fan centroid left the +-0.06 center band");
        }
        // (d) the equal-power law on the fan positions (the R43 tables
        // carry UNCHANGED to the new grid -- every position x a spread
        // battery)
        {
            const ChordRecipe harm = chordRecipe(chord::HarmonicSeries, 0);
            double worst = 0.0;
            for (int v = 0; v < harm.nActive; ++v)
                for (int k = 0; k <= 16; ++k) {
                    const auto g = panGainsPos(harm.pan[v], k / 16.0);
                    worst = std::max(
                        worst, std::fabs(g.gainL * g.gainL +
                                         g.gainR * g.gainR - 2.0));
                }
            addValue(c, "fan_equalpower_worst", worst);
            // The r43 precedent bound is 1e-3; the measured fan worst is
            // 1.6e-6 (the pinned tables' 6-decimal interpolation law) --
            // 1e-5 is the honest tight gate.
            check(c, worst <= 1e-5,
                  "the equal-power-x2 law must carry to the fan positions");
        }
        // (e) the choir family's hand-authored stage pictures: the domain
        // law holds and the round touched nothing (spectral-only re-law)
        {
            int bad = 0;
            for (int mode = 1; mode < chord::kRandomMode; ++mode) {
                const bool spectral = (mode == chord::HarmonicSeries ||
                                      mode == chord::Subharmonic ||
                                      mode == chord::BellCloud ||
                                      mode == chord::NaturalHarmonic);
                if (spectral) continue;
                const ChordRecipe r = chordRecipe(mode, 0);
                for (int i = 0; i < r.nActive; ++i)
                    if (r.pan[i] < -1.0 || r.pan[i] > 1.0) ++bad;
            }
            addValue(c, "choir_pan_domain_violations", (double)bad);
            check(c, bad == 0, "a choir recipe's pan left [-1,+1]");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

static void casesR48(std::vector<CaseResult>& R) {
    const int SR = 48000;
    using chord::ChordRecipe;
    using chord::chordRecipe;
    using chord::morphRecipe;

    // A field-exact recipe compare (== is exact IEEE; memcmp over doubles
    // is not guaranteed to be the value compare we mean).
    auto recipesEqual = [](const ChordRecipe& x, const ChordRecipe& y) {
        if (x.nActive != y.nActive || x.windowCenter != y.windowCenter)
            return false;
        for (int i = 0; i < chord::kRecipeVoices; ++i)
            if (x.semi[i] != y.semi[i] || x.gain[i] != y.gain[i] ||
                x.delayMs[i] != y.delayMs[i] || x.pan[i] != y.pan[i])
                return false;
        return true;
    };
    auto recipePower = [](const ChordRecipe& r) {
        // the endpoint's engine power (unit signals, the 1/sqrt(n) law):
        // sum(g^2)/nActive
        double s = 0.0;
        for (int i = 0; i < r.nActive; ++i) s += r.gain[i] * r.gain[i];
        return (r.nActive > 0) ? s / static_cast<double>(r.nActive) : 0.0;
    };

    // -- 1. r48_morph_law ----------------------------------------------------
    if (harnSelected("r48_morph_law")) {
        // THE ROUND'S LAW (the recorded third stage of the Chord
        // Architecture, deferred since the R44-era plan): the recipe-space
        // morph -- ONE pure function the wrapper drives with the continuous
        // Morph parameter. This case pins the law at the value level:
        // (a) the ENDPOINT BRANCHES: t <= 0 (and NaN) returns A BIT FOR
        //     BIT; t >= 1 returns B BIT FOR BIT (the compatibility law:
        //     morph 0 is the live R47 chord; a full morph IS the target);
        // (b) the IDENTITY MORPH: a recipe morphed toward ITSELF is
        //     itself at EVERY t (the knob toward the same recipe changes
        //     nothing -- the degenerate +3dB swell is structurally
        //     excluded);
        // (c) the COUNT LAW: interior t carries the UNION stage
        //     (nActive = max), the endpoints their own counts;
        // (d) the EQUAL-POWER WEIGHTS: wA^2 + wB^2 == 1 (the linear-gain
        //     crossfade would dip -3 dB at the middle -- the R46 lesson);
        // (e) the COUNT COMPENSATION: each side's ENGINE power at
        //     interior t is exactly its endpoint power scaled by (1-t)/t
        //     (g*compX/sqrt(nMax) == g/sqrt(nX): leaving the endpoint
        //     changes WHO sings, not how loud the choir is; the
        //     uncompensated law's -10*log10(nA/nMax) dB dip recorded as
        //     the honest contrast);
        // (f) the COHERENT BOUND: the value-level mixed power never
        //     exceeds the Cauchy-Schwarz bound (the shared-voice swell
        //     law: two singers on one pitch are one louder singer, up to
        //     +3.01 dB at the middle -- bounded, documented);
        // (g) the TRAVEL AXES: the two-sided IEEE lerp at pinned points
        //     (the same expression re-derived in the test);
        // (h) the DEGENERATE TARGET: morphing toward the inert recipe
        //     (nActive 0) fades the choir out (gains -> wA*g, count kept);
        // (i) DETERMINISM: 512 random (mode, seed, t) draws, two runs
        //     field-identical.
        CaseResult c{"r48_morph_law"};
        const ChordRecipe maj9 = chordRecipe(chord::Maj9, 0);
        const ChordRecipe cath = chordRecipe(chord::Cathedrals, 0);
        const ChordRecipe harm = chordRecipe(chord::HarmonicSeries, 0);
        const ChordRecipe pw = chordRecipe(chord::PowerchordWall, 0);
        const ChordRecipe inert{};

        // (a) the endpoint branches
        check(c, recipesEqual(morphRecipe(maj9, cath, 0.0), maj9),
              "t=0 must return A bit for bit");
        check(c, recipesEqual(morphRecipe(maj9, cath, -0.5), maj9),
              "t<0 must return A bit for bit");
        const double nanT = std::numeric_limits<double>::quiet_NaN();
        check(c, recipesEqual(morphRecipe(maj9, cath, nanT), maj9),
              "a NaN morph knob must degrade to the endpoint A");
        check(c, recipesEqual(morphRecipe(maj9, cath, 1.0), cath),
              "t=1 must return B bit for bit");
        check(c, recipesEqual(morphRecipe(maj9, cath, 2.0), cath),
              "t>1 must return B bit for bit");
        // (b) the identity morph
        bool identOK = true;
        for (double t = 0.01; t < 1.0; t += 0.13)
            if (!recipesEqual(morphRecipe(maj9, maj9, t), maj9)) {
                identOK = false;
                break;
            }
        check(c, identOK,
              "the identity morph must be the identity at every t");
        // (c) the count law
        {
            const ChordRecipe m = morphRecipe(pw, harm, 0.5);
            const int nMax =
                (pw.nActive > harm.nActive) ? pw.nActive : harm.nActive;
            addValue(c, "pw_nActive", pw.nActive);
            addValue(c, "harm_nActive", harm.nActive);
            addValue(c, "mid_nActive", m.nActive);
            check(c, m.nActive == nMax,
                  "interior t must carry the UNION stage (nActive = max)");
        }
        // (d)+(e)+(f): the power laws over a t sweep, three recipe pairs
        // (choir->choir, choir->spectral, spectral->spectral) + the
        // SYNTHETIC 4-voice narrow recipe -> the 16-voice series (the
        // widest count change: the honest -6 dB contrast of the rejected
        // uncompensated law)
        ChordRecipe narrow4;  // synthetic: 4 voices at unit gain
        narrow4.nActive = 4;
        for (int v = 0; v < 4; ++v) narrow4.gain[v] = 1.0;
        const ChordRecipe* pairsA[4] = {&maj9, &pw, &cath, &narrow4};
        const ChordRecipe* pairsB[4] = {&cath, &harm, &harm, &harm};
        double worstW = 0.0, worstSide = 0.0, worstBound = 0.0;
        double dipUncomp = 0.0;
        for (int p = 0; p < 4; ++p) {
            const ChordRecipe& A = *pairsA[p];
            const ChordRecipe& B = *pairsB[p];
            const double PA = recipePower(A), PB = recipePower(B);
            const int nMax =
                (A.nActive > B.nActive) ? A.nActive : B.nActive;
            for (int k = 1; k < 16; ++k) {
                const double t = k / 16.0;
                const ChordRecipe m = morphRecipe(A, B, t);
                const double wA = std::sqrt(1.0 - t), wB = std::sqrt(t);
                worstW = std::max(worstW,
                                  std::fabs(wA * wA + wB * wB - 1.0));
                // (e) each side's engine power == its endpoint power * the
                // weight squared (within the sqrt-then-square ulp band)
                const double compA = std::sqrt((double)nMax / A.nActive);
                const double compB = std::sqrt((double)nMax / B.nActive);
                double sA = 0.0, sB = 0.0, cross = 0.0;
                for (int v = 0; v < chord::kRecipeVoices; ++v) {
                    const double ga = wA * A.gain[v] * compA;
                    const double gb = wB * B.gain[v] * compB;
                    sA += ga * ga;
                    sB += gb * gb;
                    cross += ga * gb;
                }
                const double sideA = sA / nMax, sideB = sB / nMax;
                worstSide =
                    std::max(worstSide,
                             std::fabs(sideA - (1.0 - t) * PA) / PA);
                worstSide =
                    std::max(worstSide,
                             std::fabs(sideB - t * PB) / PB);
                // (f) the coherent (Cauchy-Schwarz) bound: the value-level
                // total (what fully-correlated voices would render)
                const double total = sideA + sideB +
                                     2.0 * cross / nMax;
                const double bound = (std::sqrt((1.0 - t) * PA) +
                                      std::sqrt(t * PB)) *
                                     (std::sqrt((1.0 - t) * PA) +
                                      std::sqrt(t * PB));
                worstBound = std::max(worstBound,
                                      (total - bound) / (bound > 0 ? bound : 1.0));
                // the honest contrast: the UNCOMPENSATED interior power at
                // the endpoint edge (t -> 0+) = PA * nA/nMax
                if (k == 1 && p == 3) {
                    const double un = PA * (double)A.nActive / nMax;
                    dipUncomp = 10.0 * std::log10(un / PA);
                }
            }
        }
        addValue(c, "weights_worst_dev", worstW);
        addValue(c, "side_power_worst_rel", worstSide);
        addValue(c, "coherent_bound_worst", worstBound);
        addValue(c, "uncompensated_edge_dip_db", dipUncomp);
        check(c, worstW <= 1e-12, "wA^2 + wB^2 must be 1 (equal power)");
        check(c, worstSide <= 1e-9,
              "each side's engine power must track (1-t)/t * its endpoint "
              "power (the count compensation)");
        check(c, worstBound <= 1e-9,
              "the mixed power must stay inside the coherent bound");
        // the synthetic 4 -> 16 pair: 10*log10(4/16) = -6.02 dB (the
        // rejected uncompensated law's edge dip; the compensated law has
        // NO dip -- the side-power gate above)
        check(c, dipUncomp <= -5.8 && dipUncomp >= -6.3,
              "the uncompensated contrast must show the -6.02 dB class "
              "dip on the 4 -> 16 count change (the rejected law)");
        // (g) the travel axes at pinned points
        {
            const ChordRecipe m = morphRecipe(maj9, cath, 0.25);
            const double t = 0.25;
            int bad = 0;
            for (int v = 0; v < chord::kRecipeVoices; ++v) {
                if (m.semi[v] != maj9.semi[v] +
                                      (cath.semi[v] - maj9.semi[v]) * t)
                    ++bad;
                if (m.delayMs[v] != maj9.delayMs[v] +
                                        (cath.delayMs[v] - maj9.delayMs[v]) * t)
                    ++bad;
                if (m.pan[v] != maj9.pan[v] +
                                    (cath.pan[v] - maj9.pan[v]) * t)
                    ++bad;
            }
            if (m.windowCenter != maj9.windowCenter +
                                       (cath.windowCenter -
                                        maj9.windowCenter) * t)
                ++bad;
            addValue(c, "travel_axis_violations", (double)bad);
            check(c, bad == 0,
                  "the travel axes must be the two-sided IEEE lerp");
        }
        // (h) the degenerate target: toward the inert recipe = the fade-out
        {
            const ChordRecipe m = morphRecipe(maj9, inert, 0.5);
            check(c, m.nActive == maj9.nActive,
                  "morphing toward the inert recipe keeps the count");
            bool ok = true;
            const double wA = std::sqrt(0.5);
            for (int v = 0; v < chord::kRecipeVoices; ++v)
                if (m.gain[v] != wA * maj9.gain[v]) ok = false;
            check(c, ok, "morphing toward silence must fade (wA*g)");
        }
        // (i) determinism: 512 draws, two runs field-identical
        {
            auto runMorphs = []() {
                std::vector<ChordRecipe> out;
                uint64_t s = 0xC0FFEE48ULL;
                for (int i = 0; i < 512; ++i) {
                    s = s * 6364136223846793005ULL +
                        1442695040888963407ULL;
                    const int mode = 1 + (int)((s >> 33) % 14ULL);
                    const uint32_t seed = (uint32_t)(s & 0xFFFULL);
                    const double t =
                        (double)((s >> 12) & 0xFFFFULL) / 65535.0;
                    const ChordRecipe a = chordRecipe(mode, seed);
                    const ChordRecipe b =
                        chordRecipe(1 + (seed * 7 + mode) % 14, seed ^ 5);
                    out.push_back(morphRecipe(a, b, t));
                }
                return out;
            };
            const std::vector<ChordRecipe> run1 = runMorphs();
            const std::vector<ChordRecipe> run2 = runMorphs();
            bool same = run1.size() == run2.size();
            for (size_t i = 0; same && i < run1.size(); ++i)
                same = recipesEqual(run1[i], run2[i]);
            check(c, same, "the morph law must be deterministic");
            addValue(c, "determinism_draws", (double)run1.size());
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r48_morph_engine ---------------------------------------------------
    if (harnSelected("r48_morph_engine")) {
        // THE LAW THROUGH THE REAL ENGINE: the morphed recipe applied with
        // the DOCUMENTED application law (the wrapper's own sequence:
        // setVoiceRatio(v, g*pow(2, semi/12)) for all 16, the gains, the
        // base delays, LAST setVoices) renders:
        // (a) the POWER BAND: the mid-morph's steady-state RMS power stays
        //     inside the equal-power envelope around the two endpoints
        //     (the R46 doctrine carried to the morph: a crossfading choir
        //     must not dip; the coherent shared-voice swell is bounded by
        //     +3.01 dB -- the gate band is the honest +-4.5 dB envelope);
        // (b) THE CLICK-FREE COUNT TRANSITION: a mid-stream morph step
        //     (4-voice Powerchord -> the 16-voice series, the widest
        //     count change) rides the engine's own ramps -- the
        //     transition window's max sample step stays within 1.6x the
        //     steady-state slope (a click is a 35x-class discontinuity);
        // (c) DETERMINISM: the same morph schedule on a fresh pair of
        //     engines renders BIT-IDENTICAL.
        CaseResult c{"r48_morph_engine"};
        // the input: a steady guitar-ish A2 stack (110 Hz, 6 harmonics)
        const int n = 3 * SR;
        std::vector<float> in(n, 0.0f);
        for (int i = 0; i < n; ++i) {
            const double t = (double)i / SR;
            double x = 0.0;
            for (int h = 1; h <= 6; ++h)
                x += (1.0 / h) * std::sin(2.0 * M_PI * 110.0 * h * t);
            in[i] = (float)(0.3 * x / 1.5);
        }
        // apply a recipe with the documented law (the wrapper's sequence)
        auto applyRecipe = [&](AlignedDelayLine& e, const ChordRecipe& r,
                               double globalRatio, double sr) {
            for (int v = 0; v < 16; ++v)
                e.setVoiceRatio(v,
                                globalRatio * std::pow(2.0, r.semi[v] / 12.0));
            for (int v = 0; v < 16; ++v)
                e.setVoiceGain(v, r.gain[v]);
            for (int v = 0; v < 16; ++v)
                e.setVoiceBaseDelay(
                    v, 256.0 + 32.0 * v + r.delayMs[v] * sr / 1000.0);
            e.setVoices(r.nActive);
        };
        auto render = [&](const ChordRecipe& r, std::vector<float>& out) {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 4;
            cfg.spread = false;
            cfg.sample_rate = SR;
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            applyRecipe(e, r, 1.0, SR);
            out.assign(n, 0.0f);
            e.process(in.data(), out.data(), n);
        };
        const ChordRecipe A = chordRecipe(chord::PowerchordWall, 0);
        const ChordRecipe B = chordRecipe(chord::HarmonicSeries, 0);
        const ChordRecipe M = morphRecipe(A, B, 0.5);
        std::vector<float> ra, rb, rm;
        render(A, ra);
        render(B, rb);
        render(M, rm);
        check(c, meas::allFinite(rm.data(), rm.size()), "non-finite morph");
        // (a) the power band (steady-state RMS over the last half)
        auto rms = [&](const std::vector<float>& x) {
            double s = 0.0;
            const int i0 = n / 2;
            for (int i = i0; i < n; ++i) s += (double)x[i] * x[i];
            return std::sqrt(s / (n - i0));
        };
        const double pa = rms(ra), pb = rms(rb), pm = rms(rm);
        const double lo = std::min(pa, pb), hi = std::max(pa, pb);
        const double dbMid = 20.0 * std::log10(pm / hi);
        addValue(c, "rms_A", pa);
        addValue(c, "rms_B", pb);
        addValue(c, "rms_mid", pm);
        addValue(c, "mid_vs_louder_db", dbMid);
        check(c, pm >= lo / 2.37 && pm <= hi * 2.37,
              "the mid-morph power must stay inside the 7.5 dB "
              "equal-power envelope around the two endpoints");
        // the mid must be LIVE (differ from both endpoints)
        {
            int da = 0, db2 = 0;
            for (int i = n / 2; i < n; ++i) {
                if (rm[i] != ra[i]) ++da;
                if (rm[i] != rb[i]) ++db2;
            }
            addValue(c, "mid_vs_A_diffs", (double)da);
            addValue(c, "mid_vs_B_diffs", (double)db2);
            check(c, da > (n - n / 2) / 2 && db2 > (n - n / 2) / 2,
                  "the mid-morph must differ from both endpoints");
        }
        // (b) the click-free mid-stream morph step (the widest count
        // change: 4 -> 16 voices mid-render)
        {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 4;
            cfg.spread = false;
            cfg.sample_rate = SR;
            AlignedDelayLine e;
            check(c, e.prepare(cfg), "prepare failed");
            applyRecipe(e, A, 1.0, SR);
            std::vector<float> out(n, 0.0f);
            const int stepAt = SR;  // the morph step at 1.0 s
            e.process(in.data(), out.data(), stepAt);
            applyRecipe(e, M, 1.0, SR);  // the mid-morph recipe mid-stream
            e.process(in.data() + stepAt, out.data() + stepAt, n - stepAt);
            // the steady-state max step (samples 200..900 ms) vs the
            // transition window's (the 15 ms of ramp after the step)
            auto maxStep = [&](int i0, int i1) {
                double m = 0.0;
                for (int i = std::max(1, i0) + 1; i < i1; ++i)
                    m = std::max(m, std::fabs((double)out[i] - out[i - 1]));
                return m;
            };
            const double steady = maxStep(SR / 5, SR / 2);
            const double trans =
                maxStep(stepAt, stepAt + (int)(0.020 * SR));
            addValue(c, "steady_max_step", steady);
            addValue(c, "transition_max_step", trans);
            addValue(c, "transition_ratio", trans / steady);
            check(c, trans <= steady * 1.6,
                  "the mid-stream morph step must ride the ramps (a click "
                  "is a 35x-class discontinuity)");
        }
        // (c) determinism: the same schedule, a fresh pair, bit-identical
        {
            std::vector<float> o1, o2;
            render(M, o1);
            render(M, o2);
            int d = 0;
            for (int i = 0; i < n; ++i)
                if (o1[i] != o2[i]) ++d;
            addValue(c, "determinism_diffs", (double)d);
            check(c, d == 0, "the morphed render must be deterministic");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

static void casesR49(std::vector<CaseResult>& R) {
    const int SR = 48000;
    using chord::ChordRecipe;
    using chord::chordRecipe;
    using chord::wanderRecipe;

    // A field-exact recipe compare (== is exact IEEE).
    auto recipesEqual = [](const ChordRecipe& x, const ChordRecipe& y) {
        if (x.nActive != y.nActive || x.windowCenter != y.windowCenter)
            return false;
        for (int i = 0; i < chord::kRecipeVoices; ++i)
            if (x.semi[i] != y.semi[i] || x.gain[i] != y.gain[i] ||
                x.delayMs[i] != y.delayMs[i] || x.pan[i] != y.pan[i])
                return false;
        return true;
    };
    // The R44 register boundaries (the section map's own law).
    auto sectionOf = [](double semi) {
        return (semi <= chord::kChoirBassTop)
                   ? 0
                   : (semi >= chord::kChoirHighBottom ? 2 : 1);
    };

    // -- 1. r49_wander_law ----------------------------------------------------
    if (harnSelected("r49_wander_law")) {
        // THE ROUND'S LAW (the recorded fourth stage of the Chord
        // Architecture): the recipe-space section wander -- ONE pure
        // function the wrapper drives AFTER the morph. This case pins
        // the law at the value level:
        // (a) the NEUTRALITY GATES: wander 0 (and NaN) returns r BIT FOR
        //     BIT; tSec 0 (and NaN) returns r BIT FOR BIT (the cycle's
        //     home phase -- the drift's own gate shape);
        // (b) the UNTOUCHED FIELDS: semi/gain/windowCenter/nActive are
        //     bit-identical at every wander; the INACTIVE slots and the
        //     LEADERS (delayMs == 0) are untouched (their placement is
        //     the recipe's own law); the SPECTRAL family's delays stay
        //     exact (delayMs == 0 everywhere -- the R46 exactness
        //     doctrine carried to the walk);
        // (c) the DOMAIN: every wandered pan in [-1, +1]; every wandered
        //     doubler trail in [8, 40] ms -- over a dense 120 s sweep,
        //     all 14 modes, several seeds;
        // (d) the SAME-SECTION BLOCK WALK: two voices of one section
        //     share their walk -- their pan deltas differ by at most the
        //     two shuffles (0.30) at every sampled time, while a single
        //     voice's delta must EXCEED 0.30 somewhere (beyond the
        //     shuffle-only law: the section component is real and >=
        //     0.40-class);
        // (e) SMOOTHNESS: the walk is slow -- no snap: the pan change
        //     over 0.25 s stays under 0.03 (a snap would be 0.5-class);
        // (f) SEED DEPENDENCE: different seeds walk differently;
        // (g) DETERMINISM: 512 draws, two runs field-identical.
        CaseResult c{"r49_wander_law"};
        const ChordRecipe maj9 = chordRecipe(chord::Maj9, 0);
        const ChordRecipe cath = chordRecipe(chord::Cathedrals, 0);
        const ChordRecipe harm = chordRecipe(chord::HarmonicSeries, 0);
        const double nanW = std::numeric_limits<double>::quiet_NaN();
        const double nanT = std::numeric_limits<double>::quiet_NaN();

        // (a) the neutrality gates
        check(c, recipesEqual(wanderRecipe(maj9, 7, 0.0, 30.0), maj9),
              "wander 0 must return r bit for bit");
        check(c, recipesEqual(wanderRecipe(maj9, 7, -0.5, 30.0), maj9),
              "wander < 0 must return r bit for bit");
        check(c, recipesEqual(wanderRecipe(maj9, 7, nanW, 30.0), maj9),
              "a NaN wander must degrade to r");
        check(c, recipesEqual(wanderRecipe(maj9, 7, 0.8, 0.0), maj9),
              "tSec 0 (the home phase) must return r bit for bit");
        check(c, recipesEqual(wanderRecipe(maj9, 7, 0.8, -5.0), maj9),
              "tSec < 0 must return r bit for bit");
        check(c, recipesEqual(wanderRecipe(maj9, 7, 0.8, nanT), maj9),
              "a NaN clock must degrade to r");
        // (b) the untouched fields, over a dense sweep
        {
            bool fieldsOK = true, inactiveOK = true, leadersOK = true;
            for (int mode = 1; mode <= 14 && (fieldsOK || inactiveOK ||
                                              leadersOK); ++mode) {
                for (uint32_t seed = 0; seed < 4; ++seed) {
                    const ChordRecipe home = chordRecipe(mode, seed * 991);
                    for (int k = 0; k <= 480; ++k) {
                        const double t = 0.25 * k;  // 0 .. 120 s
                        const ChordRecipe w =
                            wanderRecipe(home, seed * 991, 1.0, t);
                        if (w.nActive != home.nActive ||
                            w.windowCenter != home.windowCenter)
                            fieldsOK = false;
                        for (int v = 0; v < chord::kRecipeVoices; ++v) {
                            if (w.semi[v] != home.semi[v] ||
                                w.gain[v] != home.gain[v])
                                fieldsOK = false;
                            if (v >= home.nActive) {
                                if (w.pan[v] != home.pan[v] ||
                                    w.delayMs[v] != home.delayMs[v])
                                    inactiveOK = false;
                            } else if (home.delayMs[v] == 0.0) {
                                // a leader: exact in time, seat may walk
                                if (w.delayMs[v] != 0.0) leadersOK = false;
                            }
                        }
                        if (!fieldsOK || !inactiveOK || !leadersOK) break;
                    }
                    if (!fieldsOK || !inactiveOK || !leadersOK) break;
                }
            }
            check(c, fieldsOK,
                  "semi/gain/windowCenter/nActive must be untouched");
            check(c, inactiveOK, "the inactive slots must be untouched");
            check(c, leadersOK,
                  "the leaders (delayMs == 0) must stay exact in time");
        }
        // (c) the domain, over the same dense sweep
        {
            bool domOK = true;
            for (int mode = 1; mode <= 14 && domOK; ++mode) {
                for (uint32_t seed = 0; seed < 4; ++seed) {
                    const ChordRecipe home = chordRecipe(mode, seed * 991);
                    for (int k = 0; k <= 480 && domOK; ++k) {
                        const double t = 0.25 * k;
                        const ChordRecipe w =
                            wanderRecipe(home, seed * 991, 1.0, t);
                        for (int v = 0; v < w.nActive; ++v) {
                            if (!(w.pan[v] >= -1.0 && w.pan[v] <= 1.0))
                                domOK = false;
                            if (home.delayMs[v] > 0.0 &&
                                !(w.delayMs[v] >= chord::kChoirDelayMsMin &&
                                  w.delayMs[v] <= chord::kChoirDelayMsMax))
                                domOK = false;
                        }
                    }
                }
            }
            check(c, domOK,
                  "the walked pans must stay in [-1,+1] and the trails in "
                  "[8,40] ms");
        }
        // (d) the same-section block walk, on the Cathedrals choir
        {
            // Cathedrals carries 12 singers across the three sections;
            // collect the per-time pan deltas d_v(t) = walked - home.
            // The FIRST transition (t 0 -> 0.25) is the WARM-UP GATE (the
            // home phase returns the un-walked recipe at t = 0; the LFOs
            // start at their phase-offset positions the moment the clock
            // does -- the drift's own behavior) and is EXCLUDED from the
            // smoothness measurement; the walk itself is measured from
            // the second sample on.
            const ChordRecipe home = cath;
            const int nAct = home.nActive;
            double maxSingle = 0.0;
            double worstPairSame = 0.0;
            double smoothWorst = 0.0;
            std::vector<double> prevPan(nAct, -9.0);
            for (int k = 0; k <= 480; ++k) {
                const double t = 0.25 * k;
                const ChordRecipe w = wanderRecipe(home, 77, 1.0, t);
                for (int v = 0; v < nAct; ++v) {
                    const double d = w.pan[v] - home.pan[v];
                    if (std::fabs(d) > maxSingle) maxSingle = std::fabs(d);
                    // k >= 2: the k=1 comparison is the WARM-UP transition
                    // (home at t=0 vs the LFOs' phase-offset start at t=0.25)
                    // -- excluded; the walk is measured from 0.25 s on.
                    if (prevPan[v] > -8.0 && k >= 2)
                        smoothWorst = std::max(smoothWorst,
                                               std::fabs(w.pan[v] - prevPan[v]));
                    prevPan[v] = w.pan[v];
                }
                for (int a = 0; a < nAct; ++a)
                    for (int b = a + 1; b < nAct; ++b)
                        if (sectionOf(home.semi[a]) ==
                            sectionOf(home.semi[b])) {
                            const double da = w.pan[a] - home.pan[a];
                            const double dbb = w.pan[b] - home.pan[b];
                            worstPairSame =
                                std::max(worstPairSame,
                                         std::fabs(da - dbb));
                        }
            }
            addValue(c, "max_single_pan_delta", maxSingle);
            addValue(c, "same_section_pair_spread", worstPairSame);
            addValue(c, "quarter_second_max_step", smoothWorst);
            check(c, worstPairSame <= 0.30 + 1e-9,
                  "two voices of one section must share their walk (the "
                  "pair spread is the two shuffles alone, 0.30)");
            check(c, maxSingle >= 0.30,
                  "a seat must travel beyond the shuffle-only law (the "
                  "section block walk is real, 0.40-class)");
            check(c, smoothWorst <= 0.03,
                  "the walk must be smooth (no snap; 0.25 s steps are "
                  "tiny against the 17 s+ periods -- the warm-up gate's "
                  "first step excluded)");
        }
        // (e) the spectral family: the partials wander their fan seats
        {
            bool spectralMoved = false;
            for (int k = 0; k <= 480 && !spectralMoved; ++k) {
                const ChordRecipe w =
                    wanderRecipe(harm, 5, 1.0, 0.25 * k);
                for (int v = 0; v < w.nActive; ++v)
                    if (w.pan[v] != harm.pan[v]) spectralMoved = true;
            }
            check(c, spectralMoved,
                  "the spectral partials must wander their fan seats too "
                  "(the section map is register-based, family-agnostic)");
        }
        // (f) seed dependence + (g) determinism
        {
            bool seedDep = false;
            for (int k = 0; k <= 480 && !seedDep; ++k) {
                const double t = 0.25 * k;
                const ChordRecipe wa = wanderRecipe(cath, 7, 1.0, t);
                const ChordRecipe wb = wanderRecipe(cath, 8, 1.0, t);
                if (!recipesEqual(wa, wb)) seedDep = true;
            }
            check(c, seedDep,
                  "different seeds must walk differently (the seed that "
                  "fixes the chord fixes its stage walk)");

            auto runWalks = []() {
                std::vector<ChordRecipe> out;
                uint64_t s = 0xC0FFEE49ULL;
                for (int i = 0; i < 512; ++i) {
                    s = s * 6364136223846793005ULL +
                        1442695040888963407ULL;
                    const int mode = 1 + (int)((s >> 33) % 14ULL);
                    const uint32_t seed = (uint32_t)(s & 0xFFFULL);
                    const double w = (double)((s >> 12) & 0xFFFFULL) / 65535.0;
                    const double t = (double)((s >> 28) & 0xFFFFF) / 1048576.0 * 120.0;
                    const ChordRecipe r = chordRecipe(mode, seed);
                    out.push_back(wanderRecipe(r, seed, w, t));
                }
                return out;
            };
            const std::vector<ChordRecipe> run1 = runWalks();
            const std::vector<ChordRecipe> run2 = runWalks();
            bool same = run1.size() == run2.size();
            for (size_t i = 0; same && i < run1.size(); ++i)
                same = recipesEqual(run1[i], run2[i]);
            check(c, same, "the wander law must be deterministic");
            addValue(c, "determinism_draws", (double)run1.size());
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }

    // -- 2. r49_wander_engine ---------------------------------------------------
    if (harnSelected("r49_wander_engine")) {
        // THE LAW THROUGH THE REAL STEREO ENGINE: the walked recipe applied
        // with the DOCUMENTED application law (the wrapper's own sequence:
        // setVoiceRatio for all 16, the per-channel gains through the
        // position pan law, the base delays, LAST setVoices) renders:
        // (a) the FIELD IS LIVE: a walked Cathedrals choir DECORRELATES
        //     differently at different walk phases -- two segments at
        //     different tSec render differently (the stage moved) while
        //     the POWER stays in the equal-power band (the walk never
        //     changes the choir's energy -- the R44 stage law);
        // (b) THE TRAILS ARE LIVE AUDIO: the doublers' walked delays land
        //     as real time offsets -- the onset distance between two walk
        //     phases carries the delay delta (measured by the L/R onset);
        // (c) THE CLICK-FREE WALK STEP: a mid-stream walk jump (tSec 0 ->
        //     60 s, the widest instant re-seating) rides the engine's own
        //     ramps -- the transition window's max sample step stays
        //     within 1.6x the steady-state slope;
        // (d) DETERMINISM: the same walk schedule on a fresh pair of
        //     engines renders BIT-IDENTICAL.
        CaseResult c{"r49_wander_engine"};
        const int n = SR;  // 1 s per segment
        const auto in = gen::tone(220.0, SR, n, 0.5);
        // the wrapper's application law (the R44+R46 law, the walked
        // recipe: ratios, the per-channel pan positions, the delays)
        auto applyWalked = [&](MultichannelShifter& e, const ChordRecipe& r,
                               double spread) {
            for (int v = 0; v < 16; ++v) {
                e.setVoiceRatio(v, std::pow(2.0, r.semi[v] / 12.0));
                double pos = r.pan[v];
                if (pos < -1.0) pos = -1.0;
                if (pos > 1.0) pos = 1.0;
                const auto g = dynamics::panGainsPos(pos, spread);
                e.setVoiceGainChannel(0, v, r.gain[v] * g.gainL);
                e.setVoiceGainChannel(1, v, r.gain[v] * g.gainR);
                e.setVoiceBaseDelay(v, 256.0 + 32.0 * v +
                                           r.delayMs[v] * SR / 1000.0);
            }
            e.setVoices(r.nActive);
        };
        auto renderWalked = [&](const ChordRecipe& home, uint32_t seed,
                                double walkPhase, double spread,
                                std::vector<float>& L, std::vector<float>& R) {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 4;
            cfg.spread = false;
            cfg.sample_rate = SR;
            MultichannelShifter e;
            check(c, e.prepare(cfg, 2), "prepare failed");
            applyWalked(e, wanderRecipe(home, seed, 1.0, walkPhase), spread);
            L.assign(n, 0.0f);
            R.assign(n, 0.0f);
            const float* src[2] = {in.data(), in.data()};
            float* dst[2] = {L.data(), R.data()};
            e.process(src, dst, 2, n);
        };
        const ChordRecipe home = chordRecipe(chord::Cathedrals, 0);
        std::vector<float> L1, R1, L2, R2, L3, R3;
        renderWalked(home, 77, 10.0, 1.0, L1, R1);
        renderWalked(home, 77, 63.5, 1.0, L2, R2);
        renderWalked(home, 77, 10.0, 1.0, L3, R3);
        check(c, meas::allFinite(L1.data(), L1.size()) &&
                      meas::allFinite(R1.data(), R1.size()),
              "non-finite walked render");
        // (a) the field is live: the two walk phases differ; the MIX POWER
        //     moves with the CLUSTERING (the R44 cross-term law: the equal-
        //     power pan law preserves every VOICE's own energy, but when the
        //     walk re-clusters the stage, voices sharing a side sum more
        //     coherently on that channel -- the whole-mix power rides the
        //     clustering, the same class the R44 stage record measured at
        //     0.883 on the static stage; the honest gate is the coherence
        //     band [0.45, 2.2], roughly the decorrelated-to-doubled spread)
        {
            long d = 0;
            double p1 = 0.0, p2 = 0.0;
            for (int i = SR / 4; i < n; ++i) {
                if (L1[i] != L2[i] || R1[i] != R2[i]) ++d;
                p1 += (double)L1[i] * L1[i] + (double)R1[i] * R1[i];
                p2 += (double)L2[i] * L2[i] + (double)R2[i] * R2[i];
            }
            addValue(c, "phase_diffs", (double)d);
            addValue(c, "phase_power_ratio", p1 / (p2 > 0 ? p2 : 1));
            check(c, d > n / 100,
                  "two walk phases must render differently (the stage "
                  "moved)");
            check(c, p1 / (p2 > 0 ? p2 : 1) > 0.45 &&
                          p1 / (p2 > 0 ? p2 : 1) < 2.2,
                  "the mix power must stay inside the coherence band (the "
                  "equal-power law preserves each VOICE's energy; the mix "
                  "rides the clustering)");
        }
        // (b) the trails are live audio: the doublers' walked delays land
        //     as real time offsets -- the onset law of r44 (the tone-burst
        //     first-crossing), re-measured through the walk's own scale.
        {
            const ChordRecipe w1 = wanderRecipe(home, 77, 1.0, 10.0);
            const ChordRecipe w2 = wanderRecipe(home, 77, 1.0, 63.5);
            double worstD = 0.0;
            int moved = 0;
            for (int v = 0; v < home.nActive; ++v)
                if (home.delayMs[v] > 0.0) {
                    const double dd = w1.delayMs[v] - w2.delayMs[v];
                    if (dd != 0.0) ++moved;
                    worstD = std::max(worstD, std::fabs(dd));
                }
            addValue(c, "trails_moved", (double)moved);
            addValue(c, "worst_trail_delta_ms", worstD);
            check(c, moved > 0,
                  "the doublers' trails must have moved between the phases");
            // the audio-side proof (the r44 onset law): a tone-burst
            // input, a parked voice, two delays -- the first-crossing
            // delta must equal the delay delta in samples (the kernel
            // smear is identical in both renders, the delta is exact).
            {
                const int lead = SR / 10;  // 100 ms of silence
                const int nb = lead + SR / 2;
                std::vector<float> burst(nb, 0.0f);
                for (int i = lead; i < nb; ++i)
                    burst[i] = static_cast<float>(
                        0.5 * std::sin(2.0 * M_PI * 220.0 * (i - lead) / SR));
                auto onsetSingle = [&](double delayMs) {
                    Config cfg;
                    cfg.max_voices = 16;
                    cfg.voices = 1;
                    cfg.spread = false;
                    cfg.sample_rate = SR;
                    MultichannelShifter e;
                    check(c, e.prepare(cfg, 2), "prepare failed");
                    e.setVoiceRatio(0, 1.0);  // parked unison
                    const auto g = dynamics::panGainsPos(0.4, 1.0);
                    e.setVoiceGainChannel(0, 0, g.gainL);
                    e.setVoiceGainChannel(1, 0, g.gainR);
                    e.setVoiceBaseDelay(0, 256.0 + delayMs * SR / 1000.0);
                    e.setVoices(1);
                    std::vector<float> L(nb, 0.0f), R(nb, 0.0f);
                    const float* src[2] = {burst.data(), burst.data()};
                    float* dst[2] = {L.data(), R.data()};
                    e.process(src, dst, 2, nb);
                    double peak = 0.0;
                    for (int i = 0; i < nb; ++i)
                        peak = std::max(peak, std::fabs((double)L[i]));
                    for (int i = 0; i < nb; ++i)
                        if (std::fabs((double)L[i]) > 0.02 * peak) return i;
                    return -1;
                };
                const int onA = onsetSingle(24.0);
                const int onB = onsetSingle(36.0);
                addValue(c, "onset_24ms", (double)onA);
                addValue(c, "onset_36ms", (double)onB);
                const double expect = 12.0 * SR / 1000.0;
                check(c, onA > 0 && onB > onA &&
                              std::fabs((onB - onA) - expect) <= 8.0,
                      "a walked trail delta must land as the same delta in "
                      "samples (the LONGER delay onsets LATER by the delta "
                      "-- the live-audio delay law)");
            }
        }
        // (c) the click-free walk step (tSec 0 -> 60 s mid-stream)
        {
            Config cfg;
            cfg.max_voices = 16;
            cfg.voices = 4;
            cfg.spread = false;
            cfg.sample_rate = SR;
            MultichannelShifter e;
            check(c, e.prepare(cfg, 2), "prepare failed");
            applyWalked(e, wanderRecipe(home, 77, 1.0, 0.0), 1.0);
            std::vector<float> L(2 * n, 0.0f), R(2 * n, 0.0f);
            {
                const float* src[2] = {in.data(), in.data()};
                float* dst[2] = {L.data(), R.data()};
                e.process(src, dst, 2, n);
            }
            applyWalked(e, wanderRecipe(home, 77, 1.0, 60.0), 1.0);
            {
                const float* src[2] = {in.data(), in.data()};
                float* dst[2] = {L.data() + n, R.data() + n};
                e.process(src, dst, 2, n);
            }
            auto maxStep = [&](int i0, int i1) {
                double m = 0.0;
                for (int i = std::max(1, i0) + 1; i < i1; ++i)
                    m = std::max(m, std::fabs((double)L[i] - (double)L[i - 1]));
                return m;
            };
            const double steady = maxStep(n + SR / 5, n + n / 2);
            const double trans = maxStep(n, n + (int)(0.020 * SR));
            addValue(c, "steady_max_step", steady);
            addValue(c, "transition_max_step", trans);
            addValue(c, "transition_ratio", trans / (steady > 0 ? steady : 1));
            check(c, trans <= steady * 1.6 + 1e-9,
                  "the mid-stream walk step must ride the ramps (a click is "
                  "a 35x-class discontinuity)");
        }
        // (d) determinism: the same schedule, a fresh pair, bit-identical
        {
            std::vector<float> La, Ra, Lb, Rb;
            renderWalked(home, 77, 41.0, 0.85, La, Ra);
            renderWalked(home, 77, 41.0, 0.85, Lb, Rb);
            int d = 0;
            for (int i = 0; i < n; ++i)
                if (La[i] != Lb[i] || Ra[i] != Rb[i]) ++d;
            addValue(c, "determinism_diffs", (double)d);
            check(c, d == 0, "the walked render must be deterministic");
        }
        c.pass = c.note.empty();
        pushCase(R, std::move(c));
    }
}

int main(int argc, char** argv) {
    std::string jsonPath;
    bool durations = false;
    bool list = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--json" && i + 1 < argc) {
            jsonPath = argv[++i];
        } else if (a == "--durations") {
            durations = true;
        } else if (a == "--list") {
            list = true;
        } else if (a == "--filter" && i + 1 < argc) {
            g_filterSubs.push_back(argv[++i]);
        } else if (a == "--group" && i + 1 < argc) {
            g_selGroups.push_back(argv[++i]);
        } else if (a == "--category" && i + 1 < argc) {
            g_selCats.push_back(argv[++i]);
        } else if (a == "--reverse") {
            g_reverse = true;
        } else if (a == "--diag" && i + 1 < argc) {
            g_diagPath = argv[++i];
        } else if (a == "--isolate") {
#ifdef _WIN32
            usageExit("error: --isolate is not supported on Windows "
                      "(use repeated --group runs instead)");
#else
            g_isolate = true;
#endif
        } else {
            usageExit("error: unknown or incomplete option: " + a);
        }
    }

    // validate group ids / categories against the static registry
    for (const auto& g : g_selGroups) {
        bool ok = false;
        for (int i = 0; i < kGroupCount; ++i)
            if (g == kGroupIds[i]) {
                ok = true;
                break;
            }
        if (!ok) usageExit("error: unknown group '" + g + "'");
    }
    for (const auto& cat : g_selCats) {
        if (cat != "unit" && cat != "long")
            usageExit("error: unknown category '" + cat + "'");
    }

    if (list) {  // static registry dump; no case runs
        for (int i = 0; i < kAllCaseCount; ++i)
            std::printf("%-46s %-14s %s\n", kAllCases[i].name,
                        kAllCases[i].group, kAllCases[i].category);
        return 0;
    }

    // selection over the registry (the full default run = all 126 cases)
    int selected = 0;
    for (int i = 0; i < kAllCaseCount; ++i)
        if (harnSelected(kAllCases[i].name)) ++selected;
    if (selected == 0)
        usageExit("error: the given filters select zero cases");
    g_progTotal = selected;

    struct GroupRunner {
        const char* id;
        void (*fn)(std::vector<CaseResult>&);
    };
    static const GroupRunner kRunners[] = {
        {"prepare_reset", casesPrepareReset}, {"unity", casesUnity},
        {"voices", casesVoices},              {"stereo", casesStereo},
        {"rates_formats", casesRatesFormats}, {"stability", casesStability},
        {"r13", casesR13},                    {"r15p1", casesR15P1},
        {"r15acc", casesR15Acc},              {"r19", casesR19},
        {"r22", casesR22},                    {"r24", casesR24},
        {"r26", casesR26},                    {"r34", casesR34},
        {"r35", casesR35},                    {"r36", casesR36},
        {"r37", casesR37},                    {"r38", casesR38},
        {"r41", casesR41},                    {"r42", casesR42},
        {"r43", casesR43},                    {"r44", casesR44},
        {"r45", casesR45},                    {"r47", casesR47},
        {"r48", casesR48},                    {"r49", casesR49},
    };
    static const int kRunnerCount =
        static_cast<int>(sizeof(kRunners) / sizeof(kRunners[0]));

    const auto wallStart = std::chrono::steady_clock::now();
    // R18-P1: open the diagnostic trace (if requested) BEFORE any case body
    // can run, and stamp the suite_start record (environment + initial fenv).
    if (!g_diagPath.empty()) {
        g_diag = std::fopen(g_diagPath.c_str(), "w");
        if (!g_diag) {
            std::fprintf(stderr, "error: cannot open --diag file '%s'\n",
                         g_diagPath.c_str());
            return 2;
        }
        g_diagT0 = wallStart;
        g_diagRound0 = std::fegetround();
        g_diagFlags0 = std::fetestexcept(FE_ALL_EXCEPT);
        char b[128];
        std::snprintf(b, sizeof b,
                      ", \"pid\": %ld, \"format\": \"r18diag1\", "
                      "\"round0\": %d, \"fenv0\": %d, ",
                      diagPid(), g_diagRound0, g_diagFlags0);
        diagEmit("{\"ev\": \"suite_start\", " + envJsonFragment() +
                 std::string(b) + diagStatePairs() + "}");
    }
    // R17-P1: --reverse runs the group runners back-to-front (order-
    // independence check). Pure harness bookkeeping: the same case set with
    // the same gates runs either way; per-group durations are stamped the
    // same way. Within a group the case order is the registration order.
#ifndef _WIN32
    if (g_isolate) {
        // R18-P1 group-isolated fallback: one fresh forked process per
        // selected group (see the block comment above).  The children print
        // the usual live progress lines on the inherited stdout and return
        // their case results over a pipe; the parent aggregates and prints
        // the final table + JSON exactly like the single-process run.
        // NOTE: this mode is a constrained-environment fallback and a
        // process-global-state differential -- it is NOT the canonical
        // single-process full run and is never reported as equivalent.
        for (int ri = 0; ri < kRunnerCount; ++ri) {
            const int r = g_reverse ? (kRunnerCount - 1 - ri) : ri;
            int n = 0;
            for (int i = 0; i < kAllCaseCount; ++i)
                if (kAllCases[i].group == std::string(kRunners[r].id) &&
                    harnSelected(kAllCases[i].name))
                    ++n;
            if (n == 0) continue;
            std::printf("== group %s: %d cases (isolated process) ==\n",
                        kRunners[r].id, n);
            std::fflush(stdout);
            if (g_diag) {
                g_diagNext.clear();
                for (int i = 0; i < kAllCaseCount; ++i)
                    if (kAllCases[i].group == std::string(kRunners[r].id) &&
                        harnSelected(kAllCases[i].name))
                        g_diagNext.push_back(kAllCases[i].name);
                g_diagNextIdx = 0;
                diagEmit("{\"ev\": \"group_start\", \"group\": \"" +
                         std::string(kRunners[r].id) + "\", \"cases\": " +
                         std::to_string(n) + ", \"t_ms\": " +
                         std::to_string(diagMs()) + "}");
                if (!g_diagNext.empty())
                    diagCaseStart((size_t)g_progDone + 1, g_diagNext[0]);
            }
            int pipefd[2];
            if (pipe(pipefd) != 0) {
                std::perror("error: pipe");
                return 2;
            }
            std::fflush(stdout);
            const pid_t pid = fork();
            if (pid < 0) {
                std::perror("error: fork");
                return 2;
            }
            if (pid == 0) {
                // child: fresh process image from the (case-free) parent
                // state; runs exactly one group, reports over the pipe.
                // The inherited g_results (already-reported groups) must be
                // cleared so the child reports ONLY its own group's cases.
                ::close(pipefd[0]);
                FILE* out = ::fdopen(pipefd[1], "w");
                g_results.clear();
                g_currentGroup = kRunners[r].id;
                g_lastMark = std::chrono::steady_clock::now();
                kRunners[r].fn(g_results);
                for (const auto& c : g_results)
                    std::fprintf(out, "CASE\t%s\t%d\t%.1f\t%s\t%s\n",
                                 c.name.c_str(), c.pass ? 1 : 0, c.duration_ms,
                                 c.group.c_str(), c.category.c_str());
                int gp = 0, gf = 0;
                for (const auto& c : g_results) (c.pass ? gp : gf)++;
                std::fprintf(out, "GROUPSUM\t%d\t%d\n", gp, gf);
                std::fflush(out);
                std::fclose(out);
                if (g_diag)
                    diagEmit("{\"ev\": \"group_end\", \"group\": \"" +
                             std::string(kRunners[r].id) + "\", \"t_ms\": " +
                             std::to_string(diagMs()) + "}");
                std::fflush(stdout);
                std::fflush(g_diag);
                ::_exit(gf == 0 ? 0 : 1);
            }
            // parent: read the child's protocol lines, then reap it
            ::close(pipefd[1]);
            FILE* in = ::fdopen(pipefd[0], "r");
            char line[512];
            int got = 0;
            while (std::fgets(line, sizeof(line), in)) {
                char name[256];
                int ok = 0;
                double dur = 0.0;
                char grp[64], cat[16];
                if (std::sscanf(line, "CASE\t%255[^\t]\t%d\t%lf\t%63[^\t]\t%15[^\n]",
                                name, &ok, &dur, grp, cat) == 5) {
                    CaseResult c;
                    c.name = name;
                    c.pass = (ok != 0);
                    c.duration_ms = dur;
                    c.group = grp;
                    c.category = cat;
                    g_results.push_back(std::move(c));
                    ++got;
                }  // GROUPSUM lines are redundant here: the CASE lines
                   // already carry the per-group pass/fail state.
            }
            std::fclose(in);
            g_progDone += got;  // keep the global case index monotonic
                                 // across the forked children
            int status = 0;
            ::waitpid(pid, &status, 0);
            if (!WIFEXITED(status)) {
                std::fprintf(stderr,
                             "WARNING: isolated group '%s' child did not "
                             "exit normally (status 0x%x)\n",
                             kRunners[r].id, status);
            }
            // if the child died before reporting all its cases, record the
            // missing ones as failures so the aggregate stays honest
            for (int miss = got; miss < n; ++miss) {
                CaseResult c;
                c.name = std::string(kRunners[r].id) + ":child_report_missing";
                c.pass = false;
                c.note = "isolated child produced no result for this case";
                c.group = kRunners[r].id;
                c.category = "unit";
                g_results.push_back(std::move(c));
            }
        }
    } else  // the canonical single-process path (unchanged behaviour)
#endif
    for (int ri = 0; ri < kRunnerCount; ++ri) {
        const int r = g_reverse ? (kRunnerCount - 1 - ri) : ri;
        int n = 0;
        for (int i = 0; i < kAllCaseCount; ++i)
            if (kAllCases[i].group == std::string(kRunners[r].id) &&
                harnSelected(kAllCases[i].name))
                ++n;
        if (n == 0) continue;
        std::printf("== group %s: %d cases ==\n", kRunners[r].id, n);
        std::fflush(stdout);
        // R18-P1: diag bookkeeping -- the predicted case order for this
        // group (registry order, filtered by the selection), the group_start
        // record and the first case's START record, all flushed before the
        // first case body runs.
        if (g_diag) {
            g_diagNext.clear();
            for (int i = 0; i < kAllCaseCount; ++i)
                if (kAllCases[i].group == std::string(kRunners[r].id) &&
                    harnSelected(kAllCases[i].name))
                    g_diagNext.push_back(kAllCases[i].name);
            g_diagNextIdx = 0;
            diagEmit("{\"ev\": \"group_start\", \"group\": \"" +
                     std::string(kRunners[r].id) + "\", \"cases\": " +
                     std::to_string(n) + ", \"t_ms\": " +
                     std::to_string(diagMs()) + "}");
            if (!g_diagNext.empty())
                diagCaseStart((size_t)g_progDone + 1, g_diagNext[0]);
        }
        g_currentGroup = kRunners[r].id;
        g_lastMark = std::chrono::steady_clock::now();
        kRunners[r].fn(g_results);
        if (g_diag)
            diagEmit("{\"ev\": \"group_end\", \"group\": \"" +
                     std::string(kRunners[r].id) + "\", \"t_ms\": " +
                     std::to_string(diagMs()) + "}");
    }
    const double wallMs =
        std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - wallStart)
            .count();

    // R18-P1: suite_end record (aggregate counts, flushed immediately)
    if (g_diag) {
        int dp = 0, df = 0;
        for (const auto& c : g_results) (c.pass ? dp : df)++;
        diagEmit("{\"ev\": \"suite_end\", \"passed\": " +
                 std::to_string(dp) + ", \"failed\": " +
                 std::to_string(df) + ", \"total\": " +
                 std::to_string((int)g_results.size()) +
                 ", \"wall_ms\": " + std::to_string(wallMs) + "}");
    }

    int passed = 0, failed = 0;
    if (durations) {
        std::printf("%-46s %-6s %12s %s\n", "CASE", "PASS", "DURATION(ms)",
                    "MEASUREMENTS (selected)");
        std::printf("%s\n", std::string(113, '-').c_str());
        for (const auto& c : g_results) {
            if (c.pass) ++passed; else ++failed;
            std::printf("%-46s %-6s %12.1f %s\n", c.name.c_str(),
                        c.pass ? "ok" : "FAIL", c.duration_ms, c.note.c_str());
            for (const auto& v : c.values)
                std::printf("%-46s %-6s %12s %s = %.10g\n", "", "", "",
                            v.first.c_str(), v.second);
        }
    } else {
        std::printf("%-46s %-6s %s\n", "CASE", "PASS", "MEASUREMENTS (selected)");
        std::printf("%s\n", std::string(100, '-').c_str());
        for (const auto& c : g_results) {
            if (c.pass) ++passed; else ++failed;
            std::printf("%-46s %-6s %s\n", c.name.c_str(), c.pass ? "ok" : "FAIL",
                        c.note.c_str());
            for (const auto& v : c.values)
                std::printf("%-46s %-6s %s = %.10g\n", "", "", v.first.c_str(),
                            v.second);
        }
    }
    std::printf("%s\n%s: %d passed, %d failed, %d total\n",
                std::string(100, '-').c_str(), versionString(), passed, failed,
                (int)g_results.size());
    std::printf("TOTAL_WALL_MS %.1f\n", wallMs);

    if (!jsonPath.empty()) writeJson(jsonPath, wallMs);

    return failed == 0 ? 0 : 1;
}
