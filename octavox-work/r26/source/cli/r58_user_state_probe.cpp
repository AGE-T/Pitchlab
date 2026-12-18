// ---------------------------------------------------------------------------
// PITCHLAB R58 -- THE USER-STATE PROBE (the owner's stutter report)
// ============================================================================
// WHAT THIS TOOL MEASURES: the owner's reported configuration, verbatim --
// "master ON, one engine bank enabled (PV Classic), VOICES=1" -- against the
// VoiceBankHost kernel on THIS machine, realtime-lane, wall-clock paced:
//
//   * instances = 16 (the wrapper's bankConfigFor law: kMaxBankVoices for
//     every non-WORLD engine, regardless of the VOICES parameter);
//   * activeVoices = the VOICES parameter (1/4/8/16 -- the setVoices law
//     the wrapper drives through banksPushSurfaces);
//   * the drive: paced realtime at 512-frame blocks, 48 k, then the honest
//     split: the wet/dry voice-frame fraction, the R55 starvation
//     telemetry, the RECYCLE CHURN (jobsRecycled -- the inactive
//     instances' "seamless re-activation" slot rebuilds: buildJob = an
//     engine configure+prepare per slot, the round's suspect), the
//     AUDIO-THREAD block cost (the calling thread's own process() wall
//     time: max + mean), and the pool's total CPU (RTF).
// ---------------------------------------------------------------------------
#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include <sys/resource.h>
#include <unistd.h>

#include "exteng.h"
#include "voice_bank_host.h"

namespace {
double nowSeconds() {
    return std::chrono::duration<double>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
void sleepUntil(double t) {
    struct timespec ts{};
    const double frac = t - std::floor(t);
    ts.tv_sec = static_cast<time_t>(std::floor(t));
    ts.tv_nsec = static_cast<long>(frac * 1e9);
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
}
double cpuSeconds() {
    struct rusage ru{};
    getrusage(RUSAGE_SELF, &ru);
    return static_cast<double>(ru.ru_utime.tv_sec) +
           static_cast<double>(ru.ru_utime.tv_usec) / 1e6 +
           static_cast<double>(ru.ru_stime.tv_sec) +
           static_cast<double>(ru.ru_stime.tv_usec) / 1e6;
}

// The owner's harmonic surface (a mid-register singer at -4 st -- the
// screenshot's PITCH slider; the delay at the choir's spacing).
octavox::bank::VoiceSurface surfaceOf(int v) {
    octavox::bank::VoiceSurface s;
    s.active = true;
    s.ratio = std::pow(2.0, -4.0 / 12.0);  // -4 st (the owner's slider)
    s.gainL = 1.0;
    s.gainR = 1.0;
    s.delaySamples = 128.0 * static_cast<double>((v % 4) + 1);
    return s;
}

struct CellResult {
    bool ok = false;
    double audioSeconds = 0.0, cpu = 0.0, rtf = 0.0;
    uint64_t wet = 0, dry = 0, seam = 0, jobs = 0, recycled = 0;
    uint64_t starveEvents = 0, starvedFrames = 0;
    double wetFraction = 0.0;
    double blockMsMax = 0.0, blockMsMean = 0.0;
};

CellResult runCell(int instances, int activeVoices, int block,
                   double rate, double pacedSeconds, int engineIdx) {
    CellResult r;
    const char* engineId = "native.vardelay";
    if (engineIdx >= 1 && engineIdx <= 6)
        engineId = octavox::exteng::bankEngineIds()[
            static_cast<std::size_t>(engineIdx)];
    std::unique_ptr<octavox::bank::IVoiceBank> bank =
        octavox::bank::makeBank(engineId);
    if (!bank) return r;

    octavox::bank::BankConfig cfg;
    cfg.engineId = engineId;
    cfg.instances = instances;  // the wrapper's law: 16 for every non-WORLD
    if (engineIdx == 1 || engineIdx == 2) {
        cfg.fftSize = 2048;
        cfg.hopSize = 512;
    } else if (engineIdx == 3) {
        cfg.envelopeSemitones = 48.0;
    } else if (engineIdx == 4) {
        cfg.timepitchMode = 2;
        cfg.timepitchWindowFrames = 2048;
        cfg.envelopeSemitones = 48.0;
    } else if (engineIdx == 5) {
        cfg.signalsmithPreset = 0;
    } else if (engineIdx == 6) {
        cfg.worldF0Method = 0;
        cfg.instances = std::min(instances,
                                 octavox::bank::worldInstanceCap());
    } else {
        cfg.excursionSeconds = 0.10;
        cfg.crossfadeFrames = 1024.0;
    }

    bank->setRealtimeLane(true);
    bank->requestActivate(rate, block, cfg);
    for (int i = 0; i < 20000 && !bank->activationDone(); ++i) {
        struct timespec ns{0, 2 * 1000 * 1000};
        clock_nanosleep(CLOCK_MONOTONIC, 0, &ns, nullptr);
    }
    if (!bank->activationDone()) return r;

    const int maxN = static_cast<int>(rate) * 8;
    std::vector<float> in(static_cast<std::size_t>(maxN));
    std::vector<float> outL(static_cast<std::size_t>(block)),
        outR(static_cast<std::size_t>(block));
    // a speech-like harmonic stimulus: 220 Hz + partials
    for (std::size_t i = 0; i < in.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        in[i] = static_cast<float>(
            0.45 * std::sin(2 * 3.14159265358979 * 220.0 * t) +
            0.2 * std::sin(2 * 3.14159265358979 * 440.0 * t) +
            0.1 * std::sin(2 * 3.14159265358979 * 660.0 * t));
    }

    // THE USER'S STATE: the wrapper pushes the surface for ALL 16 slots
    // (applyVoice per slot), then setVoices(activeVoices) -- the VOICES
    // parameter's law. The inactive instances keep their slots recycled
    // (the seamless re-activation law) but produce nothing.
    for (int v = 0; v < instances; ++v) {
        octavox::bank::VoiceSurface s = surfaceOf(v);
        s.active = (v < activeVoices);
        bank->applyVoice(v, s);
    }
    bank->setVoices(activeVoices);
    bank->setEmissionLatency(std::max<int64_t>(2304, bank->latencySamples()));

    // the offline warm (deterministic; the wrapper's law)
    bank->setRealtimeLane(false);
    {
        const double warmLawSeconds =
            (0.5 + static_cast<double>(bank->latencySamples()) / rate + 0.6) + 0.5;
        const int64_t warmFinal = static_cast<int64_t>(
            rate * std::max(2.5, warmLawSeconds));
        int64_t pos = 0;
        while (pos < warmFinal) {
            const int n = std::min(block, static_cast<int>(warmFinal - pos));
            const float* src = in.data() + static_cast<std::size_t>(
                                               pos % (maxN - block));
            std::memset(outL.data(), 0, sizeof(float) * (n));
            std::memset(outR.data(), 0, sizeof(float) * (n));
            bank->process(src, outL.data(), outR.data(), n);
            pos += n;
        }
        if (!bank->warm()) return r;
    }

    // ---- the paced realtime drive (the owner's playback) ----------------
    bank->setRealtimeLane(true);
    const octavox::bank::BankTelemetry before = bank->telemetry();
    const int64_t total = static_cast<int64_t>(rate * pacedSeconds);
    int64_t pos = 0;
    const double blockPeriod = static_cast<double>(block) / rate;
    const double t0 = nowSeconds();
    double nextDeadline = t0 + blockPeriod;
    const double cpu0 = cpuSeconds();
    double blockMsSum = 0.0;
    int64_t blockCount = 0;
    while (pos < total) {
        const int n = std::min(block, static_cast<int>(total - pos));
        sleepUntil(nextDeadline);
        nextDeadline += blockPeriod;
        const float* src = in.data() + static_cast<std::size_t>(
                                          pos % (maxN - block));
        std::memset(outL.data(), 0, sizeof(float) * (n));
        std::memset(outR.data(), 0, sizeof(float) * (n));
        const double b0 = nowSeconds();
        bank->process(src, outL.data(), outR.data(), n);
        const double b1 = nowSeconds();
        const double ms = (b1 - b0) * 1e3;
        blockMsSum += ms;
        ++blockCount;
        if (ms > r.blockMsMax) r.blockMsMax = ms;
        pos += n;
    }
    const double cpu = cpuSeconds() - cpu0;

    const octavox::bank::BankTelemetry after = bank->telemetry();
    r.ok = true;
    r.audioSeconds = static_cast<double>(total) / rate;
    r.cpu = cpu;
    r.rtf = r.audioSeconds > 0.0 ? cpu / r.audioSeconds : 0.0;
    r.wet = after.wetVoiceFrames - before.wetVoiceFrames;
    r.dry = after.dryFallbackVoiceFrames - before.dryFallbackVoiceFrames;
    r.seam = after.seamVoiceFrames - before.seamVoiceFrames;
    r.jobs = after.jobsCompleted - before.jobsCompleted;
    r.recycled = after.jobsRecycled - before.jobsRecycled;
    r.starveEvents = after.jobsLate - before.jobsLate;
    r.starvedFrames = after.starvedVoiceFrames - before.starvedVoiceFrames;
    const uint64_t served = r.wet + r.dry;
    r.wetFraction = served > 0 ? static_cast<double>(r.wet) /
                                     static_cast<double>(served)
                               : 0.0;
    r.blockMsMean = blockCount > 0 ? blockMsSum / blockCount : 0.0;
    return r;
}
}  // namespace

int gBlock = 512;
double gRate = 48000.0;

int main(int argc, char** argv) {
    int engineIdx = 1;  // default: PV Classic (the owner's screenshot)
    double pacedSeconds = 8.0;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--engine" && i + 1 < argc)
            engineIdx = std::max(0, std::atoi(argv[++i]));
        else if (a == "--seconds" && i + 1 < argc)
            pacedSeconds = std::max(1.0, std::atof(argv[++i]));
        else if (a == "--block" && i + 1 < argc)
            gBlock = std::max(16, std::atoi(argv[++i]));
        else if (a == "--rate" && i + 1 < argc)
            gRate = std::max(1.0, std::atof(argv[++i]));
    }
    const int hw = static_cast<int>(std::thread::hardware_concurrency());
    const int pool = octavox::bank::poolThreadCount();
    std::printf("R58 the user-state probe (the owner's stutter report)\n");
    std::printf("  hw %d | pool %d | engine %s | %.1f s | block %d | rate %.0f\n\n",
                hw, pool,
                octavox::exteng::bankEngineIds()[static_cast<std::size_t>(engineIdx)],
                pacedSeconds, gBlock, gRate);
    std::printf("%-7s %-6s | %-8s %-8s | %-7s %-7s | %-7s %-7s %-7s | %-13s %-7s\n",
                "inst", "active", "wet%", "dryfr", "jobs", "RECYCL",
                "blkMax", "blkMean", "RTF", "starve ev/fr", "dryfr#");
    std::printf("%s\n", std::string(104, '-').c_str());
    const int activeList[] = {1, 4, 8, 16};
    for (int act : activeList) {
        const CellResult r = runCell(16, act, gBlock, gRate, pacedSeconds, engineIdx);
        if (!r.ok) {
            std::printf("%-7d %-6d | CELL FAILED (activation/warm)\n", 16, act);
            continue;
        }
        char starve[48];
        std::snprintf(starve, sizeof(starve), "%llu/%llu",
                      static_cast<unsigned long long>(r.starveEvents),
                      static_cast<unsigned long long>(r.starvedFrames));
        std::printf("%-7d %-6d | %-8.3f %-8llu | %-7llu %-7llu | %-7.3f %-7.3f %-7.3f | %-13s %-7llu\n",
                    16, act, 100.0 * r.wetFraction,
                    static_cast<unsigned long long>(r.dry),
                    static_cast<unsigned long long>(r.jobs),
                    static_cast<unsigned long long>(r.recycled),
                    r.blockMsMax, r.blockMsMean, r.rtf, starve,
                    static_cast<unsigned long long>(r.dry));
    }
    return 0;
}
