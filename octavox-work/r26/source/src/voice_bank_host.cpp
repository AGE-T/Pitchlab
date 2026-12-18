// voice_bank_host.cpp — the R52 bank kernel implementation.
// The design laws are recorded in voice_bank_host.h (the header comment) and
// PITCHLAB_R51_ENGINE_INTEGRATION_FEASIBILITY.md §11 (the approved plan).
//
// CROSS-THREAD DISCIPLINE (the pool promotion's price, the audited law):
// the collector's adapter produced wet ON the audio thread, so its lanes
// could compact freely. This kernel produces on WORKERS, so every buffer
// shared between the audio thread and the pool uses a FIXED layout (masked
// power-of-two rings, absolute indices; no compaction, no moving parts) and
// publishes progress through atomics only:
//   * InRing  — the audio thread appends at inFrontier_ (release); workers
//     read ranges below it; the dry fallback reads single frames below
//     (emissionFloor_ − kDelayMargin). The audio thread bounds appends by
//     the retention floor (the live jobs' consumedPub minima and the
//     emission margin) so un-consumed input is never overwritten.
//   * WetRing — per job, base = the job's spanStart; the worker appends at
//     spanStart + wetWritten and publishes wetPub (release); the audio
//     thread reads below wetPub (acquire). The worker's production is
//     bounded by the ring-space guard (never past emissionFloor_ − margin +
//     capacity) so un-emitted wet is never overwritten.
//   * Job identity — index (atomic) is the liveness handle; spanStart is
//     written before index's release store and read after its acquire load.

#include "voice_bank_host.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

#include "octavox/dsp.hpp"  // Config::kGlideMult parity (asserted below)





// R54: the character-bank composition helpers (the psync splice geometry's
// tracker lag/release constants) + the signalsmith latency bound.
#include "analysis/pitch_tracker_streaming.h"
#include "analysis/spectral.h"
#include "engines/signalsmith_engine.h"
// R55: the deep bank — the WORLD engine's declared L / chunk seam (the
// geometry table + the Λ law's composition inputs).
#include "engines/world_engine.h"

namespace octavox {
namespace bank {

// ONE glide law across core and banks (the §11.5 testable law).
static_assert(kGlideMult == Config::kGlideMult,
              "the bank glide constant must equal the core's Config::kGlideMult");

namespace {

// ---------------------------------------------------------------------------
// Frozen kernel constants (the collector adapter's laws, re-derived)
// ---------------------------------------------------------------------------

// The wet-grid segment length. The collector's kSegmentSeconds = 10 was
// memory-weighted for ONE voice; the choir runs up to 16 instances per bank,
// so the segment takes 2 s (24.6 MB of curves at 48 k instead of 123 MB) and
// the per-instance grid stagger (below) spreads the seams every ~2 s across
// the choir (one voice seams at a time — the other 15 mask it).
constexpr double kBankSegmentSeconds = 2.0;
constexpr int64_t kKernelMargin = 32;   // the collector's frozen margins
constexpr int64_t kLatencySafety = 64;
// R53 (the windowed-splice geometry — the collector's §4.2 constants,
// verbatim): the varispeed output window and its splice crossfade.
constexpr double kVarispeedWindowSeconds = 0.2;     // O
constexpr double kVarispeedCrossfadeSeconds = 0.015;  // X (the splice)
// R53 (the swap machinery): the wet-gain ramp length — the retiring and the
// adopting bank cross-fade over 0.25 s (linear in amplitude: the wet
// signals are correlated — both are pitch-shifted renderings of the same
// input — so a linear crossfade preserves the sum; an equal-power law
// would add +3 dB at the crossing).
constexpr double kWetGainRampSeconds = 0.25;
// R53 (the splice-grid slot law): 3 job slots per instance. The wet-grid
// engines (vardelay/pv, advance ≈ 2 s − seam) needed only 2 — the next
// window's span is far beyond the predecessor's death. The varispeed
// windowed-splice advances every wetLen − splice = 8,880 fr @48k: window
// k+2's span (span_k + 17,760) is reached by the emission BEFORE window
// k dies (span_k + wetLen + kDelayMargin = span_k + 20,224 — the choir's
// voice-delay death margin exceeds the 2-slot recycle gap) — the readiness
// would see a stale slot at every window cycle (a ~2.5k-frame dry band on
// the realtime lane; the offline deadline on the bounce lane). With 3
// slots window k+3's span (span_k + 26,640) is safely past the death —
// the extra slot is spare capacity for the wet-grid engines (their grids,
// windows and wet content are unchanged; the offline result bit-identical).

constexpr int kJobSlots = 3;
constexpr int kOfflineWaitMaxMs = 10000;  // the offline lane's bounded wait
constexpr int kPumpMaxAttempts = 10000;   // R55: the emission pump's bounded
                                          // retry budget (the offline lane's
                                          // 10 s deadline class; the realtime
                                          // lane breaks on the first empty
                                          // pull — the two-lane law)
// R54 (THE SPLICE CURVE-LENGTH LAW): the recycled window's curve must be
// long enough that the copy covers the whole build gap — the distance
// between the new span and the stream position at the recycle (the death
// cadence + the pool's service lag). Below that length a "middle hole"
// opens between the copy's end and the materialisation's from-boundary
// (the worker-timing-dependent gap), and the NEXT generation's copy
// inherits it as a HEAD hole inside the engine's read range — the
// timing-dependent wet the CI exposed (the 2-thread pair divergence).
// The law: curveLen >= wetLen + emissionL + kDelayMargin + kHistoryLag —
// then the copy always carries fully-materialised history and the hole
// never forms (the measured service lag: 1-6 blocks; the constant bound
// 16,384 = 16 x 1024-blocks, the same margin class as kDelayMargin).
constexpr int64_t kHistoryLag = 16384;
// R52 (the deterministic activation law): the wet grid opens at a FIXED
// bank-clock gate after the ACTIVATION REQUEST's block -- NOT at the
// worker's prepare-completion moment. The bank clock starts at the first
// post-request process() call; the grid (job 0) spans from
// kActivationGateSeconds later; the offline lane WAITS for the prepare
// before the gate so the wet start is a pure function of the host's block
// stream (two identical block streams produce bit-identical wet --
// the §11.4 contract). 0.5 s is >10x the measured ~46 ms prepare wall.
constexpr double kActivationGateSeconds = 0.5;
constexpr int64_t kDelayMargin = 9600 + 1024;  // 200 ms @48 k (the per-voice
// delay parameter's ms domain cap) + slack — the retention margin below the
// emission floor for the delayed dry/wet reads.
// The static full-domain envelope (the R52 no-clamp law — see the header):
// every ratio the wrapper's layers can compose (global pitch +-24 st, recipe
// semis within [−48, +48] incl. the Shepard window, drift +-50 c, detune).
constexpr double kEnvMinRatio = 0.0145;   // ~2^(−72.55/12)
constexpr double kEnvMaxRatio = 68.0;     // ~2^(+72.55/12), rounded up
constexpr uint64_t kEngineSeed = 0x50697463684C6162ULL;  // "PitchLab"
constexpr double kPi = 3.14159265358979323846;

[[nodiscard]] int64_t pow2AtLeast(int64_t v) {
    int64_t p = 1024;
    while (p < v) p <<= 1;
    return p;
}

// A masked power-of-two ring of doubles, absolute-indexed. FIXED layout:
// element (pos & mask). No compaction; the writers/retention discipline is
// the caller's law (see the file header).
struct MaskRing {
    std::vector<double> buf;
    int64_t mask = -1;  // capacity − 1 (−1 = unallocated)

    void allocate(int64_t capacity) {
        const int64_t cap = pow2AtLeast(capacity);
        buf.assign(static_cast<std::size_t>(cap), 0.0);
        mask = cap - 1;
    }
    [[nodiscard]] int64_t capacity() const { return mask + 1; }
    [[nodiscard]] double& at(int64_t pos) {
        return buf[static_cast<std::size_t>(pos & mask)];
    }
    [[nodiscard]] double at(int64_t pos) const {
        return buf[static_cast<std::size_t>(pos & mask)];
    }
    [[nodiscard]] double* writeAt(int64_t pos) {
        return buf.data() + static_cast<std::size_t>(pos & mask);
    }
    // Contiguous run from pos (for the engine's planar views), bounded by
    // the wrap boundary and `avail` (the caller's existence bound).
    [[nodiscard]] int64_t contiguous(int64_t pos, int64_t avail) const {
        const int64_t physical = (pos & mask) + 1;
        return std::min(avail, capacity() - physical + 1);
    }
};

// ---------------------------------------------------------------------------
// R58: THE SHARED ENGINE BAG — buildJob's own per-engine parameter law,
// lifted VERBATIM into one function: the jobs' engine configuration AND the
// ADMISSION DRIVE'S calibration engine configure from the SAME law (the
// drive measures the bank's TRUE class on the bank's OWN preset — not a
// hand-copied approximation). `vardelayCrossfadeOverride >= 0` overrides
// the vardelay crossfade_frames (buildJob passes the CLAMPED seam — the
// geometry's own value; the drive passes -1 = the parse's plain value).
// The parse rules mirror prepare's own cfg mirrors (ONE law, both sides).
// ---------------------------------------------------------------------------
pitchlab::EngineConfiguration bankEngineBag(const BankConfig& cfg,
                                             double vardelayCrossfadeOverride) {
    const std::string_view id(cfg.engineId ? cfg.engineId : "native.vardelay");
    const int fft = cfg.fftSize > 0 ? cfg.fftSize : 2048;
    const int hop = cfg.hopSize > 0 ? cfg.hopSize : 512;
    const double excursion =
        (std::isfinite(cfg.excursionSeconds) && cfg.excursionSeconds > 0.0)
            ? cfg.excursionSeconds
            : 0.10;
    const int tpMode = (cfg.timepitchMode >= 0 && cfg.timepitchMode <= 3)
                           ? cfg.timepitchMode
                           : 2;
    const int tpWindow =
        cfg.timepitchWindowFrames > 0 ? cfg.timepitchWindowFrames : 2048;
    const int ssPreset = cfg.signalsmithPreset == 1 ? 1 : 0;
    const int worldF0 = cfg.worldF0Method == 1 ? 1 : 0;
    const double worldFormant =
        (std::isfinite(cfg.worldFormantRatio) && cfg.worldFormantRatio > 0.0)
            ? cfg.worldFormantRatio
            : 1.0;
    pitchlab::EngineConfiguration ecfg;
    if (id == "native.pv.classic" || id == "native.pv.phaselocked") {
        ecfg.parameters.emplace_back("window", std::string("hann"));
        ecfg.parameters.emplace_back("fft_size", static_cast<int64_t>(fft));
        ecfg.parameters.emplace_back("hop", static_cast<int64_t>(hop));
        if (id == "native.pv.phaselocked")
            ecfg.parameters.emplace_back("locking_mode", std::string("identity"));
    } else if (id == "native.varispeed") {
        ecfg.parameters.emplace_back("resample_quality", std::string("reference"));
        ecfg.parameters.emplace_back("allow_aliasing", false);
    } else if (id == "native.timepitch") {
        // R54: the character bank's preset-baked bag — the §6.6 keys (the
        // collector defaults; the mode is the bank preset's own axis).
        static const char* const kTpModes[] = {"fixed", "adaptive",
                                               "pitch_synced",
                                               "pitch_formant"};
        ecfg.parameters.emplace_back("mode",
                                     std::string(kTpModes[tpMode & 3]));
        ecfg.parameters.emplace_back("window_frames",
                                     static_cast<int64_t>(tpWindow));
        ecfg.parameters.emplace_back("overlap", static_cast<int64_t>(2));
        ecfg.parameters.emplace_back("window_shape", std::string("hann"));
        ecfg.parameters.emplace_back("tolerance_frames",
                                     static_cast<int64_t>(768));
        ecfg.parameters.emplace_back("formant_ratio", 1.0);
        ecfg.parameters.emplace_back("puv_hz", 200.0);
        ecfg.parameters.emplace_back("voicing_gate", 0.0);
    } else if (id == "native.signalsmith") {
        // R54: the tracked-base character bag (preserve_formants ON feeds
        // the library's setFormantBase() from the engine's own streaming
        // pYIN tracker — the R51 study's "tracked base" intent).
        ecfg.parameters.emplace_back(
            "preset", std::string(ssPreset == 1 ? "cheaper" : "default"));
        ecfg.parameters.emplace_back("preserve_formants", true);
        ecfg.parameters.emplace_back("formant_ratio", 1.0);
    } else if (id == "native.world") {
        // R55: the deep bank's preset-baked bag (formant_ratio 1.0 = the
        // pure pitch-shift axis; f0_floor/f0_ceil the engine's own
        // validated defaults — the WORLD analysis's frozen domain).
        ecfg.parameters.emplace_back("f0_method",
                                     std::string(worldF0 == 1 ? "harvest" : "dio"));
        ecfg.parameters.emplace_back("formant_ratio", worldFormant);
        ecfg.parameters.emplace_back("f0_floor_hz", 71.0);
        ecfg.parameters.emplace_back("f0_ceil_hz", 800.0);
    } else {  // native.vardelay (the R52 law verbatim)
        ecfg.parameters.emplace_back("excursion_seconds", excursion);
        const double w = vardelayCrossfadeOverride >= 0.0
                              ? vardelayCrossfadeOverride
                              : ((std::isfinite(cfg.crossfadeFrames) &&
                                  cfg.crossfadeFrames >= 0.0)
                                     ? cfg.crossfadeFrames
                                     : 2048.0);
        ecfg.parameters.emplace_back("crossfade_frames",
                                     static_cast<int64_t>(w));
    }
    ecfg.seed = kEngineSeed;
    return ecfg;
}

}  // namespace

// ---------------------------------------------------------------------------
// BankPool — the process-wide bounded worker pool. The audited WORLD pool
// laws, promoted to the general bank kernel (the R51 §10 approval): one
// fixed-size pool serves every bank and instance in the process; threads
// exist only while clients are attached (started on the first attach, joined
// on the last detach — never at DLL unload); the audio thread only touches
// atomics (wake() = epoch increment + notify: no lock, no allocation);
// round-robin claiming under the registry lock (a detached client is never
// entered afterwards); workers help until the inflight count drains.
// ---------------------------------------------------------------------------
class BankPool {
public:
    class Client {
    public:
        virtual ~Client() = default;
        virtual void enter() = 0;
        virtual void leave() = 0;
        /// Claim + run one unit of pending work (between enter()/leave()).
        virtual bool tryRunWork() = 0;
    };

    static BankPool& instance() {
        static BankPool pool;  // constructed on first use; no threads at rest
        return pool;
    }

    static int poolSize() {
        // R55: the TEST-ONLY override (the R54 splice-determinism lesson:
        // the CI's 2-thread pool class exposed races the 1-thread sandbox
        // could not; the local pre-verification needs the same class).
        // OCTAVOX_TEST_POOL_THREADS=<n> pins the pool size for the process
        // (test binaries only set it; the shipped plugin never sees it).
        if (const char* t = std::getenv("OCTAVOX_TEST_POOL_THREADS")) {
            const int n = std::atoi(t);
            if (n >= 1 && n <= 8) return n;
        }
        const unsigned hw = std::thread::hardware_concurrency();
        const int n = hw > 2 ? static_cast<int>(hw) - 2 : 1;
        return std::clamp(n, 1, 8);  // fixed per process: hardware − 2, at most 8
    }

    void attach(Client* c) {
        std::lock_guard<std::mutex> lock(lifeMutex_);
        {
            std::lock_guard<std::mutex> reg(regMutex_);
            clients_.push_back(c);
        }
        if (threads_.empty()) {
            stop_.store(false, std::memory_order_release);
            for (int i = 0; i < poolSize(); ++i)
                threads_.emplace_back([this] { threadMain(); });
        }
        wake();
    }

    void detach(Client* c) {
        std::lock_guard<std::mutex> lock(lifeMutex_);
        bool empty = false;
        {
            std::lock_guard<std::mutex> reg(regMutex_);
            clients_.erase(std::remove(clients_.begin(), clients_.end(), c), clients_.end());
            empty = clients_.empty();
        }
        if (empty && !threads_.empty()) {
            stop_.store(true, std::memory_order_release);
            wake();
            for (std::thread& t : threads_) t.join();
            threads_.clear();
        }
    }

    /// Audio-thread safe: atomics only.
    void wake() {
        epoch_.fetch_add(1, std::memory_order_acq_rel);
        epoch_.notify_all();
    }

    [[nodiscard]] int liveThreads() const { return liveThreads_.load(); }

private:
    BankPool() = default;
    ~BankPool() = default;  // threads are always joined by the last detach

    bool runOneChunk() {
        std::size_t n = 0;
        std::size_t start = 0;
        {
            std::lock_guard<std::mutex> reg(regMutex_);
            n = clients_.size();
            if (n == 0) return false;
            cursor_ = (cursor_ + 1) % n;
            start = cursor_;
        }
        for (std::size_t i = 0; i < n; ++i) {
            Client* c = nullptr;
            {
                std::lock_guard<std::mutex> reg(regMutex_);
                if (clients_.empty()) return false;
                c = clients_[(start + i) % clients_.size()];
                c->enter();
            }
            const bool ran = c->tryRunWork();
            c->leave();
            if (ran) return true;
        }
        return false;
    }

    void threadMain() {
        liveThreads_.fetch_add(1);
        while (true) {
            const uint32_t seen = epoch_.load(std::memory_order_acquire);
            if (stop_.load(std::memory_order_acquire)) break;
            if (runOneChunk()) continue;
            epoch_.wait(seen, std::memory_order_acquire);
        }
        liveThreads_.fetch_sub(1);
    }

    std::mutex lifeMutex_;
    std::mutex regMutex_;
    std::vector<Client*> clients_;
    std::size_t cursor_ = 0;
    std::vector<std::thread> threads_;
    std::atomic<bool> stop_{false};
    std::atomic<uint32_t> epoch_{0};
    std::atomic<int> liveThreads_{0};
};

int poolThreadCount() { return BankPool::poolSize(); }

// ---------------------------------------------------------------------------
// BankHost — the R52/R53 bank kernel: up to 16 per-voice engine instances
// on the two job geometries (wet-grid for the duration-preserving engines,
// windowed-splice for the rate-following ones — the per-engine geometry
// table in prepare()).
// ---------------------------------------------------------------------------
class BankHost final : public IVoiceBank, private BankPool::Client {
public:
    BankHost();
    ~BankHost() override;

    BankHost(const BankHost&) = delete;
    BankHost& operator=(const BankHost&) = delete;

    bool prepare(double sampleRate, int maxBlock, const BankConfig& cfg) override;
    void requestActivate(double sampleRate, int maxBlock,
                         const BankConfig& cfg) override;
    bool activationDone() const override {
        return preparedFlag_.load(std::memory_order_acquire);
    }
    int instances() const override { return instances_; }
    void setVoices(int n) override {
        activeVoices_ = std::clamp(n, 0, instances_);
    }
    void applyVoice(int v, const VoiceSurface& s) override;
    void setEmissionLatency(int64_t L) override { emissionL_ = L; }
    void process(const float* in0, float* outL, float* outR, int n) override;
    int64_t latencySamples() const override { return latency_; }
    void setRealtimeLane(bool realtime) override {
        realtimeLane_.store(realtime, std::memory_order_release);
    }
    const BankTelemetry& telemetry() const override { return telemetrySnapshot_; }
    bool warm() const override { return warm_; }
    void setWetGainTarget(double g) override {
        // Audio thread, block boundary. Sanitised: a non-finite or negative
        // ask parks at 0 (silent); >1 clamps to 1 (the ramp is a fade, never
        // a boost — the mix law's headroom stays the user's).
        if (!std::isfinite(g) || g < 0.0) g = 0.0;
        if (g > 1.0) g = 1.0;
        wetGainTarget_.store(g, std::memory_order_relaxed);
    }
    void setWetGainImmediate(double g) override {
        if (!std::isfinite(g) || g < 0.0) g = 0.0;
        if (g > 1.0) g = 1.0;
        wetGainCur_ = g;  // pre-handoff (the constructing thread); the
                          // atomic handoff publishes it to the audio thread
        wetGainTarget_.store(g, std::memory_order_relaxed);
    }
    bool wetGainSilent() const override {
        return wetGainTarget_.load(std::memory_order_relaxed) <= 0.0 &&
               wetGainCur_ <= 0.0;
    }

private:
    struct Job {
        std::unique_ptr<pitchlab::PitchEngine> engine;
        std::vector<double> curve;  // wetLen_ frames; envelope-filled at (re)prepare
        pitchlab::PitchCurveView curveView{};
        MaskRing wet;               // base = spanStart (fixed layout)
        int64_t spanStart = -1;     // absolute (bank-relative) stream position
        int64_t consumed = 0;       // job-relative input frames consumed
        int64_t wetWritten = 0;     // job-relative wet frames appended
        bool finished = false;      // engine finish() called (exactly once)
        bool completedCounted = false;
        bool failed = false;        // worker-side, under the busy claim
        std::atomic<int64_t> index{-1};      // the job number (liveness)
        std::atomic<bool> dead{false};       // set ONLY by the audio thread
        std::atomic<bool> busy{false};       // the worker claim
        std::atomic<int64_t> wetPub{-1};     // published wet end (abs)
        std::atomic<int64_t> consumedPub{0}; // published consumed (abs)
    };

    struct Instance {
        Job jobs[kJobSlots];    // fixed slots (Job is not movable: atomics)
        int64_t base = 0;       // grid anchor (the stagger law)
        MaskRing histRing_;     // R54: the per-instance GLIDE HISTORY ring
                                // (the collector's lane pattern — the
                                // single continuous record of the
                                // materialised curve; the recycled jobs'
                                // curves SNAPSHOT their head from it, the
                                // live materialisation appends to it)
        // the glide machine (audio thread)
        double glideCur = 1.0;
        double glideTarget = 1.0;
        bool hasGlide = false;
        int64_t materialised = 0;
        std::atomic<int64_t> materialisedPub{0};
        std::atomic<int64_t> desired[kJobSlots]{};
        VoiceSurface surface;

        // R55 (THE DESTRUCTION DRAIN LAW): the engines are reset — their
        // quiesce drains every in-flight chunk on their OWN internal pools
        // (native.world's WorldPool; the fork-join groups complete, the
        // slots commit) — BEFORE ANY job member's memory frees. The
        // array-order member destruction interleaves the two (an earlier
        // slot's curve frees while a later slot's chunk still reads its
        // own curve — the engines' per-instance quiesce protocol is
        // correct, but the interleaved heap teardown around the live
        // chunks is not: the measured destruction race, a SIGSEGV inside
        // a live chunk's curve read). Draining ALL engines first makes
        // the teardown quiescent by construction.
        ~Instance() {
            for (Job& j : jobs) j.engine.reset();
        }
    };

    // ---- geometry (prepare) ----
    double fs_ = 0.0;
    int maxBlock_ = 0;
    int instances_ = 0;
    int activeVoices_ = 0;
    std::string cfgEngineId_;    // the prepared engine id (buildJob's bag)
    BankConfig cfg_{};           // R58: the prepared config (bankEngineBag's
                                 // ONE law — buildJob and the admission drive
                                 // read the same bag from the same source)
    double excursionCfg_ = 0.10;
    int fftCfg_ = 2048;          // the pv N (buildJob's bag)
    int hopCfg_ = 512;           // the pv H (buildJob's bag)
    int tpModeCfg_ = 2;          // R54: the timepitch mode (buildJob's bag)
    int tpWindowCfg_ = 2048;     // R54: the timepitch N (buildJob's bag)
    int ssPresetCfg_ = 0;        // R54: the signalsmith preset (buildJob's bag)
    int worldF0Cfg_ = 0;         // R55: native.world's F0 method (0 DIO /
                                 // 1 Harvest — buildJob's bag; the Λ is the
                                 // same for both, the collector's law)
    double worldFormantCfg_ = 1.0;  // R56: the formant warp (1.0 = the pure
                                 // pitch axis, the R55 baked constant)
    int64_t engineLead_ = 0;     // R55: the engine's OWN declared input
                                 // latency (the pump's producible bound —
                                 // read at every build from the engine's
                                 // latency(); every engine's emission law)
    int64_t wetLen_ = 0;        // the job's WET (output) span — the grid unit
    int64_t jobInputLen_ = 0;   // the job's INPUT span (== wetLen_ on the
                                // wet-grid; the envelope-scoped read reach on
                                // the windowed-splice — the collector's split)
    int64_t advance_ = 0;
    int64_t seamX_ = 0;
    int64_t pacingLead_ = 0;    // the curve-materialisation lead (vardelay W;
                                // 0 for pv; splice engines self-pace)
    bool spliceMode_ = false;   // windowed-splice (rate-following) geometry
    bool envAlternate_ = true;  // the prefill policy (the collector's
                                // prefillCurve: vardelay/varispeed alternate
                                // the extrema; pv engines fill envMax)
    double envMin_ = 1.0;       // the runtime curve domain floor (clamped to
    double envMax_ = 1.0;       //   the engine's declared ratio domain)
    int64_t latency_ = 0;
    int64_t curveNeedBound_ = 0;  // R54: the splice curve-length law bound
    int64_t emissionL_ = 0;
    bool prepared_ = false;
    bool warm_ = false;
    // R55: the starvation telemetry's per-voice dry-run state (audio thread
    // only — the mix's own bookkeeping, reset at prepare; a dry run that
    // spans a block boundary is ONE event) + the warm horizon (the same
    // law as warm_: activationGate + Λ + wetLen/4 — dry frames past it are
    // STARVATION, before it they are the warm-up law).
    bool mixPrevDry_[kMaxBankVoices] = {};
    int64_t warmHorizon_ = 0;

    // ---- the wet-gain ramp (the R53 swap machinery; audio thread) ----
    std::atomic<double> wetGainTarget_{1.0};  // block-boundary target
    double wetGainCur_ = 1.0;                 // the ramping gain
    double wetGainStep_ = 0.0;                // per-frame step (prepare)

    // ---- shared streams ----
    MaskRing inRing_;                     // mono input (bank-relative)
    std::atomic<int64_t> inFrontier_{0};  // the live append frontier
    std::atomic<int64_t> emissionFloor_{0};
    std::unique_ptr<Instance[]> inst_;    // [instances_] (not movable)

    // ---- pool / lifecycle ----
    std::atomic<bool> attached_{false};
    std::atomic<bool> detached_{false};
    std::atomic<int> inflight_{0};
    std::atomic<bool> failedFlag_{false};
    std::atomic<bool> realtimeLane_{true};
    std::atomic<uint32_t> progress_{0};
    int64_t streamPos_ = 0;  // audio thread only (incl. pre-activation blocks)
    int64_t activationGate_ = 0;  // the bank-clock position where the grid opens
    bool streamLive_ = false;     // the bank clock started (first post-request block)
    std::atomic<bool> preparedFlag_{false};  // the activation publish
    std::atomic<bool> activatePending_{false};
    std::atomic<bool> activateClaim_{false};
    BankConfig pendingCfg_{};   // written pre-release, read post-acquire
    double pendingRate_ = 0.0;  // ditto (the request's geometry)
    int pendingMaxBlock_ = 0;

    // ---- telemetry ----
    BankTelemetry telemetrySnapshot_;
    std::atomic<uint64_t> jobsCompleted_{0};
    std::atomic<uint64_t> jobsRecycled_{0};
    std::atomic<uint64_t> engineExceptions_{0};

    // ---- helpers ----
    [[nodiscard]] int64_t jobSpanStart(int v, int64_t k) const {
        return inst_[static_cast<std::size_t>(v)].base + k * advance_;
    }
    void quiesce();
    void detachFromPool();
    void bumpProgress() {
        progress_.fetch_add(1, std::memory_order_acq_rel);
        progress_.notify_all();
    }
    bool buildJob(Instance& in, Job& j, int64_t spanStart,
                 int64_t indexValue);
    /// The EXACT readiness readWet() will require for position c on this
    /// instance (R52 fix): true iff the mix would read PRODUCED wet at c,
    /// or c is outside the live grid (served dry BY LAW -- deterministically,
    /// never by a race). A not-yet-recycled or not-yet-produced job yields
    /// FALSE so the offline lane's bounded wait can close the gap (the
    /// original allReady() compared each voice's MAX wetPub across slots:
    /// at a job hand-over the max belonged to the RETIRING job while the
    /// mix reads the NEW one -- a racy dry inside the offline lane, breaking
    /// the §11.4 bit-exact contract. This mirror fixes that.)
    [[nodiscard]] bool readyForMix(const Instance& in, int64_t c) const {
        if (c < in.base) return true;  // before the staggered grid: dry by law
        // R52 fix (the reachability law): a position at or beyond the
        // worker's pacing bound (materialised - W) can NEVER be produced
        // within THIS block -- the curve materialisation already ran (step
        // 2) and will not advance until the next block. Waiting for it
        // would stall the offline lane to its deadline for nothing. The
        // mix serves it dry DETERMINISTICALLY (the bound is a pure function
        // of the block-start position -- two identical block streams dry
        // the same frames, so bit-exactness holds).
        if (c >= streamPos_ - seamX_) return true;  // beyond the pacing
            // bound of this block: dry by law, do not wait
        const int64_t k = (c - in.base) / advance_;
        const int64_t r = c - in.base - k * advance_;
        if (r >= wetLen_) return true;  // (unreachable with overlap; the
                                        // readWet mirror keeps it)
        const Job& j = in.jobs[static_cast<std::size_t>(
            static_cast<int>(k % kJobSlots))];
        const int64_t jIdx = j.index.load(std::memory_order_acquire);
        if (j.dead.load(std::memory_order_acquire)) {
            // R53 (the dead-law refinement): a dead slot is dry-by-law ONLY
            // when it has ADVANCED PAST the wanted window (idx > k — the
            // window was built, emitted and retired; its positions are
            // permanently dry). A dead slot BEHIND the wanted window (the
            // R52 case could not produce it: the wet-grid recycle margin is
            // ~2 s) means the recycle has not built the window yet — the
            // splice grid's recycle trails the death by only one grid cycle
            // (~6.5k frames @48k), so an unpaced drive can reach the read
            // first: NOT ready — the offline lane waits for the recycle,
            // the realtime lane counts the dry honestly.
            if (jIdx > k) return true;
            return false;
        }
        if (jIdx != k) return false;  // the
            // wanted job is dispatched (lookAhead covers e0) but not yet
            // recycled -- WAIT (the worker will publish it)
        if (j.wetPub.load(std::memory_order_acquire) <= c) return false;  // the
            // covering job has not produced up to c -- WAIT
        if (k > 0 && r < seamX_) {
            // inside the seam blend: the predecessor must be produced too
            const Job& prev = in.jobs[static_cast<std::size_t>(
                static_cast<int>((k - 1) % kJobSlots))];
            const int64_t pIdx = prev.index.load(std::memory_order_acquire);
            if (prev.dead.load(std::memory_order_acquire)) {
                // the same dead-law refinement: the dead predecessor is
                // past-the-read only when it advanced past k-1.
                if (pIdx > k - 1) return true;
                return false;
            }
            if (pIdx != k - 1) return false;
            if (prev.wetPub.load(std::memory_order_acquire) <= c) return false;
        }
        return true;
    }

    // ---- pool client (workers) ----
    void enter() override { inflight_.fetch_add(1, std::memory_order_acq_rel); }
    void leave() override {
        if (inflight_.fetch_sub(1, std::memory_order_acq_rel) == 1)
            inflight_.notify_all();
    }
    bool tryRunWork() override;

    void produceJob(Instance& in, Job& j);
    [[nodiscard]] bool readWet(const Instance& in, int64_t c, double& out,
                               bool& seam) const;
    void fillEnvelope(std::vector<double>& curve) const;
    void fillEnvelopeRange(std::vector<double>& curve, int64_t from,
                           int64_t to) const;
};

BankHost::BankHost() {
    // Attached from construction (the async-activation law: a pool worker
    // must be able to run the prepare; the pool threads live only while
    // clients are attached — idle and silent while unprepared).
    BankPool::instance().attach(this);
    attached_.store(true, std::memory_order_release);
}

BankHost::~BankHost() { quiesce(); }

void BankHost::requestActivate(double sampleRate, int maxBlock,
                               const BankConfig& cfg) {
    if (preparedFlag_.load(std::memory_order_acquire)) return;
    if (activatePending_.load(std::memory_order_acquire)) return;
    pendingCfg_ = cfg;  // audio thread: the only writer while unprepared
    pendingRate_ = sampleRate;
    pendingMaxBlock_ = maxBlock;
    // The deterministic activation law: the bank clock (re)starts at the
    // FIRST process() after this request -- the grid's gate is then a fixed
    // offset from the HOST's block stream, not the worker's timing.
    streamLive_ = false;
    activatePending_.store(true, std::memory_order_release);
    BankPool::instance().wake();
}

bool BankHost::buildJob(Instance& in, Job& j, int64_t spanStart,
                         int64_t indexValue) {
    // R53 (the curve-history law): on a RECYCLE the new window's span sits
    // ~kJobSlots*advance ahead of the old one. For the wet-grid engines the
    // shift exceeds the curve length — the new curve is entirely future,
    // the envelope fill + the forward materialisation cover it (the R52
    // law, verbatim). For the varispeed windowed-splice the shift (26,640)
    // is SHORTER than the curve (153,696): the new window's early curve
    // range is ALREADY-STREAMED history — the materialisation cursor is
    // past it and never writes it again — so the recycle COPIES the dying
    // job's curve down by the shift (the runtime glide history the engine
    // must read), and the envelope prefill covers only the future tail.
    // [The copy races nothing: the audio thread's materialisation skips
    // DEAD slots (see step 2), and the re-stamp (dead=false, then index's
    // release) publishes the copy before any new write.]
    // R54 (THE SPLICE CURVE-LENGTH LAW): the curve is sized for the
    // RECYCLE to cover the whole build gap — the splice windows recycle
    // AFTER the previous job's death (the no-holes one-cycle law), at a
    // stream position wetLen + emissionL + kDelayMargin past the OLD span
    // (the death cadence) + the pool's service lag; a curve shorter than
    // that gap leaves a "middle hole" between the copy's coverage and the
    // materialisation's from-boundary — a hole whose position carries the
    // WORKER'S TIMING, inherited by the next generation's copy as a HEAD
    // hole inside the engine's read range: the timing-dependent wet the
    // 2-thread CI exposed (the wrapper's fresh-pair law failed). The
    // sizing is a pure function of the geometry + the STABLE emission
    // latency (the wrapper sets L once, before the stream starts) —
    // deterministic; the allocation happens HERE, on the worker (the law).
    const int64_t curveNeed = curveNeedBound_;
    if (static_cast<int64_t>(j.curve.size()) != curveNeed)
        j.curve.assign(static_cast<std::size_t>(curveNeed), 1.0);
    const int64_t curveLen = static_cast<int64_t>(j.curve.size());
    // R58: the ONE per-engine parameter bag (the collector adapter's
    // buildEngineConfig law, lifted verbatim into bankEngineBag — the
    // jobs' engines and the ADMISSION DRIVE configure from the SAME law,
    // the drive measures the bank's true class).
    pitchlab::EngineConfiguration ecfg = bankEngineBag(cfg_, seamX_);
    const std::string_view id(cfgEngineId_);
    pitchlab::ProcessContext ctx;
    ctx.sampleRate = fs_;
    ctx.channels = 1;
    // R53 (the declared-block law): the pv engines size their OLA
    // accumulators from the declared block bound (accSpan = maxBlock +
    // 2N + H + 512); their finish-mode worst span is the process-mode
    // output lag + 3N ~ 7.9k frames at the defaults — the collector's
    // 4096-frame blocks carried the margin, a 512-frame caller overflows
    // at the finish ("internal accumulator overflow", the measured
    // phaselocked failure). The declared bound is raised to the engines'
    // own finish need (2N + H + 512) — THE PV FAMILY ONLY (the
    // vardelay/varispeed window sizing follows the caller's block; a
    // blanket raise quintupled the vardelay's measured RTF 0.007 ->
    // 0.036 with zero benefit). The ACTUAL feed chunks stay <= the
    // caller's block (the contract: chunks <= the declared max).
    const bool pvFamily = (cfgEngineId_ == "native.pv.classic" ||
                           cfgEngineId_ == "native.pv.phaselocked");
    if (pvFamily) {
        ctx.maxBlockFrames = std::max(maxBlock_, 2 * fftCfg_ + hopCfg_ + 512);
    } else if (cfgEngineId_ == "native.varispeed") {
        // The varispeed's own window class: its raw/filtered sliding
        // windows size from the declared block (maxBlock + 8K + 64); at a
        // 512-frame declaration the compaction churn multiplies the
        // per-call overhead ~5x and the single-thread pool falls behind
        // the emission (the measured 13.2% dry at the gate); the
        // collector's own block class (4096) is the audited shape.
        ctx.maxBlockFrames = std::max(maxBlock_, 4096);
    } else if (cfgEngineId_ == "native.timepitch") {
        // R54: the segment/grain core's compaction class — the same
        // sliding-window churn family as the varispeed (the collector's
        // own harness block 4096 is the audited shape; the psync splice
        // windows are short, the compaction runs per call).
        ctx.maxBlockFrames = std::max(maxBlock_, 4096);
    } else if (cfgEngineId_ == "native.signalsmith") {
        // R54: the library sub-blocks internally (kControlBlock); the
        // caller's block is fine (the collector's pattern).
        ctx.maxBlockFrames = maxBlock_;
    } else {
        ctx.maxBlockFrames = maxBlock_;  // vardelay: the R52 law verbatim
    }
    // R54: the job's INPUT span == the curve's length (the engine's
    // §6.6.1 item-14 contract: curve.frames == totalInputFrames; the
    // splice curve-length law sizes both — the wet-full feed-stop keeps
    // the engine's true consumption bounded by the wet window).
    ctx.totalInputFrames =
        static_cast<pitchlab::FrameCount>(j.curve.size());
    ctx.curve = &j.curveView;
    ctx.realtime = true;  // the pool law: the engine itself never waits
    // R53 (the fill-order law — THE ELEVENTH FIX): the curve composition
    // runs BEFORE configure/prepare so the engine's prepare-time
    // whole-curve scan sees the ENVELOPE bound (the documented law — the
    // R52 code filled AFTER the prepare, so the FIRST build's scan saw the
    // 1.0-assigned buffer and sized its accumulators for rho = 1: the
    // phaselocked's OLA accumulator overflowed at the first finish under a
    // 1.0125 glide; the vardelay survived on its wide margins. The
    // recycled build keeps [the copied runtime history | the envelope
    // tail] — the scan's bound stays correct for both).
    // R54 (THE HISTORY-RING SNAPSHOT — the collector's lane pattern): the
    // recycled window's curve head is the TRUE materialised glide history,
    // snapshotted from the per-instance history ring — NOT the dying job's
    // curve (the R53 copy carried the previous generation's
    // timing-dependent prefill boundary INSIDE the engine's read range:
    // the run-to-run wet divergence the 2-thread CI exposed). The ring is
    // the single continuous record (the materialisation appends every
    // block); the snapshot covers [span, min(span+curveNeed, stream)) —
    // always fully behind the stream for the splice recycle (the death
    // cadence) — and the envelope prefill covers the future tail. The
    // LIVE materialisation continues writing the job's curve beyond the
    // build-time stream (its from-boundary), so every frame the engine
    // ever reads at [0, consumed <= stream-span) is the TRUE value; the
    // prepare-time scan's view of the not-yet-streamed tail is the
    // envelope bound (the collector's prefill philosophy: the scan bounds
    // the worst case — the sizing is a bound, never a value shaper).
    // R55 FIXUP (THE MATERIALISED-BOUND LAW — the glide-crown divergence's
    // root cause, the 2-thread CI's 35,751): the snapshot's "stream" bound
    // is the MATERIELLISED position (materialisedPub), NOT the input
    // frontier. The frontier publishes at step 1 (the input append) while
    // the glide materialisation (the ring append + the live curves' copies)
    // publishes at step 2 — a worker's recycle-buildJob that reads the
    // frontier in the inter-step window snapshots ring positions
    // [materialised, frontier) whose cells are NOT YET WRITTEN (the ring's
    // zero-initialised cells): the curve carries ZEROS, the engine's
    // configure-time whole-curve scan (its own §4.4.1 law — verbatim)
    // rejects them ("curve ratio at frame N is non-finite or non-positive",
    // a CONFIG ERROR), buildJob's catch retires the WHOLE BANK
    // (failedFlag_: no further recycles, no production, the mix serves
    // dry-only) — one render of the fresh pair dies mid-render while its
    // sibling (different worker timing) produces the full wet: the
    // fresh-pair bit-identity law fails on the retargeted glide
    // (bank_glide_crown_both_banks, 35,751 diffs on the loaded CI runner;
    // reproduced locally under CPU load at the same magnitude, the bank
    // dead from ~1/3 into the render). The R54-era window was
    // microsecond-wide and its CI never hit it; R55's wait-loop
    // WAKE-THE-POOL (every 1 ms during the offline waits) + the
    // async-production pendingPump arm raised the worker-claim frequency
    // into the window (the R54 splice-saga lesson's own echo: the loaded
    // 2-thread class exposes what the quiet box cannot). materialisedPub
    // is release-stored AFTER the ring append AND the live curves' copies
    // — the acquire here gives the happens-before: every ring cell at or
    // below it is the TRUE value. The bound is one block behind the
    // frontier at most (the materialisation runs every block): the prefill
    // covers that tail and the LIVE materialisation fills it in — the
    // "every frame the engine ever reads is the TRUE value" law now holds
    // at the build moment too (it already held for the feed — the
    // completion-time wet hashes were bit-identical across every captured
    // divergent pair; the ONLY divergence was the dead bank's dry region).
    {
        const int64_t streamNow =
            in.materialisedPub.load(std::memory_order_acquire);
        const int64_t snapEnd =
            std::min(spanStart + curveLen, streamNow);
        if (spanStart < snapEnd) {
            for (int64_t q = spanStart; q < snapEnd; ++q)
                j.curve[static_cast<std::size_t>(q - spanStart)] =
                    in.histRing_.at(q);
            fillEnvelopeRange(j.curve, snapEnd - spanStart, curveLen);
        } else {
            fillEnvelope(j.curve);  // the future-span build (the wet-grid
                                    // recycle: the span is ahead of the
                                    // stream — the full prefill, the R52 law)
        }
    }
    j.curveView.ratio = j.curve.data();
    j.curveView.frames = static_cast<pitchlab::FrameCount>(j.curve.size());
    j.curveView.sampleRate = fs_;
    try {
        j.engine->configure(ecfg);
        j.engine->prepare(ctx);
        // R55 (THE ENGINE-LEAD LAW): the engine's OWN declared input
        // latency — the async-production pump's producible bound (the
        // wet can never lead the consumed input past it). Read fresh
        // from the engine at every build (the recycled engines report
        // the same value; the WORLD's 10,320, the pv family's OLA lag,
        // the vardelay's E+k — every engine's own emission law).
        engineLead_ = std::max<int64_t>(
            0, j.engine->latency().inputLatencyFrames);
    } catch (...) {
        engineExceptions_.fetch_add(1, std::memory_order_relaxed);
        failedFlag_.store(true, std::memory_order_release);
        bumpProgress();
        return false;
    }
    j.spanStart = spanStart;
    j.consumed = 0;
    j.wetWritten = 0;
    j.finished = false;
    j.completedCounted = false;
    j.failed = false;
    j.wetPub.store(spanStart, std::memory_order_relaxed);
    j.consumedPub.store(spanStart, std::memory_order_relaxed);
    j.busy.store(false, std::memory_order_relaxed);
    j.dead.store(false, std::memory_order_relaxed);
    j.index.store(indexValue, std::memory_order_release);  // identity LAST
    return true;
}

void BankHost::fillEnvelopeRange(std::vector<double>& curve, int64_t from,
                                  int64_t to) const {
    // R53: the range form of the envelope prefill (the recycle's future
    // tail): the NEUTRAL tail (1.0) for the pv family (the shaped-prefill
    // law, see fillEnvelope), the alternating extrema for the
    // vardelay/varispeed (their engines' finish paths are bounded by their
    // own output-latency caps — the probe/test-proven class).
    if (from < 0) from = 0;
    if (to > static_cast<int64_t>(curve.size())) to = static_cast<int64_t>(curve.size());
    if (to <= from) return;
    if (envAlternate_) {
        for (int64_t i = from; i < to; i += 2) {
            curve[static_cast<std::size_t>(i)] = envMax_;
            if (i + 1 < to) curve[static_cast<std::size_t>(i + 1)] = envMin_;
        }
    } else {
        std::fill(curve.begin() + static_cast<std::ptrdiff_t>(from),
                  curve.begin() + static_cast<std::ptrdiff_t>(to), 1.0);
    }
}

void BankHost::fillEnvelope(std::vector<double>& curve) const {
    // The prepare-time whole-curve scan must see a correct bound for any
    // runtime curve (the collector's envelope law), CLAMPED into the
    // engine's declared ratio domain (R53 — the pv family declares ±24 st;
    // the R52 full-domain fill would throw ConfigError at the engines'
    // prepare-time validation). The policy (R53, the collector's
    // prefillCurve law translated):
    //   * vardelay/varispeed: ALTERNATE the extrema (their engines scan
    //     ρ_min and ρ_max cumulatively; their finish paths are bounded by
    //     their own output-latency caps — the probe/test-proven class).
    //   * the pv family: THE SHAPED PREFILL — [envMax for the first N
    //     frames (the FFT size: the scan sees the domain worst, sizing the
    //     AA pre-filter and the accumulator's ρ_max lead) | 1.0 for the
    //     rest (the NEUTRAL horizon)]. The pv engines' finish() advances
    //     their analysis to the SCAN's pEnd horizon (Σρ over the curve);
    //     a domain-wide uniform fill balloons the horizon ~4x past the
    //     runtime's actual extent and the accumulator — sized for the
    //     LOCAL lead, not the total — overflows at the finish (the
    //     measured failure: "internal accumulator overflow" at the first
    //     2 s window's finish). The collector dodged this with
    //     live-scoped envelopes (its runtime ≈ its prefill); the shaped
    //     prefill is the choir's honest equivalent — the sizing at the
    //     worst, the horizon at the truth.
    const std::size_t n = curve.size();
    if (envAlternate_) {
        for (std::size_t i = 0; i < n; i += 2) {
            curve[i] = envMax_;
            if (i + 1 < n) curve[i + 1] = envMin_;
        }
    } else if (cfgEngineId_ == "native.pv.phaselocked") {
        // The phaselocked engine's prepare scan is VALIDATION-ONLY (no
        // rho_max accumulation — its duration-preserving-by-construction
        // synthesis needs no AA sizing), and its OLA accumulators are
        // grid-fixed (no rho scaling): the ALL-NEUTRAL prefill is the
        // honest bound (a domain-head would advance its analysis phases
        // through the extreme region for no sizing benefit — the measured
        // overflow class this law closes).
        std::fill(curve.begin(), curve.end(), 1.0);
    } else {
        const std::size_t head = std::min<std::size_t>(
            n, static_cast<std::size_t>(fftCfg_));
        std::fill(curve.begin(), curve.begin() + static_cast<std::ptrdiff_t>(head),
                  envMax_);
        std::fill(curve.begin() + static_cast<std::ptrdiff_t>(head), curve.end(), 1.0);
    }
}

bool BankHost::prepare(double sampleRate, int maxBlock, const BankConfig& cfg) {
    // Main thread OR a pool worker (the async-activation law). Everything
    // allocated here is bank-private; the audio thread only reads published
    // atomics (the cross-thread discipline at the file top).
    prepared_ = false;
    preparedFlag_.store(false, std::memory_order_release);
    warm_ = false;
    if (!(sampleRate > 0.0) || maxBlock <= 0) return false;
    if (cfg.instances < 1 || cfg.instances > kMaxBankVoices) return false;
    const pitchlab::EngineDescriptor* desc =
        exteng::registry().findById(cfg.engineId ? cfg.engineId : "native.vardelay");
    if (desc == nullptr) return false;
    // R55: THE SUPPORTED-RATE LAW — an engine that declares an exact
    // supported-rate list (native.world: 44100/48000/88200/96000, the
    // WORLD analysis's validated set) rejects the prepare CLEANLY at
    // any other rate: the bank stays inert (the wrapper treats an
    // unprepared bank as the dry/core path — the async-activation
    // failure path never even engages; a ConfigError throw from the
    // engine's own configure would arrive per-JOB, far too late).
    if (!desc->capabilities.supportedSampleRates.empty()) {
        bool rateOk = false;
        for (uint32_t r : desc->capabilities.supportedSampleRates)
            if (std::llround(sampleRate) == static_cast<long>(r)) {
                rateOk = true;
                break;
            }
        if (!rateOk) return false;
    }

    fs_ = sampleRate;
    maxBlock_ = maxBlock;
    // R58: THE GENERAL ADMISSION LAW (the owner's stutter report's root
    // cause — the measured 96 k collapse: pv.classic 16 active voices =
    // 84% dry, 1170 starve events, RTF 1.02 on the 2-core sandbox; the
    // always-16 instance count saturates the pool on every machine the
    // per-instance RTF cannot carry, and the realtime lane's dry fallback
    // IS the audible stutter). The FIRST prepare of each engine runs the
    // 1-instance calibration drive (the bank's OWN preset bag, the
    // activation worker — absorbed by the warm-up), the cap = the same
    // 1.44x safety law (capFromRtf), and EVERY bank's instance count
    // clamps to it (a voice over the cap stays on bank 0 — the frozen
    // core's path, never a fault; the wrapper's banner displays N/16 —
    // the no-silent-fallback law). WORLD keeps its own R57 law
    // (engineInstanceCap delegates to worldInstanceCap; this drive is a
    // no-op for it — its calibration lives at setupProcessing). An
    // explicit pin (tests/tools) always wins: the determinism contract.
    (void)calibrateEngineAdmission(cfg.engineId ? cfg.engineId
                                                : "native.vardelay",
                                   sampleRate, cfg);
    instances_ = std::min(cfg.instances,
                          engineInstanceCap(cfg.engineId
                                                ? cfg.engineId
                                                : "native.vardelay"));
    activeVoices_ = instances_;
    cfgEngineId_.assign(cfg.engineId ? cfg.engineId : "native.vardelay");
    fftCfg_ = cfg.fftSize > 0 ? cfg.fftSize : 2048;
    hopCfg_ = cfg.hopSize > 0 ? cfg.hopSize : 512;
    excursionCfg_ = (std::isfinite(cfg.excursionSeconds) && cfg.excursionSeconds > 0.0)
                        ? cfg.excursionSeconds
                        : 0.10;
    tpModeCfg_ = (cfg.timepitchMode >= 0 && cfg.timepitchMode <= 3)
                     ? cfg.timepitchMode
                     : 2;
    tpWindowCfg_ = cfg.timepitchWindowFrames > 0 ? cfg.timepitchWindowFrames
                                                 : 2048;
    ssPresetCfg_ = cfg.signalsmithPreset == 1 ? 1 : 0;
    worldF0Cfg_ = cfg.worldF0Method == 1 ? 1 : 0;
    worldFormantCfg_ =
        (std::isfinite(cfg.worldFormantRatio) && cfg.worldFormantRatio > 0.0)
            ? cfg.worldFormantRatio
            : 1.0;
    cfg_ = cfg;  // R58: the ONE config source (bankEngineBag's law)
    activationGate_ = static_cast<int64_t>(kActivationGateSeconds * fs_);
    if (activationGate_ < static_cast<int64_t>(maxBlock_) * 4)
        activationGate_ = static_cast<int64_t>(maxBlock_) * 4;

    // ---- THE PER-ENGINE GEOMETRY TABLE (the collector's chainGeometry
    // law, mirrored; Λ itself comes from exteng::bankLatencyFrames — ONE
    // law, the wrapper and the kernel share it). -------------------------
    const std::string_view id(desc->info.id);
    // R54: the MODE-SCOPED duration law — native.timepitch's descriptor
    // field stays Preserving (the collector's own frozen declaration; the
    // §6.6 amendment is mode-scoped: fixed/adaptive Preserving,
    // pitch_synced/pitch_formant RateFollowing). The kernel reads the MODE.
    spliceMode_ = (desc->capabilities.duration ==
                   pitchlab::DurationBehaviour::RateFollowing) ||
                  (id == "native.timepitch" && tpModeCfg_ >= 2);
    envAlternate_ = true;  // the default prefill policy (the collector's
                           // prefillCurve: vardelay/varispeed alternate)
    // The runtime-curve domain: the engine's declared ratio range, further
    // capped by the varispeed envelope preset (the R53 scoping decision).
    envMin_ = desc->capabilities.minRatio > 0.0 ? desc->capabilities.minRatio
                                                 : kEnvMinRatio;
    envMax_ = desc->capabilities.maxRatio > 0.0 ? desc->capabilities.maxRatio
                                                 : kEnvMaxRatio;
    double envelopeSt = 48.0;
    if (std::isfinite(cfg.envelopeSemitones) && cfg.envelopeSemitones > 0.0)
        envelopeSt = cfg.envelopeSemitones;
    if (id == "native.vardelay") {
        double w = cfg.crossfadeFrames;
        if (!std::isfinite(w) || w < 0.0) w = 2048.0;
        wetLen_ = std::max<int64_t>(1024, static_cast<int64_t>(kBankSegmentSeconds * fs_));
        seamX_ = std::min<int64_t>(static_cast<int64_t>(w), wetLen_ / 4);
        jobInputLen_ = wetLen_;
        pacingLead_ = seamX_;  // the fade-before lookahead (W)
    } else if (id == "native.pv.classic" || id == "native.pv.phaselocked") {
        // The pv wet-grid: the seam is the FFT size N (the collector's law —
        // the engines have no crossfade of their own; the seam blend is the
        // job-splice equal-power crossfade), Λ = N + H + 96. The prefill is
        // the UNIFORM max (pv.classic's whole-curve ρ_max scan — the
        // collector's prefillCurve policy for the pv family).
        const int64_t n = cfg.fftSize > 0 ? cfg.fftSize : 2048;
        wetLen_ = std::max<int64_t>(1024, static_cast<int64_t>(kBankSegmentSeconds * fs_));
        seamX_ = std::min<int64_t>(n, wetLen_ / 4);
        jobInputLen_ = wetLen_;
        pacingLead_ = 0;  // the collector: pv paces at the consumption edge
        envAlternate_ = false;
    } else if (id == "native.timepitch" && tpModeCfg_ >= 2) {
        // R54: the timepitch psync/fd WINDOWED-SPLICE geometry (the
        // collector's Task-33 continuation correction, mirrored): the
        // MC90 rate-following production cannot run on the flat grid —
        // short output windows, 15 ms splices, the rate-following read
        // INSIDE each window. The window floor holds the streaming pYIN
        // tracker's warm-up (2*trackerWin + 4*pMax); engineLatIn = the
        // engine's own §6.6.1 item-10 composition incl. the MEASURED
        // tracker lag + release margin. The envelope is engine-domain
        // capped (0.25..4.0 — the descriptor's own law) and preset-scoped
        // (the varispeed R53 law).
        constexpr int kResamplerK = 16;  // §7 Standard half-width (frozen)
        const double pMax = std::floor(fs_ / 50.0);
        const int64_t lamTr =
            pitchlab::analysis::trackerLagFrames(fs_, pMax, 4);
        const int64_t releaseMargin =
            pitchlab::analysis::trackerReleaseMargin(fs_, pMax);
        const int64_t engineLatIn = static_cast<int64_t>(2.0 * pMax) +
                                    2 * kResamplerK + 128 + lamTr +
                                    releaseMargin;
        const int64_t trackerWin =
            pitchlab::analysis::analysisStftFrames(fs_);
        wetLen_ = std::max<int64_t>(
            std::llround(kVarispeedWindowSeconds * fs_),
            2 * trackerWin + 4 * static_cast<int64_t>(pMax));
        seamX_ = std::max<int64_t>(
            8, std::llround(kVarispeedCrossfadeSeconds * fs_));
        envMax_ = std::min(envMax_, std::exp2(envelopeSt / 12.0));
        jobInputLen_ = engineLatIn +
                       static_cast<int64_t>(std::ceil(
                           static_cast<double>(wetLen_) * envMax_)) +
                       kKernelMargin + kLatencySafety;
        pacingLead_ = 0;  // self-paced (the splice class)
        envAlternate_ = false;  // the collector's prefillCurve: timepitch
                                // scans r_max (the uniform policy; the
                                // alternate is the vardelay/varispeed law)
    } else if (id == "native.timepitch") {
        // R54: the timepitch fixed/adaptive WET-GRID (the collector's
        // host-path law): the seam is the window N; Λ = N + 2K + 256 (the
        // whole-window production-delay bound — the engine's offline N/2 +
        // Hs + 2K + 64 is the zero-pad schedule, NOT the realtime delay)
        // + the R54 read-tail term (exteng::bankLatencyFrames).
        const int64_t n = std::min<int64_t>(
            std::max<int64_t>(tpWindowCfg_, 64), 16384);
        wetLen_ = std::max<int64_t>(1024, static_cast<int64_t>(kBankSegmentSeconds * fs_));
        seamX_ = std::min<int64_t>(n, wetLen_ / 4);
        jobInputLen_ = wetLen_;
        pacingLead_ = 0;
    } else if (id == "native.signalsmith") {
        // R54: the TIME-ALIGNED wet-grid (the collector's world/signalsmith
        // pattern): the job's INPUT span extends beyond the wet window by
        // the library's own latency bound, so every wet frame is producible
        // from process() with REAL input — finish() is never needed (the
        // feed loop's wet-full stop + the consumed bound order it). The
        // seam is the latency bound's quarter cap (the collector's law).
        const int64_t engineLat = pitchlab::signalsmithLatencyBoundFrames(fs_, ssPresetCfg_);
        wetLen_ = std::max<int64_t>(1024, static_cast<int64_t>(kBankSegmentSeconds * fs_));
        seamX_ = std::min<int64_t>(engineLat, wetLen_ / 4);
        jobInputLen_ = wetLen_ + engineLat;
        pacingLead_ = 0;
        envAlternate_ = false;  // the uniform-max prefill (the collector's
                                // prefillCurve: signalsmith scans r_max)
    } else if (id == "native.world") {
        // R55: THE DEEP BANK — the WORLD vocoder (the collector's
        // world/signalsmith chainGeometry branch, mirrored): WET-GRID,
        // duration-preserving, TIME-ALIGNED — the job's INPUT span extends
        // beyond the wet window by the engine's own declared L, so every
        // wet frame a job owes is producible from process() with REAL
        // input — the engine's finish() flush (which for native.world
        // would have to wait for its internal chunk pool on the calling
        // thread) is never needed. The seam is the engine's ANALYSIS CHUNK
        // (worldChunkFrames — the collector's law; the engine joins its
        // own chunks with a 10 ms raised-cosine crossfade inside the wet
        // span, the kernel's job-splice crossfade rides at the chunk
        // boundary). The engine's internal chunk pool (the WorldPool —
        // process-wide, hardware-2 capped at 8) parallelises the
        // CheapTrick/D4C frame parts INSIDE a chunk with a FIXED 4-part
        // partition (core-count-independent determinism — the audited
        // WORLD law, inherited verbatim by the verbatim move); the kernel
        // pool drives the JOB grid (2 slots per instance). The prefill is
        // the uniform-max class (the collector's prefillCurve: world is
        // not in the alternate list — it scans r_max at the prepare-time
        // whole-curve bound).
        const int64_t engineLat =
            pitchlab::worldLatencyFrames(fs_, worldF0Cfg_ == 1);
        wetLen_ = std::max<int64_t>(1024, static_cast<int64_t>(kBankSegmentSeconds * fs_));
        seamX_ = std::min<int64_t>(pitchlab::worldChunkFrames(fs_), wetLen_ / 4);
        jobInputLen_ = wetLen_ + engineLat;
        pacingLead_ = 0;
        envAlternate_ = false;  // the uniform-max prefill (the collector's
                                // prefillCurve: world scans r_max)
    } else if (spliceMode_) {
        // The windowed-splice geometry (varispeed — the collector's §4.2):
        // short output windows O, 15 ms splices, the rate-following read
        // INSIDE each window; the job's input span covers the window's
        // envelope-scoped read reach. The engine self-paces (no adapter
        // pacing — the input-arrival bound is the pacing).
        const int64_t windowO = std::max<int64_t>(
            64, std::llround(kVarispeedWindowSeconds * fs_));
        seamX_ = std::max<int64_t>(8,
                     std::llround(kVarispeedCrossfadeSeconds * fs_));
        wetLen_ = windowO;
        envMax_ = std::min(envMax_, std::exp2(envelopeSt / 12.0));
        jobInputLen_ = static_cast<int64_t>(
                           std::ceil(static_cast<double>(windowO) * envMax_)) +
                       kKernelMargin + kLatencySafety;
        pacingLead_ = 0;
    } else {
        return false;  // an engine with no geometry table entry yet (R54+)
    }
    advance_ = wetLen_ - seamX_;
    if (advance_ <= 0) return false;
    // Λ — the single law (exteng::bankLatencyFrames; the geometry inputs
    // pass straight through from the config).
    exteng::BankGeometryIn gin;
    gin.crossfadeFrames = cfg.crossfadeFrames;
    gin.fftSize = cfg.fftSize;
    gin.hopSize = cfg.hopSize;
    gin.envelopeSemitones = cfg.envelopeSemitones;
    gin.maxBlockFrames = maxBlock_;  // the R54 emission read-tail term
                                     // (the pv seam band's fix — the Λ law
                                     // carries the whole story; see
                                     // exteng.cpp's composition block)
    const int64_t lat = exteng::bankLatencyFrames(cfg.engineId, gin, fs_);
    if (lat <= 0) return false;
    latency_ = lat;
    emissionL_ = latency_;  // the wrapper corrects via setEmissionLatency
    // R54: the splice curve-need bound (THE CURVE-LENGTH LAW — the single
    // sizing constant the recycled curves, the job input spans and the
    // history ring share; computed BEFORE the first buildJob).
    curveNeedBound_ =
        std::max<int64_t>(jobInputLen_,
                          spliceMode_ ? (wetLen_ + emissionL_ + kDelayMargin +
                                         kHistoryLag)
                                      : jobInputLen_);
    wetGainCur_ = 1.0;
    wetGainTarget_.store(1.0, std::memory_order_relaxed);
    wetGainStep_ = 1.0 / std::max(1.0, kWetGainRampSeconds * fs_);

    // The shared input ring: the retention span covers the stagger spread +
    // the job INPUT span + the emission lag + the delay margin + block
    // slack (R53: jobInputLen_, not wetLen_ — the splice jobs read further
    // ahead than their wet windows).
    const int64_t inCap =
        2 * std::max<int64_t>(jobInputLen_,
                              spliceMode_ ? (wetLen_ + emissionL_ +
                                             kDelayMargin + kHistoryLag)
                                          : jobInputLen_) +
        emissionL_ + kDelayMargin + 2 * maxBlock_ + 4096;
    inRing_.allocate(inCap);

    // The wet ring: production runs ahead of the (delayed) emission reads by
    // at most emissionL + delay margin + block + pacing lead (the
    // collector's Λ-sized lane law, kept verbatim).
    const int64_t wetCap = emissionL_ + kDelayMargin + maxBlock_ + seamX_ + 4096;

    inst_.reset(new Instance[static_cast<std::size_t>(instances_)]());
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        // §11.3 stagger law, ON TOP of the activation gate: the grid opens
        // at the fixed gate; the per-instance stagger spreads the seams.
        in.base = activationGate_ + (v * advance_) / instances_;
        // R54: the per-instance glide-history ring (the snapshot source
        // for the recycled splice windows' curve heads — the collector's
        // lane pattern). The capacity covers the build gap (the death
        // cadence + the service lag) with the curve-length law's margin.
        in.histRing_.allocate(curveNeedBound_ + kDelayMargin +
                              4 * maxBlock_ + 4096);
        for (int s = 0; s < kJobSlots; ++s) {
            Job& j = in.jobs[static_cast<std::size_t>(s)];
            // R53: the curve spans the job's INPUT span (the wet-grid's
            // input span == its wet span; the splice job's is the
            // envelope-scoped read reach — the collector's split).
            j.curve.assign(static_cast<std::size_t>(jobInputLen_), 1.0);
            j.curveView.ratio = j.curve.data();
            j.curveView.frames = static_cast<pitchlab::FrameCount>(
                j.curve.size());  // R54: the per-slot size (the resize law)
            j.curveView.sampleRate = fs_;
            j.wet.allocate(wetCap);
            j.engine = exteng::makeEngine(cfg.engineId);
            if (!j.engine) return false;
        }
    }
    // [R52: the streamPos_/inFrontier_ resets REMOVED -- the worker MUST
    // NOT write them (the audio thread advances the bank clock through the
    // pre-activation blocks; a worker-side reset raced those increments).
    // The ring content before the prepared moment is simply absent; the
    // grid reads from the gate, and the offline lane's prepare-wait (see
    // process()) guarantees preparedPos <= gate on the deterministic lane.]
    failedFlag_.store(false, std::memory_order_release);
    detached_.store(false, std::memory_order_release);
    telemetrySnapshot_ = BankTelemetry{};
    jobsCompleted_.store(0, std::memory_order_relaxed);
    jobsRecycled_.store(0, std::memory_order_relaxed);
    engineExceptions_.store(0, std::memory_order_relaxed);
    // R55: the starvation telemetry's state — the warm horizon (the same
    // law as warm_) and the per-voice dry-run trackers start clean.
    warmHorizon_ = activationGate_ + latency_ + wetLen_ / 4;
    for (int v = 0; v < kMaxBankVoices; ++v) mixPrevDry_[v] = false;

    // The initial jobs (0 and 1) per instance — main thread, allocation OK.
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        for (int64_t k = 0; k < kJobSlots; ++k) {
            Job& j = in.jobs[static_cast<std::size_t>(k % kJobSlots)];
            if (!buildJob(in, j, jobSpanStart(v, k), k)) return false;
            in.desired[static_cast<std::size_t>(k % kJobSlots)]
                .store(k, std::memory_order_relaxed);
        }
        in.glideCur = 1.0;
        in.glideTarget = 1.0;
        in.hasGlide = false;
        in.materialised = 0;
        in.materialisedPub.store(0, std::memory_order_release);
        in.surface = VoiceSurface{};
    }

    prepared_ = true;
    preparedFlag_.store(true, std::memory_order_release);
    return true;
}

void BankHost::applyVoice(int v, const VoiceSurface& s) {
    if (!prepared_ || v < 0 || v >= instances_) return;
    Instance& in = inst_[static_cast<std::size_t>(v)];
    in.surface = s;
    // R53 (the domain-clamp law): a ratio the engine cannot render (the
    // choir's reachable ±72.55 st vs the engines' declared domains, or a
    // preset-tightened varispeed envelope) sings at the domain EDGE —
    // counted, never a fault (the collector's slack law; the glide machine
    // keeps its own unclamped state so the voice re-enters the domain the
    // moment the recipe brings it back).
    const bool clamped = s.ratio < envMin_ || s.ratio > envMax_;
    if (clamped) telemetrySnapshot_.clampEvents++;
    if (!in.hasGlide) {
        in.glideCur = s.ratio;  // a fresh voice starts AT its target
        in.hasGlide = true;
    } else {
        in.glideTarget = s.ratio;
    }
}

void BankHost::process(const float* in0, float* outL, float* outR, int n) {
    // The deterministic activation law, audio-thread side: the bank clock
    // starts at THIS call (the first process() after the request -- the
    // request's own block). Pre-activation blocks advance the clock (the
    // gate is a fixed offset from them); their input is NOT ringed (the
    // grid never reads before the gate).
    if (!streamLive_) {
        streamPos_ = 0;
        inFrontier_.store(0, std::memory_order_release);
        streamLive_ = true;
    }
    // 0) THE ACTIVATION WAIT, moved to the very top (the deterministic
    // gate's other half -- the R52 second fix): the OFFLINE lane holds
    // EVERY block (from the request's own block) until the worker's
    // prepare has published. This makes the ring's first written position
    // a DETERMINISTIC function of the block stream (block 0 of the bank
    // clock): the append below runs on a prepared bank from the very
    // first block, the grid reads from the fixed gate, and two identical
    // block streams produce bit-identical wet. (The wait previously lived
    // in step 5, AFTER the prepared-return -- a not-yet-prepared bank
    // returned before ever waiting, so the ring's start position raced
    // the worker's prepare completion.)
    if (!realtimeLane_.load(std::memory_order_acquire) && !prepared_) {
        if (activatePending_.load(std::memory_order_acquire) ||
            !preparedFlag_.load(std::memory_order_acquire)) {
            const auto deadline0 = std::chrono::steady_clock::now() +
                                   std::chrono::milliseconds(kOfflineWaitMaxMs);
            while (!preparedFlag_.load(std::memory_order_acquire)) {
                if (std::chrono::steady_clock::now() >= deadline0) break;
                telemetrySnapshot_.offlineWaits++;
                // R53 fix (the timed-wait law): std::atomic::wait has NO
                // timeout — the deadline was checked only BETWEEN waits, so
                // a pool that went idle (no further progress bumps) parked
                // the offline lane FOREVER (the varispeed grid's long idle
                // windows between job cycles exposed it). The offline lane
                // MAY block (the two-lane law) — a bounded 1 ms poll is the
                // honest primitive; the realtime lane never waits at all.
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
    }
    if (!prepared_ || n <= 0) {
        if (n > 0) {
            streamPos_ += n;
            inFrontier_.store(streamPos_, std::memory_order_release);
        }
        return;
    }
    const bool failed = failedFlag_.load(std::memory_order_acquire);

    // ---- 1) input ring append (bounded by the retention floor) -----------
    {
        // floor = min(live jobs' consumedPub, emissionFloor − delay margin)
        int64_t floor = streamPos_ - emissionL_ - kDelayMargin;
        for (int v = 0; v < instances_; ++v) {
            for (int s = 0; s < kJobSlots; ++s) {
                const Job& j = inst_[static_cast<std::size_t>(v)]
                                   .jobs[static_cast<std::size_t>(s)];
                const int64_t idx = j.index.load(std::memory_order_relaxed);
                if (idx < 0) continue;
                floor = std::min(floor, j.consumedPub.load(std::memory_order_relaxed));
            }
        }
        int64_t room = inRing_.capacity() - (streamPos_ - floor);
        if (room > 0) {
            const int64_t take = std::min<int64_t>(n, room);
            double* dst = inRing_.writeAt(streamPos_);
            const int64_t cont = inRing_.contiguous(streamPos_, take);
            for (int64_t i = 0; i < cont; ++i)
                dst[i] = static_cast<double>(in0[i]);
            for (int64_t i = cont; i < take; ++i)
                inRing_.at(streamPos_ + i) = static_cast<double>(in0[i]);
        }
        // A defensive overflow (room <= 0: every job stalled far behind the
        // pacing bound) skips the append — the engines re-offer next block.
    }
    const int64_t p = streamPos_;
    streamPos_ += n;
    inFrontier_.store(streamPos_, std::memory_order_release);

    // ---- 2) glide materialisation (per voice, into covering jobs) --------
    // R54: THE HISTORY RING IS THE PRIMARY RECORD — the glide values are
    // materialised ONCE per instance into the per-instance ring (the
    // collector's lane pattern), and the LIVE jobs' curves are filled FROM
    // the ring (a plain copy — the same values, the same order). The ring
    // is the snapshot source for the recycled windows' curve heads (the
    // R53 per-job copy carried the previous generation's timing-dependent
    // prefill boundary — the 2-thread CI's wet divergence; see buildJob).
    // Bounded per block (n doubles), allocation-free: the audio-thread law.
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        if (!in.hasGlide) continue;
        const bool gliding = in.glideCur != in.glideTarget;
        const double target = in.glideTarget;
        double cur = in.glideCur;
        const int64_t m = in.materialised;
        const int64_t upto = streamPos_;
        // R53 (the domain-clamp law, write side): the WRITTEN value is
        // clamped into the engine's domain (a voice beyond the edge sings
        // at the edge); the glide state itself stays raw so the voice
        // re-enters the domain the moment the recipe returns it.
        const double lo = envMin_, hi = envMax_;
        // (a) the ring append [m, upto) — the primary record
        for (int64_t q = m; q < upto; ++q) {
            const double c = cur < lo ? lo : (cur > hi ? hi : cur);
            in.histRing_.at(q) = c;
            if (gliding) cur = target + (cur - target) * kGlideMult;
        }
        // (b) the live jobs' curves — copies from the ring
        for (int s = 0; s < kJobSlots; ++s) {
            Job& j = in.jobs[static_cast<std::size_t>(s)];
            const int64_t idx = j.index.load(std::memory_order_acquire);
            if (idx < 0) continue;
            // R53: a DEAD slot's curve is frozen — never materialised.
            if (j.dead.load(std::memory_order_acquire)) continue;
            const int64_t span = j.spanStart;  // stable while live (the
                                               // death/re-stamp ordering)
            const int64_t from = std::max(m, span);
            // R53: the curve covers the job's INPUT span; R54: the splice
            // curve-length law sizes the recycled curves beyond it — the
            // per-slot size is the bound.
            const int64_t to = std::min(
                upto, span + static_cast<int64_t>(j.curve.size()));
            if (to <= from) continue;
            double* curve = j.curve.data();
            for (int64_t q = from; q < to; ++q)
                curve[static_cast<std::size_t>(q - span)] =
                    in.histRing_.at(q);
        }
        in.glideCur = cur;
        in.materialised = upto;
        in.materialisedPub.store(upto, std::memory_order_release);
    }

    // ---- 3) job grid maintenance (death + desired indices) ----------------
    const int64_t e0 = streamPos_ - emissionL_;  // the emission content start
    emissionFloor_.store(e0, std::memory_order_release);
    // R52 (the seam-transit law): the dispatch looks ONE FULL SECOND beyond
    // the emission window -- the worker performs the next job's RECYCLE
    // (the engine's ~ms configure+prepare) comfortably before the mix
    // reaches the seam, so the realtime lane's only fallback source is a
    // genuinely saturated pool (the admission law), never the recycle
    // latency itself. [The delivery CI's 4-vCPU --gate-hard 2 measured
    // 320 dry voice-frames clustered at the 2 s seam transits without
    // this lead; with it the recycle completes ~1 s ahead of the read.
    // The offline lane is unaffected: the wait still pins the wet to the
    // same deterministic gate.]
    const int64_t lookAhead =
        streamPos_ + std::max<int64_t>(latency_ + 2 * kKernelMargin,
                                       static_cast<int64_t>(fs_));
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        for (int s = 0; s < kJobSlots; ++s) {
            Job& j = in.jobs[static_cast<std::size_t>(s)];
            const int64_t idx = j.index.load(std::memory_order_relaxed);
            if (idx < 0) continue;
            if (!j.dead.load(std::memory_order_relaxed) &&
                e0 - kDelayMargin >= j.spanStart + wetLen_) {
                // The job's whole wet span (incl. its seam tail) is emitted.
                // [R52 fix -- THE ROOT CAUSE of the offline stall: the
                // original collector condition was e0 >= span + wetLen, but
                // THIS kernel's mix reads at the DELAYED positions
                // c = e0 - delaySamples (the choir's base delays, up to
                // kDelayMargin): a job whose span end the undelayed e0
                // passed could STILL be inside a delayed seam read. Killing
                // it there orphaned the blend (the readWet predecessor
                // vanished mid-seam) and the offline wait then blocked on
                // the dead predecessor until every block's deadline. The
                // margin moves death past the LAST possible delayed read.]
                j.dead.store(true, std::memory_order_release);
            }
            int64_t want = idx;
            while (jobSpanStart(v, want + kJobSlots) <= lookAhead) {
                want += kJobSlots;
            }
            if (want > idx) {
                in.desired[static_cast<std::size_t>(s)]
                    .store(want, std::memory_order_release);
            }
        }
    }

    // ---- 4) dispatch -------------------------------------------------------
    BankPool::instance().wake();

    // ---- 5) the offline lane's bounded wait --------------------------------
    const bool realtime = realtimeLane_.load(std::memory_order_acquire);
    if (!realtime && !failed) {
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(kOfflineWaitMaxMs);
        // (5a -- the activation wait -- was moved to the top of this
        // function: see step 0. The wait below is the WET wait only.)
        // allReady(): every position this block's mix will read (per active
        // voice, over the delayed read window) is ready per readyForMix()
        // -- probing the window ends AND every grid boundary (span start,
        // seam start, span end) inside it, the monotone breakpoints of the
        // readiness function. (The R52 fix: readiness is per-POSITION, not
        // per-voice-max -- see readyForMix.)
        auto allReady = [&]() {
            if (failedFlag_.load(std::memory_order_acquire)) return true;
            for (int v = 0; v < activeVoices_; ++v) {
                const Instance& in = inst_[static_cast<std::size_t>(v)];
                const int64_t d =
                    static_cast<int64_t>(in.surface.delaySamples);
                const int64_t cLo = e0 - d;
                const int64_t cHi = e0 + (n - 1) - d;
                if (cHi < 0 || cLo >= p) continue;  // nothing read this block
                const int64_t lo = std::max<int64_t>(cLo, 0);
                const int64_t hi = std::min<int64_t>(cHi, p - 1);
                if (!readyForMix(in, lo) || !readyForMix(in, hi)) return false;
                const int64_t kFirst =
                    lo > in.base ? (lo - in.base) / advance_ : 0;
                for (int64_t k = kFirst;; ++k) {
                    const int64_t span = in.base + k * advance_;
                    if (span > hi) break;
                    if (span >= lo && !readyForMix(in, span)) return false;
                    const int64_t seamStart = span + seamX_;
                    if (seamStart >= lo && seamStart <= hi &&
                        !readyForMix(in, seamStart))
                        return false;
                    const int64_t spanEnd = span + wetLen_ - 1;
                    if (spanEnd >= lo && spanEnd <= hi &&
                        !readyForMix(in, spanEnd))
                        return false;
                }
            }
            return true;
        };
        while (!allReady()) {
            if (std::chrono::steady_clock::now() >= deadline) break;
            // R55: WAKE THE POOL (the async-production law — the same fix
            // as the per-position wait below): the async engines' emission
            // pump claims run on the workers; this pre-probe holds the
            // feed thread and must not dead against its own production.
            BankPool::instance().wake();
            telemetrySnapshot_.offlineWaits++;
            // R53 fix (the timed-wait law — see the activation wait above):
            // the bounded poll replaces the timeoutless atomic wait; the
            // deadline is now ALWAYS enforced.
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    // ---- 6) the mix (FIX ORDER: instance ascending, sample ascending) ----
    // R53: the wet-gain ramp advances per frame (linear toward the atomic
    // target at kWetGainRampSeconds); at the untouched default the gain is
    // EXACTLY 1.0 for every frame — the multiply is bit-neutral and the
    // R52 lockstep record holds verbatim.
    {
        const double target = wetGainTarget_.load(std::memory_order_relaxed);
        if (wetGainCur_ != target) {
            const double step = wetGainStep_ * static_cast<double>(n);
            wetGainCur_ = wetGainCur_ < target
                              ? std::min(target, wetGainCur_ + step)
                              : std::max(target, wetGainCur_ - step);
        }
    }
    const double gBank = wetGainCur_;
    if (failed) {
        // Dry-only at each voice's position (the retire law's end state).
        // The bank gain gBank multiplies the whole contribution (wet and
        // fallback alike — x*1.0 is bit-exact, the untouched default).
        for (int v = 0; v < activeVoices_; ++v) {
            const Instance& in = inst_[static_cast<std::size_t>(v)];
            if (!in.surface.active) continue;
            const double gL = in.surface.gainL, gR = in.surface.gainR;
            const int64_t d = static_cast<int64_t>(in.surface.delaySamples);
            for (int i = 0; i < n; ++i) {
                const int64_t c = (e0 + i) - d;
                if (c < activationGate_ || c >= p) continue;  // pre-gate: skip
                outL[i] += static_cast<float>(inRing_.at(c) * gL * gBank);
                outR[i] += static_cast<float>(inRing_.at(c) * gR * gBank);
                telemetrySnapshot_.dryFallbackVoiceFrames++;
            }
        }
        telemetrySnapshot_.failed = true;
        return;
    }
    for (int v = 0; v < activeVoices_; ++v) {
        const Instance& in = inst_[static_cast<std::size_t>(v)];
        if (!in.surface.active) continue;
        const double gL = in.surface.gainL, gR = in.surface.gainR;
        const int64_t d = static_cast<int64_t>(in.surface.delaySamples);
        for (int i = 0; i < n; ++i) {
            const int64_t c = (e0 + i) - d;
            // the activation gate: no wet content before the fixed gate
            // (deterministic skip -- the bank's clock-zero zone)
            if (c < activationGate_ || c >= p) continue;
            double wet = 0.0;
            bool seam = false;
            // R54 (THE PER-POSITION OFFLINE WAIT — the residual
            // nondeterminism's fix): the R52/R53 allReady pre-probe
            // verified only the monotone BREAKPOINTS of the readiness
            // function; the retire/adopt boundary and the production
            // frontier can leave a mid-window position unready at the mix
            // moment — a TIMING-DEPENDENT dry (the 2-thread CI's fresh-
            // pair divergence: identical wet content, different dry
            // positions). The OFFLINE lane now retries the position
            // (bounded by the same 10 s deadline class) until the wet
            // arrives OR readyForMix declares it dry-by-law (the
            // deterministic law positions — never waited on); the
            // REALTIME lane is untouched (never waits, counts the dry —
            // the two-lane law verbatim).
            bool got = readWet(in, c, wet, seam);
            if (!got && !realtime && !failed) {
                const auto deadline = std::chrono::steady_clock::now() +
                                      std::chrono::milliseconds(
                                          kOfflineWaitMaxMs);
                while (!got) {
                    if (readyForMix(in, c)) break;  // dry by LAW — the
                                                    // wait cannot close it
                    if (std::chrono::steady_clock::now() >= deadline) break;
                    // R55: WAKE THE POOL — the async engines' emission
                    // pump claims run on the workers; without the wake a
                    // frozen input frontier (this wait holds the only
                    // feed thread) leaves the outstanding chunks unclaimed
                    // and the wait deadlocks against itself (the measured
                    // WORLD stall's second half).
                    BankPool::instance().wake();
                    telemetrySnapshot_.offlineWaits++;
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    got = readWet(in, c, wet, seam);
                }
            }
            if (got) {
                outL[i] += static_cast<float>(wet * gL * gBank);
                outR[i] += static_cast<float>(wet * gR * gBank);
                telemetrySnapshot_.wetVoiceFrames++;
                if (seam) telemetrySnapshot_.seamVoiceFrames++;
                mixPrevDry_[v] = false;
            } else {
                outL[i] += static_cast<float>(inRing_.at(c) * gL * gBank);
                outR[i] += static_cast<float>(inRing_.at(c) * gR * gBank);
                telemetrySnapshot_.dryFallbackVoiceFrames++;
                // R55: THE STARVATION TELEMETRY — a dry frame PAST the warm
                // horizon is a steady-state miss (a job hand-over or a
                // production gap the pool did not close in time): count the
                // frame, and count the RUN (a maximal consecutive dry span,
                // per voice — spanning block boundaries as one) as one
                // EVENT. Before the horizon the dry frames are the warm-up
                // law, never events (the admission instrument measures the
                // STEADY pace — the collector CI law's class).
                if (c >= warmHorizon_) {
                    telemetrySnapshot_.starvedVoiceFrames++;
                    if (!mixPrevDry_[v]) {
                        telemetrySnapshot_.jobsLate++;
                        mixPrevDry_[v] = true;
                    }
                }
            }
        }
    }
    telemetrySnapshot_.jobsCompleted = jobsCompleted_.load(std::memory_order_relaxed);
    telemetrySnapshot_.jobsRecycled = jobsRecycled_.load(std::memory_order_relaxed);
    telemetrySnapshot_.engineExceptions =
        engineExceptions_.load(std::memory_order_relaxed);
    telemetrySnapshot_.failed = failedFlag_.load(std::memory_order_acquire);
    warm_ = streamPos_ >= (activationGate_ + latency_ + wetLen_ / 4);
}

bool BankHost::readWet(const Instance& in, int64_t c, double& out,
                               bool& seam) const {
    // The collector's readWet law (the seam blend included), per instance
    // grid, with the delayed read position c.
    const int64_t b = in.base;
    if (c < b) return false;
    const int64_t k = (c - b) / advance_;
    const int64_t r = c - b - k * advance_;
    if (r >= wetLen_) return false;
    const Job& j = in.jobs[static_cast<std::size_t>(
        static_cast<int>(k % kJobSlots))];
    if (j.dead.load(std::memory_order_acquire)) return false;
    if (j.index.load(std::memory_order_acquire) != k) return false;
    const int64_t wetEnd = j.wetPub.load(std::memory_order_acquire);
    if (c >= wetEnd || c < j.spanStart) return false;  // not produced yet
    if (k == 0 || r >= seamX_) {
        // R53 (the absolute-read law — THE R53 ROOT FIX): the wet ring is
        // ABSOLUTE-indexed (the writes at spanStart+wetWritten, the
        // ring-space guard over absolute positions) — the R52 read here
        // passed the OFFSET (c - spanStart), landing on different cells
        // than the engine wrote unless spanStart happened to be a multiple
        // of the ring capacity. The vardelay's aliased reads delivered
        // deterministic WRONG-ALIGNMENT wet (its tests' laws — live, pair-
        // identical, mix-0 — could not tell); the varispeed's windows
        // (span 50,640, ring 262,144) read purely UNWRITTEN cells: zeros.
        // The absolute index delivers the true wet for every engine.
        out = j.wet.at(c);
        return true;
    }
    const Job& prev = in.jobs[static_cast<std::size_t>(
        static_cast<int>((k - 1) % kJobSlots))];
    if (prev.dead.load(std::memory_order_acquire) ||
        prev.index.load(std::memory_order_acquire) != k - 1) {
        return false;  // the predecessor must be alive by the death law
    }
    const int64_t prevEnd = prev.wetPub.load(std::memory_order_acquire);
    if (c >= prevEnd || c < prev.spanStart) return false;
    const double u = kPi * 0.5 * static_cast<double>(r + 1) /
                     static_cast<double>(seamX_);
    out = std::cos(u) * prev.wet.at(c) +  // R53: the absolute-read law
          std::sin(u) * j.wet.at(c);
    seam = true;
    return true;
}

// ---------------------------------------------------------------------------
// Workers
// ---------------------------------------------------------------------------

void BankHost::produceJob(Instance& in, Job& j) {
    // R53: the INPUT span (the feed bound — the splice jobs read further
    // than their wet windows) and the WET span (the output cap) are
    // DISTINCT; on the wet-grid engines they are the same number.
    // R54: the per-job input span follows the curve's sizing (the splice
    // curve-length law; the wet-grid unchanged at jobInputLen_ == wetLen_).
    const int64_t inSpan = static_cast<int64_t>(j.curve.size());
    const int64_t wetSpan = wetLen_;
    const int64_t frontier = inFrontier_.load(std::memory_order_acquire);
    const int64_t mat = in.materialisedPub.load(std::memory_order_acquire);
    const int64_t eFloor = emissionFloor_.load(std::memory_order_acquire);
    const int64_t readFloor = eFloor - kDelayMargin;  // the delayed reads

    // Feed loop: offer the engine its unconsumed input in <= maxBlock chunks.
    // [R58: a per-claim production QUANTUM (8 x maxBlock) was measured
    // against the seam band -- the band UNCHANGED (672 frames: the
    // deterministic hand-over boundary, not the claim burst); the law was
    // REVERTED -- only measured wins are kept. The band stays the round's
    // recorded open item.]
    // R53 (the wet-full feed-stop law): the splice job's GOAL is its wet
    // window — once wetWritten == wetSpan the remaining input span is never
    // needed (the engine consumed only ~O*rho of it). Feeding past a full
    // window drove the varispeed's AA-FIR buffer to exhaustion (the read
    // frozen, the raw still arriving, the filtered window unable to compact
    // — "renderer capacity starvation", a hard engine fault): the collector
    // never saw this because its LANE keeps draining (free>0) so the
    // engine's read keeps advancing; THIS kernel's per-job wet ring only
    // frees at the recycle, so the feed stops at the full window. The
    // wet-grid engines are unaffected (their input and wet spans coincide —
    // the consumed bound fires first, exactly as in R52).
    while (j.consumed < inSpan && j.wetWritten < wetSpan) {
        const int64_t absPos = j.spanStart + j.consumed;
        const int64_t avail = frontier - absPos;
        if (avail <= 0) break;
        int64_t chunk = std::min<int64_t>({maxBlock_, inSpan - j.consumed, avail});
        chunk = std::min(chunk, inRing_.contiguous(absPos, chunk));
        if (chunk <= 0) break;
        const double* src = inRing_.writeAt(absPos);  // read view (const use)
        // Pacing (the collector's law, per geometry): WET-GRID production
        // must not outrun the materialised curve by more than the pacing
        // lead (vardelay: the fade-before lookahead W; pv: 0 — the
        // consumption edge). SPLICE engines (varispeed) pace themselves
        // against their own read trajectories — the input-arrival bound
        // above IS the pacing (the collector: "no adapter pacing").
        int64_t outCap = INT64_MAX;
        if (!spliceMode_) {
            outCap = (mat - pacingLead_) - (j.spanStart + j.wetWritten);
        }
        // Ring-space guard (the WORLD commit law): never produce further
        // than the delayed emission floor + capacity.
        outCap = std::min(outCap, (readFloor + j.wet.capacity()) -
                                      (j.spanStart + j.wetWritten));
        if (outCap < 0) outCap = 0;
        outCap = std::min(outCap, wetSpan - j.wetWritten);
        if (outCap < 0) outCap = 0;
        double* dst = (outCap > 0) ? j.wet.writeAt(j.spanStart + j.wetWritten)
                                   : nullptr;
        // The engine's output view must be contiguous: chunk at the wrap.
        if (outCap > 0) {
            outCap = std::min(outCap,
                              j.wet.contiguous(j.spanStart + j.wetWritten, outCap));
            dst = j.wet.writeAt(j.spanStart + j.wetWritten);
        }
        const double* inCh[1] = {src};
        double* outCh[1] = {dst};
        pitchlab::AudioBlockView inView{inCh, 1, chunk};
        pitchlab::AudioBlockOut outView{outCh, 1, outCap};
        pitchlab::ProcessReport rep{};
        try {
            rep = j.engine->process(inView, static_cast<int>(chunk), outView,
                                    static_cast<int>(outCap), j.curveView,
                                    j.consumed);
        } catch (...) {
            engineExceptions_.fetch_add(1, std::memory_order_relaxed);
            j.failed = true;
            failedFlag_.store(true, std::memory_order_release);
            bumpProgress();
            return;
        }
        if (rep.inputFramesConsumed < 0 || rep.outputFramesProduced < 0 ||
            rep.inputFramesConsumed > chunk ||
            rep.outputFramesProduced > outCap) {
            engineExceptions_.fetch_add(1, std::memory_order_relaxed);
            j.failed = true;
            failedFlag_.store(true, std::memory_order_release);
            bumpProgress();
            return;
        }
        j.consumed += rep.inputFramesConsumed;
        j.consumedPub.store(j.spanStart + j.consumed, std::memory_order_release);
        const int64_t append =
            std::min<int64_t>(rep.outputFramesProduced, wetSpan - j.wetWritten);
        if (append > 0) {
            j.wetWritten += append;
            j.wetPub.store(j.spanStart + j.wetWritten, std::memory_order_release);
        }
        if (rep.inputFramesConsumed == 0) break;  // pacing/lane bound: retry
                                                  // after the next block
        bumpProgress();
    }
    // R55 (THE EMISSION PUMP — the async-production law): when the feed
    // loop exits with the wet not full, the engine may still owe frames
    // from ALREADY-FED input — native.world's chunks complete on its own
    // internal pool asynchronously (measured on this class: the emission
    // trailed the consumption by ~2 chunks at every frontier pause), and
    // the engine's realtime-lane process() never waits (the pool law —
    // the collector's fast machines closed the lag inside the feed
    // window, so its adapter never needed this). The kernel PUMPS:
    // zero-input process() calls whose emit() pulls whatever the engine's
    // workers committed since the last call. The pump's bounded retry
    // covers only the PRODUCIBLE lead (wet < consumed − Λ: the engine's
    // own emission law — a wet frame needs its Λ of input first); past
    // that the wet needs NEW INPUT (the frontier bound), and at the
    // input's end (consumed == inSpan) it pumps to the full wet span
    // (every chunk was submitted from real input — the time-aligned
    // geometry's guarantee). The OFFLINE lane sleeps 1 ms between empty
    // pulls (the two-lane determinism law: the bounce gets every wet
    // frame — bit-exact); the REALTIME lane pulls once and returns
    // (never waits — the next dispatch retries; the emission's own
    // L-slack covers the in-flight depth on every admitted class).
    // A no-op for the synchronous engines (their wet lands inside the
    // feed — the producible bound is already satisfied) and for the
    // splice class (the wet-full feed-stop exits with input still owed).
    // (the splice class never reaches the pump: its wet-full feed-stop
    // exits with input still owed — guarded here)
    if (!spliceMode_ && j.wetWritten < wetSpan && !j.finished) {
        const bool rtLane = realtimeLane_.load(std::memory_order_acquire);
        const bool inputExhausted = j.consumed >= inSpan;
        for (int attempt = 0; attempt < kPumpMaxAttempts &&
                               j.wetWritten < wetSpan && !j.failed;
             ++attempt) {
            // R55 FIX: the ENGINE's own declared lead (engineLead_, read
            // at build from latency().inputLatencyFrames — every engine's
            // own emission law) — NOT the chain Λ (which carries the
            // read-tail margins, the R54 +2*maxBlock law) and NOT zero
            // (the pv family's OLA lag would make the pump spin its whole
            // retry budget on every claim — the measured wrapper-suite
            // stall). The pump pulls exactly what the already-fed input
            // can produce; past the lead the wet needs NEW input.
            const int64_t producible = j.consumed - engineLead_;
            if (!inputExhausted && j.wetWritten >= producible) break;
            int64_t free = (readFloor + j.wet.capacity()) -
                           (j.spanStart + j.wetWritten);
            free = std::min(free, wetSpan - j.wetWritten);
            free = std::min(free,
                            j.wet.contiguous(j.spanStart + j.wetWritten, free));
            if (free <= 0) break;
            double* dst = j.wet.writeAt(j.spanStart + j.wetWritten);
            double* outCh[1] = {dst};
            const double* inCh[1] = {nullptr};
            pitchlab::AudioBlockView inView{inCh, 1, 0};
            pitchlab::AudioBlockOut outView{outCh, 1, free};
            pitchlab::ProcessReport rep{};
            try {
                rep = j.engine->process(inView, 0, outView,
                                        static_cast<int>(free), j.curveView,
                                        j.consumed);
            } catch (...) {
                engineExceptions_.fetch_add(1, std::memory_order_relaxed);
                j.failed = true;
                failedFlag_.store(true, std::memory_order_release);
                bumpProgress();
                return;
            }
            const int64_t append = std::min<int64_t>(
                std::max<int64_t>(rep.outputFramesProduced, 0),
                wetSpan - j.wetWritten);
            if (append > 0) {
                j.wetWritten += append;
                j.wetPub.store(j.spanStart + j.wetWritten,
                               std::memory_order_release);
                bumpProgress();
            }
            if (j.wetWritten >= wetSpan) break;
            if (rep.outputFramesProduced <= 0) {
                if (rtLane) break;  // never wait on the realtime lane
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
    }
    // The finish (exactly once, after all real input): the engine's bounded
    // tail. The collector accepts the semantic-zero edge (the seam's
    // ~zero-weight end hides it — the measured law). R55: with the pump
    // above the finish is the LAST RESORT on the wet-grid (the pump pulls
    // every real-input chunk; the finish's semantic-zero padding covers
    // only what lies beyond the real input — never the wet span of a
    // correctly-geometried job).
    if (!j.finished && j.consumed >= inSpan) {
        j.finished = true;
        if (j.wetWritten < wetSpan) {
            int64_t free = (readFloor + j.wet.capacity()) -
                           (j.spanStart + j.wetWritten);
            free = std::min(free, wetSpan - j.wetWritten);
            free = std::min(free, j.wet.contiguous(j.spanStart + j.wetWritten, free));
            if (free > 0) {
                double* dst = j.wet.writeAt(j.spanStart + j.wetWritten);
                double* outCh[1] = {dst};
                pitchlab::AudioBlockOut outView{outCh, 1, free};
                try {
                    const pitchlab::ProcessReport rep =
                        j.engine->finish(outView, static_cast<int>(free));
                    const int64_t append = std::min<int64_t>(
                        std::max<int64_t>(rep.outputFramesProduced, 0),
                        wetSpan - j.wetWritten);
                    if (append > 0) {
                        j.wetWritten += append;
                        j.wetPub.store(j.spanStart + j.wetWritten,
                                       std::memory_order_release);
                    }
                } catch (...) {
                    engineExceptions_.fetch_add(1, std::memory_order_relaxed);
                    j.failed = true;
                    failedFlag_.store(true, std::memory_order_release);
                }
            }
        }
        bumpProgress();
    }
    if (j.wetWritten >= wetSpan && !j.completedCounted) {
        j.completedCounted = true;
        jobsCompleted_.fetch_add(1, std::memory_order_relaxed);
        bumpProgress();
    }
}

bool BankHost::tryRunWork() {
    if (detached_.load(std::memory_order_acquire)) return false;
    // The async activation FIRST (a whole-bank claim; the heavy allocation
    // happens HERE, on this worker — never on the audio thread).
    if (activatePending_.load(std::memory_order_acquire)) {
        bool expected = false;
        if (activateClaim_.compare_exchange_strong(expected, true,
                                                   std::memory_order_acq_rel)) {
            const BankConfig cfg = pendingCfg_;
            const double rate = pendingRate_;
            const int maxBlock = pendingMaxBlock_;
            // A failed activation leaves the bank inert (the mix gate
            // stays closed; the failure surfaces through telemetry).
            (void)prepare(rate, maxBlock, cfg);
            activatePending_.store(false, std::memory_order_release);
            activateClaim_.store(false, std::memory_order_release);
            bumpProgress();  // R52: wake the offline lane's activation wait
        }
        return true;  // the activation attempt itself is progress
    }
    if (failedFlag_.load(std::memory_order_acquire)) return false;
    bool progressed = false;
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        for (int s = 0; s < kJobSlots; ++s) {
            Job& j = in.jobs[static_cast<std::size_t>(s)];
            const int64_t idx = j.index.load(std::memory_order_acquire);
            if (idx < 0) continue;
            const int64_t want =
                in.desired[static_cast<std::size_t>(s)].load(std::memory_order_acquire);
            // Recycle duty: a DEAD slot the audio thread wants advanced.
            // Inactive voices keep their slots current too (the seamless
            // re-activation law — the materialisation keeps their spans
            // moving so a later applyVoice starts warm).
            // R53 (the no-holes law): the recycle advances the slot by
            // EXACTLY ONE grid cycle (idx + kJobSlots) — never straight to
            // the desired's newest. The wet-grid engines never saw the
            // difference (the 1 s dispatch lookahead < their ~2 s advance:
            // the desired WAS one step); the varispeed windowed-splice
            // (advance 8,880) would jump its slots 16+ windows ahead and
            // LEAVE HOLES in the grid (windows never built, their readiness
            //forever false, the offline lane on the deadline every block). The
            // grid now advances at the death cadence — every window built,
            // exactly once, in order.
            if (j.dead.load(std::memory_order_acquire) && want > idx) {
                bool expected = false;
                if (j.busy.compare_exchange_strong(expected, true,
                                                   std::memory_order_acq_rel)) {
                    const int64_t next = idx + kJobSlots;  // ONE cycle: no holes
                    if (buildJob(in, j, jobSpanStart(v, next), next)) {
                        jobsRecycled_.fetch_add(1, std::memory_order_relaxed);
                    }
                    j.busy.store(false, std::memory_order_release);
                    progressed = true;
                }
                continue;
            }
            // Production duty: an active voice's live job with pending work.
            // (R53: the wet-full feed-stop law — a splice job whose wet
            // window is complete has no pending input, whatever its input
            // span says; see produceJob.)
            if (v >= activeVoices_ || j.failed) continue;
            const bool pendingInput =
                j.consumed < jobInputLen_ && j.wetWritten < wetLen_ &&
                inFrontier_.load(std::memory_order_acquire) >
                    (j.spanStart + j.consumed);
            const bool pendingFinish =
                !j.finished && j.consumed >= jobInputLen_ && j.wetWritten < wetLen_;
            // R55 (THE ASYNC-PRODUCTION PENDING): a job whose wet still
            // trails its PRODUCIBLE frontier (consumed − Λ: the engine's
            // emission law) has asynchronous production outstanding —
            // native.world's chunks complete on its own pool after the
            // feed; the emission pump (produceJob) pulls them into the
            // wet. Without this arm the worker never re-claims such a job
            // while the input frontier is paused (the offline mix's wait
            // freezes the frontier) and the wet never lands — the measured
            // WORLD stall. A no-op for the synchronous engines (their wet
            // lands inside the feed; the bound is already satisfied).
            const bool pendingPump =
                !spliceMode_ && !j.finished && j.wetWritten < wetLen_ &&
                j.wetWritten < j.consumed - engineLead_;
            if (!pendingInput && !pendingFinish && !pendingPump) continue;
            bool expected = false;
            if (j.busy.compare_exchange_strong(expected, true,
                                               std::memory_order_acq_rel)) {
                // R53 (the honest-progress law): a claimed job whose produce
                // advanced NOTHING (consumed, wet, finish) is NOT progress —
                // the pacing/availability bound held it back, and reporting
                // progress anyway spun the pool hot forever on a bank whose
                // materialisation had not started yet (a kernel-level host
                // driven before any applyVoice: mat = 0 pins the pv pacing
                // bound at zero). The worker sleeps until the next wake.
                const int64_t consumedBefore = j.consumed;
                const int64_t wetBefore = j.wetWritten;
                const bool finishedBefore = j.finished;
                produceJob(in, j);
                j.busy.store(false, std::memory_order_release);
                if (j.consumed != consumedBefore || j.wetWritten != wetBefore ||
                    j.finished != finishedBefore)
                    progressed = true;
            }
        }
    }
    return progressed;
}

void BankHost::quiesce() {
    if (!attached_.load(std::memory_order_acquire)) return;
    BankPool::instance().detach(this);
    attached_.store(false, std::memory_order_release);
    detached_.store(true, std::memory_order_release);
    while (true) {
        const int n = inflight_.load(std::memory_order_acquire);
        if (n == 0) break;
        inflight_.wait(n, std::memory_order_acquire);
    }
}

void BankHost::detachFromPool() { quiesce(); }

std::unique_ptr<IVoiceBank> makeBank(const char* engineId) {
    // R53: the kernel hosts the four spectral-bank engines — the wet-grid
    // (vardelay, pv.classic, pv.phaselocked) and the windowed-splice
    // (varispeed) geometries (the per-engine table in prepare()). Unknown
    // ids yield an inert slot.
    // R55: + native.world — the DEEP BANK (the wet-grid time-aligned
    // geometry with the engine's own chunk seam; the instances under the
    // admission cap; the §11.2 heavy class).
    if (engineId == nullptr) return nullptr;
    const std::string_view id(engineId);
    if (id != "native.vardelay" && id != "native.pv.classic" &&
        id != "native.pv.phaselocked" && id != "native.varispeed" &&
        id != "native.timepitch" && id != "native.signalsmith" &&
        id != "native.world")
        return nullptr;
    auto host = std::make_unique<BankHost>();
    return host;  // IVoiceBank interface; prepare() validates the config
}

//==========================================================================
// R57: THE WORLD ADMISSION CALIBRATION (the owner's directive: "no
// silent fallback; as far as it can be raised, it goes; then the cap")
//==========================================================================
namespace {
/// The admission state: the process-wide cap cache + the calibration
/// record. The pin (tests/tools) wins over the calibration; the static
/// table stands until one of them lands. Reads are lock-free (the audio
/// thread reads worldInstanceCap() inside bankConfigFor's bake -- the
/// wrapper's own law).
std::atomic<int> gWorldCapPinned{0};       // 0 = the static law stands
std::atomic<bool> gWorldCalibrated{false};
std::atomic<double> gWorldRtf{0.0};
std::once_flag gWorldCalibOnce;

/// The calibration drive: one WORLD engine instance, ~0.25 s of 220 Hz
/// sine at `rate`, offline (the bounded-wait lane -- deterministic),
/// wall-timed. Returns the measured RTF (cpu-seconds per audio-second)
/// or 0.0 on any failure (the static law then stands -- always visible).
double driveWorldRtf(double sampleRate) {
    namespace pl = pitchlab;
    try {
        auto engine = exteng::makeEngine("native.world");
        if (!engine) return 0.0;
        // The engine's own configuration defaults (the descriptor's:
        // DIO, formant 1.0) -- the bank's default WORLD preset class.
        pl::EngineConfiguration cfg{};
        cfg.parameters.clear();  // engine defaults; the seed participates
        cfg.seed = 0x57574F52u;  // "WORLD" — the calibration's fixed seed
        engine->configure(cfg);

        const int kRate = static_cast<int>(std::llround(sampleRate));
        // The drive geometry: 0.25 s of audio in 2048-frame chunks (the
        // production job chunk class), one channel, a constant ratio-1
        // curve over the whole input timeline (the calibration measures
        // the engine's throughput, not a musical surface).
        const int64_t total = static_cast<int64_t>(0.25 * kRate);
        const int chunk = 2048;
        // The curve covers EXACTLY the real input timeline (the
        // engine's own validation law: curve.frames == totalInputFrames;
        // the padding reads beyond the timeline clamp to the last frame
        // -- the PerSample index law).
        std::vector<double> ratioArr(static_cast<size_t>(total), 1.0);
        pl::PitchCurveView curve{};
        curve.ratio = ratioArr.data();
        curve.frames = static_cast<pl::FrameCount>(total);
        curve.sampleRate = sampleRate;
        pl::ProcessContext ctx{};
        ctx.sampleRate = sampleRate;
        ctx.channels = 1;
        ctx.maxBlockFrames = chunk;
        ctx.totalInputFrames = static_cast<pl::FrameCount>(total);
        ctx.curve = &curve;
        ctx.realtime = false;  // offline: the bounded wait -- deterministic
        engine->prepare(ctx);
        const int64_t padIn = engine->latency().inputLatencyFrames;

        // The input buffer (sine 220 Hz) + the output scratch.
        std::vector<double> inBuf(chunk, 0.0);
        std::vector<double> outBuf(chunk * 2, 0.0);

        const auto t0 = std::chrono::steady_clock::now();
        int64_t consumed = 0;
        int64_t fed = 0;
        const int64_t feedTotal = total + padIn;
        while (fed < feedTotal) {
            const int n = static_cast<int>(
                std::min<int64_t>(chunk, feedTotal - fed));
            for (int i = 0; i < n; ++i) {
                const double t = static_cast<double>(fed + i) / sampleRate;
                inBuf[static_cast<size_t>(i)] =
                    0.5 * std::sin(2.0 * 3.14159265358979323846 * 220.0 * t);
            }
            const double* inCh[1] = {inBuf.data()};
            double* outCh[1] = {outBuf.data()};
            pl::AudioBlockView inView{inCh, 1, n};
            pl::AudioBlockOut outView{outCh, 1,
                                       static_cast<int>(outBuf.size())};
            auto rep = engine->process(inView, n, outView,
                                       static_cast<int>(outBuf.size()),
                                       curve, static_cast<pl::FrameCount>(fed));
            (void)rep;
            fed += n;
            consumed += n;
        }
        {
            double* outCh[1] = {outBuf.data()};
            pl::AudioBlockOut outView{outCh, 1,
                                       static_cast<int>(outBuf.size())};
            (void)engine->finish(outView, static_cast<int>(outBuf.size()));
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double wall =
            std::chrono::duration<double>(t1 - t0).count();
        const double audio = static_cast<double>(total) / sampleRate;
        return (wall > 1e-9 && audio > 1e-9) ? (wall / audio) : 0.0;
    } catch (const std::exception& e) {
        // The honest diagnostic: the calibration's failure reason goes to
        // stderr (the same class as the kernel's own telemetry prints --
        // a silent static fallback would hide exactly the failure the
        // admission law needs to see).
        std::fprintf(stderr,
                     "R57 WORLD admission calibration: the drive failed "
                     "(%s) -- the static table stands\n",
                     e.what());
        return 0.0;  // the defensive fallback: the static law stands
    } catch (...) {
        std::fprintf(stderr,
                     "R57 WORLD admission calibration: the drive failed "
                     "(unknown) -- the static table stands\n");
        return 0.0;  // the defensive fallback: the static law stands
    }
}
}  // namespace

int worldInstanceCap() {
    const int pin = gWorldCapPinned.load(std::memory_order_acquire);
    if (pin > 0) return pin;  // an explicit pin always wins
    return worldInstanceCapStatic();
}

void setWorldInstanceCap(int n) {
    if (n < 1) n = 1;
    if (n > kMaxBankVoices) n = kMaxBankVoices;
    gWorldCapPinned.store(n, std::memory_order_release);
}

double calibrateWorldAdmission(double sampleRate) {
    double measured = 0.0;
    std::call_once(gWorldCalibOnce, [&]() {
        // Only the WORLD-supported rates calibrate (44100/48000/88200/
        // 96000 -- the R55 supported-rate law); any other rate keeps the
        // static table.
        const long rr = std::llround(sampleRate);
        if (rr != 44100 && rr != 48000 && rr != 88200 && rr != 96000)
            return;
        measured = driveWorldRtf(sampleRate);
        if (measured > 0.0) {
            const int pool = poolThreadCount();
            const int cap = worldCapFromRtf(pool, measured);
            // The calibration installs ONLY when no explicit pin stands
            // (the tests' determinism contract -- a pin always wins).
            if (gWorldCapPinned.load(std::memory_order_acquire) == 0)
                gWorldCapPinned.store(cap, std::memory_order_release);
            gWorldRtf.store(measured, std::memory_order_release);
            gWorldCalibrated.store(true, std::memory_order_release);
        }
    });
    return measured > 0.0 ? measured
                           : gWorldRtf.load(std::memory_order_acquire);
}

bool worldAdmissionCalibrated() {
    return gWorldCalibrated.load(std::memory_order_acquire);
}

double worldAdmissionRtf() {
    return gWorldRtf.load(std::memory_order_acquire);
}


//==========================================================================
// R58: THE GENERAL ADMISSION LAW (see voice_bank_host.h's block comment —
// the R55/R57 WORLD admission generalised to every engine; the owner's
// stutter report's measured root cause: the always-16 instance count
// saturates the pool — the dry fallback IS the audible stutter).
//==========================================================================
namespace {

/// The admission slot of the 7 known engine ids (the registry's stable
/// order; -1 = unknown — an unknown engine is never gated by this law,
/// makeBank rejects it anyway).
int admissionSlot(const char* engineId) {
    if (engineId == nullptr) return -1;
    const std::string_view id(engineId);
    if (id == "native.vardelay") return 0;
    if (id == "native.pv.classic") return 1;
    if (id == "native.pv.phaselocked") return 2;
    if (id == "native.varispeed") return 3;
    if (id == "native.timepitch") return 4;
    if (id == "native.signalsmith") return 5;
    if (id == "native.world") return 6;
    return -1;
}

/// The static pre-calibration rows (the R51 study's published
/// per-instance classes at 48 k — the CONSERVATIVE worst rows; the first
/// prepare's calibration replaces them with THIS machine's measured row;
/// a failed drive keeps them, with the failure printed — never silent):
///   vardelay 0.03, pv.classic 0.016, pv.phaselocked 0.063, varispeed
///   0.03 (the resampler-bound class), timepitch 0.128 (the psync
///   worst), signalsmith 0.045 (the probe's measured class), world 0.416
///   (the R55 row — the WORLD slot is read through worldInstanceCap, the
///   row is the record's own documentation).
constexpr double kStaticRtf48[7] = {0.030, 0.016, 0.063, 0.030,
                                    0.128, 0.045, 0.416};

/// The per-engine admission state (the R57 gWorldCapPinned/gWorldCalibOnce
/// pattern, per engine). The calibration installs its cap INTO `pin` (the
/// R57 law's own semantics — an explicit setEngineInstanceCap AFTER the
/// calibration overrides it; the tests' determinism contract).
struct AdmissionRow {
    std::atomic<int> pin{0};       // 0 = the static law stands
    std::atomic<bool> calibrated{false};
    std::atomic<double> rtf{0.0};
    std::once_flag once;
};
AdmissionRow gEngineAdmission[7];

/// R58: THE PER-ENGINE CALIBRATION DRIVE (the R57 driveWorldRtf's own
/// shape, generalised): ONE instance of the engine at the bank's OWN
/// preset bag (bankEngineBag — the honest class), 0.5 s of 220 Hz sine (the
/// tracker-class engines' warm-up amortised — the WORLD drive's 0.25 s
/// stays at its own law), in 2048-frame chunks, offline (the bounded-wait
/// lane — deterministic), wall-timed. Returns the measured RTF or 0.0 on
/// any failure (the static row then stands — the failure printed).
double driveEngineRtf(const char* engineId, double sampleRate,
                       const BankConfig& cfg) {
    namespace pl = pitchlab;
    try {
        auto engine = exteng::makeEngine(engineId);
        if (!engine) return 0.0;
        engine->configure(bankEngineBag(cfg, -1.0));

        const int kRate = static_cast<int>(std::llround(sampleRate));
        const int64_t total = static_cast<int64_t>(0.5 * kRate);
        const int chunk = 2048;
        std::vector<double> ratioArr(static_cast<std::size_t>(total), 1.0);
        pl::PitchCurveView curve{};
        curve.ratio = ratioArr.data();
        curve.frames = static_cast<pl::FrameCount>(total);
        curve.sampleRate = sampleRate;
        pl::ProcessContext ctx{};
        ctx.sampleRate = sampleRate;
        ctx.channels = 1;
        ctx.maxBlockFrames = chunk;
        ctx.totalInputFrames = static_cast<pl::FrameCount>(total);
        ctx.curve = &curve;
        ctx.realtime = false;
        engine->prepare(ctx);
        const int64_t padIn = engine->latency().inputLatencyFrames;

        std::vector<double> inBuf(chunk, 0.0);
        std::vector<double> outBuf(chunk * 2, 0.0);
        const auto t0 = std::chrono::steady_clock::now();
        int64_t fed = 0;
        const int64_t feedTotal = total + padIn;
        while (fed < feedTotal) {
            const int n = static_cast<int>(
                std::min<int64_t>(chunk, feedTotal - fed));
            for (int i = 0; i < n; ++i) {
                const double t = static_cast<double>(fed + i) / sampleRate;
                inBuf[static_cast<std::size_t>(i)] =
                    0.5 * std::sin(2.0 * 3.14159265358979323846 * 220.0 * t);
            }
            const double* inCh[1] = {inBuf.data()};
            double* outCh[1] = {outBuf.data()};
            pl::AudioBlockView inView{inCh, 1, n};
            pl::AudioBlockOut outView{outCh, 1,
                                       static_cast<int>(outBuf.size())};
            (void)engine->process(inView, n, outView,
                                  static_cast<int>(outBuf.size()), curve,
                                  static_cast<pl::FrameCount>(fed));
            fed += n;
        }
        {
            double* outCh[1] = {outBuf.data()};
            pl::AudioBlockOut outView{outCh, 1,
                                       static_cast<int>(outBuf.size())};
            (void)engine->finish(outView, static_cast<int>(outBuf.size()));
        }
        const auto t1 = std::chrono::steady_clock::now();
        const double wall = std::chrono::duration<double>(t1 - t0).count();
        const double audio = static_cast<double>(total) / sampleRate;
        return (wall > 1e-9 && audio > 1e-9) ? (wall / audio) : 0.0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,
                     "R58 engine admission calibration (%s): the drive "
                     "failed (%s) -- the static row stands\n",
                     engineId ? engineId : "?", e.what());
        return 0.0;
    } catch (...) {
        std::fprintf(stderr,
                     "R58 engine admission calibration (%s): the drive "
                     "failed (unknown) -- the static row stands\n",
                     engineId ? engineId : "?");
        return 0.0;
    }
}
}  // namespace

int engineInstanceCap(const char* engineId) {
    const int slot = admissionSlot(engineId);
    if (slot < 0) return kMaxBankVoices;
    if (slot == 6) return worldInstanceCap();  // the R57 law owns WORLD
    const AdmissionRow& row = gEngineAdmission[slot];
    const int pin = row.pin.load(std::memory_order_acquire);
    if (pin > 0) return pin;  // an explicit pin (or the installed calibration) always wins
    const bool calibrated = row.calibrated.load(std::memory_order_acquire);
    if (calibrated && row.rtf.load(std::memory_order_acquire) > 0.0)
        return capFromRtf(poolThreadCount(),
                          row.rtf.load(std::memory_order_acquire));
    return capFromRtf(poolThreadCount(), kStaticRtf48[slot]);
}

void setEngineInstanceCap(const char* engineId, int n) {
    if (n < 1) n = 1;
    if (n > kMaxBankVoices) n = kMaxBankVoices;
    const int slot = admissionSlot(engineId);
    if (slot < 0 || slot == 6) return;  // WORLD pins through setWorldInstanceCap
    gEngineAdmission[slot].pin.store(n, std::memory_order_release);
}

bool engineAdmissionCalibrated(const char* engineId) {
    const int slot = admissionSlot(engineId);
    if (slot < 0) return false;
    if (slot == 6) return worldAdmissionCalibrated();
    return gEngineAdmission[slot].calibrated.load(std::memory_order_acquire);
}

double engineAdmissionRtf(const char* engineId) {
    const int slot = admissionSlot(engineId);
    if (slot < 0) return 0.0;
    if (slot == 6) return worldAdmissionRtf();
    return gEngineAdmission[slot].rtf.load(std::memory_order_acquire);
}

double calibrateEngineAdmission(const char* engineId, double sampleRate,
                                const BankConfig& cfg) {
    const int slot = admissionSlot(engineId);
    if (slot < 0 || slot == 6) return 0.0;  // WORLD owns its own R57 law
    AdmissionRow& row = gEngineAdmission[slot];
    // The pin's own economy: an explicit pin (the tests' global 16, a
    // tool's pin) makes the drive's measurement pointless (the pin wins
    // regardless -- the R57 law's own semantics); skip the ~0.5 s drive
    // (the suite's binary pins every engine at startup -- six drives per
    // run would be dead wall time).
    if (row.pin.load(std::memory_order_acquire) != 0) return 0.0;
    std::call_once(row.once, [&]() {
        const double measured = driveEngineRtf(engineId, sampleRate, cfg);
        if (measured > 0.0) {
            // the calibration installs ONLY when no explicit pin stands
            // (the R57 law's own semantics — the tests' determinism
            // contract: a pin always wins over the calibration).
            if (row.pin.load(std::memory_order_acquire) == 0)
                row.pin.store(capFromRtf(poolThreadCount(), measured),
                              std::memory_order_release);
            row.rtf.store(measured, std::memory_order_release);
            row.calibrated.store(true, std::memory_order_release);
        }
    });
    return row.rtf.load(std::memory_order_acquire);
}

}  // namespace bank
}  // namespace octavox
