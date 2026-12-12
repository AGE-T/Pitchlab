// R55 local diagnostic (NOT part of the delivery): drive the WORLD bank
// offline like the capacity tool's warm loop, printing progress — locates
// the stall layer (activation / job production / wet emission).
#include "voice_bank_host.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using octavox::bank::IVoiceBank;

int main() {
    std::printf("probe: makeBank(native.world)\n");
    auto bank = octavox::bank::makeBank("native.world");
    if (!bank) { std::printf("makeBank FAILED\n"); return 1; }
    octavox::bank::BankConfig cfg;
    cfg.engineId = "native.world";
    cfg.instances = 1;
    cfg.worldF0Method = 0;
    bank->setRealtimeLane(true);
    bank->requestActivate(48000.0, 512, cfg);
    for (int i = 0; i < 3000 && !bank->activationDone(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    std::printf("activationDone=%d lat=%lld\n", (int)bank->activationDone(),
                (long long)bank->latencySamples());
    if (!bank->activationDone()) return 2;

    const int maxN = 48000 * 8;
    std::vector<float> in(maxN);
    for (int k = 0; k < maxN; ++k) {
        const double t = (double)k / 48000.0;
        in[k] = (float)(0.4 * std::sin(6.283185307179586 * 220.0 * t));
    }
    std::vector<float> oL(512), oR(512);
    bank->setVoices(1);
    octavox::bank::VoiceSurface s;
    s.active = true; s.ratio = 1.0; s.gainL = 0.5; s.gainR = 0.5; s.delaySamples = 256.0;
    bank->applyVoice(0, s);
    bank->setEmissionLatency(std::max<int64_t>(2304, bank->latencySamples()));
    bank->setRealtimeLane(false);  // offline like the warm

    int64_t pos = 0;
    const int64_t total = 48000 * 4;
    int iter = 0;
    while (pos < total) {
        const int n = 512;
        const float* src = in.data() + (pos % (maxN - 512));
        std::memset(oL.data(), 0, sizeof(float) * n);
        std::memset(oR.data(), 0, sizeof(float) * n);
        bank->process(src, oL.data(), oR.data(), n);
        pos += n;
        if ((++iter % 40) == 0) {
            const auto& t = bank->telemetry();
            std::printf("pos=%lld wet=%llu dry=%llu jobs=%u late=%llu starved=%llu failed=%d warm=%d\n",
                        (long long)pos,
                        (unsigned long long)t.wetVoiceFrames,
                        (unsigned long long)t.dryFallbackVoiceFrames,
                        (unsigned)t.jobsCompleted,
                        (unsigned long long)t.jobsLate,
                        (unsigned long long)t.starvedVoiceFrames,
                        (int)t.failed, (int)bank->warm());
            std::fflush(stdout);
        }
    }
    std::printf("done warm=%d\n", (int)bank->warm());
    return 0;
}
