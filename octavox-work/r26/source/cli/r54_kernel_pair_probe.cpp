// r54_kernel_pair_probe.cpp — R54 investigation: the kernel-level pair
// determinism for the timepitch psync splice under 2 pool threads — drives
// the BankHost directly (1 and 16 instances), renders pairs, and dumps the
// per-instance per-window wet hashes to localise the divergence.
#include "voice_bank_host.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using octavox::bank::IVoiceBank;
using octavox::bank::VoiceSurface;

namespace {
struct NoiseLcg {
    uint64_t s;
    explicit NoiseLcg(uint64_t seed) : s(seed ? seed : 1) {}
    double next01() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint64_t r = (s >> 11) & ((1ULL << 53) - 1ULL);
        return static_cast<double>(r) / 9007199254740992.0;
    }
};
}  // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const int instances = argc > 1 ? std::atoi(argv[1]) : 16;
    const int blocks = argc > 2 ? std::atoi(argv[2]) : 260;
    const int N = 1024;
    const double fs = 48000.0;

    auto render = [&](std::vector<float>& out) {
        auto bank = octavox::bank::makeBank("native.timepitch");
        octavox::bank::BankConfig cfg;
        cfg.engineId = "native.timepitch";
        cfg.timepitchMode = 2;
        cfg.timepitchWindowFrames = 2048;
        cfg.envelopeSemitones = 48.0;
        cfg.instances = instances;
        bank->setRealtimeLane(false);
        bank->requestActivate(fs, N, cfg);
        std::vector<float> in(static_cast<std::size_t>(N));
        NoiseLcg rng(0x525032ULL);
        for (int i = 0; i < N; ++i) {
            const double t = i / fs;
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.283185307179586 * 220.0 * t) +
                        0.08 * std::sin(6.283185307179586 * 330.0 * t) +
                        (2.0 * rng.next01() - 1.0) * 0.02);
        }
        std::vector<float> outL(static_cast<std::size_t>(N)),
            outR(static_cast<std::size_t>(N));
        for (int b = 0; b < 500 && !bank->activationDone(); ++b) {
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            bank->process(in.data(), outL.data(), outR.data(), N);
        }
        if (!bank->activationDone()) { std::printf("activation FAILED\n"); return; }
        bank->setVoices(instances);
        for (int v = 0; v < instances; ++v) {
            VoiceSurface s;
            s.active = true;
            s.ratio = 1.0 + 0.0125 * v;
            s.gainL = s.gainR = 0.5;
            s.delaySamples = 256.0 + 32.0 * (v % 8);
            bank->applyVoice(v, s);
        }
        out.assign(static_cast<std::size_t>(N * blocks), 0.0f);
        for (int b = 0; b < blocks; ++b) {
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            bank->process(in.data(), outL.data(), outR.data(), N);
            std::memcpy(out.data() + static_cast<std::size_t>(b * N),
                        outL.data(), sizeof(float) * static_cast<std::size_t>(N));
        }
        const auto& t = bank->telemetry();
        std::printf("  telemetry: wet=%llu dry=%llu jobs=%llu recycled=%llu "
                    "waits=%llu clamps=%llu exc=%llu\n",
                    (unsigned long long)t.wetVoiceFrames,
                    (unsigned long long)t.dryFallbackVoiceFrames,
                    (unsigned long long)t.jobsCompleted,
                    (unsigned long long)t.jobsRecycled,
                    (unsigned long long)t.offlineWaits,
                    (unsigned long long)t.clampEvents,
                    (unsigned long long)t.engineExceptions);
    };

    std::vector<float> a, b;
    std::printf("render A (instances=%d):\n", instances);
    render(a);
    std::printf("render B:\n");
    render(b);
    if (a.size() != b.size()) {
        std::printf("SIZE MISMATCH %zu vs %zu\n", a.size(), b.size());
        return 1;
    }
    long first = -1, count = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) {
            if (first < 0) first = static_cast<long>(i);
            ++count;
        }
    }
    std::printf("pair diffs: %ld of %zu  first at %ld (block %ld, sample %ld)\n",
                count, a.size(), first,
                first >= 0 ? first / N : -1L, first >= 0 ? first % N : -1L);
    return 0;
}
