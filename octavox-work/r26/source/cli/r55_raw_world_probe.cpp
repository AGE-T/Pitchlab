// R55 local diagnostic 2 (NOT part of the delivery): drive the RAW WORLD
// engine realtime-style (ctx.realtime=true, like the kernel's pool law) and
// print consumed/produced — isolates the engine/WorldPool layer from the
// kernel.
#include "engines/world_engine.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using namespace pitchlab;

int main() {
    auto eng = makeWorldEngine();
    EngineConfiguration cfg;
    cfg.parameters.emplace_back("f0_method", std::string("dio"));
    cfg.parameters.emplace_back("formant_ratio", 1.0);
    cfg.parameters.emplace_back("f0_floor_hz", 71.0);
    cfg.parameters.emplace_back("f0_ceil_hz", 800.0);
    cfg.seed = 1234;
    eng->configure(cfg);

    const int64_t fs = 48000;
    const int64_t L = worldLatencyFrames((double)fs, false);
    const int64_t nIn = 96000 + L;  // the kernel's job input span shape
    const int64_t wetSpan = 96000;
    std::vector<double> curve((size_t)nIn, 1.0);
    for (size_t i = 0; i < 2048 && i < curve.size(); ++i) curve[i] = 4.0;  // the shaped prefill
    PitchCurveView cv{curve.data(), (FrameCount)curve.size()};

    ProcessContext ctx;
    ctx.sampleRate = (double)fs;
    ctx.channels = 1;
    ctx.maxBlockFrames = 512;
    ctx.totalInputFrames = (FrameCount)nIn;
    ctx.curve = &cv;
    ctx.realtime = true;  // the kernel's pool law
    eng->prepare(ctx);
    std::printf("prepared L=%lld poolLive=%d poolSize=%d\n",
                (long long)L, testing::worldPoolLiveThreads(), testing::worldPoolSize());

    std::vector<double> in((size_t)(4096 + 512), 0.0);
    for (size_t k = 0; k < in.size(); ++k)
        in[k] = 0.4 * std::sin(6.283185307179586 * 220.0 * (double)k / (double)fs);
    std::vector<double> out((size_t)4096, 0.0);
    int64_t consumed = 0, produced = 0;
    int iter = 0;
    while (consumed < nIn && produced < wetSpan) {
        const int64_t chunk = std::min<int64_t>(512, nIn - consumed);
        const double* inCh[1] = {in.data() + (iter % 8) * 512};
        double* outCh[1] = {out.data()};
        AudioBlockView iv{inCh, 1, (int)chunk};
        AudioBlockOut ov{outCh, 1, (int)out.size()};
        ProcessReport rep = eng->process(iv, (int)chunk, ov, (int)out.size(), cv, (FrameCount)consumed);
        consumed += rep.inputFramesConsumed;
        produced += rep.outputFramesProduced;
        if ((++iter % 64) == 0) {
            std::printf("iter=%d consumed=%lld produced=%lld starved=%d\n",
                        iter, (long long)consumed, (long long)produced, (int)rep.starved);
            std::fflush(stdout);
        }
        if (rep.inputFramesConsumed == 0) {
            // nothing consumable: give the WorldPool time, then retry
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    std::printf("DONE consumed=%lld produced=%lld\n", (long long)consumed, (long long)produced);
    return produced >= wetSpan ? 0 : 3;
}
