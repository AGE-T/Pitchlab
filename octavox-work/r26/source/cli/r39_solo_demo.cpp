// OCTAVOX R39 -- the IN-PLUGIN solo/audition demo render (audible proof).
// ============================================================================
// PROVENANCE: our own demo tool (round 39). The user asked to be able to
// listen to the SUB and the HARMONICS layers SEPARATELY, INSIDE the pitch
// chain of the generated VST ("a generált vst-ben kellene ezeket használni,
// nem külön effekt... a pitch chainen belül"). The R38 SOLO LAW (parameter
// id 49 "Low End Solo", the editor's row-D cycler) delivers exactly that;
// this tool renders AUDIBLE EVIDENCE through the SAME core the shipped
// VST3 bundle wraps (MultichannelShifter: engines -> wet/dry -> LowEndStage
// -> width), with the exact configuration of the shipped Balanced build
// (Lagrange6 + Decimated detector -- vst3/octavox_build_config.h defaults)
// and the exact parameter surface the host maps onto the engine
// (octavox_native_processor.cpp:411-427: kSubEnable..kLowSolo -> LowEndParams).
//
// THE SIGNAL: a rising legato bass phrase E2-F2-G2 (82.41/87.31/98 Hz)
// with a held, briefly-vibratoed final G2 -- every note inside BOTH the
// detector's [60 Hz..] validity floor AND the harmonics section's
// f0 <= crossover (100 Hz) window, every sub f0/2 (41.2/43.7/49 Hz)
// inside the default 20..60 Hz sub range gate. Realistic material for
// the low-end stage, synthetic by construction (disclosed; the engine
// knows nothing about that).
//
// THE CHAIN: pitch = -5 semitones (ratio 0.749153), wet = 100% -- the
// LowEndStage therefore sees the fully PITCHED signal (fundamentals
// 61.7/65.4/73.4 Hz -- inside the 100 Hz key band, so the layers ride a
// strong envelope) while its layers generate from the engine's
// INPUT-pitch telemetry (dsp.cpp:2306-2322: the tracker source is the
// reference engine's trackedHz/lastEstimateHz, pure feed-forward; the
// stage input is the wet/dry mix). Sub = a tracked sine at f0/2
// (41.2..49 Hz, clearly BELOW the pitched fundamental); the harmonics
// bank at 2..6*f0 (164.8..588 Hz, clearly ABOVE).
//
// THE FIVE RENDERS (identical input, identical engine state, only the
// Low End surface differs -- exactly what turning the SOLO knob does):
//   1_pitch_only.wav    sub/harm OFF           (the pitched chain alone)
//   2_full_mix.wav       sub+harm ON, solo 0    (pitch + sub + harmonics)
//   3_solo_sub.wav       solo 1 = SUB ONLY      (the dry fades to EXACT 0)
//   4_solo_harm.wav      solo 2 = HARMONICS ONLY
//   5_solo_layers.wav    solo 3 = BOTH LAYERS   (no pitched signal)
//
// THE MEASUREMENT (printed): Goertzel line amplitudes over the steady tail
// of the held G2 (input f0 = 98 Hz, sub = 49 Hz, shifted fundamental =
// 73.42 Hz) on channel 0:
//    49.0 Hz = the SUB line (nothing else generates there)
//    73.4 Hz = the SHIFTED fundamental (the dry -- the sub sits at 49)
//   220.3 Hz = the shifted signal's 3rd partial -- the DRY fingerprint
//   196.0 Hz = the bank's 2nd line (2 x 98) -- absent from the shifted
//              partial set (73.4, 146.8, 220.3, 293.7, 367.1, 440.5)
//   392.0 Hz = the bank's 4th line (4 x 98) -- also bank-only
// Expected semantics: solo SUB kills the dry fingerprint AND the bank
// lines; solo HARM kills 49 and the dry fingerprint; the full mix carries
// all; pitch-only carries the dry fingerprint but no bank lines.
//
// Usage: octavox_r39_solo_demo --outdir <dir>
// Exit 0 on success. No arguments -> prints usage.
// ============================================================================
#include "octavox/dsp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../tests/wav_io.hpp"

namespace {

constexpr double kPi = 3.14159265358979323846;

// ---------------------------------------------------------------------------
// The input phrase: E2 F2 G2 A2 (0.72 s each, 45 ms gaps) + a held A2
// (0.6 s with +-8 cent 5 Hz vibrato, then 1.0 s steady for measurement).
// Six partials at 1/n (saw-ish), 12 ms attack, exponential decay to 0.65,
// 25 ms release. Peak-normalised to 0.5.
// ---------------------------------------------------------------------------
struct Seg {
    double hz;
    double dur;
    bool vibrato;
};

std::vector<float> makeBassPhrase(int sr) {
    const Seg segs[] = {
        {82.41, 0.72, false},  // E2
        {87.31, 0.72, false},  // F2
        {98.00, 0.72, false},  // G2
        {98.00, 0.60, true},   // G2 held, vibrato
        {98.00, 1.00, false},  // G2 steady (measurement window)
    };
    const double gap = 0.045;
    std::vector<float> x;
    for (const Seg& s : segs) {
        const int n = static_cast<int>(s.dur * sr);
        const int atk = static_cast<int>(0.012 * sr);
        const int rel = static_cast<int>(0.025 * sr);
        double phase[6] = {0, 0, 0, 0, 0, 0};
        for (int i = 0; i < n; ++i) {
            const double t = double(i) / sr;
            // envelope
            double e = 1.0;
            if (i < atk) e = double(i) / atk;
            else if (i >= n - rel) e = double(n - 1 - i) / rel;
            else e = 0.65 + 0.35 * std::exp(-3.0 * (t - 0.012));
            // instantaneous frequency (vibrato in cents)
            double f = s.hz;
            if (s.vibrato) f *= std::pow(2.0, 8.0 * std::sin(2 * kPi * 5.0 * t) / 1200.0);
            double v = 0.0;
            for (int p = 0; p < 6; ++p) {
                phase[p] += 2 * kPi * (f * (p + 1)) / sr;
                v += std::sin(phase[p]) / (p + 1);
            }
            x.push_back(static_cast<float>(e * v));
        }
        const int g = static_cast<int>(gap * sr);
        for (int i = 0; i < g; ++i) x.push_back(0.0f);
    }
    const int tail = static_cast<int>(0.35 * sr);
    for (int i = 0; i < tail; ++i) x.push_back(0.0f);
    double peak = 0.0;
    for (float v : x) peak = std::max(peak, std::fabs(double(v)));
    const double s = peak > 0 ? 0.25 / peak : 1.0;
    for (float& v : x) v = static_cast<float>(double(v) * s);
    return x;
}

// ---------------------------------------------------------------------------
// Goertzel amplitude of a line over a window (2*|sum|/N -- the amplitude of
// a real sinusoid at that frequency, approx; used comparatively).
// ---------------------------------------------------------------------------
double goertzel(const std::vector<float>& x, int i0, int n, double f, int sr) {
    const double w = 2 * kPi * f / sr;
    const double cw = 2 * std::cos(w);
    double s0 = 0, s1 = 0, s2 = 0;
    for (int i = i0; i < i0 + n; ++i) {
        s0 = double(x[i]) + cw * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s1 - s2 * std::cos(w);
    const double im = s2 * std::sin(w);
    return 2.0 * std::sqrt(re * re + im * im) / n;
}

double db(double a) { return a > 1e-9 ? 20.0 * std::log10(a) : -999.0; }

// ---------------------------------------------------------------------------
// One render: fresh MultichannelShifter (deterministic, no state bleed),
// the shipped Balanced build configuration, the plugin's Low End surface.
// ---------------------------------------------------------------------------
struct Metrics {
    double peak = 0, rms = 0;
    double g49 = 0, g73 = 0, g220 = 0, g196 = 0, g392 = 0;
    double subHz = 0, harmHz = 0, subGate = 0, harmGate = 0, tracked = 0;
};

int g_blk = 128;  // the host block size (a real DAW streams 32..1024)

Metrics renderCase(const std::vector<float>& in, int sr, bool lowEndOn,
                   int solo, const std::string& outPath,
                   const std::string& csvPath = std::string()) {
    using octavox::Config;
    using octavox::DetectorMode;
    using octavox::Interpolation;
    using octavox::LowEndParams;
    using octavox::MultichannelShifter;

    MultichannelShifter shifter;
    Config cfg;
    cfg.sample_rate = sr;
    cfg.ratio = std::pow(2.0, -5.0 / 12.0);   // -5 semitones (a fourth down)
    cfg.interpolation = Interpolation::Lagrange6;  // the Balanced build
    cfg.detector_mode = DetectorMode::Decimated;   // the Balanced build
    if (!shifter.prepare(cfg, 2)) {
        std::fprintf(stderr, "prepare failed\n");
        std::exit(1);
    }
    shifter.setWetDry(1.0);     // 100% wet: the stage sees the PITCHED signal
    shifter.setStereoWidth(1.0); // inert (bit-neutral default)
    LowEndParams p;
    p.subOn = lowEndOn;
    p.subLevelDb = 0.0;   // the plugin default (id 40)
    p.subOctaves = 1;
    p.subRangeLoHz = 20.0;   // plugin defaults (ids 42/43)
    p.subRangeHiHz = 60.0;
    p.harmOn = lowEndOn;
    p.harmLevelDb = -3.0;  // tucked under (id 45)
    p.harmShape = 0.5;
    p.lowDuck = 0.0;
    p.crossoverHz = 100.0;
    p.soloMode = solo;       // <-> host parameter id 49 "Low End Solo"
    shifter.setLowEnd(p);

    const int n = static_cast<int>(in.size());
    std::vector<float> out(n * 2);
    const int blk = g_blk;
    // PLANAR block scratch: the shifter's process() takes per-channel
    // pointers (exactly what the VST3 wrapper receives from the host --
    // planar in/out). We deinterleave-into/interleave-from these so the
    // engines and the stage never alias each other's buffers.
    std::vector<float> bL(blk), bR(blk);
    int done = 0;
    FILE* csv = csvPath.empty() ? nullptr : std::fopen(csvPath.c_str(), "w");
    if (csv)
        std::fprintf(csv,
                     "t_s,estimate_hz,tracked_hz,conf,sub_hz,harm_hz,"
                     "sub_gate,harm_gate\n");
    while (done < n) {
        const int m = std::min(blk, n - done);
        const float* inP[2] = {in.data() + done, in.data() + done};
        float* outP[2] = {bL.data(), bR.data()};
        shifter.process(inP, outP, 2, m);
        for (int i = 0; i < m; ++i) {
            out[2 * (done + i)] = bL[i];
            out[2 * (done + i) + 1] = bR[i];
        }
        done += m;
        if (csv)
            std::fprintf(csv, "%.4f,%.2f,%.2f,%.3f,%.2f,%.2f,%.3f,%.3f\n",
                         double(done) / sr, shifter.lastEstimateHz(),
                         shifter.trackedHz(),
                         1.0 - shifter.lastEstimateCmndfMin(),
                         shifter.lowEndSubHz(), shifter.lowEndHarmHz(),
                         shifter.lowEndSubGate(), shifter.lowEndHarmGate());
    }
    if (csv) std::fclose(csv);

    // Diagnostics (the stage's own view, at the stream end).
    Metrics m;
    m.tracked = shifter.trackedHz();
    m.subHz = shifter.lowEndSubHz();
    m.harmHz = shifter.lowEndHarmHz();
    m.subGate = shifter.lowEndSubGate();
    m.harmGate = shifter.lowEndHarmGate();

    // Peak / RMS on channel 0.
    double peak = 0, sum2 = 0;
    for (int i = 0; i < n; ++i) {
        const double v = out[2 * i];
        peak = std::max(peak, std::fabs(v));
        sum2 += v * v;
    }
    m.peak = peak;
    m.rms = std::sqrt(sum2 / n);

    // The measurement window: the LAST 0.9 s of the steady held G2 (input
    // f0 = 98 Hz; sub = 49 Hz; shifted fundamental = 73.42 Hz).
    const int win = static_cast<int>(0.9 * sr);
    const int i0 = n - static_cast<int>(0.35 * sr) - win;  // before the tail
    std::vector<float> ch0(win);  // channel 0 ONLY (the stream is interleaved)
    for (int i = 0; i < win; ++i) ch0[i] = out[2 * (i0 + i)];
    m.g49 = goertzel(ch0, 0, win, 49.0, sr);
    m.g73 = goertzel(ch0, 0, win, 73.42, sr);
    m.g220 = goertzel(ch0, 0, win, 220.3, sr);
    m.g196 = goertzel(ch0, 0, win, 196.0, sr);
    m.g392 = goertzel(ch0, 0, win, 392.0, sr);

    octavox::wav::writeWav(outPath, out.data(), n, 2, sr);  // n = FRAMES
    return m;
}

}  // namespace

int main(int argc, char** argv) {
    const char* outdir = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--outdir") && i + 1 < argc) outdir = argv[++i];
        else if (!std::strcmp(argv[i], "--block") && i + 1 < argc)
            g_blk = std::atoi(argv[++i]);
        else {
            std::fprintf(stderr,
                         "usage: octavox_r39_solo_demo --outdir <dir> "
                         "[--block N]\n");
            return 2;
        }
    }
    if (!outdir) {
        std::fprintf(stderr, "usage: octavox_r39_solo_demo --outdir <dir> "
                             "[--block N]\n");
        return 2;
    }
    const std::string dir = outdir;

    const int sr = 48000;
    const std::vector<float> in = makeBassPhrase(sr);
    std::printf("input: E2-F2-G2 bass phrase, %d samples (%.2f s), "
                "6 partials 1/n, peak 0.25\n",
                static_cast<int>(in.size()), double(in.size()) / sr);
    std::printf("chain: MultichannelShifter (the shipped core), Lagrange6 + "
                "Decimated (the Balanced build), pitch -5 st, wet 100%%\n");
    std::printf("surface: Sub ON +0 dB (range 20..60 Hz, 1 octave), Harm ON "
                "+0 dB shape 0.5, Duck 0, Xover 100 Hz -- plugin defaults, ids 39..48\n");
    std::printf("solo <-> host parameter id 49 \"Low End Solo\" "
                "(0=off 1=sub 2=harm 3=both), host block %d\n\n", g_blk);

    struct Case {
        const char* file;
        bool lowEndOn;
        int solo;
        const char* label;
    };
    const Case cases[] = {
        {"1_pitch_only.wav", false, 0, "pitch only (sub/harm OFF)"},
        {"2_full_mix.wav", true, 0, "full mix (solo OFF)"},
        {"3_solo_sub.wav", true, 1, "SOLO = SUB"},
        {"4_solo_harm.wav", true, 2, "SOLO = HARMONICS"},
        {"5_solo_layers.wav", true, 3, "SOLO = BOTH LAYERS"},
    };

    std::printf("%-20s %-28s %7s %7s | %7s %7s %7s %7s %7s | %s\n",
                "file", "mode", "peak", "rms",
                "49Hz", "73Hz", "220Hz", "196Hz", "392Hz",
                "stage (subHz/harmHz/gates, tracked)");
    for (const Case& c : cases) {
        const std::string csv =
            (c.solo == 0 && c.lowEndOn) ? dir + "/traj_full_mix.csv" : "";
        const Metrics m =
            renderCase(in, sr, c.lowEndOn, c.solo, dir + "/" + c.file, csv);
        std::printf("%-20s %-28s %7.3f %7.4f | %7.1f %7.1f %7.1f %7.1f %7.1f | "
                    "%.1f / %.1f / %.2f+%.2f, tracked %.1f Hz\n",
                    c.file, c.label, m.peak, m.rms,
                    db(m.g49), db(m.g73), db(m.g220), db(m.g196), db(m.g392),
                    m.subHz, m.harmHz, m.subGate, m.harmGate, m.tracked);
    }
    std::printf("\nline legend: 49 Hz = the sub line; 73/220 Hz = the SHIFTED "
                "signal's fundamental/3rd partial (the dry fingerprint); "
                "196/392 Hz = harmonics-bank-only lines (2nd/4th of 98 Hz)\n");
    std::printf("solo semantics: SOLO=SUB mutes the dry fingerprint AND the "
                "bank; SOLO=HARM mutes 49 Hz and the dry fingerprint; "
                "BOTH keeps only the two generated layers\n");
    return 0;
}
