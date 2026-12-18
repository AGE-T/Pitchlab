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
//   * THE JOB GRID (two geometries, per engine — the collector's law):
//     wet-grid (duration-preserving: vardelay, pv.classic, pv.phaselocked):
//     long segments (kBankSegmentSeconds), 2 job slots per instance,
//     overlapping by the engine-native seam (vardelay: the crossfade W; pv:
//     the FFT size N), equal-power crossfades at the seams, grid start
//     staggered per instance (v * advance / n — the §11.3 phase-offset law).
//     windowed-splice (rate-following: varispeed): short output windows
//     (0.2 s), 15 ms splices, the rate-following read INSIDE each window,
//     the job's INPUT span = the window's envelope-scoped read reach
//     (ceil(O·envMax) + 96) — the input and wet lengths DIFFER (the
//     collector's split, R53).
//
//   * THE CURVE-RING (the choir's law): the wrapper IS the automation
//     source; the glide writes per-sample ratios into each job's curve
//     buffer from the SHARED Config glide constant (kGlideMult — one chord
//     change glides at the same rate on core and bank voices; a testable
//     law). The engine's prepare-time whole-curve scan sees the ENVELOPE
//     (per-engine policy, clamped into the engine's declared ratio domain —
//     R53: pv engines get the uniform-max fill, vardelay/varispeed the
//     alternating extrema fill, the collector's prefillCurve law); the
//     runtime curve is clamped into the engine/envelope domain with the
//     collector's slack law (defensive, COUNTED — telemetry.clampEvents:
//     a voice the engine cannot render sings at the domain edge, never a
//     fault).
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
#include <cmath>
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
    uint64_t jobsLate = 0;                // R55: the STARVATION telemetry —
                                          // steady-state dry EVENTS: a maximal
                                          // consecutive run of dry voice-frames
                                          // served PAST the warm horizon (per
                                          // voice: one event = one job hand-over
                                          // or production gap that reached the
                                          // mix — 0 in every admitted
                                          // configuration; the warm-up band's
                                          // dry frames are NOT events, they are
                                          // the law, counted in
                                          // dryFallbackVoiceFrames only)
    uint64_t starvedVoiceFrames = 0;      // R55: the frames behind the events
                                          // (the severity — the admission
                                          // table's dry% column derives from
                                          // this over the served total)
    bool failed = false;                  // a fault invalidated the bank (retire)
};

/// The bank configuration (preset-baked first — the R52 surface law: the
/// engine's own knobs are NOT host parameters). The per-engine fields are
/// read by the engine they name; the wrapper's banksSync carries the same
/// constants (the preset-baked law, processor-side).
struct BankConfig {
    const char* engineId = "native.vardelay";
    double excursionSeconds = 0.10;  // E: the Doppler excursion (vardelay)
    double crossfadeFrames = 1024.0; // W: the vardelay crossfade == the seam
    int fftSize = 2048;              // N: the pv FFT size == the pv seam
    int hopSize = 512;               // H: the pv hop
    double envelopeSemitones = 48.0; // the varispeed envelope cap (the
                                      // no-clamp default == the engine's
                                      // ±48 st domain; a tighter preset
                                      // trades reach for latency)
    int timepitchMode = 2;           // R54: native.timepitch's mode — 2 =
                                     // pitch_synced (TD-PSOLA, the bank
                                     // preset), 3 = pitch_formant (the FD
                                     // axis; the R56 preset-pack material),
                                     // 0/1 = fixed/adaptive (the OLA/WSOLA
                                     // wet-grid)
    int timepitchWindowFrames = 2048;  // R54: N (the fixed/adaptive seam +
                                     // Λ; the collector default)
    int signalsmithPreset = 0;       // R54: 0 default / 1 cheaper (the
                                     // library preset — the latency bound
                                     // follows)
    int worldF0Method = 0;           // R55: native.world's F0 method —
                                     // 0 = DIO (fast, the bank preset),
                                     // 1 = Harvest (accurate; the R56
                                     // preset-pack axis). The Λ is the
                                     // SAME for both (the collector's own
                                     // measured 80 ms headroom law)
    double worldFormantRatio = 1.0; // R56: native.world's formant warp —
                                     // 1.0 = the pure pitch axis (the R55
                                     // baked constant, the default-)
                                     // neutrality law); the FD warp's
                                     // sibling (the World Formant Warp
                                     // recipe's own axis, the R54 FD-)
                                     // identity's foundation). The Λ does
                                     // not move (both headroom constants
                                     // are the engine's own 80 ms law)
    int instances = 16;              // per-voice cardinality (<= kMaxBankVoices;
                                     // R55: native.world clamps to
                                     // kWorldBankInstanceCap — the §11.2
                                     // heavy-class admission law)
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
    /// R58: the ADMITTED instance count (the general admission law's
    /// clamp result at prepare — == the requested count when this
    /// machine's cap never bit; the banner/load line's N/16 numerator).
    /// Read any time after the construction (0 before the activation).
    virtual int instances() const = 0;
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
    // ---- the R53 swap machinery (the engine retire/fade/adopt law,
    // PITCHLAB_R51 §11.5) -----------------------------------------------
    /// Audio thread, block boundary: the wet-contribution gain TARGET. The
    /// internal per-frame ramp moves toward the target at kWetGainRampRate
    /// (linear in amplitude — the correlated-source crossfade law: a
    /// retiring and an adopting bank sum to a constant during the ramp).
    /// The default target (and the initial gain) is EXACTLY 1.0 — a bank
    /// nobody touches multiplies by 1.0, bit-neutral (the R52 lockstep
    /// record holds verbatim).
    virtual void setWetGainTarget(double g) = 0;
    /// Snap the gain CUR and TARGET together (no ramp) — the swap machinery's
    /// construct-time silence: a pending host starts at exactly 0 and ramps
    /// up only at its adoption. Call BEFORE the host processes (the handoff
    /// ordering makes the snap visible to the audio thread).
    virtual void setWetGainImmediate(double g) = 0;
    /// Audio thread poll: the ramp reached ~0 and the target IS 0 (the
    /// retire completion — the wrapper stops calling process() and hands
    /// the host to the freeing thread).
    virtual bool wetGainSilent() const = 0;
};

constexpr int kMaxBankVoices = 16;

/// (forward: the process-wide pool size — defined below, used by the
/// class-graded admission cap above it)
int poolThreadCount();

/// R55: the WORLD bank's ADMISSION CAP CEILING (the §11.2 heavy-class law:
/// "per section + admission cap (3–6, re-measured under the deep L)" —
/// the re-measured law's upper bound; the largest machine class's row).
constexpr int kWorldBankInstanceCap = 6;

/// R55: the WORLD bank's CLASS-GRADED admission cap — the static measured
/// table's row for THIS machine (the R51 admission policy: static and
/// measured first; dynamic RTF-based capping is a later extension). The
/// measured 1-instance RTF of the DIO bank preset is 0.416 total-CPU per
/// audio-second (the 2-core sandbox class; the 4-vCPU CI runner measures
/// its own row inside the delivery CI) — the cap grants 5 instances per
/// 3 pool threads (the RTF with a 1.44x safety factor: the seam transits
/// + the in-flight chunk depth + the measurement noise of the shared
/// classes), clamped to [1, kWorldBankInstanceCap]:
///   1 pool thread (2-3 hw cores)  -> 1 instance
///   2 pool threads (4-5 hw cores)  -> 3
///   3 pool threads                 -> 5
///   4+ pool threads (8+ hw cores)  -> 6 (the §11.2 ceiling)
/// The kernel CLAMPS the WORLD bank's instance count to this at prepare
/// (a voice over the cap stays on bank 0 — the frozen core's path; never
/// a fault); the wrapper bakes the same number into its WORLD preset
/// (the two agree by law — ONE definition, here).
inline int worldInstanceCapStatic() {
    const int pool = poolThreadCount();
    int n = (pool * 5) / 3;  // floor(pool / 0.6) — the measured law
    if (n < 1) n = 1;
    if (n > kWorldBankInstanceCap) n = kWorldBankInstanceCap;
    return n;
}

/// R57 (the owner's directive, verbatim): "World módban ne legyen silent
/// fallback, ameddig felhúzható, addig menjen. Aztán korlátozás." — no
/// silent fallback; as far as the machine can raise it, it goes; then the
/// cap. THE ADMISSION BECOMES A MEASURED LAW: a 1-instance calibration
/// render (the WORLD engine at the session's rate, ~0.25 s of 220 Hz
/// sine, driven offline ONCE PER PROCESS at setupProcessing — main
/// thread, before audio starts) measures THIS machine's true RTF, and the
/// cap = the same 1.44x safety law applied to the measured RTF
/// (worldCapFromRtf), with the CEILING AT THE VOICE COUNT (16): the
/// static law's own 6 was the pre-measurement bound (the §11.2 record's
/// upper row), and this round's owner directive lifts it — the honest
/// ledger records the amendment. The static table remains the law when
/// no calibration has landed (an unsupported rate, a calibration failure
/// — always VISIBLE through worldAdmissionCalibrated()).
/// worldInstanceCap() stays THE SINGLE DEFINITION: every consumer (the
/// wrapper's baked cfg.instances, the kernel's prepare clamp, the
/// wrapper tests' expectations) reads the same function -- the two agree
/// by law.
int worldInstanceCap();

/// Pin the WORLD admission (tests/tools; clamped [1, kMaxBankVoices]).
/// An explicit pin ALWAYS wins over the calibration (the calibration
/// installs only when no pin stands -- the tests' determinism contract).
void setWorldInstanceCap(int n);

/// The R57 admission law's PURE form (the test target): the cap granted
/// for a measured 1-instance RTF on a `pool`-thread machine -- the
/// 1.44x safety factor (the seam transits + the in-flight chunk depth +
/// the shared-class noise; the R55 law's own factor, unchanged), the
/// ceiling at the voice count (the "as far as it can be raised"
/// directive), the floor 1.
inline int worldCapFromRtf(int pool, double rtf) {
    if (pool < 1) pool = 1;
    if (!(rtf > 0.0) || !std::isfinite(rtf)) return 1;
    int n = static_cast<int>(std::floor(static_cast<double>(pool) /
                                        (rtf * 1.44)));
    if (n < 1) n = 1;
    if (n > kMaxBankVoices) n = kMaxBankVoices;
    return n;
}

/// Run the ONE-PER-PROCESS admission calibration at `sampleRate` (the
/// setupProcessing call, MAIN THREAD, before audio). Returns the
/// measured RTF; 0.0 when the calibration could not run (the static
/// table then stands -- worldAdmissionCalibrated() == false).
double calibrateWorldAdmission(double sampleRate);

/// The admission state (telemetry/tests): the calibrated flag + the
/// measured RTF (0.0 when the static law stands).
bool worldAdmissionCalibrated();
double worldAdmissionRtf();

//----------------------------------------------------------------------------
// R58: THE GENERAL ADMISSION LAW (the owner's stutter report -- "ha a master
// kapcsoló be van kapcsolva, akkor minden motor akad": the measured root
// cause is the pool's saturation under the ALWAYS-16 instance count -- the
// 2-core sandbox's probe row: pv.classic @96 k / 16 active voices = 84%
// dry, 1170 starve events, RTF 1.02 -- the engine layer disintegrates and
// the realtime lane's dry fallback IS the audible stutter; in ENGINE-VOICE
// mode the muted core no longer masks the fallback, every band is heard).
// THE LAW (the R55/R57 WORLD admission generalised to every engine):
//
//   * engineInstanceCap(engineId) -- THE SINGLE DEFINITION (the wrapper's
//     banner, the kernel's prepare clamp, the tests' expectations). WORLD
//     delegates to worldInstanceCap() (its own calibrated law, R57).
//   * Every OTHER engine: a 1-instance calibration drive AT THE FIRST
//     PREPARE of that engine (on the activation worker, inside prepare --
//     the drive runs BEFORE the allocation, ~0.25 s of sine at the
//     session's rate with the bank's OWN preset bag, wall-timed) measures
//     THIS machine's true per-instance RTF (the bank's curve/materialisation
//     overhead included -- the probe's honest class, not the engine-alone
//     study row); the cap = the SAME 1.44x safety law (capFromRtf), the
//     ceiling at the voice count (16).
//   * The STATIC table (the R51 study's published per-instance rows,
//     rate-scaled) stands when no calibration lands (the drive's failure
//     prints -- never silent). An explicit pin (setEngineInstanceCap /
//     setWorldInstanceCap -- tests/tools) ALWAYS wins: the determinism
//     contract.
//   * The kernel's prepare clamps EVERY bank's instance count to the cap
//     (a voice over the cap stays on bank 0 -- the frozen core's path,
//     never a fault); the wrapper's banner displays N/16 for any capped
//     engine (the R57 WORLD display generalised -- "no silent fallback").
//----------------------------------------------------------------------------

/// The pure admission law (the R57 worldCapFromRtf's own formula, the
/// general name): the cap granted for a measured 1-instance RTF on a
/// `pool`-thread machine -- the 1.44x safety factor, the ceiling at the
/// voice count, the floor 1.
inline int capFromRtf(int pool, double rtf) {
    if (pool < 1) pool = 1;
    if (!(rtf > 0.0) || !std::isfinite(rtf)) return 1;
    int n = static_cast<int>(std::floor(static_cast<double>(pool) /
                                        (rtf * 1.44)));
    if (n < 1) n = 1;
    if (n > kMaxBankVoices) n = kMaxBankVoices;
    return n;
}

/// R58: the admission cap of an engine id (the SINGLE DEFINITION).
/// WORLD = worldInstanceCap() (the R57 calibrated law); every other
/// engine = the process-wide calibrated table (the first prepare's
/// measured row), the static R51-study row (rate-scaled) when no
/// calibration landed, the explicit pin when one stands.
int engineInstanceCap(const char* engineId);

/// Pin an engine's admission cap (tests/tools; clamped [1, kMaxBankVoices]
/// -- an explicit pin ALWAYS wins over the calibration and the static row,
/// the WORLD law's own determinism contract).
void setEngineInstanceCap(const char* engineId, int n);

/// The engine's admission state (telemetry/tests): the calibrated flag +
/// the measured RTF (0.0 when the static row stands) for the given id.
bool engineAdmissionCalibrated(const char* engineId);
double engineAdmissionRtf(const char* engineId);

/// R58: the per-engine calibration drive (ONE PER ENGINE PER PROCESS, at
/// the bank's FIRST prepare -- the activation worker; `cfg` is the bank's
/// own config: the drive configures the engine with the bank's OWN preset
/// bag, the honest class). Returns the measured per-instance RTF (the
/// bank-class: the engine + the bank's per-voice overhead measured at the
/// drive) or 0.0 on failure (the static row then stands -- the failure
/// printed, never silent). The WORLD engine keeps its own
/// calibrateWorldAdmission (the R57 setupProcessing law) -- this drive is
/// a no-op for "native.world".
double calibrateEngineAdmission(const char* engineId, double sampleRate,
                                const BankConfig& cfg);

/// Construct a bank for an engine id (nullptr for an unknown engine — the
/// wrapper treats that as an inert bank slot). R53: the four spectral-bank
/// engines (vardelay, pv.classic, pv.phaselocked, varispeed). R54: +
/// native.timepitch (the mode-scoped geometry: fixed/adaptive the wet-grid,
/// psync/fd the windowed-splice with the tracker warm-up window) and
/// native.signalsmith (the time-aligned wet-grid, the job input extended by
/// the library latency). R55: + native.world (the DEEP BANK — the wet-grid
/// time-aligned geometry with the engine's own chunk seam, the instances
/// under the admission cap, the deep-L report).
std::unique_ptr<IVoiceBank> makeBank(const char* engineId);

/// The process-wide pool size (the WORLD law: clamp(cores - 2, 1, 8)).
int poolThreadCount();

}  // namespace bank
}  // namespace octavox
