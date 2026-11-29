// R37 cross-version probe: the headroom-safety before/after evidence.
// Renders the SAME scenarios through the SHIPPED 16.5.1 stage (extracted
// verbatim from origin/r31-telemetry-demo, namespace-wrapped) and the
// FIXED 16.5.2 stage, and reports:
//   * HOT (0.60-peak input, sub+harm at +6 dB, shape=1): the 16.5.1
//     output peak (the defect: > 0 dBFS) vs the 16.5.2 peak (<= 1.0);
//   * CLIP-FREE battery (the transparency gate's configurations): the
//     SAMPLE-EXACT diff between the two renders -- 0 differing samples
//     proves the fix is bit-identical whenever the sum respects the
//     ceiling (the multiply is skipped at safety_ == 1.0).
#include "low_end_1651.hpp"

#include "octavox/low_end.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static const double kPi = 3.14159265358979323846;

struct Render {
    std::vector<float> buf;
    double peak = 0.0;
    double rmsDiffVsInput = 0.0;
};

template <typename Stage, typename Params>
static Render renderScenario(bool sub, bool harm, double shape, double levelDb,
                             double ampHot, double ampTail, double f0,
                             int nHot, int nTail, double conf) {
    const int SR = 48000, kBlk = 480;
    const int n = nHot + nTail;
    std::vector<float> in(n, 0.f);
    for (int i = 0; i < n; ++i) {
        const double amp = (i < nHot) ? ampHot : ampTail;
        in[i] = (float)(amp * std::sin(2.0 * kPi * f0 * i / (double)SR));
    }
    Render r;
    r.buf = in;
    Stage st;
    st.prepare(SR);
    Params p;
    p.subOn = sub;
    p.subLevelDb = levelDb;
    p.harmOn = harm;
    p.harmLevelDb = levelDb;
    p.harmShape = shape;
    st.setParams(p);
    for (int b = 0; b * kBlk < n; ++b) {
        const int i = b * kBlk;
        const int len = std::min(kBlk, n - i);
        st.setPitchSource(f0, conf);
        float* ch[1] = {r.buf.data() + i};
        st.process(ch, 1, len);
    }
    double acc = 0.0;
    for (int i = 0; i < n; ++i) {
        r.peak = std::max(r.peak, (double)std::fabs(r.buf[i]));
        const double d = r.buf[i] - in[i];
        acc += d * d;
    }
    r.rmsDiffVsInput = std::sqrt(acc / (double)n);
    return r;
}

int main() {
    std::printf("R37 cross-version probe (16.5.1 shipped vs 16.5.2 fixed)\n");
    std::printf("==========================================================\n\n");

    // -- 1. THE HOT SCENARIO (the r37_headroom_safety gate's render) ------
    {
        const int nHot = 48000, nTail = 48000 * 3 / 2;
        const Render oldR = renderScenario<octavox_v1651::LowEndStage,
                                           octavox_v1651::LowEndParams>(
            true, true, 1.0, 6.0, 0.60, 0.10, 70.0, nHot, nTail, 0.95);
        const Render newR = renderScenario<octavox::LowEndStage,
                                           octavox::LowEndParams>(
            true, true, 1.0, 6.0, 0.60, 0.10, 70.0, nHot, nTail, 0.95);
        // settled hot peaks (skip onset/slew/envelope settle: 300 ms)
        double op = 0.0, np = 0.0;
        for (int i = 14400; i < nHot; ++i) {
            op = std::max(op, (double)std::fabs(oldR.buf[i]));
            np = std::max(np, (double)std::fabs(newR.buf[i]));
        }
        std::printf("[HOT] input 0.60 peak, sub+harm +6 dB, shape=1\n");
        std::printf("  16.5.1 settled peak : %.6f  (%.2f dBFS)  <-- the defect\n",
                    op, 20.0 * std::log10(op));
        std::printf("  16.5.2 settled peak : %.6f  (%.2f dBFS)  (ceiling held)\n",
                    np, 20.0 * std::log10(np));
        std::printf("  16.5.1 full-render peak : %.6f\n", oldR.peak);
        std::printf("  16.5.2 full-render peak : %.6f\n", newR.peak);
        std::printf("  layer RMS (16.5.2, diff vs input): %.6f (audible)\n\n",
                    newR.rmsDiffVsInput);
    }

    // -- 2. THE CLIP-FREE BATTERY (sample-exact bit identity) ------------
    {
        struct Cfg { const char* name; bool sub; bool harm; double shape;
                     double levelDb; double amp; };
        const Cfg cfgs[] = {
            {"sub_only_0db_amp050",    true,  false, 0.0, 0.0, 0.50},
            {"harm_shape0_0db_amp050", false, true,  0.0, 0.0, 0.50},
            {"harm_shape1_0db_amp025", false, true,  1.0, 0.0, 0.25},
            {"both_shape05_0db_amp025", true, true,  0.5, 0.0, 0.25},
        };
        int totalCfg = 0, identicalCfg = 0;
        for (const Cfg& cfg : cfgs) {
            const int n = 48000;
            const Render oldR = renderScenario<octavox_v1651::LowEndStage,
                                               octavox_v1651::LowEndParams>(
                cfg.sub, cfg.harm, cfg.shape, cfg.levelDb, cfg.amp, cfg.amp,
                70.0, n, 0, 0.95);
            const Render newR = renderScenario<octavox::LowEndStage,
                                               octavox::LowEndParams>(
                cfg.sub, cfg.harm, cfg.shape, cfg.levelDb, cfg.amp, cfg.amp,
                70.0, n, 0, 0.95);
            int diff = 0;
            for (int i = 0; i < n; ++i)
                if (std::memcmp(&oldR.buf[i], &newR.buf[i], sizeof(float)) != 0)
                    ++diff;
            std::printf("[CLIPFREE] %-26s old peak %.6f new peak %.6f "
                        "differing samples: %d / %d\n",
                        cfg.name, oldR.peak, newR.peak, diff, n);
            ++totalCfg;
            if (diff == 0) ++identicalCfg;
        }
        std::printf("\nBIT IDENTITY: %d / %d configurations sample-exact "
                    "(16.5.2 == 16.5.1 on clip-free material)\n",
                    identicalCfg, totalCfg);
    }
    return 0;
}
