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
#include <cstring>
#include <mutex>
#include <thread>

#include "octavox/dsp.hpp"  // Config::kGlideMult parity (asserted below)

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
constexpr int kJobSlots = 2;            // §11.5 (the collector's 3 is
                                        // memory-weighted for one voice)
constexpr int kOfflineWaitMaxMs = 10000;  // the offline lane's bounded wait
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
// VardelayBankHost — the R52 bank: up to 16 per-voice native.vardelay
// instances on the wet-grid job model.
// ---------------------------------------------------------------------------
class VardelayBankHost final : public IVoiceBank, private BankPool::Client {
public:
    VardelayBankHost();
    ~VardelayBankHost() override;

    VardelayBankHost(const VardelayBankHost&) = delete;
    VardelayBankHost& operator=(const VardelayBankHost&) = delete;

    bool prepare(double sampleRate, int maxBlock, const BankConfig& cfg) override;
    void requestActivate(double sampleRate, int maxBlock,
                         const BankConfig& cfg) override;
    bool activationDone() const override {
        return preparedFlag_.load(std::memory_order_acquire);
    }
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
        // the glide machine (audio thread)
        double glideCur = 1.0;
        double glideTarget = 1.0;
        bool hasGlide = false;
        int64_t materialised = 0;
        std::atomic<int64_t> materialisedPub{0};
        std::atomic<int64_t> desired[kJobSlots]{};
        VoiceSurface surface;
    };

    // ---- geometry (prepare) ----
    double fs_ = 0.0;
    int maxBlock_ = 0;
    int instances_ = 0;
    int activeVoices_ = 0;
    double excursionCfg_ = 0.10;
    int64_t wetLen_ = 0;
    int64_t advance_ = 0;
    int64_t seamX_ = 0;
    int64_t latency_ = 0;
    int64_t emissionL_ = 0;
    bool prepared_ = false;
    bool warm_ = false;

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
    bool buildJob(Job& j, int64_t spanStart, int64_t indexValue);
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
        if (j.dead.load(std::memory_order_acquire)) return true;  // retired:
            // the death condition (e0 >= span + wetLen) makes this position
            // dry deterministically -- never a race
        if (j.index.load(std::memory_order_acquire) != k) return false;  // the
            // wanted job is dispatched (lookAhead covers e0) but not yet
            // recycled -- WAIT (the worker will publish it)
        if (j.wetPub.load(std::memory_order_acquire) <= c) return false;  // the
            // covering job has not produced up to c -- WAIT
        if (k > 0 && r < seamX_) {
            // inside the seam blend: the predecessor must be produced too
            const Job& prev = in.jobs[static_cast<std::size_t>(
                static_cast<int>((k - 1) % kJobSlots))];
            if (prev.dead.load(std::memory_order_acquire)) return true;  // the
                // delayed-death law guarantees a dead predecessor is past
                // every possible read; readWet() serves that position dry
                // -- the mirror must never wait on the dead
            if (prev.index.load(std::memory_order_acquire) != k - 1) return false;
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
};

VardelayBankHost::VardelayBankHost() {
    // Attached from construction (the async-activation law: a pool worker
    // must be able to run the prepare; the pool threads live only while
    // clients are attached — idle and silent while unprepared).
    BankPool::instance().attach(this);
    attached_.store(true, std::memory_order_release);
}

VardelayBankHost::~VardelayBankHost() { quiesce(); }

void VardelayBankHost::requestActivate(double sampleRate, int maxBlock,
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

bool VardelayBankHost::buildJob(Job& j, int64_t spanStart, int64_t indexValue) {
    pitchlab::EngineConfiguration ecfg;
    ecfg.parameters.emplace_back("excursion_seconds", excursionCfg_);
    ecfg.parameters.emplace_back("crossfade_frames", static_cast<int64_t>(seamX_));
    ecfg.parameters.emplace_back("read_kernel", std::string("small-sinc"));
    ecfg.seed = kEngineSeed;
    pitchlab::ProcessContext ctx;
    ctx.sampleRate = fs_;
    ctx.channels = 1;
    ctx.maxBlockFrames = maxBlock_;
    ctx.totalInputFrames = wetLen_;
    ctx.curve = &j.curveView;
    ctx.realtime = true;  // the pool law: the engine itself never waits
    try {
        j.engine->configure(ecfg);
        j.engine->prepare(ctx);
    } catch (...) {
        engineExceptions_.fetch_add(1, std::memory_order_relaxed);
        failedFlag_.store(true, std::memory_order_release);
        bumpProgress();
        return false;
    }
    fillEnvelope(j.curve);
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

void VardelayBankHost::fillEnvelope(std::vector<double>& curve) const {
    // The prepare-time whole-curve scan must see a correct sMax bound for any
    // runtime curve (the collector's envelope law). The alternating fill
    // derives the full-domain sMax; the runtime curve (always inside the
    // wrapper's reachable set) overwrites it before the engine reads it.
    const std::size_t n = curve.size();
    for (std::size_t i = 0; i < n; i += 2) {
        curve[i] = kEnvMaxRatio;
        if (i + 1 < n) curve[i + 1] = kEnvMinRatio;
    }
}

bool VardelayBankHost::prepare(double sampleRate, int maxBlock, const BankConfig& cfg) {
    // Main thread OR a pool worker (the async-activation law). Everything
    // allocated here is bank-private; the audio thread only reads published
    // atomics (the cross-thread discipline at the file top).
    prepared_ = false;
    preparedFlag_.store(false, std::memory_order_release);
    warm_ = false;
    if (!(sampleRate > 0.0) || maxBlock <= 0) return false;
    if (cfg.instances < 1 || cfg.instances > kMaxBankVoices) return false;
    if (exteng::registry().findById(cfg.engineId ? cfg.engineId : "native.vardelay") ==
        nullptr)
        return false;

    fs_ = sampleRate;
    maxBlock_ = maxBlock;
    instances_ = cfg.instances;
    activeVoices_ = cfg.instances;
    excursionCfg_ = (std::isfinite(cfg.excursionSeconds) && cfg.excursionSeconds > 0.0)
                        ? cfg.excursionSeconds
                        : 0.10;
    wetLen_ = std::max<int64_t>(1024, static_cast<int64_t>(kBankSegmentSeconds * fs_));
    activationGate_ = static_cast<int64_t>(kActivationGateSeconds * fs_);
    if (activationGate_ < static_cast<int64_t>(maxBlock_) * 4)
        activationGate_ = static_cast<int64_t>(maxBlock_) * 4;
    double w = cfg.crossfadeFrames;
    if (!std::isfinite(w) || w < 0.0) w = 2048.0;
    seamX_ = std::min<int64_t>(static_cast<int64_t>(w), wetLen_ / 4);
    advance_ = wetLen_ - seamX_;
    latency_ = seamX_ + kKernelMargin + kLatencySafety;
    emissionL_ = latency_;  // the wrapper corrects via setEmissionLatency

    // The shared input ring: the retention span covers the stagger spread +
    // one segment + the emission lag + the delay margin + block slack.
    const int64_t inCap =
        2 * wetLen_ + emissionL_ + kDelayMargin + 2 * maxBlock_ + 4096;
    inRing_.allocate(inCap);

    // The wet ring: production runs ahead of the (delayed) emission reads by
    // at most emissionL + delay margin + block + pacing lead.
    const int64_t wetCap = emissionL_ + kDelayMargin + maxBlock_ + seamX_ + 4096;

    inst_.reset(new Instance[static_cast<std::size_t>(instances_)]());
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        // §11.3 stagger law, ON TOP of the activation gate: the grid opens
        // at the fixed gate; the per-instance stagger spreads the seams.
        in.base = activationGate_ + (v * advance_) / instances_;
        for (int s = 0; s < kJobSlots; ++s) {
            Job& j = in.jobs[static_cast<std::size_t>(s)];
            j.curve.assign(static_cast<std::size_t>(wetLen_), 1.0);
            j.curveView.ratio = j.curve.data();
            j.curveView.frames = wetLen_;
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

    // The initial jobs (0 and 1) per instance — main thread, allocation OK.
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        for (int64_t k = 0; k < kJobSlots; ++k) {
            Job& j = in.jobs[static_cast<std::size_t>(k % kJobSlots)];
            if (!buildJob(j, jobSpanStart(v, k), k)) return false;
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

void VardelayBankHost::applyVoice(int v, const VoiceSurface& s) {
    if (!prepared_ || v < 0 || v >= instances_) return;
    Instance& in = inst_[static_cast<std::size_t>(v)];
    in.surface = s;
    if (!in.hasGlide) {
        in.glideCur = s.ratio;  // a fresh voice starts AT its target
        in.hasGlide = true;
    } else {
        in.glideTarget = s.ratio;
    }
}

void VardelayBankHost::process(const float* in0, float* outL, float* outR, int n) {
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
                const uint32_t gen = progress_.load(std::memory_order_acquire);
                if (preparedFlag_.load(std::memory_order_acquire)) break;
                progress_.wait(gen, std::memory_order_acquire);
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
    for (int v = 0; v < instances_; ++v) {
        Instance& in = inst_[static_cast<std::size_t>(v)];
        if (!in.hasGlide) continue;
        const bool gliding = in.glideCur != in.glideTarget;
        const double target = in.glideTarget;
        double cur = in.glideCur;
        const int64_t m = in.materialised;
        const int64_t upto = streamPos_;
        for (int s = 0; s < kJobSlots; ++s) {
            Job& j = in.jobs[static_cast<std::size_t>(s)];
            const int64_t idx = j.index.load(std::memory_order_acquire);
            if (idx < 0) continue;
            const int64_t span = j.spanStart;  // stable while live (the
                                               // death/re-stamp ordering)
            const int64_t from = std::max(m, span);
            const int64_t to = std::min(upto, span + wetLen_);
            if (to <= from) continue;
            double* curve = j.curve.data();
            const int64_t base = span;
            if (gliding) {
                for (int64_t q = from; q < to; ++q) {
                    curve[static_cast<std::size_t>(q - base)] = cur;
                    cur = target + (cur - target) * kGlideMult;
                }
            } else {
                std::fill(curve + static_cast<std::size_t>(from - base),
                          curve + static_cast<std::size_t>(to - base), cur);
            }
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
            telemetrySnapshot_.offlineWaits++;
            const uint32_t gen = progress_.load(std::memory_order_acquire);
            if (allReady()) break;  // re-check before the wait (no lost wake)
            progress_.wait(gen, std::memory_order_acquire);
        }
    }

    // ---- 6) the mix (FIX ORDER: instance ascending, sample ascending) -----
    if (failed) {
        // Dry-only at each voice's position (the retire law's end state).
        for (int v = 0; v < activeVoices_; ++v) {
            const Instance& in = inst_[static_cast<std::size_t>(v)];
            if (!in.surface.active) continue;
            const double gL = in.surface.gainL, gR = in.surface.gainR;
            const int64_t d = static_cast<int64_t>(in.surface.delaySamples);
            for (int i = 0; i < n; ++i) {
                const int64_t c = (e0 + i) - d;
                if (c < activationGate_ || c >= p) continue;  // pre-gate: skip
                outL[i] += static_cast<float>(inRing_.at(c) * gL);
                outR[i] += static_cast<float>(inRing_.at(c) * gR);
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
            if (readWet(in, c, wet, seam)) {
                outL[i] += static_cast<float>(wet * gL);
                outR[i] += static_cast<float>(wet * gR);
                telemetrySnapshot_.wetVoiceFrames++;
                if (seam) telemetrySnapshot_.seamVoiceFrames++;
            } else {
                outL[i] += static_cast<float>(inRing_.at(c) * gL);
                outR[i] += static_cast<float>(inRing_.at(c) * gR);
                telemetrySnapshot_.dryFallbackVoiceFrames++;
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

bool VardelayBankHost::readWet(const Instance& in, int64_t c, double& out,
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
        out = j.wet.at(c - j.spanStart);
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
    out = std::cos(u) * prev.wet.at(c - prev.spanStart) +
          std::sin(u) * j.wet.at(c - j.spanStart);
    seam = true;
    return true;
}

// ---------------------------------------------------------------------------
// Workers
// ---------------------------------------------------------------------------

void VardelayBankHost::produceJob(Instance& in, Job& j) {
    const int64_t spanLen = wetLen_;
    const int64_t frontier = inFrontier_.load(std::memory_order_acquire);
    const int64_t mat = in.materialisedPub.load(std::memory_order_acquire);
    const int64_t eFloor = emissionFloor_.load(std::memory_order_acquire);
    const int64_t readFloor = eFloor - kDelayMargin;  // the delayed reads

    // Feed loop: offer the engine its unconsumed input in <= maxBlock chunks.
    while (j.consumed < spanLen) {
        const int64_t absPos = j.spanStart + j.consumed;
        const int64_t avail = frontier - absPos;
        if (avail <= 0) break;
        int64_t chunk = std::min<int64_t>({maxBlock_, spanLen - j.consumed, avail});
        chunk = std::min(chunk, inRing_.contiguous(absPos, chunk));
        if (chunk <= 0) break;
        const double* src = inRing_.writeAt(absPos);  // read view (const use)
        // Pacing (the collector's law): production must not outrun the
        // materialised curve by more than the pacing lead (the fade-before
        // lookahead W = seamX_).
        int64_t outCap = (mat - seamX_) - (j.spanStart + j.wetWritten);
        // Ring-space guard (the WORLD commit law): never produce further
        // than the delayed emission floor + capacity.
        outCap = std::min(outCap, (readFloor + j.wet.capacity()) -
                                      (j.spanStart + j.wetWritten));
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
            std::min<int64_t>(rep.outputFramesProduced, spanLen - j.wetWritten);
        if (append > 0) {
            j.wetWritten += append;
            j.wetPub.store(j.spanStart + j.wetWritten, std::memory_order_release);
        }
        if (rep.inputFramesConsumed == 0) break;  // pacing/lane bound: retry
                                                  // after the next block
        bumpProgress();
    }
    // The finish (exactly once, after all real input): the engine's bounded
    // tail. The collector accepts the semantic-zero edge (the seam's
    // ~zero-weight end hides it — the measured law).
    if (!j.finished && j.consumed >= spanLen) {
        j.finished = true;
        if (j.wetWritten < spanLen) {
            int64_t free = (readFloor + j.wet.capacity()) -
                           (j.spanStart + j.wetWritten);
            free = std::min(free, spanLen - j.wetWritten);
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
                        spanLen - j.wetWritten);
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
    if (j.wetWritten >= spanLen && !j.completedCounted) {
        j.completedCounted = true;
        jobsCompleted_.fetch_add(1, std::memory_order_relaxed);
        bumpProgress();
    }
}

bool VardelayBankHost::tryRunWork() {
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
            if (j.dead.load(std::memory_order_acquire) && want > idx) {
                bool expected = false;
                if (j.busy.compare_exchange_strong(expected, true,
                                                   std::memory_order_acq_rel)) {
                    if (buildJob(j, jobSpanStart(v, want), want)) {
                        jobsRecycled_.fetch_add(1, std::memory_order_relaxed);
                    }
                    j.busy.store(false, std::memory_order_release);
                    progressed = true;
                }
                continue;
            }
            // Production duty: an active voice's live job with pending work.
            if (v >= activeVoices_ || j.failed) continue;
            const bool pendingInput =
                j.consumed < wetLen_ &&
                inFrontier_.load(std::memory_order_acquire) >
                    (j.spanStart + j.consumed);
            const bool pendingFinish =
                !j.finished && j.consumed >= wetLen_ && j.wetWritten < wetLen_;
            if (!pendingInput && !pendingFinish) continue;
            bool expected = false;
            if (j.busy.compare_exchange_strong(expected, true,
                                               std::memory_order_acq_rel)) {
                produceJob(in, j);
                j.busy.store(false, std::memory_order_release);
                progressed = true;
            }
        }
    }
    return progressed;
}

void VardelayBankHost::quiesce() {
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

void VardelayBankHost::detachFromPool() { quiesce(); }

std::unique_ptr<IVoiceBank> makeBank(const char* engineId) {
    // R52: the wet-grid kernel is implemented for native.vardelay; every
    // later engine lands with its geometry (R53: pv/varispeed + the
    // windowed-splice mode). Unknown ids yield an inert slot.
    if (engineId == nullptr) return nullptr;
    const std::string_view id(engineId);
    if (id != "native.vardelay") return nullptr;
    auto host = std::make_unique<VardelayBankHost>();
    return host;  // IVoiceBank interface; prepare() validates the config
}

}  // namespace bank
}  // namespace octavox
