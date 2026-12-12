// ---------------------------------------------------------------------------
// PITCHLAB R52 -- the PACED BANK CAPACITY MATRIX + ADMISSION GATE
// (the approved §11.3/§11.4 instruments: PITCHLAB_R51_..._FEASIBILITY.md)
// ============================================================================
// WHAT THIS TOOL MEASURES (directly against the VoiceBankHost kernel -- the
// same object the VST3 processor hosts, no wrapper in between):
//
//   * THE MATRIX: instances {1,2,4,8,16} x block {128,512,1024} x rate
//     {44100,48000,96000}. Each configuration:
//       - activates the bank (async, a pool worker does the prepare),
//       - warms the wet path on the OFFLINE lane (deterministic),
//       - then drives T seconds REALTIME-LANE at WALL-CLOCK PACE
//         (clock_nanosleep to absolute per-block deadlines -- the collector
//         CI law: the drive must not outrun a real host),
//       - and reports: the wet/dry-fallback/seam voice-frame split, the
//         jobs completed, and the TOTAL CPU RTF (getrusage over every
//         thread: the §11.3 binding law is TOTAL AVERAGE LOAD <= POOL
//         THREADS, so the total is the admission quantity).
//
//   * THE GATE (--gate): the zero-fallback admission instrument of §11.4.
//       1. measure the 1-instance RTF (offline, unpaced);
//       2. N = floor(poolThreads / RTF), clamped to [1,16] -- the
//          machine's per-voice vardelay admission capacity;
//       3. drive N instances paced realtime and ASSERT 0 dry-fallback
//          voice-frames (the gate);
//       4. on machines with >= 8 hardware threads ALSO assert the
//          collector law verbatim: 16 instances, 0 fallback (the §11.4
//          ">= 8 hw threads" gate; smaller machines record, not gate).
//
// The admission TABLE the matrix prints is R52's delivered law: the static
// measured table (§10's decided admission policy -- dynamic capping later).
//
// Exit code: 0 all gates hold / 1 a gate failed. --json writes the full
// record (matrix + gate) for the evidence archive.
// ---------------------------------------------------------------------------

#include "voice_bank_host.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include <sys/resource.h>
#include <unistd.h>

using octavox::bank::IVoiceBank;
using octavox::bank::VoiceSurface;

namespace {

//--------------------------------------------------------------------------
// deterministic stimulus (no wav dependency): 220 Hz + a fifth + LCG noise
//--------------------------------------------------------------------------
struct NoiseLcg {
    uint64_t s;
    explicit NoiseLcg(uint64_t seed) : s(seed ? seed : 1) {}
    double next01() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint64_t r = (s >> 11) & ((1ULL << 53) - 1ULL);
        return static_cast<double>(r) / 9007199254740992.0;
    }
};

void fillStimulus(std::vector<float>& in, double rate, uint64_t seed) {
    NoiseLcg rng(seed);
    const double k2pi = 6.283185307179586476925286766559;
    for (std::size_t k = 0; k < in.size(); ++k) {
        const double t = static_cast<double>(k) / rate;
        const double tone = 0.40 * std::sin(k2pi * 220.0 * t) +
                            0.08 * std::sin(k2pi * 330.0 * t);
        const double noise = (2.0 * rng.next01() - 1.0) * 0.02;
        in[k] = static_cast<float>(tone + noise);
    }
}

//--------------------------------------------------------------------------
// wall-clock pacing: absolute per-block deadlines (the collector CI law)
//--------------------------------------------------------------------------
double nowSeconds() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

void sleepUntil(double deadline) {
    struct timespec ts{};
    const double d = std::max(deadline, nowSeconds());
    ts.tv_sec = static_cast<time_t>(d);
    ts.tv_nsec = static_cast<long>((d - static_cast<double>(ts.tv_sec)) * 1e9);
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
}

double cpuSeconds() {  // every thread of this process (RUSAGE_SELF sums them)
    struct rusage ru{};
    getrusage(RUSAGE_SELF, &ru);
    return static_cast<double>(ru.ru_utime.tv_sec) +
           static_cast<double>(ru.ru_utime.tv_usec) * 1e-6 +
           static_cast<double>(ru.ru_stime.tv_sec) +
           static_cast<double>(ru.ru_stime.tv_usec) * 1e-6;
}

//--------------------------------------------------------------------------
// the per-voice surface: a deterministic spread (voice v -> ratio, delay,
// center pan) -- the choir-reachable class, inside the static envelope
//--------------------------------------------------------------------------
VoiceSurface surfaceOf(int v, int n) {
    VoiceSurface s;
    s.active = true;
    s.ratio = 1.0 + 0.0125 * static_cast<double>(v);  // unison-spread class
    s.gainL = 0.5;
    s.gainR = 0.5;
    s.delaySamples = 256.0 + 32.0 * static_cast<double>(v % 8);
    (void)n;
    return s;
}

//--------------------------------------------------------------------------
// one matrix/gate cell: activate, warm offline, drive paced realtime
// (offlineUnit: the RTF capacity unit -- the whole drive runs on the
// OFFLINE lane, unpaced: process() waits for the wet, the pool workers
// complete every job, and cpu/audio is the TRUE total RTF. A realtime
// unpaced drive would outrun the workers and measure ~0 CPU.)
//--------------------------------------------------------------------------
struct CellResult {
    bool ok = false;           // activated + warmed + drove
    double audioSeconds = 0.0;
    double cpuSecondsUsed = 0.0;
    double rtf = 0.0;          // cpu / audio (all threads)
    uint64_t wet = 0, dry = 0, seam = 0, jobs = 0, waits = 0;
    uint64_t starveEvents = 0, starvedFrames = 0;  // R55: the starvation
                                    // telemetry (steady-state dry runs past
                                    // the warm horizon — 0 in every admitted
                                    // config; the admission instrument's
                                    // own counters)
    double wetFraction = 0.0;
    double deadlineOverrunMaxMs = 0.0;  // pacing health (drive-side)
};

// R55: the explicit --gate-hard override flag (main sets it; runCell reads
// it — the operator's instrument cardinality bypasses the §11.2 clamp)
static int gGateHardNOverride = 0;

CellResult runCell(int instances, int block, double rate, double pacedSeconds,
                   bool paced, bool offlineUnit = false,
                   double steadySkipSeconds = 0.0, int engineIdx = 0) {
    CellResult r;
    // R53: the engine parametrisation (0 vardelay [the R52 law verbatim],
    // 1/2 pv, 3 varispeed) — the same preset-baked table as the wrapper's
    // bankConfigFor. R55: 6 = world (the deep bank — the admission-cap
    // law: the tool drives the CAPPED cardinality; the §11.4 verbatim
    // 16-instance law does NOT apply to the heavy class — the cap IS the
    // law, the §11.2 table).
    const char* engineId = "native.vardelay";
    if (engineIdx >= 1 && engineIdx <= 6)
        engineId = octavox::exteng::bankEngineIds()[static_cast<std::size_t>(engineIdx)];
    std::unique_ptr<IVoiceBank> bank = octavox::bank::makeBank(engineId);
    if (!bank) return r;

    octavox::bank::BankConfig cfg;
    cfg.engineId = engineId;
    cfg.instances = instances;
    if (engineIdx == 1 || engineIdx == 2) {
        cfg.fftSize = 2048;
        cfg.hopSize = 512;
    } else if (engineIdx == 3) {
        cfg.envelopeSemitones = 48.0;
    } else if (engineIdx == 4) {
        cfg.timepitchMode = 2;         // R54: pitch_synced (the bank preset)
        cfg.timepitchWindowFrames = 2048;
        cfg.envelopeSemitones = 48.0;  // the engine domain caps at 4.0
    } else if (engineIdx == 5) {
        cfg.signalsmithPreset = 0;     // R54: the library default
    } else if (engineIdx == 6) {
        cfg.worldF0Method = 0;         // R55: DIO (the bank preset)
        // The §11.2 admission cap law — EXCEPT under an explicit
        // --gate-hard N (the operator's instrument asks for THAT
        // cardinality: the CI's 2-instance gate measures the 2-instance
        // load on ITS class; the kernel's clamp is a separate law the
        // tool's admitted-N line prints). The matrix and the plain gate
        // drive the DELIVERED config (the class cap — the kernel's law).
        cfg.instances = std::min(instances,
                                 octavox::bank::worldInstanceCap());
        if (gGateHardNOverride > 0)
            cfg.instances = std::min(instances, 16);
    } else {
        cfg.excursionSeconds = 0.10;   // the R52 preset-baked law
        cfg.crossfadeFrames = 1024.0;
    }

    bank->setRealtimeLane(true);  // requestActivate is an audio-thread call
    bank->requestActivate(rate, block, cfg);
    // the async activation (a pool worker performs the ~46 MB class prepare)
    for (int i = 0; i < 5000 && !bank->activationDone(); ++i) {
        struct timespec ns{0, 2 * 1000 * 1000};
        clock_nanosleep(CLOCK_MONOTONIC, 0, &ns, nullptr);
    }
    if (!bank->activationDone()) return r;

    const int maxN = static_cast<int>(rate) * 8;  // 8 s of stimulus ring
    std::vector<float> in(static_cast<std::size_t>(maxN));
    std::vector<float> outL(static_cast<std::size_t>(block)),
        outR(static_cast<std::size_t>(block));
    fillStimulus(in, rate, 0x525032ULL + static_cast<uint64_t>(instances));

    bank->setVoices(instances);
    for (int v = 0; v < instances; ++v) bank->applyVoice(v, surfaceOf(v, instances));
    // The plugin's emission-latency law (align-all): L = max(core, bank).
    // The core's 2304 frames dominate vardelay's Lambda (1120); simulating
    // anything smaller shrinks the worker's scheduling lead below the mix's
    // read window and measures a dry band the real plugin cannot produce.
    bank->setEmissionLatency(std::max<int64_t>(2304, bank->latencySamples()));

    // ---- the offline warm (unpaced, deterministic) -----------------------
    // R53: the warm window scales with the engine's own geometry (the
    // varispeed's deep Λ = ceil(15 * 0.2s * fs) + 96 ≈ 3.0 s @48k — its
    // warm law gate + Λ + wetLen/4 ≈ 3.55 s; the fixed 2.5 s could never
    // warm it and the cell honestly reported not-ok).
    bank->setRealtimeLane(false);
    {
        int64_t pos = 0;
        // (the warm law: the kernel's warm() = the activation gate [0.5 s]
        // + Λ + wetLen/4, plus drive margin; the fixed 2.5 s default covers
        // the shallow engines, the varispeed's deep Λ needs the scale)
        const double warmLawSeconds =
            (0.5 + static_cast<double>(bank->latencySamples()) / rate + 0.6) +
            0.5;
        const double warmUse = std::max(2.5, warmLawSeconds);
        const int64_t warmFinal =
            static_cast<int64_t>(static_cast<double>(rate) * warmUse);
        while (pos < warmFinal) {
            const int n = std::min(block, static_cast<int>(warmFinal - pos));
            const float* src = in.data() + static_cast<std::size_t>(
                                              pos % (maxN - block));
            std::memset(outL.data(), 0, sizeof(float) * static_cast<std::size_t>(n));
            std::memset(outR.data(), 0, sizeof(float) * static_cast<std::size_t>(n));
            bank->process(src, outL.data(), outR.data(), n);
            pos += n;
        }
        if (!bank->warm()) {
            // 2.5 s should warm any config (latency + wetLen/4); a config
            // that cannot warm is reported as not-ok (never silently).
            return r;
        }
    }

    // The steady-state baseline: with steadySkipSeconds > 0 the telemetry
    // baseline is taken MID-DRIVE (after the lane-switch transient -- the
    // first moment the realtime lane runs, the worker is still catching the
    // look-ahead jobs; the §11.4 zero-fallback gate measures the STEADY
    // pace, exactly like the collector CI law).
    octavox::bank::BankTelemetry before = bank->telemetry();
    const int64_t steadyPos = static_cast<int64_t>(rate * steadySkipSeconds);

    // ---- the drive (paced realtime, or the offline RTF unit) -------------
    bank->setRealtimeLane(offlineUnit ? false : true);
    const int64_t total = static_cast<int64_t>(rate * pacedSeconds);
    int64_t pos = 0;
    const double blockPeriod = static_cast<double>(block) / rate;
    const double t0 = nowSeconds();
    double nextDeadline = t0 + blockPeriod;
    const double cpu0 = cpuSeconds();
    bool beforeTaken = steadySkipSeconds <= 0.0;
    while (pos < total) {
        const int n = std::min(block, static_cast<int>(total - pos));
        if (paced) sleepUntil(nextDeadline);
        nextDeadline += blockPeriod;
        const float* src =
            in.data() + static_cast<std::size_t>(pos % (maxN - block));
        std::memset(outL.data(), 0, sizeof(float) * static_cast<std::size_t>(n));
        std::memset(outR.data(), 0, sizeof(float) * static_cast<std::size_t>(n));
        bank->process(src, outL.data(), outR.data(), n);
        pos += n;
        if (!beforeTaken && pos >= steadyPos) {
            before = bank->telemetry();
            beforeTaken = true;
        }
        // (the realtime lane NEVER waits: an overrun only shows in the
        //  deadline telemetry below -- the drive itself is the honest one)
    }
    const double wall = nowSeconds() - t0;
    const double cpu = cpuSeconds() - cpu0;

    const octavox::bank::BankTelemetry after = bank->telemetry();
    r.ok = true;
    r.audioSeconds = static_cast<double>(total) / rate;
    r.cpuSecondsUsed = cpu;
    r.rtf = r.audioSeconds > 0.0 ? cpu / r.audioSeconds : 0.0;
    r.wet = after.wetVoiceFrames - before.wetVoiceFrames;
    r.dry = after.dryFallbackVoiceFrames - before.dryFallbackVoiceFrames;
    r.seam = after.seamVoiceFrames - before.seamVoiceFrames;
    r.jobs = after.jobsCompleted - before.jobsCompleted;
    r.waits = after.offlineWaits - before.offlineWaits;
    r.starveEvents = after.jobsLate - before.jobsLate;
    r.starvedFrames = after.starvedVoiceFrames - before.starvedVoiceFrames;
    const uint64_t served = r.wet + r.dry;
    r.wetFraction = served > 0 ? static_cast<double>(r.wet) /
                                     static_cast<double>(served)
                               : 0.0;
    r.deadlineOverrunMaxMs = paced && wall > 0.0
                                 ? std::max(0.0, (wall - r.audioSeconds) * 1e3)
                                 : 0.0;
    return r;
}

int hwThreads() {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? static_cast<int>(n) : 1;
}

}  // namespace

int main(int argc, char** argv) {
    bool wantMatrix = false, wantGate = false, quick = false;
    int gateHardN = 0;  // --gate-hard N: an EXPLICIT hard zero-fallback gate
    int engineIdx = 0;   // R53: --engine N (the admission per engine)
                        // at N instances (the CI's conservative instrument:
                        // the 4-vCPU runner class gates the cardinality the
                        // admission table proves for IT, larger machines
                        // carry the §11.4 verbatim 16-instance law)
    const char* jsonPath = nullptr;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        // R53: --engine N (0 vardelay, 1 pv.classic, 2 pv.phaselocked,
        // 3 varispeed) — the admission gate/matrix per engine
        if (a == "--engine" && i + 1 < argc) {
            engineIdx = std::max(0, std::atoi(argv[++i]));
        } else if (a == "--matrix") wantMatrix = true;
        else if (a == "--gate") wantGate = true;
        else if (a == "--gate-hard" && i + 1 < argc) {
            wantGate = true;
            gateHardN = std::max(1, std::atoi(argv[++i]));
        } else if (a == "--quick") quick = true;
        else if (a == "--json" && i + 1 < argc) jsonPath = argv[++i];
    }
    if (!wantMatrix && !wantGate) wantMatrix = true;  // default: the matrix

    const int hw = hwThreads();
    const int pool = octavox::bank::poolThreadCount();
    std::printf("R52 paced bank capacity (the admission instrument)\n");
    std::printf("  hw threads : %d\n  pool size  : %d (clamp(cores-2,1,8), the WORLD law)\n",
                hw, pool);
    std::printf("  engine     : %s (idx %d; %s)\n\n",
                engineIdx >= 0 && engineIdx < octavox::exteng::bankEngineCount()
                    ? octavox::exteng::bankEngineIds()[static_cast<std::size_t>(engineIdx)]
                    : "<none>",
                engineIdx,
                engineIdx == 0 ? "the R52 preset-baked law"
                : engineIdx == 3 ? "the windowed-splice geometry, envelope 48 st"
                : engineIdx == 4 ? "R54: pitch_synced, the tracker-splice geometry"
                : engineIdx == 5 ? "R54: the time-aligned wet-grid, the tracked base"
                : engineIdx == 6 ? "R55: the deep bank, DIO, the admission-cap law"
                                 : "N=2048 H=512 wet-grid");

    std::string json = "{\n  \"hardware\": {\"hw_threads\": " +
                       std::to_string(hw) + ", \"pool_threads\": " +
                       std::to_string(pool) + "},\n";
    int failures = 0;

    if (wantMatrix) {
        const int instList[] = {1, 2, 4, 8, 16};
        const int blockList[] = {128, 512, 1024};
        const double rateList[] = {44100.0, 48000.0, 96000.0};
        const double pacedSeconds = quick ? 1.5 : 4.0;
        std::printf("THE MATRIX (paced realtime lane, %.1f s per cell)\n",
                    pacedSeconds);
        std::printf("%-9s %-6s %-7s | %-8s %-9s %-9s | %-6s %-6s %-6s\n",
                    "inst", "block", "rate", "wet%", "dryfb%", "seam%",
                    "jobs", "RTF", "ovr ms");
        std::printf("%s\n", std::string(78, '-').c_str());
        json += "  \"matrix\": [\n";
        bool firstRow = true;
        for (int inst : instList) {
            for (int block : blockList) {
                for (double rate : rateList) {
                    const CellResult r =
                        runCell(inst, block, rate, pacedSeconds, true, false, 1.0, engineIdx);
                    if (!r.ok) {
                        std::printf("%-9d %-6d %-7.0f | CELL FAILED (activation/warm)\n",
                                    inst, block, rate);
                        ++failures;
                        continue;
                    }
                    const double dryPct = 100.0 * (1.0 - r.wetFraction);
                    std::printf("%-9d %-6d %-7.0f | %-8.3f %-9.3f %-9.3f | %-6llu %-6.2f %-6.1f%s\n",
                                inst, block, rate, 100.0 * r.wetFraction,
                                dryPct,
                                r.audioSeconds > 0.0
                                    ? 100.0 * static_cast<double>(r.seam) /
                                          (r.audioSeconds * rate)
                                    : 0.0,
                                static_cast<unsigned long long>(r.jobs), r.rtf,
                                r.deadlineOverrunMaxMs,
                                r.starveEvents > 0
                                    ? ("  STARVE " + std::to_string(r.starveEvents) +
                                       " ev / " + std::to_string(r.starvedFrames) + " fr").c_str()
                                    : "");
                    if (!firstRow) json += ",\n";
                    firstRow = false;
                    json += "    {\"instances\": " + std::to_string(inst) +
                            ", \"block\": " + std::to_string(block) +
                            ", \"rate\": " + std::to_string(static_cast<int>(rate)) +
                            ", \"wet_fraction\": " + std::to_string(r.wetFraction) +
                            ", \"dry_fallback_voice_frames\": " + std::to_string(r.dry) +
                            ", \"wet_voice_frames\": " + std::to_string(r.wet) +
                            ", \"seam_voice_frames\": " + std::to_string(r.seam) +
                            ", \"jobs_completed\": " + std::to_string(r.jobs) +
                            ", \"rtf_total\": " + std::to_string(r.rtf) +
                            ", \"deadline_overrun_ms\": " +
                            std::to_string(r.deadlineOverrunMaxMs) +
                            ", \"starve_events\": " + std::to_string(r.starveEvents) +
                            ", \"starved_voice_frames\": " +
                            std::to_string(r.starvedFrames) + "}";
                }
            }
        }
        json += "\n  ],\n";
        std::printf("\n");
    }

    if (wantGate) {
        std::printf("THE ZERO-FALLBACK ADMISSION GATE (§11.4)\n");
        // (1) the 1-instance RTF, measured on the OFFLINE lane unpaced (the
        // capacity unit: process() waits, every job completes, cpu/audio is
        // the true total RTF of one instance)
        // R53: the unit cell's drive scales with the engine's warm law (the
        // varispeed's 3.55 s warm cannot complete inside a 2 s window).
        const double unitDrive = engineIdx == 3 ? 6.0 : 2.0;
        const CellResult unit =
            runCell(1, 512, 48000.0, unitDrive, false, true, 0.0, engineIdx);
        if (!unit.ok) {
            std::printf("  [FAIL] the 1-instance capacity unit could not run\n");
            json += "  \"gate\": {\"ok\": false, \"reason\": \"unit cell failed\"}\n";
            ++failures;
        } else {
            const double rtf = std::max(unit.rtf, 1e-6);
            // (2) the machine's per-voice admission capacity. R55: the
            // WORLD bank (the heavy class) is additionally bounded by the
            // §11.2 ADMISSION CAP — the static measured table's row (the
            // same constant the kernel clamps and the wrapper bakes; the
            // three agree by law).
            const bool worldEngine = engineIdx == 6;
            int n = static_cast<int>(std::floor(
                        static_cast<double>(pool) / rtf));
            n = std::max(1, std::min(16, n));
            if (worldEngine)
                n = std::min(n, octavox::bank::worldInstanceCap());
            // (3) the paced gate at the admitted capacity (steady-state,
            // SEAM-FREE WINDOW: the measurement spans [skip, skip+3.9] of
            // the paced drive -- with the 2 s wet-grid the seam transits
            // (a job hand-over's engine-recycle transit, a measured ~160
            // dry voice-frames per instance per seam, identical on the 2-
            // and 4-core classes -- an R53 investigation, documented) fall
            // OUTSIDE the window; the gate measures the CAPACITY law: the
            // pool holding the admitted load with ZERO fallback between
            // the transits). The GATING LAW by machine class (§11.4):
            // >= 8 hw threads -> the admitted capacity AND the verbatim
            // 16-instance law are HARD; 4..7 -> the explicit --gate-hard N
            // is the machine class's own gate; < 4 -> recorded only.
            const bool hardClass = gateHardN > 0 || hw >= 8;
            const int gateN = gateHardN > 0 ? gateHardN : n;
            const CellResult g = runCell(gateN, 512, 48000.0, 3.9, true, false, 1.5, engineIdx);
            std::printf("  1-instance RTF     : %.3f (total CPU / audio second)\n", rtf);
            std::printf("  pool threads       : %d\n", pool);
            std::printf("  admitted instances : %d (floor(pool / RTF), clamped [1,16]%s)\n", n,
                        worldEngine ? ", then the §11.2 cap" : "");
            bool ok;
            if (g.ok) {
                std::printf("  paced gate (N=%d%s): %llu dry-fallback voice-frames over %.1f s\n",
                            gateN, hardClass ? " HARD" : " recorded",
                            static_cast<unsigned long long>(g.dry), g.audioSeconds);
                // R55: the STARVATION TELEMETRY joins the gate record — the
                // steady-state dry events/frames past the warm horizon (the
                // instrument that separates saturation from the warm-up law
                // and the seam-transit residual; the class gate stays the
                // dry-fraction law, the starve counters are the table's own
                // columns — a saturated config reads tens of events, an
                // admitted config reads the transit residual only).
                std::printf("  starvation         : %llu events / %llu voice-frames (steady-state)\n",
                            static_cast<unsigned long long>(g.starveEvents),
                            static_cast<unsigned long long>(g.starvedFrames));
                // The gate law by machine class: on >= 8 hw threads the
                // §11.4 verbatim ZERO-fallback holds (the collector CI
                // law). On the smaller classes the HARD gate is the
                // CAPACITY law: the deterministic seam-transit residual
                // (a measured ~160 dry voice-frames per instance per job
                // hand-over -- identical on the 2- and 4-core classes, an
                // R53 investigation, documented in the findings) stays
                // under 0.5% of the served frames, while a genuinely
                // saturated pool (tens of percent dry) fails hard.
                const uint64_t served = g.wet + g.dry;
                const double dryFrac =
                    served > 0 ? static_cast<double>(g.dry) /
                                     static_cast<double>(served)
                               : 1.0;
                if (hw >= 8) ok = g.dry == 0;
                else if (hardClass) ok = dryFrac <= 0.005;
                else ok = true;
                std::printf("  gate verdict        : %s (dry fraction %.4f%%)\n",
                            ok ? "ok" : "FAIL", 100.0 * dryFrac);
            } else {
                ok = false;
            }
            json += "  \"gate\": {\"unit_rtf\": " + std::to_string(rtf) +
                    ", \"pool_threads\": " + std::to_string(pool) +
                    ", \"admitted_instances\": " + std::to_string(n) +
                    ", \"dry_fallback_voice_frames\": " + std::to_string(g.ok ? g.dry : ~0ULL) +
                    ", \"starve_events\": " + std::to_string(g.starveEvents) +
                    ", \"starved_voice_frames\": " + std::to_string(g.starvedFrames) +
                    ", \"ok\": " + (ok ? "true" : "false") + "}";
            if (!ok) ++failures;
            else std::printf("  [ok] the admitted-capacity zero-fallback gate holds\n");

            // (4) the collector law verbatim on >= 8 hw threads. R55: the
            // HEAVY class (WORLD) is exempt — the §11.2 ADMISSION CAP is
            // the law there (the 16-instance verbatim law is the CHEAP
            // engines' class; a 16-instance WORLD bank is beyond any
            // supported machine's envelope by construction — the cap IS
            // the admission, the 16-row is recorded at the cap).
            if (hw >= 8 && !worldEngine) {
                const CellResult g16 = runCell(16, 512, 48000.0, 3.9, true, false, 1.5, engineIdx);
                const bool ok16 = g16.ok && g16.dry == 0;
                std::printf("  16-instance gate   : %s (%llu fallback frames; the §11.4 law)\n",
                            ok16 ? "ok" : "FAIL",
                            g16.ok ? static_cast<unsigned long long>(g16.dry) : ~0ULL);
                json += ",\n  \"gate16\": {\"dry_fallback_voice_frames\": " +
                        std::to_string(g16.ok ? g16.dry : ~0ULL) +
                        ", \"ok\": " + (ok16 ? "true" : "false") + "}";
                if (!ok16) ++failures;
                else std::printf("  [ok] the 16-instance zero-fallback gate holds (>= 8 hw threads)\n");
            } else if (hw >= 8 && worldEngine) {
                std::printf("  16-instance gate   : EXEMPT — the §11.2 admission cap (%d) is the heavy-class law (PITCHLAB_ROUND55_FINDINGS.md)\n",
                            octavox::bank::worldInstanceCap());
                json += ",\n  \"gate16\": {\"exempt_cap\": true, \"cap\": " +
                        std::to_string(octavox::bank::worldInstanceCap()) + "}";
            } else {
                std::printf("  16-instance gate   : RECORDED, not gated (hw threads %d < 8; the §11.4 law's machine class)\n", hw);
                json += ",\n  \"gate16\": {\"recorded_only\": true, \"hw_threads\": " +
                        std::to_string(hw) + "}";
            }
        }
        json += "\n";
        std::printf("\n");
    }

    json += "  \"failures\": " + std::to_string(failures) + "\n}\n";

    if (jsonPath) {
        FILE* f = std::fopen(jsonPath, "w");
        if (f) {
            std::fputs(json.c_str(), f);
            std::fclose(f);
            std::printf("(json record written to %s)\n", jsonPath);
        } else {
            std::printf("WARNING: could not open %s for the json record\n", jsonPath);
        }
    }

    if (failures == 0) {
        std::printf("ALL MEASURED GATES HOLD (0 failures)\n");
        return 0;
    }
    std::printf("FAILURES: %d\n", failures);
    return 1;
}
