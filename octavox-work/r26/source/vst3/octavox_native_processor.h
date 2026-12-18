// ---------------------------------------------------------------------------
// OCTAVOX native core -- VST3 wrapper: the single-component effect (R16-P4b)
// ============================================================================
// PROVENANCE: this wrapper is OUR OWN independent harmonizer implementation
// built around the octavox native DSP core (our own design; see
// native/include/octavox/dsp.hpp). It is NOT a reproduction of the original
// Eventide Octavox plug-in; no target code is contained here and the original
// binary was never executed. The VST3 SDK (v3.7.12_build_20, Steinberg dual
// license) is used as-is and is NOT redistributed with this evidence package.
//
// DESIGN (see VST3_WRAPPER.md for the full note):
//   * SingleComponentEffect base: one object = IComponent + IAudioProcessor
//     + IEditController -- the SDK's supported minimal lifecycle for a
//     non-distributable effect; proper initialize/terminate, bus lists and
//     the host-managed parameter container come from the base.
//   * Buses: symmetric Main In/Out only, mono (1) or stereo (2) channels;
//     the DSP is a MultichannelShifter (one AlignedDelayLine engine per
//     channel = structural channel isolation).
//   * 39 parameters (6 global + 4 per voice x 8 + the R34 stereo width)
//     defined in octavox_params.h;
//     all host-automatable; the audio thread reads them EXCLUSIVELY through
//     the host's IParameterChanges queues (lock-free by design -- no shared
//     mutable state with the UI thread except the host-managed parameter
//     objects themselves).
//   * Sample-accurate automation: process() splits the host block into
//     segments at the parameter-event sample offsets and applies the events
//     at each segment start (the core's tested BLOCK-BOUNDARY semantics at
//     finer granularity). Bit-exact equivalence with the core's tested
//     block-boundary implementation is gated by the wrapper test suite
//     (octavox_vst3_tests.cpp, case segmentation_equivalence_BITEXACT).
//   * State: a versioned binary blob ('OVR1' v1) = full Config + the live
//     39-value surface (octavox_params.cpp writeStateData/readStateData).
//     Restore = prepare(Config) + re-apply the surface = the documented
//     deterministic-from-stream-position-0 contract. IComponent::setState /
//     getState are the authoritative paths; the EditController-state methods
//     are aliased to the same blob for hosts that use them.
//   * Latency: the engine's latencySamples() (the dry path is latency
//     aligned). Tail: a config-derived safe upper bound (the ring-range
//     law), documented in VST3_WRAPPER.md.
//   * In-place safety: hosts may pass in == out channel buffers; the core
//     requires non-aliasing, so aliased blocks are copied through
//     preallocated per-channel scratch (chunked, never grown, in process()).
//   * NO allocation and NO blocking locks in process(); everything is
//     preallocated in setActive()/setupProcessing (gated by the wrapper
//     test no_alloc_steady_state with the project's global-new counter).
// ---------------------------------------------------------------------------
#pragma once

#include "octavox_params.h"

#include "octavox/chord.hpp"
#include "octavox/dynamics.hpp"  // R43: the chord dynamics module
#include "octavox/dsp.hpp"
#include "octavox/telemetry.hpp"

#include "octavox_bag_surface.h"
#include "octavox_engine_voice.h"  // R57: the engine-voice vendor interface     // R56: the bank-bag vendor interface
#include "octavox_motor_load.h"  // R58: the motor-load vendor interface
#include "octavox_telemetry_interface.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
// (public.sdk/source/vst/vstsinglecomponenteffect.h is included FIRST by
// octavox_params.h -- the setState/getState rename ordering)

#include <atomic>
#include <mutex>
#include <vector>
#include <memory>

#include "base/source/timer.h"  // R53: the 50 ms duty timer (the L-report
                                 // + swap + free law, the collector's own)
#include "voice_bank_host.h"  // R52: the bank kernel (src/, include path)

namespace octavox {
namespace vst3wrap {

class OctavoxNativeProcessor : public Steinberg::Vst::SingleComponentEffect,
                               public IPitchTelemetry,
                               public IBagSurface,
                               public IEngineVoiceControl,
                               public IMotorLoad,
                               private Steinberg::ITimerCallback {
public:
    OctavoxNativeProcessor();
    ~OctavoxNativeProcessor() override;

    //--- R31: vendor queryInterface (the R29 vendor-interface pattern) -----
    // The m02-style telemetry is served through IPitchTelemetry (a custom
    // IID answered HERE, before the base chain), keeping the 38-parameter
    // automation surface and the state blob byte-frozen. R56: the BANK BAG
    // is served through IBagSurface the SAME way (queryInterface next to
    // the base chain -- the per-engine knobs are NOT host parameters, the
    // R52 iron rule 3 intact: the parameter count stays 80).
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID iid,
                                                 void** obj) SMTG_OVERRIDE;

    //--- from IPitchTelemetry (R31; see octavox_telemetry_interface.h) -----
    Steinberg::tresult PLUGIN_API getVoiceFrame(Steinberg::int32 voice,
                                                double* frame14) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API getCellId(Steinberg::int32 cell,
                                            Steinberg::int32* idOut) SMTG_OVERRIDE;
    Steinberg::uint64 PLUGIN_API consumeDirtyBits() SMTG_OVERRIDE;
    Steinberg::uint64 PLUGIN_API getDirtyBits() SMTG_OVERRIDE;

    //--- from IBagSurface (R56; see octavox_bag_surface.h) ------------------
    /// The BANK BAG edit path: sanitised through the descriptor table's
    /// law, the bank's config epoch bumps (a bag edit IS a config swap at
    /// the same engine index -- the R53 retire/fade/adopt machinery
    /// delivers it; the live L report follows mid-stream when the axis
    /// moves the latency). MAIN THREAD (the editor's UI thread / the
    /// state-restore / the preset-load paths).
    Steinberg::tresult PLUGIN_API setBagValue(Steinberg::int32 bank,
                                              Steinberg::int32 key,
                                              double value) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API getBagValue(Steinberg::int32 bank,
                                               Steinberg::int32 key,
                                               double* valueOut) SMTG_OVERRIDE;
    Steinberg::uint64 PLUGIN_API getBagEpoch(Steinberg::int32 bank) SMTG_OVERRIDE;

    //--- from IEngineVoiceControl (R57; see octavox_engine_voice.h) ---------
    /// The ENGINE-VOICE mode flag setter. MAIN THREAD (the editor's
    /// switch -- the same writer contract the bag has). Bookkeeping only:
    /// ON remembers the CURRENT WetDry as the restore value (the editor
    /// performs the parameter macro itself, host-legally, BEFORE this
    /// call -- the surface still carries the pre-mode value here); OFF
    /// keeps the remembered value for the next OFF macro. The flag rides
    /// the blob v13 section; NO audio path of its own (the coherence
    /// law: a mode-ON render == the same surface with WetDry=0 by hand).
    Steinberg::tresult PLUGIN_API setMode(Steinberg::int32 on) SMTG_OVERRIDE;
    /// The mode flag + the remembered pre-mode WetDry (any thread).
    Steinberg::tresult PLUGIN_API getMode(Steinberg::int32* onOut,
                                          double* savedWetOut) SMTG_OVERRIDE;
    /// The R57 WORLD admission read (the "no silent fallback" law -- the
    /// banner's N/16). Any thread.
    Steinberg::tresult PLUGIN_API getWorldAdmission(
        Steinberg::int32* admittedOut, Steinberg::int32* requestedOut) SMTG_OVERRIDE;

    //--- from IMotorLoad (R58; see octavox_motor_load.h) --------------------
    /// The per-bank admission pair (the general admission law's display --
    /// the N/16 of ANY capped engine, the no-silent-fallback law). Any
    /// thread (the cached host state).
    Steinberg::tresult PLUGIN_API getBankAdmission(
        Steinberg::int32 bank, Steinberg::int32* admittedOut,
        Steinberg::int32* requestedOut) SMTG_OVERRIDE;
    /// The bank's LIVE motor load (the stutter made visible: the dry
    /// percent + the starvation events of the last 50 ms poll window).
    /// Any thread (the duty's cached atomics).
    Steinberg::tresult PLUGIN_API getMotorLoad(
        Steinberg::int32 bank, double* dryPercentOut,
        Steinberg::int32* starveEventsOut) SMTG_OVERRIDE;

    // The SDK's documented pattern for an FObject-based class that adds an
    // extra FUnknown-derived interface (fobject.h): declare the refcount
    // in the most-derived class so it overrides BOTH FUnknown subobjects
    // (the SingleComponentEffect chain and the IPitchTelemetry branch).
    REFCOUNT_METHODS(SingleComponentEffect)

    //--- from IEditController ----------------------------------------------
    // R33: the minimal editor (IPlugView; fixed-size software-rendered
    // view -- see octavox_minimal_view.h). The processor itself owns no
    // view state; every createView call hands out a fresh MinimalView.
    Steinberg::IPlugView* PLUGIN_API createView(
        const Steinberg::FIDString name) SMTG_OVERRIDE;

    //--- from IPluginBase ---------------------------------------------------
    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API terminate() SMTG_OVERRIDE;

    //--- from IComponent ----------------------------------------------------
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    // EditController-state aliases (some hosts call these on the combined
    // component; they carry the SAME full state blob -- idempotent).
    Steinberg::tresult PLUGIN_API setEditorState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API getEditorState(Steinberg::IBStream* state) SMTG_OVERRIDE;
    // R20-P0: IEditController::setComponentState -- the base returns
    // kNotImplemented; aliased to the authoritative setState so hosts that
    // drive the controller path get the parameter-value sync (idempotent).
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream* state) SMTG_OVERRIDE;

    //--- from IAudioProcessor ----------------------------------------------
    Steinberg::tresult PLUGIN_API setBusArrangements(Steinberg::Vst::SpeakerArrangement* inputs,
                                                     Steinberg::int32 numIns,
                                                     Steinberg::Vst::SpeakerArrangement* outputs,
                                                     Steinberg::int32 numOuts) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API canProcessSampleSize(Steinberg::int32 symbolicSampleSize) SMTG_OVERRIDE;
    Steinberg::uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup& setup) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setProcessing(Steinberg::TBool state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) SMTG_OVERRIDE;
    Steinberg::uint32 PLUGIN_API getTailSamples() SMTG_OVERRIDE;

    //--- factory ------------------------------------------------------------
    static Steinberg::FUnknown* createInstance(void* /*context*/) {
        return static_cast<Steinberg::Vst::IAudioProcessor*>(new OctavoxNativeProcessor());
    }

    OBJ_METHODS(OctavoxNativeProcessor, Steinberg::Vst::SingleComponentEffect)

    // Exposed for the in-process wrapper test (read-only diagnostics).
    const Config& engineConfig() const { return cfg_; }
    const Surface& liveSurface() const { return surface_; }
    bool engineReady() const { return engineReady_; }

    /// R53: the MAIN-THREAD duty poll — the 50 ms timer's body (the L-report
    /// flush + the swap construction + the retired hosts' free). PUBLIC by
    /// design: the minimal view's Linux timer calls it as the fallback
    /// carrier (where the SDK Timer needs a platform run loop), and the
    /// wrapper tests drive it at deterministic block boundaries (the
    /// simulated host's main thread). MAIN THREAD ONLY (the same contract
    /// as the editor poll).
    void banksMainDuty();

private:
    // -- engine + live state (see the threading notes in VST3_WRAPPER.md) ---
    MultichannelShifter engine_;
    Config cfg_{};            // the engine configuration (core defaults until
                              // a state restore carries others)
    Surface surface_{};       // the live 52-value mirror; written ONLY from
                              // process() (audio thread; authoritative) and
                              // from setState (host guarantees processing is
                              // paused -- documented reliance)
    int channels_ = 2;        // negotiated bus channel count (1 or 2)
    bool engineReady_ = false;
    bool active_ = false;

    /// R42: the last applied chord recipe's active voice count (0 = no
    /// chord applied). Feeds the telemetry poll's voice count in chord
    /// mode (the manual Voices parameter is inert there). Audio thread.
    int lastChordVoices_ = 0;

    /// R43: the dynamic layer's phase -- the number of stream samples
    /// processed since the cycle's last home position. The block tick
    /// applies the motion/drift targets at the block's START phase and
    /// then advances by the block length (the phase law, pinned by the
    /// wrapper suite). Reset to 0 on every layer-defining edit (mode,
    /// seed, motion, drift: the cycle restarts at the recipe's home
    /// position). Audio thread.
    uint64_t dynSamplePos_ = 0;

    /// R44: the last chord-pushed per-voice base delay, in SAMPLES (all
    /// NaN = never pushed; initialised in the constructor). The engine's
    /// setVoiceBaseDelay is NOT a no-op at an unchanged value: the pending
    /// apply re-computes the park target of every parking voice from its
    /// CURRENT fractional phase (applyPendingSurface -> parkVoice), so
    /// re-pushing an unchanged delay every block would perturb the parked
    /// reads and break the R43 neutrality on the spectral modes
    /// (probe-measured: 144000/144000 samples differ without the cache).
    /// The chord layer therefore pushes ONLY on change; the cache is
    /// invalidated whenever the manual layer takes the delays back
    /// (applyManualVoices) or the whole surface is re-applied
    /// (applyFullSurface -- a re-prepare or a state restore).
    double chordDelayCache_[kEngineVoiceCapacity] = {};

    // -- R31: m02-style telemetry (poller + dirty bits; see telemetry.hpp) --
    TelemetryPoller telemetry_;
    /// The latency value last handed to the host via
    /// restartComponent(kLatencyChanged) (0 = none yet). Main thread only.
    uint32 lastLatencyReported_ = 0;
    /// Notify the host when the reported latency changed (the R30 U-2
    /// principle: the latency must be live-updated whenever a prepare or a
    /// configuration change alters it). MAIN THREAD ONLY (setupProcessing /
    /// setActive / setState paths -- per the VST3 spec restartComponent is
    /// a main-thread call).
    void notifyLatencyIfChanged();

    // -- preallocated scratch for in-place (aliased) host buffers -----------
    std::vector<float> scratch_[2];
    int scratchCap_ = 0;      // samples per channel currently allocated

    // -- helpers (audio thread; no allocation, no locks) --------------------
    double sampleRate() const { return processSetup.sampleRate > 0
                                        ? static_cast<double>(processSetup.sampleRate)
                                        : cfg_.sample_rate; }
    double globalRatio() const;
    /// R42: is the chord layer active (surface chord mode > 0)?
    bool chordActive() const { return surface_.chordMode >= 0.5; }
    /// R43: is the DYNAMIC layer active (a chord mode AND at least one of
    /// motion/drift nonzero)? When false the block tick touches the
    /// engine ZERO times (the default surface is bit-identical to the
    /// pre-R43 behaviour -- the master neutrality law).
    bool dynamicsActive() const {
        return chordActive() && (surface_.chordMotion != 0.0 ||
                                 surface_.chordDrift > 0.0);
    }
    /// R43: is the PAN layer engaged (pan > 0 on a stereo configuration)?
    /// Mono ignores the pan (one channel = no field; the broadcast gain
    /// path is used unchanged).
    bool panActive() const {
        return surface_.chordPan > 0.0 && channels_ > 1;
    }
    /// R48: is the MORPH layer active (a live chord, a real target, an
    /// interior amount)? When false the morph branch touches the engine
    /// ZERO times (the default surface is bit-identical to the pre-R48
    /// behaviour -- the master neutrality law). The gate is deliberately
    /// the same shape as dynamicsActive(): amount 0 with a target set is
    /// still inert (morphRecipe returns A bit for bit at t <= 0 -- the
    /// short-circuit just saves the target recipe build).
    bool morphActive() const {
        return chordActive() && surface_.morphMode >= 0.5 &&
               surface_.morphAmount > 0.0;
    }
    /// R49: is the WANDER layer active (a live chord with a nonzero
    /// amount)? When false the wander branch touches the engine ZERO
    /// times (the default surface is bit-identical to the pre-R49
    /// behaviour -- the master neutrality law; the law itself also
    /// returns r bit for bit at wander 0 and at the home phase -- the
    /// double gate is the doctrine, not a load-bearing branch).
    bool wanderActive() const {
        return chordActive() && surface_.chordWander > 0.0;
    }
    /// Push `n` per-voice layer gains through the pan law: pan inactive ->
    /// the BROADCAST setVoiceGain (the R42 call, bit-identical); active ->
    /// per-channel setVoiceGainChannel with layer_gain * pan_gain (the
    /// equal-power-x2 law; the engine's ramps carry the transition).
    /// R47: the position is each voice's OWN pan parameter (the manual
    /// layer's stage -- the R43/R44 auto even-slot grid is retired from
    /// the manual layer: a single voice stands DEAD CENTER until placed).
    void pushVoiceGains(const double* gains, int n);
    /// R43: re-apply the MANUAL layer's gains through the pan law (the
    /// pan parameter's manual-mode handler -- ratios/mutes/delays are
    /// untouched; only the gains move).
    void applyManualGains();
    /// R42: apply the chord recipe (mode, seed) to the engine's voice
    /// layer: all kEngineVoiceCapacity slots get ratio + gain (no stale
    /// state can survive a preset switch), then setVoices(nActive) -- the
    /// motor's activation/gain/normalisation ramps make the switch
    /// click-free by construction.
    void applyChordToEngine();
    /// R42: re-apply the MANUAL surface's voice layer (the chord->Off
    /// transition: the manual values were mirroring all along).
    void applyManualVoices();
    /// setSpread/setRatio clear the per-voice overrides (core contract), so
    /// the wrapper re-applies every non-zero voice offset after them; in
    /// chord mode the recipe is re-applied on top (the chord owns the
    /// voice layer -- the Pitch glide carries the whole chord).
    void retargetRatios();
    void applyVoiceRatio(int v);
    /// Apply ONE parameter (plain value) to the surface mirror + the engine.
    void applyParamToEngine(uint32_t id, double plain);
    /// R35: rebuild + push the Low End parameter block to the core's
    /// chain-end stage (one call per Low End parameter change).
    void applyLowEndToEngine();
    /// Apply the whole surface to a freshly prepared engine (canonical order
    /// -- mirrored by the wrapper test's hand-driven reference).
    void applyFullSurface();
    /// Ensure the in-place scratch covers `n` samples; grows only outside
    /// process() (setActive/setupProcessing); process() chunks instead.
    void ensureScratch(int n);
    /// One core process() call for [pos, end) with aliasing protection.
    void processChunk(const float* const* in, float* const* out, int pos, int end);

    // -- R52: the bank kernel layer (see PITCHLAB_R51 §11) ------------------
    /// R53: the 50 ms duty tick (the ITimerCallback mix-in; the SDK Timer
    /// runs it on a platform thread with a run loop — the editor's Linux
    /// timer polls banksMainDuty() directly as the fallback carrier).
    void onTimer(Steinberg::Timer* timer) override;
    /// The bank hosts (constructed at setActive — the async-activation law;
    /// nullptr slots are inert). Never touched at the default surface.
    /// R53: the ADOPT side of the swap machinery — the audio thread owns
    /// these pointers at block boundaries (one exchange per swap).
    std::unique_ptr<bank::IVoiceBank> bankHosts_[kBankCount];
    /// R53 (the engine retire/fade/adopt law, §11.5): the pending swap-in
    /// host — CONSTRUCTED + ACTIVATED by the main-thread duty (the 50 ms
    /// timer / the editor poll fallback), handed off here (release), ADOPTED
    /// by the audio thread when warm (acquire). Nullptr = no swap in flight.
    std::atomic<bank::IVoiceBank*> bankPending_[kBankCount] = {};
    /// R53: the retiring host (the swap's fade-out side) — parked by the
    /// audio thread at the adopt, PROCESSED each block until wetGainSilent(),
    /// then pushed to the free ring (the audio thread is the single
    /// producer; the duty timer drains + frees).
    bank::IVoiceBank* bankRetiring_[kBankCount] = {};
    /// R53: the SPSC retire ring (audio-thread pushes, timer pops + frees;
    /// the entry is freeable once the block counter passes its park block —
    /// the audio thread's last touch is ordered before that increment).
    static constexpr int kBankFreeRing = 16;
    std::atomic<bank::IVoiceBank*> bankFreeRing_[kBankFreeRing] = {};
    std::atomic<uint64_t> bankFreeRingBlock_[kBankFreeRing] = {};
    std::atomic<uint32_t> bankFreeHead_{0};  // the producer index (audio)
    std::atomic<uint32_t> bankFreeTail_{0};  // the consumer index (timer)
    /// R53: the wrapper's track of each active host's engine index (the
    /// swap detection compares it with the live selector value).
    int bankActiveEngineIdx_[kBankCount] = {-1, -1, -1, -1};
    /// R53: the pending host's engine index (the duty timer's swap record,
    /// written at the hand-off; the adopt checks it against the selector).
    std::atomic<int> bankPendingIdx_[kBankCount] = {};
    /// R53: the audio thread's swap request (the timer constructs when set).
    std::atomic<bool> bankSwapWanted_[kBankCount] = {};
    /// R53: the process() block counter (the retire ring's grace clock) and
    /// the L-change flag (the kLatencyChanged report's audio-thread side).
    std::atomic<uint64_t> bankBlockCounter_{0};
    std::atomic<bool> latencyNotifyPending_{false};
    int64_t bankLastLatencyAudio_ = -1;  ///< the last L seen on the audio side
    /// R53: the 50 ms main-thread duty timer (the latency report + the swap
    /// construction + the retired-host freeing — the collector's own
    /// mechanism, kLatencyPollMs, inherited verbatim; the editor's Linux
    /// timer is the fallback carrier where the SDK timer needs a run loop).
    Steinberg::Timer* bankDutyTimer_ = nullptr;
    bool banksAnyActive_ = false;   ///< cached: master && any bank enabled
    bool banksConfigDirty_ = true;  ///< audio thread: (re)activation due
    double bankMixCur_[kBankCount] = {};   ///< the slewed mix gate (10 ms)
    std::vector<float> bankWetInj_[2];     ///< the injection pair
    std::vector<float> bankWetB_[kBankCount][2];  ///< per-bank wet scratch
    int bankWetCap_ = 0;
    bool banksRealtimeLane_ = true;  ///< the lane flag cache (R52)
    bool banksNeedSurfacePush_ = false;  ///< a bank activated: re-push voices
    bool banksWereReady_[kBankCount] = {};  ///< the activation transitions
    // -- R56: THE BANK BAG (the surface closure's core state) -------------
    /// The canonical bag rows (sanitised by construction; the canonical
    /// defaults == the R55 preset-baked constants). Read by ANY thread
    /// through the seqlock; written ONLY under bagMutex_ with the seqlock
    /// protocol (odd = writer in flight).
    double bankBag_[kBankCount][bag::kSlotCount];
    /// The live-bag SEQLOCK: one counter per bank. The audio thread's
    /// initial-activation path reads the LIVE bag (not a stale snapshot)
    /// wait-free with a bounded retry; the writer pair runs under the
    /// writer mutex (the editor's UI thread / the state restore).
    std::atomic<uint64_t> bagSeq_[kBankCount] = {};
    /// The CONFIG EPOCH per bank (monotone from 1; bumps on every bag
    /// edit). The swap detection compares it with the active host's
    /// adopted epoch -- a bag edit is a config swap at the same engine
    /// index, delivered through the R53 retire/fade/adopt machinery.
    std::atomic<uint64_t> bagEpoch_[kBankCount] = {};
    /// The active host's adopted epoch (audio thread; the epoch of the
    /// config the ACTIVE host runs).
    uint64_t bankActiveEpoch_[kBankCount] = {};
    /// The pending host's epoch (the duty timer's swap record, written at
    /// the hand-off; the adopt takes it).
    std::atomic<uint64_t> bankPendingEpoch_[kBankCount] = {};
    /// The first-activation epoch record (the epoch of the config the
    /// async-activation worker is preparing; set at the FIRST request --
    /// requestActivate is idempotent, the first call's config wins).
    uint64_t bankReqEpoch_[kBankCount] = {};
    bool bankReqEpochRecorded_[kBankCount] = {};
    /// The writer pair's mutex (setBagValue / setState / the state
    /// restore path -- MAIN THREAD only by contract).
    mutable std::mutex bagMutex_;
    /// R57: the ENGINE-VOICE mode flag (0 off / 1 on; the editor's
    /// BANKS-panel switch; setMode writes MAIN THREAD, getMode reads any
    /// thread -- a single flag needs no seqlock) and the remembered
    /// pre-mode WetDry (the OFF macro's restore value; both persist in
    /// the blob v13 section).
    std::atomic<int> engineVoiceMode_{0};
    std::atomic<double> engineVoiceSavedWet_{1.0};
    /// R58: the motor-load cache (the 50 ms duty's poll -- the stutter
    /// made visible): the per-bank admission count, the live dry percent
    /// (the last window's served split) and the window's starvation
    /// events. The poll runs on the MAIN thread (banksMainDuty); the
    /// getters read the atomics (any thread).
    std::atomic<int> motorAdmitted_[kBankCount]{};
    std::atomic<double> motorDryPct_[kBankCount]{};
    std::atomic<int> motorStarve_[kBankCount]{};
    /// R58: the poll's previous counters (the 50 ms delta window -- the
    /// LIVE load, not the cumulative; main thread only).
    uint64_t motorPrevWet_[kBankCount] = {};
    uint64_t motorPrevDry_[kBankCount] = {};
    uint64_t motorPrevLate_[kBankCount] = {};
    /// The enabled engine id for bank b (false: disabled/unknown -> inert).
    bool bankEngineIdOf(int b, const char** id) const;
    /// R53: the raw selector index for bank b (no master/enable gate — the
    /// construct/swap paths read the choice itself, clamped append-only).
    int bankEngineIdxBySelector(int b) const;
    /// R53: the per-engine preset-baked BankConfig (the wrapper's table —
    /// the same constants the R52 law baked for vardelay). R56: the LIVE
    /// BANK BAG of bank b overrides the baked fields (the canonical
    /// defaults == the baked constants: the default bag reproduces the R55
    /// configuration BIT-EXACTLY -- the default-neutrality law); the hop
    /// clamps DOWN into H <= N/2 (the descriptor table's materialisation
    /// law). Reads the live bag through the seqlock (audio-thread safe).
    bank::BankConfig bankConfigFor(int b, const char* engineId) const;
    /// R56: the LIVE bag snapshot of bank b (the seqlock read, bounded
    /// retry; the canonical defaults on an impossible torn read).
    void bagSnapshot(int b, double out[bag::kSlotCount]) const;
    /// R52: does bank b run (master + enable + a valid engine)?
    bool bankShouldRun(int b) const;
    /// Main thread: construct the hosts + the wet scratch (setActive).
    void banksConstruct();
    /// Main thread: destroy the hosts (setActive(false)/destructor).
    void banksTeardown();
    /// Audio thread, once per block BEFORE the segmentation loop: issue the
    /// async activation requests for newly enabled banks; the swap ADOPT
    /// (one pointer exchange when the pending host is warm); refresh the
    /// emission-latency alignment; slew the mix gates.
    void banksSync(int n);
    /// Audio thread: compute the block's bank wet into bankWetInj_ (the
    /// fix-order law: bank order ascending) from the chunk's mono input.
    /// R53: the pending (silent, warming) and retiring (fading) hosts are
    /// processed alongside the active one (the swap window's cost).
    void banksProcessChunk(const float* in0, int n);
    /// Audio thread: park a retired host into the free ring (false: the
    /// ring is full — retry next block; the host stays with its owner).
    bool pushRetire(bank::IVoiceBank* h);
    /// The bank mirror of the voice surface (the same motor values the core
    /// receives; called from applyChordToEngine / the manual paths).
    void banksPushSurfaces(const double* semi, const double* gains,
                           const double* panPos, const double* delayMs,
                           int nActive, double g);
    void banksPushManual();
};

}  // namespace vst3wrap
}  // namespace octavox
