#pragma once

// ---------------------------------------------------------------------------
// OCTAVOX VOICE BANK HOST — the R52 bank kernel (PITCHLAB_R51 study §11:
// the approved pool architecture; see
// PITCHLAB_R51_ENGINE_INTEGRATION_FEASIBILITY.md)
// ============================================================================
// THE DESIGN (the approved laws, in one place):
//
//   * Bank 0 = the frozen aligned-delay core (untouched; this file knows
//     nothing about it). A BankHost IS bank k >= 1: an additive wet layer
//     fed the SAME mono input (channel 0) and the SAME per-voice surface the
//     core receives, summed post-core pre-chain-end (the wrapper's
//     MultichannelShifter bank-wet injection point).
//
//   * THE POOL: one process-wide bounded worker pool (BankPool) serves every
//     bank and instance (the WORLD pool pattern promoted to the general
//     kernel — the R51 §10 approval). Audio thread NEVER waits (realtime
//     lane) and never touches an engine: ring write -> curve write ->
//     dispatch (atomics) -> mix ready partials in FIXED order -> not-ready
//     frames served latency-compensated dry at the voice's gain/pan position
//     (counted telemetry). Workers run engine->process()/finish() AND the
//     job recycling prepares (allocation never on the audio thread).
//
//   * THE JOB GRID (per instance, the collector's wet-grid law for
//     duration-preserving engines): long segments (kBankSegmentSeconds),
//     2 job slots per instance, overlapping by the engine-native seam
//     (seamX = the vardelay crossfade W), equal-power crossfades at the
//     seams, grid start staggered per instance (v * advance / n — the
//     §11.3 phase-offset law: seams and pool load spread across time).
//
//   * THE CURVE-RING (the choir's law): the wrapper IS the automation
//     source; the glide writes per-sample ratios into each job's curve
//     buffer from the SHARED Config glide constant (kGlideMult — one chord
//     change glides at the same rate on core and bank voices; a testable
//     law). The engine's prepare-time whole-curve scan sees the ENVELOPE
//     (the voice's full reachable ratio domain — no runtime clamp can fire,
//     no envelope-exit rebuild churn); the runtime curve is clamped to it
//     with the collector's slack law (defensive only).
//
//   * THE TWO-LANE DETERMINISM LAW (§11.4): offline lane (bounce, every
//     suite) — process() MAY wait (bounded) for the wet: bit-exact holds;
//     realtime lane — never waits: counted dry fallback. The paced
//     zero-fallback gate (>= 8 hw threads, wall-clock paced drive) is the
//     admission instrument (the collector CI law, inherited).
//
//   * LATENCY: the bank's chain-Latency is the collector adapter's
//     composition (Lambda = W + margins for vardelay — the curve-pacing
//     bound, NOT the engine's offline E + k declaration). The bank's wet
//     emission is read (pluginL - Lambda_bank) behind readiness — the
//     compensation band; the plugin reports max(core, deepest active bank).
// ---------------------------------------------------------------------------

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "exteng.h"

namespace octavox {
namespace bank {

/// The shared glide constant (the core's Config::kGlideMult — the R51 §11.5
/// law: ONE constant, cross-backend glide parity; asserted equal to the
/// core's at compile time in voice_bank_host.cpp).
inline constexpr double kGlideMult = 0.9995;

/// The per-voice motor surface (§11.1): exactly what the recipe layers
/// already compute for the core — ratio (g * 2^(semi/12)), the panned gain
/// pair, the singer's base delay in samples, and the active flag.
struct VoiceSurface {
    double ratio = 1.0;
    double gainL = 1.0;
    double gainR = 1.0;
    double delaySamples = 0.0;  // the choir base-delay law (samples)
    bool active = false;
};

/// The bank telemetry (counters only; the wrapper polls after process()).
struct BankTelemetry {
    uint64_t dryFallbackVoiceFrames = 0;  // voice-frames served dry (realtime lane)
    uint64_t wetVoiceFrames = 0;          // voice-frames served wet
    uint64_t seamVoiceFrames = 0;         // voice-frames read inside a seam blend
    uint64_t clampEvents = 0;             // runtime curve clamps into the envelope
    uint64_t engineExceptions = 0;        // worker engine faults (the bank falls back)
    uint64_t jobsCompleted = 0;           // jobs that produced their full wet
    uint64_t jobsRecycled = 0;            // slot re-stamps by workers
    uint64_t offlineWaits = 0;            // offline-lane bounded waits taken
    bool failed = false;                  // a fault invalidated the bank (retire)
};

/// The bank configuration (preset-baked first — the R52 surface law: the
/// engine's own knobs are NOT host parameters).
struct BankConfig {
    const char* engineId = "native.vardelay";
    double excursionSeconds = 0.10;  // E: the Doppler excursion (preset-baked)
    double crossfadeFrames = 1024.0; // W: the engine crossfade == the seam
    int instances = 16;              // per-voice cardinality (<= kMaxBankVoices)
};

/// The motor API (§11.1): what the recipe layers already drive, lifted to an
/// interface. The wrapper calls these EXACTLY where it drives the core.
class IVoiceBank {
public:
    virtual ~IVoiceBank() = default;
    /// Main thread OR worker (the async-activation law): allocates everything
    /// (rings, curves, engines' first prepare). Returns false on an
    /// unsupported configuration (the bank stays inert).
    virtual bool prepare(double sampleRate, int maxBlock, const BankConfig& cfg) = 0;
    /// Audio thread, allocation-free: request the ASYNC ACTIVATION — a pool
    /// worker performs prepare() (the ~46 MB allocation class NEVER happens
    /// on the audio thread; the RT-alloc gate). Idempotent while pending or
    /// prepared. The bank contributes nothing until activationDone().
    virtual void requestActivate(double sampleRate, int maxBlock,
                                 const BankConfig& cfg) = 0;
    /// Audio thread poll (acquire): the activation completed (prepare
    /// succeeded and the wet path is armed).
    virtual bool activationDone() const = 0;
    /// Audio thread, block boundary: the active voice count.
    virtual void setVoices(int n) = 0;
    /// Audio thread, block boundary: a voice's surface (wait-free store).
    virtual void applyVoice(int v, const VoiceSurface& s) = 0;
    /// Audio thread, block boundary: the PLUGIN's reported latency L (the
    /// emission alignment — the bank's wet for content position c is emitted
    /// with the block whose (streamPos − L) window covers c; the bank holds
    /// its wet (L − Λ_bank) behind readiness: the compensation band).
    virtual void setEmissionLatency(int64_t L) = 0;
    /// Audio thread: consume n mono input frames, ADD the bank's wet
    /// contribution for the SAME emission window into outL/outR (the
    /// fix-order law: bank order then voice order; the caller zeroes the
    /// buffers). Realtime lane never waits; offline lane may wait (bounded).
    virtual void process(const float* in0, float* outL, float* outR, int n) = 0;
    /// The bank's chain latency (frames; constant while prepared).
    virtual int64_t latencySamples() const = 0;
    /// The lane switch (atomic; the wrapper sets it from the host context).
    virtual void setRealtimeLane(bool realtime) = 0;
    /// Main thread (or after process on the audio thread — counters only).
    virtual const BankTelemetry& telemetry() const = 0;
    /// True while the wet path is warm (the first Lambda frames after
    /// activation are served dry regardless of lane).
    virtual bool warm() const = 0;
};

constexpr int kMaxBankVoices = 16;

/// Construct a bank for an engine id (nullptr for an unknown engine — the
/// wrapper treats that as an inert bank slot).
std::unique_ptr<IVoiceBank> makeBank(const char* engineId);

/// The process-wide pool size (the WORLD law: clamp(cores - 2, 1, 8)).
int poolThreadCount();

}  // namespace bank
}  // namespace octavox
