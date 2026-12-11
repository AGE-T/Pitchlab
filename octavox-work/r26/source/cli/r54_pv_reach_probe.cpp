// r54_pv_reach_probe.cpp — R54 investigation: the pv engines' PRODUCTION
// REACH (consumed -> produced curve at 512-chunk streaming), the quantity
// the emission-read margin depends on. Temporary investigation tool.
#include "exteng.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <cstdlib>

using namespace pitchlab;

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const double fs = 48000.0;
    const int N = 2048, H = 512;
    const char* ids[] = {"native.pv.classic", "native.pv.phaselocked"};
    for (const char* id : ids) {
        auto eng = octavox::exteng::makeEngine(id);
        if (!eng) { std::printf("%s: no factory\n", id); continue; }
        EngineConfiguration ecfg;
        ecfg.parameters.emplace_back("window", std::string("hann"));
        ecfg.parameters.emplace_back("fft_size", static_cast<int64_t>(N));
        ecfg.parameters.emplace_back("hop", static_cast<int64_t>(H));
        if (std::strcmp(id, "native.pv.phaselocked") == 0)
            ecfg.parameters.emplace_back("locking_mode", std::string("identity"));
        ProcessContext ctx;
        ctx.sampleRate = fs;
        ctx.channels = 1;
        ctx.maxBlockFrames = 2 * N + H + 512;  // the R53 declared-block law
        ctx.totalInputFrames = 96000;  // a 2 s job span
        std::vector<double> curve(96000, 1.0);
        PitchCurveView cview{curve.data(), 96000, fs};
        ctx.curve = &cview;
        eng->configure(ecfg);
        eng->prepare(ctx);
        const PitchEngine::Latency lat = eng->latency();
        std::printf("%s: latencyIn=%d latencyOut=%d\n", id,
                    (int)lat.inputLatencyFrames, (int)lat.outputLatencyFrames);
        std::vector<double> inBuf(96000);
        for (std::size_t k = 0; k < inBuf.size(); ++k)
            inBuf[k] = 0.4 * std::sin(2.0 * M_PI * 220.0 * k / fs);
        std::vector<double> out(2048);
        FrameCount consumed = 0, produced = 0;
        std::printf("  per-512-chunk: consumed -> produced (reach = consumed - produced)\n");
        int calls = 0;
        while (consumed < 96000) {
            const int chunk = (int)std::min<FrameCount>(512, 96000 - consumed);
            const double* inCh[1] = {inBuf.data() + consumed};
            double* outCh[1] = {out.data()};
            AudioBlockView inView{inCh, 1, chunk};
            AudioBlockOut outView{outCh, 1, 2048};
            ProcessReport rep = eng->process(inView, chunk, outView, 2048,
                                             cview, consumed);
            consumed += rep.inputFramesConsumed;
            produced += rep.outputFramesProduced;
            if (calls < 24 || rep.outputFramesProduced != chunk)
                std::printf("    call %2d: in=%3d out=%4d  (cum in=%5lld out=%5lld, reach=%5lld)\n",
                            calls, chunk, rep.outputFramesProduced,
                            (long long)consumed, (long long)produced,
                            (long long)(consumed - produced));
            if (rep.inputFramesConsumed == 0) break;
            ++calls;
        }
        double* outCh[1] = {out.data()};
        AudioBlockOut outView{outCh, 1, 2048};
        ProcessReport rep = eng->finish(outView, 2048);
        std::printf("    finish: out=%d (total %lld; span 96000)\n",
                    rep.outputFramesProduced,
                    (long long)(produced + rep.outputFramesProduced));
        std::printf("\n");
    }
    return 0;
}
