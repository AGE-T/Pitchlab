// ---------------------------------------------------------------------------
// PITCHLAB R46 -- the stereo/loudness audit probe (the user's two reports,
// measured on the REAL 16.10.0 core, no SDK, cmake-free like close_suite.sh)
// ============================================================================
// BUG #1 "mono/dual-mono input -> stereo with a continuously moving image,
//         a Haas-like offset between the channels, even with one voice":
//   P1  engine dual-mono determinism -- bit-identical channels in, L vs R
//       out at (a) unity 1 voice, (b) SHIFTED 1 voice, (c) 8-voice spread.
//       The engine-divergence question: identical inputs MUST give
//       bit-identical channels.
//   P2  the divergence amplifier -- near-dual-mono in (R = L + 1 LSB
//       TPDF noise, the float32 granularity of a "dual mono" render),
//       SHIFTED voice: does a ~6e-8 input difference grow into a large,
//       wandering inter-channel difference (the moving Haas image)?
//       Control legs: the same noise on BOTH channels (linear reference)
//       and the exact dual-mono rerun (determinism reference).
//   P3  the choir recipe end-to-end (the wrapper's exact application law,
//       pan 1.0): the Powerchord's inter-channel structure -- the by-design
//       Haas (doublers 8..40 ms) quantified: per-channel RMS, L-R RMS,
//       the inter-channel time offset estimate.
//   P4  the DRIFT tick (the wrapper's dynamic-layer law, drift 0.18 =
//       Sunday Choir): the choir with per-block drift re-application --
//       the image movement quantified (the L-R balance centroid over 5 s
//       windows + the wander of the inter-channel offset).
//
// BUG #2 "with more voices the volume drops drastically (1 voice much
//         louder than 8)":
//   P5  the loudness law -- manual surface, spread chord, N in
//       {1,2,4,8,16}: RMS(N)/RMS(1) in dB vs the 1/N and 1/sqrt(N) laws.
//       Two legs: harmonic-rich input (the honest case) and the same-pitch
//       stack (spread OFF: every voice the same pitch -- the correlated
//       worst case, the comb/kioltas question).
//   P6  the same-pitch SECTION (the Powerchord middle law: 3 voices on one
//       pitch at 0/30/16 ms, the pan law's positions) -- per-channel RMS,
//       the comb depth on each channel, the section loudness vs a solo.
//   P7  the full choir presets end-to-end: total wet RMS per preset vs the
//       single-voice reference (the recipe gains + the 1/nActive law).
//
// Build: see build.sh (the close_suite.sh pattern, Release -O2).
// Output: one JSON object on stdout + a human summary on stderr.
// ---------------------------------------------------------------------------
#include "octavox/dsp.hpp"
#include "octavox/chord.hpp"
#include "octavox/dynamics.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace octavox;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 128;          // the wrapper's segmentation block
constexpr int kSeconds = 30;
constexpr int kN = kSr * kSeconds;   // the render length

// -- deterministic PRNG (splitmix64 -- the project's own family) -----------
struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() {
        s += 0x9E3779B97F4A7C15ULL;
        uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    double uniform() {  // [0,1)
        return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
    }
    double tpdf() {  // triangular on [-1,1), mean 0
        return uniform() - uniform();
    }
};

// -- the test input: a singing-like tone (vibrato + harmonics + breath) ----
// 220 Hz with +-30 cents at 5.5 Hz, three harmonics, a -66 dB noise floor:
// rich enough for the detector + the comb measurements, deterministic.
void makeInput(std::vector<float>& in, uint64_t seed) {
    in.resize(kN);
    Rng rng(seed);
    double phase = 0.0;
    for (int i = 0; i < kN; ++i) {
        const double t = i / kSr;
        const double vib = 30.0 * std::sin(2.0 * M_PI * 5.5 * t);
        const double f = 220.0 * std::pow(2.0, vib / 1200.0);
        phase += 2.0 * M_PI * f / kSr;
        const double env =
            0.85 + 0.15 * std::sin(2.0 * M_PI * 0.7 * t + 0.3);
        double x = std::sin(phase) + 0.45 * std::sin(2.0 * phase) +
                   0.22 * std::sin(3.0 * phase);
        x *= 0.22 * env;
        x += 0.0005 * rng.tpdf();  // the breath floor
        in[i] = static_cast<float>(x);
    }
}

struct Stats {
    double rmsL = 0, rmsR = 0, peakL = 0, peakR = 0;
    double rmsDiff = 0, maxDiff = 0;  // |L-R|
    long diffCount = 0;               // samples with L != R (bit-exactness)
    // the running inter-channel balance in 5 s windows (the image movement)
    std::vector<double> winBalance;   // (rmsL-rmsR)/(rmsL+rmsR) per window
    std::vector<double> winRmsDiff;
};

Stats measure(const std::vector<float>& L, const std::vector<float>& R,
              int skipSamples) {
    Stats st;
    const int winLen = 5 * static_cast<int>(kSr);
    double sL = 0, sR = 0, sD = 0;
    long cnt = 0, winStart = skipSamples;
    double wL = 0, wR = 0, wD = 0;
    long wc = 0;
    for (int i = skipSamples; i < static_cast<int>(L.size()); ++i) {
        const double l = L[i], r = R[i];
        const double d = std::fabs(l - r);
        sL += l * l; sR += r * r; sD += d * d;
        if (d > st.maxDiff) st.maxDiff = d;
        if (l != r) ++st.diffCount;
        st.peakL = std::max(st.peakL, std::fabs(l));
        st.peakR = std::max(st.peakR, std::fabs(r));
        wL += l * l; wR += r * r; wD += d * d; ++wc;
        ++cnt;
        if (wc == winLen) {
            const double rl = std::sqrt(wL / wc), rr = std::sqrt(wR / wc);
            st.winBalance.push_back((rl - rr) / (rl + rr + 1e-30));
            st.winRmsDiff.push_back(std::sqrt(wD / wc));
            wL = wR = wD = 0; wc = 0;
        }
    }
    if (wc > 0) {
        const double rl = std::sqrt(wL / wc), rr = std::sqrt(wR / wc);
        st.winBalance.push_back((rl - rr) / (rl + rr + 1e-30));
        st.winRmsDiff.push_back(std::sqrt(wD / wc));
    }
    st.rmsL = cnt ? std::sqrt(sL / cnt) : 0;
    st.rmsR = cnt ? std::sqrt(sR / cnt) : 0;
    st.rmsDiff = cnt ? std::sqrt(sD / cnt) : 0;
    return st;
}

// drive a stereo engine over the whole signal in kBlock blocks
void run(MultichannelShifter& e, const std::vector<float>& inL,
         const std::vector<float>& inR, std::vector<float>& outL,
         std::vector<float>& outR) {
    outL.assign(inL.size(), 0.0f);
    outR.assign(inR.size(), 0.0f);
    for (int p = 0; p < static_cast<int>(inL.size()); p += kBlock) {
        const int n = std::min(kBlock, static_cast<int>(inL.size()) - p);
        const float* src[2] = {inL.data() + p, inR.data() + p};
        float* dst[2] = {outL.data() + p, outR.data() + p};
        e.process(src, dst, 2, n);
    }
}

// the wrapper's exact R44+R46 choir application (panActive: chordPan = 1.0;
// the R46 doubler micro-detune included -- the shipped law)
void applyRecipe(MultichannelShifter& e, const chord::ChordRecipe& r,
                 double globalRatio, double panSpread, double sr,
                 const Config& cfg, bool r46Detune = true) {
    static constexpr double kDet[4] = {4.0, -3.0, 5.0, -4.0};
    for (int v = 0; v < 16; ++v) {
        const double cents =
            (r46Detune && r.delayMs[v] > 0.0) ? kDet[v & 3] : 0.0;
        e.setVoiceRatio(v,
                        globalRatio * std::pow(2.0, (r.semi[v] + cents / 100.0) / 12.0));
    }
    for (int v = 0; v < 16; ++v) {
        if (panSpread > 0.0) {
            const dynamics::PanGains pg =
                dynamics::panGainsPos(r.pan[v], panSpread);
            e.setVoiceGainChannel(0, v, r.gain[v] * pg.gainL);
            e.setVoiceGainChannel(1, v, r.gain[v] * pg.gainR);
        } else {
            e.setVoiceGain(v, r.gain[v]);
        }
    }
    for (int v = 0; v < 16; ++v) {
        double d = cfg.base_delay + 32.0 * v + r.delayMs[v] * sr / 1000.0;
        if (!(d > 1.0)) d = 1.0;
        e.setVoiceBaseDelay(v, d);
    }
    e.setVoices(r.nActive);
}

double db(double x) { return 20.0 * std::log10(std::max(x, 1e-30)); }

}  // namespace

int main() {
    std::vector<float> in, inNoise;  // the dual-mono source + the 1-LSB variant
    makeInput(in, 42);
    inNoise = in;
    {
        Rng rng(777);
        for (auto& x : inNoise) {
            // 1 LSB of float32 at ~0.22 amplitude ~= 1.5e-8; use 2e-8 TPDF
            x = static_cast<float>(static_cast<double>(x) + 2e-8 * rng.tpdf());
        }
    }
    const int skip = static_cast<int>(2 * kSr);  // skip the cold start 2 s

    Config cfg;                 // the wrapper's defaultConfig() equivalent
    cfg.sample_rate = kSr;
    cfg.max_voices = 16;

    // =====================================================================
    // P1: engine dual-mono determinism
    // =====================================================================
    fprintf(stderr, "== P1: dual-mono determinism ==\n");
    {
        struct Leg { const char* name; double ratio; int voices; };
        const Leg legs[] = {
            {"unity_1v", 1.0, 1},
            {"shift_1v", 0.5, 1},
            {"shift_8v_spread", 0.5, 8},
            {"shift_16v_spread", 0.5, 16},
        };
        for (const Leg& lg : legs) {
            MultichannelShifter e;
            Config c = cfg;
            c.ratio = lg.ratio;
            c.spread = true;
            if (!e.prepare(c, 2)) { fprintf(stderr, "prepare fail\n"); return 1; }
            e.setRatio(lg.ratio);
            e.setVoices(lg.voices);
            std::vector<float> oL, oR;
            run(e, in, in, oL, oR);
            const Stats st = measure(oL, oR, skip);
            printf("P1 {\"leg\":\"%s\",\"diffCount\":%ld,\"maxDiff\":%.3e,"
                   "\"rmsDiff\":%.3e}\n",
                   lg.name, st.diffCount, st.maxDiff, st.rmsDiff);
            fprintf(stderr, "  %-18s diffCount=%ld maxDiff=%.3e\n",
                    lg.name, st.diffCount, st.maxDiff);
        }
    }

    // =====================================================================
    // P2: the divergence amplifier (near-dual-mono, SHIFTED voice)
    // =====================================================================
    fprintf(stderr, "== P2: divergence amplifier (R = L + 2e-8 TPDF) ==\n");
    {
        // (a) the perturbed right channel
        {
            MultichannelShifter e;
            Config c = cfg; c.ratio = 0.5; c.spread = true;
            e.prepare(c, 2);
            e.setRatio(0.5);
            e.setVoices(1);
            std::vector<float> oL, oR;
            run(e, in, inNoise, oL, oR);
            const Stats st = measure(oL, oR, skip);
            printf("P2 {\"leg\":\"perturbed_R\",\"rmsDiff\":%.6e,\"maxDiff\":"
                   "%.6e,\"windows\":[", st.rmsDiff, st.maxDiff);
            for (size_t i = 0; i < st.winRmsDiff.size(); ++i)
                printf("%s%.4e", i ? "," : "", st.winRmsDiff[i]);
            printf("]}\n");
            fprintf(stderr, "  perturbed_R rmsDiff=%.3e maxDiff=%.3e\n",
                    st.rmsDiff, st.maxDiff);
        }
        // (b) the linear reference: the SAME noise on BOTH channels
        {
            MultichannelShifter e;
            Config c = cfg; c.ratio = 0.5; c.spread = true;
            e.prepare(c, 2);
            e.setRatio(0.5);
            e.setVoices(1);
            std::vector<float> oL, oR;
            run(e, inNoise, inNoise, oL, oR);
            const Stats st = measure(oL, oR, skip);
            printf("P2 {\"leg\":\"both_perturbed\",\"rmsDiff\":%.6e,"
                   "\"maxDiff\":%.6e}\n", st.rmsDiff, st.maxDiff);
            fprintf(stderr, "  both_perturbed rmsDiff=%.3e maxDiff=%.3e\n",
                    st.rmsDiff, st.maxDiff);
        }
        // (c) 8 voices, perturbed right (the multi-voice spread of the same)
        {
            MultichannelShifter e;
            Config c = cfg; c.ratio = 0.5; c.spread = true;
            e.prepare(c, 2);
            e.setRatio(0.5);
            e.setVoices(8);
            std::vector<float> oL, oR;
            run(e, in, inNoise, oL, oR);
            const Stats st = measure(oL, oR, skip);
            printf("P2 {\"leg\":\"perturbed_R_8v\",\"rmsDiff\":%.6e,"
                   "\"maxDiff\":%.6e}\n", st.rmsDiff, st.maxDiff);
            fprintf(stderr, "  perturbed_R_8v rmsDiff=%.3e maxDiff=%.3e\n",
                    st.rmsDiff, st.maxDiff);
        }
    }

    // =====================================================================
    // P3: the choir recipe end-to-end (Powerchord, pan 1.0)
    // =====================================================================
    fprintf(stderr, "== P3: Powerchord choir (pan 1.0) ==\n");
    {
        const chord::ChordRecipe r = chord::chordRecipe(1, 0);
        MultichannelShifter e;
        e.prepare(cfg, 2);
        applyRecipe(e, r, 1.0, 1.0, kSr, cfg);
        std::vector<float> oL, oR;
        run(e, in, in, oL, oR);
        const Stats st = measure(oL, oR, skip);
        double balSpread = 0;
        for (double b : st.winBalance) balSpread += std::fabs(b);
        balSpread /= st.winBalance.size();
        printf("P3 {\"nActive\":%d,\"rmsL\":%.6f,\"rmsR\":%.6f,\"rmsDiff\":"
               "%.6f,\"maxDiff\":%.6f,\"winBalanceSpread\":%.4f}\n",
               r.nActive, st.rmsL, st.rmsR, st.rmsDiff, st.maxDiff,
               balSpread);
        fprintf(stderr, "  nActive=%d rmsL=%.4f rmsR=%.4f rms(L-R)=%.4f "
                "winBalanceSpread=%.4f\n",
                r.nActive, st.rmsL, st.rmsR, st.rmsDiff, balSpread);
    }

    // =====================================================================
    // P4: the drift tick (Sunday Choir: mode 4, pan 0.65, drift 0.18)
    // =====================================================================
    fprintf(stderr, "== P4: drift tick (drift 0.18) ==\n");
    {
        const chord::ChordRecipe r = chord::chordRecipe(4, 0);
        MultichannelShifter e;
        e.prepare(cfg, 2);
        applyRecipe(e, r, 1.0, 0.65, kSr, cfg);
        std::vector<float> oL(kN, 0.0f), oR(kN, 0.0f);
        const double drift = 0.18;
        const uint32_t seed = 0;
        uint64_t samplePos = 0;
        for (int p = 0; p < kN; p += kBlock) {
            const int n = std::min(kBlock, kN - p);
            const double tSec = static_cast<double>(samplePos) / kSr;
            for (int v = 0; v < 16; ++v)
                e.setVoiceRatio(
                    v, std::pow(2.0,
                                (r.semi[v] +
                                 dynamics::driftCents(v, seed, drift, tSec) /
                                     100.0) /
                                    12.0));
            const float* src[2] = {in.data() + p, in.data() + p};
            float* dst[2] = {oL.data() + p, oR.data() + p};
            e.process(src, dst, 2, n);
            samplePos += n;
        }
        const Stats st = measure(oL, oR, skip);
        double balSpread = 0;
        for (double b : st.winBalance) balSpread += std::fabs(b);
        balSpread /= st.winBalance.size();
        printf("P4 {\"drift\":%.2f,\"rmsL\":%.6f,\"rmsR\":%.6f,\"rmsDiff\":"
               "%.6f,\"winBalanceSpread\":%.4f,\"windows\":[",
               drift, st.rmsL, st.rmsR, st.rmsDiff, balSpread);
        for (size_t i = 0; i < st.winBalance.size(); ++i)
            printf("%s%.4f", i ? "," : "", st.winBalance[i]);
        printf("]}\n");
        fprintf(stderr, "  rmsL=%.4f rmsR=%.4f winBalanceSpread=%.4f\n",
                st.rmsL, st.rmsR, balSpread);
    }

    // =====================================================================
    // P5: the loudness law (manual spread chord vs same-pitch stack)
    // =====================================================================
    fprintf(stderr, "== P5: the loudness law ==\n");
    {
        const int Ns[] = {1, 2, 4, 8, 16};
        for (int spreadOn = 1; spreadOn >= 0; --spreadOn) {
            for (int n : Ns) {
                MultichannelShifter e;
                Config c = cfg;
                c.ratio = 0.5;
                c.spread = spreadOn != 0;
                e.prepare(c, 2);
                e.setRatio(0.5);
                e.setVoices(n);
                std::vector<float> oL, oR;
                run(e, in, in, oL, oR);
                const Stats st = measure(oL, oR, skip);
                printf("P5 {\"spread\":%d,\"voices\":%d,\"rms\":%.6f,"
                       "\"peak\":%.6f}\n",
                       spreadOn, n, st.rmsL, st.peakL);
                fprintf(stderr, "  spread=%d N=%2d rms=%.5f (%.2f dB) "
                        "peak=%.4f\n",
                        spreadOn, n, st.rmsL, db(st.rmsL), st.peakL);
            }
        }
    }

    // =====================================================================
    // P6: the same-pitch section (Powerchord middle: 0/30/16 ms)
    // =====================================================================
    fprintf(stderr, "== P6: the same-pitch section ==\n");
    {
        // solo reference: 1 shifted voice, gain 1, center
        double soloRms = 0;
        {
            MultichannelShifter e;
            Config c = cfg; c.ratio = 0.5; c.spread = false;
            e.prepare(c, 2);
            e.setRatio(0.5);
            e.setVoices(1);
            std::vector<float> oL, oR;
            run(e, in, in, oL, oR);
            const Stats st = measure(oL, oR, skip);
            soloRms = st.rmsL;
        }
        // the section: 3 voices, same ratio, delays 0/30/16 ms,
        // the pan positions 0 / -0.70 / +0.70, gains 1/0.62/0.58;
        // two legs: the R44 exact-pitch comb vs the R46 ensemble detune
        for (int leg = 0; leg < 2; ++leg) {
        {
            MultichannelShifter e;
            Config c = cfg; c.ratio = 0.5; c.spread = false;
            e.prepare(c, 2);
            e.setRatio(0.5);
            const double gains[3] = {1.0, 0.62, 0.58};
            const double pans[3] = {0.0, -0.70, 0.70};
            const double ms[3] = {0.0, 30.0, 16.0};
            const double cents[3] = {0.0, leg == 0 ? 0.0 : 4.0,
                                     leg == 0 ? 0.0 : -3.0};
            for (int v = 0; v < 3; ++v) {
                e.setVoiceRatio(v, 0.5 * std::pow(2.0, cents[v] / 1200.0));
                const dynamics::PanGains pg =
                    dynamics::panGainsPos(pans[v], 1.0);
                e.setVoiceGainChannel(0, v, gains[v] * pg.gainL);
                e.setVoiceGainChannel(1, v, gains[v] * pg.gainR);
                e.setVoiceBaseDelay(v, cfg.base_delay + 32.0 * v +
                                              ms[v] * kSr / 1000.0);
            }
            for (int v = 3; v < 16; ++v) e.setVoiceGain(v, 0.0);
            e.setVoices(3);
            std::vector<float> oL, oR;
            run(e, in, in, oL, oR);
            const Stats st = measure(oL, oR, skip);
            printf("P6 {\"leg\":\"%s\",\"soloRms\":%.6f,\"secRmsL\":%.6f,\"secRmsR\":%.6f,"
                   "\"secRmsDiff\":%.6f,\"ratioL\":%.4f,\"ratioR\":%.4f,"
                   "\"ratioTotal\":%.4f}\n",
                   leg == 0 ? "r44_exact" : "r46_detuned",
                   soloRms, st.rmsL, st.rmsR, st.rmsDiff,
                   st.rmsL / soloRms, st.rmsR / soloRms,
                   std::sqrt((st.rmsL * st.rmsL + st.rmsR * st.rmsR) /
                             (2.0 * soloRms * soloRms)));
            fprintf(stderr, "  %-12s solo=%.5f  section L=%.5f R=%.5f  "
                    "L/solo=%.3f R/solo=%.3f\n",
                    leg == 0 ? "r44_exact" : "r46_detuned", soloRms, st.rmsL,
                    st.rmsR, st.rmsL / soloRms, st.rmsR / soloRms);
        }
        }
    }

    // =====================================================================
    // P7: the full choir presets (total wet loudness vs the 1-voice ref)
    // =====================================================================
    fprintf(stderr, "== P7: the choir presets ==\n");
    {
        double refRms = 0;
        {
            MultichannelShifter e;
            Config c = cfg; c.ratio = 1.0; c.spread = true;
            e.prepare(c, 2);
            e.setRatio(1.0);
            e.setVoices(1);
            std::vector<float> oL, oR;
            run(e, in, in, oL, oR);
            const Stats st = measure(oL, oR, skip);
            refRms = std::sqrt(0.5 * (st.rmsL * st.rmsL + st.rmsR * st.rmsR));
        }
        const int modes[] = {1, 2, 3, 4, 5, 6, 7, 8, 12, 9, 10, 11, 13};
        for (int leg = 0; leg < 2; ++leg) {
        for (int mode : modes) {
            const chord::ChordRecipe r = chord::chordRecipe(mode, 0);
            MultichannelShifter e;
            e.prepare(cfg, 2);
            applyRecipe(e, r, 1.0, 1.0, kSr, cfg, leg == 1);
            std::vector<float> oL, oR;
            run(e, in, in, oL, oR);
            const Stats st = measure(oL, oR, skip);
            const double tot = std::sqrt(0.5 * (st.rmsL * st.rmsL +
                                                st.rmsR * st.rmsR));
            printf("P7 {\"leg\":\"%s\",\"mode\":%d,\"name\":\"%s\",\"nActive\":%d,"
                   "\"rms\":%.6f,\"ref\":%.6f,\"ratio\":%.4f,"
                   "\"ratio_db\":%.2f}\n",
                   leg == 0 ? "r44_exact" : "r46_detuned", mode,
                   chord::chordModeName(mode), r.nActive, tot, refRms,
                   tot / refRms, db(tot / refRms));
            fprintf(stderr, "  %s %-18s n=%2d rms=%.5f  vs solo %.2f dB\n",
                    leg == 0 ? "R44" : "R46", chord::chordModeName(mode),
                    r.nActive, tot, db(tot / refRms));
        }
        }
    }

    fprintf(stderr, "== probe done ==\n");
    return 0;
}
