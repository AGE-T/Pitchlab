// r54_timepitch_split_probe.cpp — R54 investigation: the timepitch psync
// engine's ANY-BLOCK-SPLIT determinism (the contract's T-E6/T-E7 law) — the
// same input + curve through different feed chunk patterns must produce
// BIT-IDENTICAL output. If it does, the nondeterminism is kernel-level;
// if not, the engine's tracker/MC90 decode is chunk-dependent.
#include "exteng.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace pitchlab;

static uint64_t fnv(const std::vector<double>& v) {
    uint64_t h = 1469598103934665603ULL;
    for (double x : v) {
        uint64_t b = 0;
        std::memcpy(&b, &x, 8);
        h = (h ^ b) * 1099511628211ULL;
    }
    return h;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const double fs = 48000.0;
    const int64_t span = 48288;  // the kernel's psync job input span
    // Render: drive the engine over a LONG stream (multiple windows' worth,
    // 200k frames) with different chunk patterns; compare full outputs.
    const int64_t total = 200000;
    auto render = [&](int chunkA, int chunkB, std::vector<double>& out) {
        auto eng = octavox::exteng::makeEngine("native.timepitch");
        EngineConfiguration ecfg;
        ecfg.parameters.emplace_back("mode", std::string("pitch_synced"));
        ecfg.parameters.emplace_back("window_frames", static_cast<int64_t>(2048));
        ecfg.parameters.emplace_back("overlap", static_cast<int64_t>(2));
        ecfg.parameters.emplace_back("window_shape", std::string("hann"));
        ecfg.parameters.emplace_back("tolerance_frames", static_cast<int64_t>(768));
        ecfg.parameters.emplace_back("formant_ratio", 1.0);
        ecfg.parameters.emplace_back("puv_hz", 200.0);
        ecfg.parameters.emplace_back("voicing_gate", 0.0);
        ProcessContext ctx;
        ctx.sampleRate = fs;
        ctx.channels = 1;
        ctx.maxBlockFrames = 4096;  // the kernel's declared block for timepitch
        ctx.totalInputFrames = total;
        std::vector<double> curve(static_cast<std::size_t>(total), 1.0125);
        PitchCurveView cview{curve.data(), static_cast<FrameCount>(total), fs};
        ctx.curve = &cview;
        eng->configure(ecfg);
        eng->prepare(ctx);
        std::vector<double> in(static_cast<std::size_t>(total));
        for (int64_t k = 0; k < total; ++k)
            in[static_cast<std::size_t>(k)] =
                0.4 * std::sin(2.0 * M_PI * 220.0 * k / fs) +
                0.15 * std::sin(2.0 * M_PI * 330.0 * k / fs);
        out.assign(static_cast<std::size_t>(total) + 8192, 0.0);
        int64_t consumed = 0, produced = 0;
        bool toggle = false;
        while (consumed < total) {
            const int chunk = static_cast<int>(std::min<int64_t>(
                toggle ? chunkA : chunkB, total - consumed));
            toggle = !toggle;
            if (chunk <= 0) break;
            const double* inCh[1] = {in.data() + consumed};
            double* outCh[1] = {out.data() + produced};
            AudioBlockView inView{inCh, 1, chunk};
            AudioBlockOut outView{outCh, 1,
                                  static_cast<FrameCount>(out.size() - produced)};
            ProcessReport rep = eng->process(inView, chunk, outView,
                                             static_cast<int>(out.size() - produced),
                                             cview, consumed);
            consumed += rep.inputFramesConsumed;
            produced += rep.outputFramesProduced;
            if (rep.inputFramesConsumed == 0) {
                std::printf("  engine stalled at consumed=%lld\n",
                            (long long)consumed);
                break;
            }
        }
        // the finish tail
        double* outCh[1] = {out.data() + produced};
        AudioBlockOut outView{outCh, 1,
                              static_cast<FrameCount>(out.size() - produced)};
        ProcessReport rep = eng->finish(outView,
                                        static_cast<int>(out.size() - produced));
        produced += rep.outputFramesProduced;
        out.resize(static_cast<std::size_t>(produced));
        return produced;
    };
    std::vector<double> a, b, c;
    const int64_t pa = render(512, 512, a);
    const int64_t pb = render(1024, 1024, b);
    const int64_t pc = render(512, 1500, c);  // the mixed pattern
    std::printf("produced: 512x2=%lld 1024=%lld mixed=%lld\n",
                (long long)pa, (long long)pb, (long long)pc);
    std::printf("hash 512:  %016llx\n", (unsigned long long)fnv(a));
    std::printf("hash 1024: %016llx\n", (unsigned long long)fnv(b));
    std::printf("hash mixed: %016llx\n", (unsigned long long)fnv(c));
    if (pa == pb && pa == pc) {
        long d1 = 0, d2 = 0;
        for (int64_t i = 0; i < pa; ++i) {
            if (a[static_cast<std::size_t>(i)] != b[static_cast<std::size_t>(i)]) ++d1;
            if (a[static_cast<std::size_t>(i)] != c[static_cast<std::size_t>(i)]) ++d2;
        }
        std::printf("diffs 512-vs-1024: %ld   512-vs-mixed: %ld\n", d1, d2);
    }
    return 0;
}
