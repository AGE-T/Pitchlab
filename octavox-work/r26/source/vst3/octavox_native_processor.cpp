// ---------------------------------------------------------------------------
// OCTAVOX native core -- VST3 wrapper: the single-component effect impl
// (R16-P4b). See octavox_native_processor.h for the design note.
// ============================================================================
#include "octavox_native_processor.h"

#include "octavox_build_config.h"
#include "octavox_ids.h"
#include "octavox_minimal_view.h"

#include "exteng.h"  // R52: the bank engine list (bankEngineIdOf)

#include "base/source/fstreamer.h"
#include "base/source/fobject.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "public.sdk/source/vst/vstbus.h"

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace octavox {
namespace vst3wrap {

using Steinberg::int32;
using Steinberg::tresult;
using Steinberg::uint32;
using Steinberg::uint64;
using Steinberg::TBool;
using Steinberg::IBStream;
using namespace Steinberg::Vst;

// Fresh UIDs minted for this wrapper (not copied from any SDK sample);
// per-variant FUIDs since R18-WDB, per-ROUND identities since R40 (see
// octavox_build_config.h -- the side-by-side law: a host keys a plugin by
// its class FUID, so every delivery round mints its own):
//   LAGRANGE6  processor {2463B082-0D3A-BAAD-5CB5-B374A4A5F9BE} (R40 mint)
//              factory   {C4577231-FB3D-EB97-118C-9C5C0563CC7C} (R40 mint)
//   OBSKERNEL6 processor {463DFFF7-1E95-1A24-CB01-0934F8BDB2DD} (R40 mint)
//              factory   {1FB51E67-F87A-A310-E7FD-813D98AC8694} (R40 mint)
// (declared as constexpr TUIDs in octavox_build_config.h -- DECLARE_UID form;
//  the R16-R39 lineage UIDs are retired with the installed older builds)

//==========================================================================
// Construction / lifecycle
//==========================================================================

OctavoxNativeProcessor::OctavoxNativeProcessor() {
    surface_ = defaultSurface();
    cfg_ = defaultConfig();
    // R56: the BANK BAG initialises at the CANONICAL defaults (== the R55
    // preset-baked constants -- the default-neutrality law: the default bag
    // reproduces the R55 configuration bit-exactly at every engine choice;
    // the blob chain test pins it on both sides of the version line).
    for (int b = 0; b < kBankCount; ++b) {
        for (int k = 0; k < bag::kSlotCount; ++k)
            bankBag_[b][k] = bag::kCanonicalDefaults[k];
        bagSeq_[b].store(0, std::memory_order_relaxed);
        bagEpoch_[b].store(1, std::memory_order_relaxed);
    }
    processSetup.sampleRate = 0;
    processSetup.maxSamplesPerBlock = 0;
    // R44: the chord delay-push cache starts NEVER-PUSHED (all NaN).
    for (int v = 0; v < kEngineVoiceCapacity; ++v)
        chordDelayCache_[v] = std::numeric_limits<double>::quiet_NaN();
}

OctavoxNativeProcessor::~OctavoxNativeProcessor() {
    // R53: the duty timer must NEVER fire into a destructing processor —
    // stop it first (terminate() normally did; this is the non-conformant
    // host's belt-and-suspenders). The bank hosts' unique_ptrs then
    // destruct in member order (each quiesces: pool detach + drain).
    if (bankDutyTimer_ != nullptr) {
        bankDutyTimer_->stop();
        bankDutyTimer_->release();
        bankDutyTimer_ = nullptr;
    }
    // R53 (the exit-drain law): a processor destroyed without the
    // setActive(false) cycle (the wrapper tests' direct terminate+release;
    // a non-conformant host) must not LEAK the swap machinery's hosts —
    // the pending/retiring/free-ring hosts are raw pointers only
    // banksTeardown() drained. A leaked host keeps the process-wide pool
    // non-empty, its exit-time destructor finds joinable threads and the
    // std::terminate aborts AFTER main — losing the buffered test output
    // (the measured failure class of this round). The processing is
    // stopped by definition at destruction — the drain is safe.
    for (int b = 0; b < kBankCount; ++b) {
        if (bank::IVoiceBank* p = bankPending_[b].exchange(nullptr)) delete p;
        if (bank::IVoiceBank* r = bankRetiring_[b]) {
            bankRetiring_[b] = nullptr;
            delete r;
        }
    }
    while (true) {
        const uint32_t tail = bankFreeTail_.load(std::memory_order_relaxed);
        if (tail == bankFreeHead_.load(std::memory_order_acquire)) break;
        if (bank::IVoiceBank* h = bankFreeRing_[tail % kBankFreeRing].exchange(nullptr))
            delete h;
        bankFreeTail_.store(tail + 1, std::memory_order_release);
    }
}

//==========================================================================
// R31: vendor telemetry interface + the latency-truth notification
//==========================================================================

tresult PLUGIN_API OctavoxNativeProcessor::queryInterface(const Steinberg::TUID iid,
                                                          void** obj) {
    // The vendor telemetry IID is answered FIRST (the R29 vendor-interface
    // pattern); everything else (IComponent/IAudioProcessor/IEditController/
    // IConnectionPoint/FUnknown...) falls through to the base chain. R56:
    // the BANK BAG's IBagSurface answers the SAME way -- next to the base
    // chain, before the fall-through.
    QUERY_INTERFACE(iid, obj, IPitchTelemetry::iid, IPitchTelemetry)
    QUERY_INTERFACE(iid, obj, IBagSurface::iid, IBagSurface)
    // R57: the ENGINE-VOICE mode's vendor interface answers the same way
    // (the mode flag is NOT a host parameter -- the 80 stays 80).
    QUERY_INTERFACE(iid, obj, IEngineVoiceControl::iid, IEngineVoiceControl)
    // R58: the motor-load vendor interface (the admission caps + the live
    // dry/starve meter -- the stutter made visible).
    QUERY_INTERFACE(iid, obj, IMotorLoad::iid, IMotorLoad)
    return SingleComponentEffect::queryInterface(iid, obj);
}

tresult PLUGIN_API OctavoxNativeProcessor::getVoiceFrame(int32 voice, double* frame14) {
    if (!frame14 || voice < 0 || voice >= kTelemetryMaxVoices)
        return Steinberg::kResultFalse;
    for (int id = 0; id < kTelIdCount; ++id) frame14[id] = telemetry_.cell(voice, id);
    return Steinberg::kResultTrue;
}

tresult PLUGIN_API OctavoxNativeProcessor::getCellId(int32 cell, int32* idOut) {
    if (!idOut || cell < 0 || cell >= kTelIdCount)
        return Steinberg::kResultFalse;
    // Cells 0..6 are reserved (the original's m02 handled ids 7..13; we
    // keep the numbering aligned for cross-reference readability).
    *idOut = (cell >= kTelCentsFromC4) ? cell : -1;
    return Steinberg::kResultTrue;
}

uint64 PLUGIN_API OctavoxNativeProcessor::consumeDirtyBits() {
    return telemetry_.consumeDirtyBits();
}

uint64 PLUGIN_API OctavoxNativeProcessor::getDirtyBits() {
    return telemetry_.dirtyBits();
}

//==========================================================================
// R56: the BANK BAG vendor surface (IBagSurface; see octavox_bank_bag.h)
//==========================================================================

void OctavoxNativeProcessor::bagSnapshot(int b, double out[bag::kSlotCount]) const {
    // The LIVE-bag SEQLOCK read (any thread; the audio thread's
    // initial-activation path and the duty construct read the LIVE bag
    // here -- never a stale snapshot). Bounded retry: a correct writer
    // pair runs under bagMutex_ with the even/odd protocol, so a torn read
    // is practically impossible; the bounded fallback carries the
    // canonical defaults (defensive only).
    if (b < 0 || b >= kBankCount || out == nullptr) return;
    for (int attempt = 0; attempt < 64; ++attempt) {
        const uint64_t s0 = bagSeq_[b].load(std::memory_order_acquire);
        if (s0 & 1u) continue;  // writer in flight
        for (int k = 0; k < bag::kSlotCount; ++k) out[k] = bankBag_[b][k];
        const uint64_t s1 = bagSeq_[b].load(std::memory_order_acquire);
        if (s0 == s1) return;  // consistent pair
    }
    // The impossible torn read: the canonical defaults (defensive).
    for (int k = 0; k < bag::kSlotCount; ++k) out[k] = bag::kCanonicalDefaults[k];
}

tresult PLUGIN_API OctavoxNativeProcessor::setBagValue(int32 bank, int32 key,
                                                       double value) {
    // MAIN THREAD (the editor's UI thread / the state-restore / the
    // preset-load paths -- the writer pair's contract). The value law is
    // the descriptor table's OWN (octavox_bank_bag.h: clamp/quantise or
    // the nearest choice) -- one law for every consumer; the epoch bumps
    // ONLY on a real change (a no-op edit is not an edit); the seqlock
    // pair publishes the row.
    if (bank < 0 || bank >= kBankCount) return Steinberg::kResultFalse;
    if (key < 0 || key >= bag::kSlotCount) return Steinberg::kResultFalse;
    if (!std::isfinite(value)) return Steinberg::kResultFalse;
    const double v = bag::sanitizeSlot(key, value);
    std::lock_guard<std::mutex> lock(bagMutex_);
    if (bankBag_[bank][key] != v) {
        bagSeq_[bank].fetch_add(1, std::memory_order_relaxed);  // -> odd
        bankBag_[bank][key] = v;
        bagSeq_[bank].fetch_add(1, std::memory_order_release);  // -> even
        bagEpoch_[bank].fetch_add(1, std::memory_order_acq_rel);
    }
    return Steinberg::kResultTrue;
}

tresult PLUGIN_API OctavoxNativeProcessor::getBagValue(int32 bank, int32 key,
                                                       double* valueOut) {
    if (bank < 0 || bank >= kBankCount || !valueOut) return Steinberg::kResultFalse;
    if (key < 0 || key >= bag::kSlotCount) return Steinberg::kResultFalse;
    double row[bag::kSlotCount];
    bagSnapshot(bank, row);
    *valueOut = row[key];
    return Steinberg::kResultTrue;
}

uint64 PLUGIN_API OctavoxNativeProcessor::getBagEpoch(int32 bank) {
    if (bank < 0 || bank >= kBankCount) return 0;
    return bagEpoch_[bank].load(std::memory_order_acquire);
}

//==========================================================================
// R57: the ENGINE-VOICE vendor interface (see octavox_engine_voice.h)
//==========================================================================

tresult PLUGIN_API OctavoxNativeProcessor::setMode(int32 on) {
    // MAIN THREAD (the editor's switch / the state-restore path -- the
    // same writer contract the bag has). Bookkeeping ONLY: ON remembers
    // the CURRENT WetDry as the OFF macro's restore value. The CONTRACT:
    // the editor performs the parameter macro (WetDry -> 0) through its
    // own host-legal gesture path BEFORE this call, so the surface still
    // carries the pre-mode value here; OFF keeps the remembered value.
    // The flag carries NO audio path of its own (the coherence law: the
    // mode-ON render == the same surface with WetDry=0 set by hand).
    const bool want = (on != 0);
    if (want) engineVoiceSavedWet_.store(surface_.wetDry,
                                         std::memory_order_release);
    engineVoiceMode_.store(want ? 1 : 0, std::memory_order_release);
    return Steinberg::kResultTrue;
}

tresult PLUGIN_API OctavoxNativeProcessor::getMode(int32* onOut,
                                                   double* savedWetOut) {
    if (onOut == nullptr || savedWetOut == nullptr)
        return Steinberg::kResultFalse;
    *onOut = engineVoiceMode_.load(std::memory_order_acquire);
    *savedWetOut = engineVoiceSavedWet_.load(std::memory_order_acquire);
    return Steinberg::kResultTrue;
}

tresult PLUGIN_API OctavoxNativeProcessor::getWorldAdmission(
    int32* admittedOut, int32* requestedOut) {
    // The R57 "no silent fallback" law: the banner's N/16 read. The
    // admitted count is the LIVE calibrated cap (the single definition
    // -- bank::worldInstanceCap()), the requested is the bank voice
    // capacity itself (16): the banner says exactly how far THIS
    // machine raised the WORLD bank and where the cap bit.
    if (admittedOut == nullptr || requestedOut == nullptr)
        return Steinberg::kResultFalse;
    *admittedOut = static_cast<int32>(bank::worldInstanceCap());
    *requestedOut = static_cast<int32>(bank::kMaxBankVoices);
    return Steinberg::kResultTrue;
}

//==========================================================================
// R58: the IMotorLoad vendor interface (see octavox_motor_load.h)
//==========================================================================

tresult PLUGIN_API OctavoxNativeProcessor::getBankAdmission(
    int32 bank, int32* admittedOut, int32* requestedOut) {
    // The general admission law's display pair: the ACTIVE host's admitted
    // instance count (the kernel's prepare clamp -- == the ask when this
    // machine's cap never bit) vs the wrapper's constant ask (16). The
    // pair is the banner/load line's N/16 -- the no-silent-fallback law.
    if (admittedOut == nullptr || requestedOut == nullptr)
        return Steinberg::kResultFalse;
    if (bank < 0 || bank >= kBankCount)
        return Steinberg::kResultFalse;
    *admittedOut = motorAdmitted_[bank].load(std::memory_order_acquire);
    *requestedOut = static_cast<int32>(bank::kMaxBankVoices);
    return Steinberg::kResultTrue;
}

tresult PLUGIN_API OctavoxNativeProcessor::getMotorLoad(
    int32 bank, double* dryPercentOut, int32* starveEventsOut) {
    // The LIVE motor load (the stutter made visible): the last poll
    // window's served split (the realtime lane's dry-fallback fraction)
    // + the window's starvation events. The 50 ms duty refreshes the
    // cache (banksMainDuty's fourth duty); the getters read the atomics.
    if (dryPercentOut == nullptr || starveEventsOut == nullptr)
        return Steinberg::kResultFalse;
    if (bank < 0 || bank >= kBankCount)
        return Steinberg::kResultFalse;
    *dryPercentOut = motorDryPct_[bank].load(std::memory_order_acquire);
    *starveEventsOut = motorStarve_[bank].load(std::memory_order_acquire);
    return Steinberg::kResultTrue;
}

//==========================================================================
// R33: the minimal editor
//==========================================================================

Steinberg::IPlugView* PLUGIN_API OctavoxNativeProcessor::createView(
    const Steinberg::FIDString name) {
    // Only the standard "Editor" view type is served (ViewType::kEditor);
    // anything else (including nullptr) gets no view, per the VST3 contract.
    if (name && std::strcmp(name, ViewType::kEditor) == 0)
        return new MinimalView(this, this);
    return nullptr;
}

void OctavoxNativeProcessor::notifyLatencyIfChanged() {
    const uint32 lat = getLatencySamples();
    if (lat == lastLatencyReported_) return;
    lastLatencyReported_ = lat;
    // componentHandler is the host connection captured by initialize()
    // (ComponentBase keeps it); restartComponent is a main-thread call per
    // the VST3 spec -- every caller below is on the main thread.
    if (componentHandler) componentHandler->restartComponent(kLatencyChanged);
}

tresult PLUGIN_API OctavoxNativeProcessor::initialize(Steinberg::FUnknown* context) {
    const tresult r = SingleComponentEffect::initialize(context);
    if (r != Steinberg::kResultOk) return r;

    // R20-P0 (fresh-instance semantics on re-initialization): initialize()
    // must yield the DOCUMENTED DEFAULT state, not a carry-over of a
    // previous lifecycle. A host may legally run terminate()->initialize()
    // on the same instance (project reset / re-insert); EditController's
    // terminate() removes all parameters and SingleComponentEffect removes
    // the buses, but the engine config + the live surface SURVIVED as member
    // state -- after re-initialization the parameter objects would report
    // defaults while the engine still ran the previous surface (the same
    // class of host-display/DSP divergence R20-P0 fixes at construction).
    // Reset both to the documented defaults here; a host that wants the old
    // state back re-sends it via setState (the restore path is unaffected:
    // it always fully overwrites surface_/cfg_ from the stream).
    surface_ = defaultSurface();
    cfg_ = defaultConfig();
    processSetup.sampleRate = 0;
    processSetup.maxSamplesPerBlock = 0;
    // R31: fresh lifecycle = fresh latency bookkeeping + telemetry state.
    lastLatencyReported_ = 0;
    telemetry_.reset();

    // Buses: symmetric main in/out, stereo by default (mono negotiated via
    // setBusArrangements).
    addAudioInput(STR16("Audio Input"), SpeakerArr::kStereo);
    addAudioOutput(STR16("Audio Output"), SpeakerArr::kStereo);

    // Parameters + units (the host-managed container from EditControllerEx1).
    registerParameters(parameters);
    registerUnits(*this);
    // R53: the 50 ms main-thread duty timer (the collector's kLatencyPollMs
    // mechanism, inherited): the kLatencyChanged report flush + the swap
    // construction + the retired hosts' freeing. Runs on a platform thread
    // with a run loop; the editor's Linux timer polls banksMainDuty()
    // directly where the SDK timer needs one (the collector's own fallback
    // law). Ownership: ours (an FObject ref); stopped in terminate().
    if (bankDutyTimer_ == nullptr)
        bankDutyTimer_ = Steinberg::Timer::create(this, 50);
    return Steinberg::kResultOk;
}

tresult PLUGIN_API OctavoxNativeProcessor::terminate() {
    engineReady_ = false;
    active_ = false;
    // R53: stop the duty timer BEFORE the base teardown (a firing timer
    // into a terminating component is the classic dangling-callback class;
    // the hosts themselves quiesce at setActive(false) — the conformant
    // path — and any still-live ones destruct with the processor).
    if (bankDutyTimer_ != nullptr) {
        bankDutyTimer_->stop();
        bankDutyTimer_->release();
        bankDutyTimer_ = nullptr;
    }
    return SingleComponentEffect::terminate();
}

//==========================================================================
// Bus negotiation: symmetric mono or stereo only
//==========================================================================

tresult PLUGIN_API OctavoxNativeProcessor::setBusArrangements(SpeakerArrangement* inputs,
                                                              int32 numIns,
                                                              SpeakerArrangement* outputs,
                                                              int32 numOuts) {
    if (numIns != 1 || numOuts != 1) return Steinberg::kResultFalse;
    if (inputs == nullptr || outputs == nullptr) return Steinberg::kResultFalse;
    const int32 nIn = SpeakerArr::getChannelCount(inputs[0]);
    const int32 nOut = SpeakerArr::getChannelCount(outputs[0]);
    if (nIn != nOut) return Steinberg::kResultFalse;
    if (nIn != 1 && nIn != 2) return Steinberg::kResultFalse;

    // Accept the arrangement and update the bus objects (the host then reads
    // the negotiated layout back via getBusArrangement). The bus lists are
    // protected members of the SingleComponentEffect base (FCast pattern as
    // in the SDK's again sample).
    if (auto* inBus = Steinberg::FCast<AudioBus>(audioInputs.at(0)))
        inBus->setArrangement(inputs[0]);
    if (auto* outBus = Steinberg::FCast<AudioBus>(audioOutputs.at(0)))
        outBus->setArrangement(outputs[0]);
    channels_ = nIn;
    if (active_) {
        // Bus change while active: re-prepare for the new channel count
        // (allocate-and-rebuild path -- off the audio thread by contract).
        cfg_.sample_rate = sampleRate();
        engineReady_ = engine_.prepare(cfg_, channels_);
        if (engineReady_) applyFullSurface();
    }
    return engineReady_ || !active_ ? Steinberg::kResultOk : Steinberg::kResultFalse;
}

tresult PLUGIN_API OctavoxNativeProcessor::canProcessSampleSize(int32 symbolicSampleSize) {
    return symbolicSampleSize == SymbolicSampleSizes::kSample32 ? Steinberg::kResultTrue
                                                                : Steinberg::kResultFalse;
}

//==========================================================================
// Processing setup / activation
//==========================================================================

tresult PLUGIN_API OctavoxNativeProcessor::setupProcessing(ProcessSetup& setup) {
    if (setup.symbolicSampleSize != SymbolicSampleSizes::kSample32)
        return Steinberg::kResultFalse;
    // R52 (the two-lane determinism law, §11.4): the HOST's process mode
    // selects the lane — kOffline (bounce/export/print) selects the
    // OFFLINE lane (the pool may wait bounded -> bit-exact wet); anything
    // else selects the REALTIME lane (never wait; counted dry fallback).
    // Cached here AND re-cached every process() block (a host may switch
    // modes between calls; the per-block propagation happens in
    // banksSync).
    banksRealtimeLane_ = (setup.processMode != Steinberg::Vst::kOffline);
    // The core's documented sample-rate domain: (0, 1e6] Hz (the R13-b
    // detector window law's int-cast safety bound -- dsp.hpp/dsp.cpp).
    // Refuse out-of-domain setups BEFORE accepting them into processSetup
    // (a rejected setup must not poison the last accepted one).
    if (!(setup.sampleRate > 0.0) || setup.sampleRate > 1.0e6)
        return Steinberg::kResultFalse;
    processSetup = setup;

    // R57: the WORLD ADMISSION CALIBRATION (the owner's directive: "no
    // silent fallback; as far as it can be raised, it goes; then the
    // cap"): once per process, at setup (MAIN THREAD, before any audio
    // starts -- the same class as the WORLD engine's own declared
    // latency), a 1-instance WORLD drive measures THIS machine's RTF and
    // installs the measured cap (the 1.44x safety law, ceiling at the
    // voice count). An explicit pin (tests/tools) always wins; a
    // non-WORLD-supported rate or a calibration failure keeps the R55
    // static table (always visible through the admission telemetry).
    (void)bank::calibrateWorldAdmission(setup.sampleRate);

    // Preallocate the in-place scratch for the host's maximum block size
    // (plus a safety margin; process() chunks if a host ever exceeds it --
    // no allocation in process()).
    const int32 want = setup.maxSamplesPerBlock > 0 ? setup.maxSamplesPerBlock : 1024;
    ensureScratch(static_cast<int>(want) + 64);

    if (active_) {
        cfg_.sample_rate = static_cast<double>(setup.sampleRate);
        engineReady_ = engine_.prepare(cfg_, channels_);
        if (engineReady_) applyFullSurface();
        if (!engineReady_) return Steinberg::kResultFalse;
        // R31: a re-prepare at a new rate can change the reported latency
        // (the R30 U-2 principle: live-update the host).
        notifyLatencyIfChanged();
    }
    return Steinberg::kResultOk;
}

tresult PLUGIN_API OctavoxNativeProcessor::setActive(TBool state) {
    if (state) {
        if (processSetup.sampleRate <= 0) return Steinberg::kResultFalse;
        cfg_.sample_rate = static_cast<double>(processSetup.sampleRate);
        // prepare() with matching buffer-determining fields reconfigures in
        // place (zero allocation -- the R13-c fast path); a changed rate /
        // channel count takes the allocate-and-rebuild path (here, not on
        // the audio thread).
        engineReady_ = engine_.prepare(cfg_, channels_);
        if (!engineReady_) return Steinberg::kResultFalse;
        applyFullSurface();
        active_ = true;
        // R52: the bank layer — construct the hosts (main thread) + the
        // wet scratch; the activation itself is ASYNC (a pool worker
        // prepares; the audio thread never allocates).
        banksConstruct();
        {
            const int cap =
                static_cast<int>(processSetup.maxSamplesPerBlock) > 0
                    ? static_cast<int>(processSetup.maxSamplesPerBlock)
                    : 4096;
            bankWetInj_[0].assign(static_cast<std::size_t>(cap), 0.0f);
            bankWetInj_[1].assign(static_cast<std::size_t>(cap), 0.0f);
            for (int b = 0; b < kBankCount; ++b) {
                bankWetB_[b][0].assign(static_cast<std::size_t>(cap), 0.0f);
                bankWetB_[b][1].assign(static_cast<std::size_t>(cap), 0.0f);
            }
            bankWetCap_ = cap;
        }
        // R31: fresh activation = fresh telemetry state, and the host is
        // told the (possibly changed) latency (the R30 U-2 principle).
        telemetry_.reset();
        notifyLatencyIfChanged();
    } else {
        active_ = false;  // suspend: engine state is kept; reset = the
                          // setActive(false)->(true) cycle (documented)
        banksTeardown();  // R52: the hosts quiesce (join-in-last-detach)
    }
    return Steinberg::kResultOk;
}

tresult PLUGIN_API OctavoxNativeProcessor::setProcessing(TBool /*state*/) {
    // Pure suspend/resume notification: the engine state keeps advancing by
    // design (the core's state transparency contract); no action needed.
    return Steinberg::kResultOk;
}

uint32 PLUGIN_API OctavoxNativeProcessor::getLatencySamples() {
    // R52: the reported latency = the deepest ACTIVE path (align-all):
    // the frozen core or the deepest active bank's chain-Λ.
    // R53: a PENDING swap host counts TOO (the pre-alignment law: its wet
    // is being produced against the emission L — aligning L before the
    // adoption makes the adopt's emission already correct; a cancelled
    // swap reverts L at the next report).
    uint32 lat = engineReady_ ? static_cast<uint32>(engine_.latencySamples()) : 0u;
    if (banksAnyActive_) {
        for (int b = 0; b < kBankCount; ++b) {
            const bank::IVoiceBank* h = bankHosts_[b].get();
            if (h == nullptr || !h->activationDone()) continue;
            if (!bankShouldRun(b)) continue;
            const int64_t bl = h->latencySamples();
            if (bl > static_cast<int64_t>(lat)) lat = static_cast<uint32>(bl);
        }
    }
    for (int b = 0; b < kBankCount; ++b) {
        const bank::IVoiceBank* p = bankPending_[b].load(std::memory_order_acquire);
        if (p == nullptr || !p->activationDone()) continue;
        const int64_t bl = p->latencySamples();
        if (bl > static_cast<int64_t>(lat)) lat = static_cast<uint32>(bl);
    }
    return lat;
}

uint32 PLUGIN_API OctavoxNativeProcessor::getTailSamples() {
    if (!engineReady_) return kNoTail;
    // Safe upper bound on the wet-path delay extent: the core's ring-range
    // law is  base + 32*(max_voices-1) + 3*grain + 8 < 2^18  samples; the
    // tail adds the intrinsic latency (the dry path is latency aligned, so
    // it ends with the wet). Deliberately conservative (a host hint, not a
    // DSP-critical value); see VST3_WRAPPER.md.
    const double extent = cfg_.base_delay + 32.0 * (cfg_.max_voices - 1) +
                          3.0 * cfg_.grain + 8.0 + engine_.latencySamples();
    return static_cast<uint32>(extent);
}

//==========================================================================
// Parameter application (audio thread; wait-free, allocation-free)
//==========================================================================

double OctavoxNativeProcessor::globalRatio() const {
    return std::pow(2.0, surface_.pitchSemi / 12.0);
}

void OctavoxNativeProcessor::applyChordToEngine() {
    // R42 (Chord Architecture I) + R43 (II, the dynamic layer) + R44 (the
    // Choir Voicing): the recipe application. All 16 slots get ratio +
    // gain + base delay (a switch between presets of different widths can
    // never leave stale state in the voice bank -- the wider recipe
    // re-writes every slot it deactivates), LAST setVoices(nActive) (one
    // normalisation step; the motor's activation/deactivation gain ramps +
    // the per-voice ratio glide + the 12 ms delay crossfade make the
    // switch click-free by construction -- gated by the
    // r42_chord_switch_clickfree + r44_choir_application_bitexact core
    // cases).
    // The Off gate: this function is never called at mode 0 (the callers
    // short-circuit; the default surface's chord layer touches the engine
    // ZERO times -- the pre-R42 matrices are untouched by construction).
    //
    // R43: when the dynamic layer is ACTIVE the recipe's semitones ride
    // the Shepard window (the tent envelope scales the recipe gains) and
    // the per-voice drift adds its seeded cents -- all through the SAME
    // one-bit-exact ratio path. When the dynamic layer is INERT the
    // composed targets are the recipe's own values BIT FOR BIT (the
    // r43_dynamic_layer_bitexact + r44_choir_application_bitexact core
    // gates) and the gain push takes the broadcast path at pan 0 (the
    // R42 call sequence, bit-identical).
    //
    // R44: (a) the Shepard window is the RECIPE's own -- 24 st (the R43
    // law [0,48)) for the spectral family, 0 st (the CENTERED window
    // [-24,+24), full envelope at the input's pitch) for the choir
    // family; (b) the pan is the RECIPE's own STAGE POSITION
    // (panGainsPos(pos, chordPan) -- the spectral recipes carry the R43
    // even-index grid, so their pan field is bit-identical to R43; the
    // choir recipes carry their standing picture); (c) the delays are
    // the CHOIR BASE-DELAY LAW (choirBaseDelaySamples: the engine's own
    // default spacing + the singer's lateness -- 0 ms reproduces the
    // R42/R43 placement exactly).
    const int mode = static_cast<int>(std::lround(surface_.chordMode));
    if (mode <= 0) return;
    const uint32_t seed =
        static_cast<uint32_t>(std::lround(surface_.chordSeed)) % chord::kSeedRange;
    chord::ChordRecipe r = chord::chordRecipe(mode, seed);
    if (r.nActive <= 0) return;  // defensive: the inert recipe
    // R48 (the Morphing Layer): the equal-power recipe morph toward the
    // TARGET recipe -- a PURE recipe-space transform BEFORE the unchanged
    // application law below (everything downstream -- the R43/R44/R46
    // composition, the pan push, the delay push, setVoices -- sees one
    // recipe, whatever its origin). The gate: a live chord + a real
    // target + an interior amount; at the defaults (and at amount 0, or
    // with no target) the branch is skipped entirely -- the R47 law
    // untouched, bit-identical (the master neutrality law; the law
    // itself also returns A bit for bit at t <= 0 -- the double gate is
    // the doctrine, not a load-bearing branch).
    if (morphActive()) {
        const int tmode = static_cast<int>(std::lround(surface_.morphMode));
        const uint32_t tseed = static_cast<uint32_t>(
                                   std::lround(surface_.morphSeed)) %
                               chord::kSeedRange;
        const chord::ChordRecipe target = chord::chordRecipe(tmode, tseed);
        if (target.nActive > 0)
            r = chord::morphRecipe(r, target, surface_.morphAmount);
    }
    // The dynamic clock, computed ONCE (the R43/R44/R46 composition and
    // the R49 wander share the same phase -- one clock, one home).
    const double tSec = static_cast<double>(dynSamplePos_) / sampleRate();
    // R49 (the Section-Wandering Stage): the choir's spatial breath --
    // a SECOND pure recipe-space transform, applied AFTER the morph (the
    // wander breathes over whatever picture the morph mixed; everything
    // downstream -- the R43/R44/R46 composition, the pan push, the delay
    // push, setVoices -- sees one recipe, whatever its origin). The gate:
    // a live chord + a nonzero amount; at the default (and at wander 0,
    // or at the cycle's home phase) the branch is skipped entirely -- the
    // R48 law untouched, bit-identical (the master neutrality law; the
    // law itself also returns r bit for bit at wander 0 / tSec 0 -- the
    // double gate is the doctrine, not a load-bearing branch).
    if (wanderActive())
        r = chord::wanderRecipe(r, seed, surface_.chordWander, tSec);
    const double g = globalRatio();
    // The R43/R44/R46 composition:
    //   semi_eff = shepard.semi + doublerDetune/100 + drift/100
    //   gain_eff = recipe.gain * shepard.env
    // (the dynamics module's own bit-neutrality gates make every term the
    // identity at 0).
    //
    // R46: the DOUBLER MICRO-DETUNE -- shared law helper (see
    // octavox_params.h doublerDetuneCents for the full contract + the
    // measured reason). The LEADERS (delayMs == 0) and the SPECTRAL family
    // stay EXACT; the doublers carry the fixed per-slot ensemble scatter.
    double semiEff[kEngineVoiceCapacity];
    double gainEff[kEngineVoiceCapacity];
    const bool dyn = dynamicsActive();
    const double motion = surface_.chordMotion;
    const double drift = surface_.chordDrift;
    for (int v = 0; v < kEngineVoiceCapacity; ++v) {
        const double detuneCents = doublerDetuneCents(v, r.delayMs[v]);
        if (dyn) {
            const dynamics::ShepardVoice sv =
                dynamics::shepardVoice(r.semi[v], motion, tSec,
                                       r.windowCenter);
            semiEff[v] = sv.semi +
                         (detuneCents +
                          dynamics::driftCents(v, seed, drift, tSec)) /
                             100.0;
            gainEff[v] = r.gain[v] * sv.env;
        } else {
            // bit-exact identity at detune 0 (the R42 path; the spectral
            // family and the leaders); the doublers carry their fixed
            // micro-detune (the R46 law).
            semiEff[v] = r.semi[v] + detuneCents / 100.0;
            gainEff[v] = r.gain[v];
        }
    }
    // ONE bit-exact ratio path: the SAME formula as the manual offset path
    // (applyVoiceRatio) -- preset semitones may exceed the manual +-24 st
    // surface (the 16th harmonic is +48 st, the 16th subharmonic is -48).
    for (int v = 0; v < kEngineVoiceCapacity; ++v)
        engine_.setVoiceRatio(v, g * std::pow(2.0, semiEff[v] / 12.0));
    // R44: the gain push through the recipe's stage positions. Pan
    // inactive (or mono): the BROADCAST setVoiceGain -- the exact R42
    // call, bit-identical. Pan active: the per-channel carrier with
    // layer_gain * pan_gain (the equal-power-x2 law at the recipe's own
    // position -- R47: the spectral family carries the CENTERED-FAN grid,
    // and each of the first 8 slots takes the user's PAN knob as an
    // OFFSET on the recipe position, clamped into [-1,+1]: nudge any
    // preset voice without leaving the preset).
    if (!panActive()) {
        for (int v = 0; v < kEngineVoiceCapacity; ++v)
            engine_.setVoiceGain(v, gainEff[v]);
    } else {
        for (int v = 0; v < kEngineVoiceCapacity; ++v) {
            const double userOff = (v < kMaxVoices) ? surface_.pan[v] : 0.0;
            double pos = r.pan[v] + userOff;
            if (pos < -1.0) pos = -1.0;
            if (pos > 1.0) pos = 1.0;
            const dynamics::PanGains pg =
                dynamics::panGainsPos(pos, surface_.chordPan);
            engine_.setVoiceGainChannel(0, v, gainEff[v] * pg.gainL);
            engine_.setVoiceGainChannel(1, v, gainEff[v] * pg.gainR);
        }
    }
    // R44: the singers' lateness (the CHOIR BASE-DELAY LAW). The recipe's
    // delayMs rides ON TOP of the engine's own per-voice default spacing
    // -- at 0 ms (the spectral family, the leaders) the pushed value is
    // the engine's own default, bit-neutral (the R42/R43 placement). The
    // push is CHANGE-GATED (the chordDelayCache_): the engine's
    // setVoiceBaseDelay is NOT a no-op at an unchanged value (a pending
    // apply re-computes the parking voices' park targets from their
    // current fractional phase), so the every-block dynamic tick skips
    // unchanged delays -- the R43 spectral neutrality holds bit-exactly
    // (probe-measured).
    for (int v = 0; v < kEngineVoiceCapacity; ++v) {
        const double d =
            choirBaseDelaySamples(v, r.delayMs[v], sampleRate(), cfg_);
        if (d == chordDelayCache_[v]) continue;  // unchanged: skip
        chordDelayCache_[v] = d;
        engine_.setVoiceBaseDelay(v, d);
    }
    engine_.setVoices(r.nActive);
    lastChordVoices_ = r.nActive;
    // R52: the BANK mirror — the same motor surface to the active banks
    // (the zero-touch law: banksAnyActive_ false at the default surface).
    if (banksAnyActive_) {
        double panPos[kEngineVoiceCapacity];
        for (int v = 0; v < kEngineVoiceCapacity; ++v) {
            const double userOff = (v < kMaxVoices) ? surface_.pan[v] : 0.0;
            double pos = r.pan[v] + userOff;
            if (pos < -1.0) pos = -1.0;
            if (pos > 1.0) pos = 1.0;
            panPos[v] = pos;
        }
        banksPushSurfaces(semiEff, gainEff, panPos, r.delayMs, r.nActive, g);
    }
}

void OctavoxNativeProcessor::pushVoiceGains(const double* gains, int n) {
    // R43+R47: the pan-aware gain push of the MANUAL layer. Pan inactive
    // (or mono): the BROADCAST setVoiceGain -- the exact R42 call,
    // bit-identical. Pan active: the per-channel carrier with
    // layer_gain * pan_gain at each voice's OWN position (the user's Pan
    // knob, scaled by the Voice Spread -- the manual layer's stage).
    // The R43/R44 auto even-slot grid (voice 0 hard left over the full
    // 8-slot grid regardless of the active count -- the measured "1
    // voice = hard left" bug) is RETIRED: at the default pans every
    // manual voice stands DEAD CENTER (panGainsPos(0, s) is exactly
    // {1.0, 1.0}, so the per-channel path is bit-neutral by itself).
    if (!panActive()) {
        for (int v = 0; v < n; ++v) engine_.setVoiceGain(v, gains[v]);
        return;
    }
    for (int v = 0; v < n; ++v) {
        const dynamics::PanGains pg =
            dynamics::panGainsPos(surface_.pan[v], surface_.chordPan);
        engine_.setVoiceGainChannel(0, v, gains[v] * pg.gainL);
        engine_.setVoiceGainChannel(1, v, gains[v] * pg.gainR);
    }
}

void OctavoxNativeProcessor::applyManualGains() {
    // R43+R47: the manual layer's gains through the per-voice pan law
    // (the pan parameter's manual-mode handler; the 8 manual voices).
    pushVoiceGains(surface_.gain, kMaxVoices);
    // R57 (THE PAN AUDIT'S DEFECT #2 FIX -- the bank mirror's staleness):
    // a manual-mode surface change (PAN/Spread/gain/mute/delay -- every
    // handler that routes here) also re-pushes the ACTIVE banks' voice
    // surfaces, or the banks keep rendering the STALE pre-edit gains
    // (the pan they never saw) until a transition re-pushed them. The
    // push is idempotent at unchanged values and the delay push is
    // cache-gated (the R43 spectral neutrality law -- the same class the
    // block-boundary one-shot push at banksSync covers, applied at the
    // same param-application boundary). In CHORD mode this path is never
    // taken (the chord handlers route through applyChordToEngine, which
    // pushes the banks itself).
    if (banksAnyActive_) banksPushManual();
}

void OctavoxNativeProcessor::applyManualVoices() {
    // R42: the chord->Off transition -- the manual surface's voice layer,
    // re-applied in the canonical order (the same sequence as
    // applyFullSurface's voice part; the manual values were mirroring in
    // the surface all along, so nothing stale can return).
    // R44: the manual layer takes the delays back -- the chord delay-push
    // cache is INVALIDATED (the next chord-on re-pushes every value).
    for (int v = 0; v < kEngineVoiceCapacity; ++v)
        chordDelayCache_[v] = std::numeric_limits<double>::quiet_NaN();
    engine_.setSpread(surface_.spread >= 0.5);
    retargetRatios();
    // R43: the gains ride the pan-aware push (the broadcast path at pan 0
    // -- the exact R42 call sequence, bit-identical). R47: the manual
    // stage is the per-voice pan surface (all-center at the defaults).
    pushVoiceGains(surface_.gain, kMaxVoices);
    for (int v = 0; v < kMaxVoices; ++v)
        engine_.setVoiceMute(v, surface_.mute[v] >= 0.5);
    for (int v = 0; v < kMaxVoices; ++v)
        engine_.setVoiceBaseDelay(
            v, msToBaseDelaySamples(surface_.baseMs[v], sampleRate(), cfg_.grain));
    {
        const int n = static_cast<int>(std::lround(surface_.voices));
        engine_.setVoices(n >= 1 && n <= kMaxVoices ? n : 1);
    }
    lastChordVoices_ = 0;
    banksPushManual();  // R52: the manual layer's bank mirror
}

void OctavoxNativeProcessor::retargetRatios() {
    // setRatio()/setSpread() clear the per-voice overrides (core contract);
    // re-apply every non-zero offset on top of the fresh global target.
    engine_.setRatio(globalRatio());
    for (int v = 0; v < kMaxVoices; ++v) {
        if (surface_.offset[v] != 0.0)
            engine_.setVoiceRatio(v, globalRatio() * std::pow(2.0, surface_.offset[v] / 12.0));
    }
    // R42: in chord mode the recipe is re-applied on top (the chord owns
    // the voice layer; the global-ratio glide carries the whole chord).
    if (chordActive()) applyChordToEngine();
}

void OctavoxNativeProcessor::applyVoiceRatio(int v) {
    if (surface_.offset[v] != 0.0) {
        engine_.setVoiceRatio(v, globalRatio() * std::pow(2.0, surface_.offset[v] / 12.0));
    } else {
        // Clearing one override requires the setRatio()+re-apply dance (the
        // core has no per-voice clear API).
        retargetRatios();
    }
}

void OctavoxNativeProcessor::applyParamToEngine(uint32_t id, double plain) {
    if (!std::isfinite(plain)) return;
    switch (id) {
    case ParamId::kBypass:
        surface_.bypass = plain;
        engine_.setBypass(plain >= 0.5);
        return;
    case ParamId::kPitch:
        surface_.pitchSemi = plain;
        retargetRatios();
        return;
    case ParamId::kVoices:
        surface_.voices = plain;
        // R42: in chord mode the chord layer owns the active voice count
        // (the manual value mirrors and takes effect when the mode is Off).
        if (!chordActive()) {
            const int n = static_cast<int>(std::lround(plain));
            engine_.setVoices(n >= 1 && n <= kMaxVoices ? n : 1);
        }
        return;
    case ParamId::kSpread:
        surface_.spread = plain;
        // R42: in chord mode the recipe's per-voice ratios override the
        // spread table (the toggle is inert there; it takes effect on Off).
        if (!chordActive()) {
            engine_.setSpread(plain >= 0.5);
            retargetRatios();
        }
        return;
    case ParamId::kFeedback:
        surface_.feedback = plain;
        engine_.setFeedback(plain);
        return;
    case ParamId::kWetDry:
        surface_.wetDry = plain;
        engine_.setWetDry(plain);
        return;
    case ParamId::kStereoWidth:  // R34: the chain-end width stage
        surface_.stereoWidth = plain;
        engine_.setStereoWidth(plain);
        return;
    // -- R35: the Low End section (ids 39..48; one surface field each,
    // then the rebuilt LowEndParams block goes to the core's stage) -----
    case ParamId::kSubEnable:
        surface_.subEnable = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kSubLevel:
        surface_.subLevelDb = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kSubOctaves:
        surface_.subOctaves = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kSubRangeLo:
        surface_.subRangeLoHz = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kSubRangeHi:
        surface_.subRangeHiHz = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kHarmEnable:
        surface_.harmEnable = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kHarmLevel:
        surface_.harmLevelDb = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kHarmShape:
        surface_.harmShape = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kLowDuck:
        surface_.lowDuck = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kLowXover:
        surface_.lowXoverHz = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kLowSolo:  // R38: the Low End solo/audition mode
        surface_.lowSolo = plain;
        applyLowEndToEngine();
        return;
    case ParamId::kChordMode:  // R42: the chord layer switch
        surface_.chordMode = plain;
        dynSamplePos_ = 0;  // R43: the cycle restarts at the recipe's home
        if (chordActive())
            applyChordToEngine();
        else
            applyManualVoices();  // the chord->Off transition
        return;
    case ParamId::kChordSeed:  // R42: the random recipe's seed
        surface_.chordSeed = plain;
        dynSamplePos_ = 0;  // R43: a new recipe = a new home
        // Meaningful only in Random mode (the help text's law); in a fixed
        // preset mode the re-application is idempotent (same recipe) --
        // harmless, keeps one code path.
        if (chordActive()) applyChordToEngine();
        return;
    case ParamId::kChordMotion:  // R43: the Shepard glide
        surface_.chordMotion = plain;
        dynSamplePos_ = 0;  // the glide starts at the recipe's home
        // With the dynamics now on, the chord targets carry the window;
        // with them off (motion 0 and drift 0) this re-applies the STATIC
        // recipe (the voices glide home). Inert at chord Off.
        if (chordActive()) applyChordToEngine();
        return;
    case ParamId::kChordDrift:  // R43: the seeded per-voice wander
        surface_.chordDrift = plain;
        dynSamplePos_ = 0;  // the wander starts at its home phase
        if (chordActive()) applyChordToEngine();
        return;
    case ParamId::kChordPan:  // R43: the per-voice pan spread (R47: re-titled
        surface_.chordPan = plain;   // Voice Spread -- the stage width)
        // The pan is a voice-layer law (BOTH layers): re-push the gains of
        // whichever layer owns the voice bank. Ratios/mutes/delays are
        // untouched -- only the gains move (the engine's ramps carry it).
        if (chordActive())
            applyChordToEngine();
        else
            applyManualGains();
        return;
    case ParamId::kMorphMode:  // R48: the morph TARGET's mode
        surface_.morphMode = plain;
        dynSamplePos_ = 0;  // a new target = a new recipe mix = the cycle
                            // restarts at the home phase (the same
                            // layer-defining law as the chord mode)
        // Inert at chord Off (the morph is a chord-layer law); at no
        // target (0) or amount 0 the re-application is the unchanged
        // live recipe (idempotent, keeps one code path).
        if (chordActive()) applyChordToEngine();
        return;
    case ParamId::kMorphSeed:  // R48: the target's Random seed
        surface_.morphSeed = plain;
        dynSamplePos_ = 0;
        // Meaningful only with target mode 14 (the help text's law); in
        // every other configuration the re-application is idempotent --
        // harmless, keeps one code path (the chord seed's own law).
        if (chordActive()) applyChordToEngine();
        return;
    case ParamId::kMorphAmount:  // R48: the continuous morph amount
        surface_.morphAmount = plain;
        // NO phase reset: the amount is a MIX POSITION (the same law as
        // Voice Spread) -- an automated morph ramp must be seamless, and
        // the voices' travel rides the engine's own ratio glide. The
        // morph is a chord-layer law: inert at chord Off.
        if (chordActive()) applyChordToEngine();
        return;
    case ParamId::kChordWander:  // R49: the section-wandering amount
        surface_.chordWander = plain;
        dynSamplePos_ = 0;  // the wander is TIME-DEPENDENT (the drift's
                            // own law): the edit is layer-defining, the
                            // cycle restarts at its home phase (an
                            // automated wander ramp re-anchors the walk
                            // the same way a drift edit does)
        // Inert at chord Off (the wander is a chord-layer law); at wander
        // 0 the re-application is the unchanged recipe (idempotent,
        // keeps one code path).
        if (chordActive()) applyChordToEngine();
        return;
    case ParamId::kBankMaster:  // R52: the banks master gate
        surface_.bankMaster = plain;
        banksConfigDirty_ = true;
        return;
    default: break;
    }
    // R52: the bank parameters (ids 68..79) — the surface mirror + the
    // config-dirty flag (the async activation/sync runs at the block
    // boundary; the mix parameters ride the block's slew).
    if (id >= static_cast<uint32_t>(ParamId::kBankEnableBase) &&
        id <= static_cast<uint32_t>(ParamId::kBankMixBase + 3 * (kBankCount - 1))) {
        const uint32_t rel = id - static_cast<uint32_t>(ParamId::kBankEnableBase);
        const int b = static_cast<int>(rel / 3u);
        switch (rel % 3u) {
        case 0: surface_.bankEnable[b] = plain; break;
        case 1: surface_.bankEngine[b] = plain; break;
        default: surface_.bankMix[b] = plain; break;
        }
        banksConfigDirty_ = true;
        return;
    }
    // R47: the per-voice pan parameters (ids 55..62) -- the voice's own
    // stage position. The pan is a voice-layer law (BOTH layers): in a
    // chord mode the knob offsets the recipe slot's position (re-apply
    // the recipe); in manual mode the voice stands at its own position
    // (re-push the manual gains). Ratios/mutes/delays are untouched.
    if (id >= static_cast<uint32_t>(ParamId::kVoicePanBase) &&
        id < static_cast<uint32_t>(ParamId::kVoicePanBase) + kMaxVoices) {
        const int v =
            static_cast<int>(id - static_cast<uint32_t>(ParamId::kVoicePanBase));
        surface_.pan[v] = plain;
        if (chordActive())
            applyChordToEngine();
        else
            applyManualGains();
        return;
    }
    const uint32_t rel = id - static_cast<uint32_t>(ParamId::kVoiceOffsetBase);
    if (id < static_cast<uint32_t>(ParamId::kVoiceOffsetBase) || rel >= 4u * kMaxVoices) return;
    const int v = static_cast<int>(rel / 4u);
    // R42: in chord mode the manual voice parameters only mirror into the
    // surface (the chord layer owns the voice layer -- ratios, gains,
    // mutes, delays, count; the mirrored values take effect on mode Off).
    if (chordActive()) {
        switch (rel % 4u) {
        case 0: surface_.offset[v] = plain; break;
        case 1: surface_.gain[v] = plain; break;
        case 2: surface_.mute[v] = plain; break;
        default: surface_.baseMs[v] = plain; break;
        }
        return;
    }
    switch (rel % 4u) {
    case 0:
        surface_.offset[v] = plain;
        applyVoiceRatio(v);
        break;
    case 1:
        surface_.gain[v] = plain;
        // R43: the pan-aware push when the pan layer is engaged; the
        // plain R42 call otherwise (bit-identical).
        if (panActive())
            applyManualGains();
        else
            engine_.setVoiceGain(v, plain);
        break;
    case 2:
        surface_.mute[v] = plain;
        engine_.setVoiceMute(v, plain >= 0.5);
        break;
    case 3:
        surface_.baseMs[v] = plain;
        engine_.setVoiceBaseDelay(v, msToBaseDelaySamples(plain, sampleRate(), cfg_.grain));
        break;
    default: break;
    }
}

void OctavoxNativeProcessor::applyLowEndToEngine() {
    // R35: the Low End block is rebuilt from the surface mirror and pushed
    // to the core's chain-end stage (one setParams call; the stage's own
    // setters are the control path). The surface fields were clamped by
    // plainFromNormalized at entry, and the core clamps defensively too.
    LowEndParams p;
    p.subOn = surface_.subEnable >= 0.5;
    p.subLevelDb = surface_.subLevelDb;
    p.subOctaves = (surface_.subOctaves >= 1.5) ? 2 : 1;
    p.subRangeLoHz = surface_.subRangeLoHz;
    p.subRangeHiHz = surface_.subRangeHiHz;
    p.harmOn = surface_.harmEnable >= 0.5;
    p.harmLevelDb = surface_.harmLevelDb;
    p.harmShape = surface_.harmShape;
    p.lowDuck = surface_.lowDuck;
    p.crossoverHz = surface_.lowXoverHz;
    // R38: the solo mode (0..3; the stage clamps defensively too)
    p.soloMode = (surface_.lowSolo >= 0.5 && surface_.lowSolo < 1.5)   ? 1
                 : (surface_.lowSolo >= 1.5 && surface_.lowSolo < 2.5) ? 2
                 : (surface_.lowSolo >= 2.5)                           ? 3
                                                                      : 0;
    engine_.setLowEnd(p);
}

void OctavoxNativeProcessor::applyFullSurface() {
    // Canonical order (mirrored by the wrapper test's hand-driven
    // reference): spread -> ratio -> per-voice overrides -> gains -> mutes
    // -> delays -> voices -> feedback -> wet/dry -> bypass -> width ->
    // low-end. R42's final rule: a nonzero chord mode re-applies the
    // recipe ON TOP (the chord layer owns the voice layer; the manual
    // application above is the mode-Off branch of the same canonical
    // order).
    // R44: a full-surface application (a re-prepare or a state restore)
    // resets the delay plumbing -- invalidate the chord delay cache (the
    // final chord re-apply below re-pushes every value it owns).
    for (int v = 0; v < kEngineVoiceCapacity; ++v)
        chordDelayCache_[v] = std::numeric_limits<double>::quiet_NaN();
    engine_.setSpread(surface_.spread >= 0.5);
    retargetRatios();
    // R43: the gains ride the pan-aware push (the broadcast path at pan 0
    // -- the exact R42 call sequence, bit-identical). R47: the manual
    // stage is the per-voice pan surface (all-center at the defaults).
    pushVoiceGains(surface_.gain, kMaxVoices);
    for (int v = 0; v < kMaxVoices; ++v)
        engine_.setVoiceMute(v, surface_.mute[v] >= 0.5);
    for (int v = 0; v < kMaxVoices; ++v)
        engine_.setVoiceBaseDelay(
            v, msToBaseDelaySamples(surface_.baseMs[v], sampleRate(), cfg_.grain));
    {
        const int n = static_cast<int>(std::lround(surface_.voices));
        engine_.setVoices(n >= 1 && n <= kMaxVoices ? n : 1);
    }
    engine_.setFeedback(surface_.feedback);
    engine_.setWetDry(surface_.wetDry);
    engine_.setStereoWidth(surface_.stereoWidth);  // R34
    applyLowEndToEngine();                          // R35
    engine_.setBypass(surface_.bypass >= 0.5);
    if (chordActive()) applyChordToEngine();        // R42 (the final rule)
    else banksPushManual();                         // R52 (the manual mirror)
}

//==========================================================================
// process(): sample-accurate segmentation + aliasing-safe chunking
//==========================================================================

void OctavoxNativeProcessor::ensureScratch(int n) {
    if (n > scratchCap_) {
        for (int c = 0; c < 2; ++c) scratch_[c].assign(static_cast<size_t>(n), 0.0f);
        scratchCap_ = n;
    }
}

void OctavoxNativeProcessor::processChunk(const float* const* in, float* const* out,
                                          int pos, int end) {
    const int len = end - pos;
    if (len <= 0 || channels_ <= 0) return;
    bool alias = false;
    for (int c = 0; c < channels_; ++c)
        if (in[c] == out[c]) { alias = true; break; }
    if (!alias) {
        const float* src[2] = {in[0] + pos, channels_ > 1 ? in[1] + pos : nullptr};
        float* dst[2] = {out[0] + pos, channels_ > 1 ? out[1] + pos : nullptr};
        banksProcessChunk(src[0], len);  // R52: the wet injection (pre-core)
        engine_.process(src, dst, channels_, len);
    } else {
        // Copy this chunk's input into scratch first (the core requires
        // non-aliasing in/out); scratch is chunk-sized, never grown here.
        int p = pos;
        while (p < end) {
            const int seg = std::min(end - p, scratchCap_);
            for (int c = 0; c < channels_; ++c)
                std::memcpy(scratch_[c].data(), in[c] + p, sizeof(float) * seg);
            const float* src[2] = {scratch_[0].data(),
                                   channels_ > 1 ? scratch_[1].data() : nullptr};
            float* dst[2] = {out[0] + p, channels_ > 1 ? out[1] + p : nullptr};
            banksProcessChunk(src[0], seg);  // R52: the wet injection
            engine_.process(src, dst, channels_, seg);
            p += seg;
        }
    }
}

tresult PLUGIN_API OctavoxNativeProcessor::process(ProcessData& data) {
    // R52 (the two-lane law): the per-block process mode is authoritative
    // (a host may switch modes between calls; the setupProcessing cache is
    // only the initial value). kOffline selects the offline lane (the pool
    // may wait bounded -> bit-exact wet); anything else the realtime lane.
    banksRealtimeLane_ = (data.processMode != Steinberg::Vst::kOffline);
    if (!active_ || !engineReady_) {
        // Not prepared: honest zero output (never garbage), silence flags
        // cleared -- hosts only reach here in exceptional setups.
        if (data.outputs && data.numOutputs > 0 && data.outputs[0].channelBuffers32) {
            for (int32 c = 0; c < data.outputs[0].numChannels; ++c)
                std::memset(data.outputs[0].channelBuffers32[c], 0,
                            sizeof(float) * size_t(data.numSamples > 0 ? data.numSamples : 0));
            data.outputs[0].silenceFlags = 0;
        }
        return Steinberg::kResultOk;
    }
    if (data.symbolicSampleSize != SymbolicSampleSizes::kSample32)
        return Steinberg::kResultFalse;

    const int n = data.numSamples;
    const int ch = channels_;
    const float* inArr[2] = {nullptr, nullptr};
    float* outArr[2] = {nullptr, nullptr};
    if (n > 0) {
        if (!data.inputs || data.numInputs < 1 || !data.inputs[0].channelBuffers32 ||
            !data.outputs || data.numOutputs < 1 || !data.outputs[0].channelBuffers32)
            return Steinberg::kResultFalse;
        if (data.inputs[0].numChannels < ch || data.outputs[0].numChannels < ch)
            return Steinberg::kResultFalse;
        for (int c = 0; c < ch; ++c) {
            inArr[c] = data.inputs[0].channelBuffers32[c];
            outArr[c] = data.outputs[0].channelBuffers32[c];
        }
    }

    // ---- collect the parameter queues (host-owned, lock-free) ------------
    struct QueueCursor {
        IParamValueQueue* q;
        int32 idx;
    };
    QueueCursor curs[kMaxQueues];
    int nCurs = 0;
    IParameterChanges* changes = data.inputParameterChanges;
    if (changes) {
        const int32 qc = changes->getParameterCount();
        for (int32 i = 0; i < qc && nCurs < kMaxQueues; ++i) {
            IParamValueQueue* q = changes->getParameterData(i);
            if (q && q->getPointCount() > 0) curs[nCurs++] = {q, 0};
        }
    }

    // applyEventsAt(o): consume+apply every point with offset <= o. Points
    // arrive sorted per queue; late/stale points are applied too (defensive,
    // value semantics identical).
    auto applyEventsAt = [&](int32 o) {
        for (int i = 0; i < nCurs; ++i) {
            IParamValueQueue* q = curs[i].q;
            const ParamID id = q->getParameterId();
            int32 off = 0;
            ParamValue val = 0;
            while (curs[i].idx < q->getPointCount()) {
                if (q->getPoint(curs[i].idx, off, val) != Steinberg::kResultTrue) break;
                if (off > o) break;
                applyParamToEngine(id, plainFromNormalized(id, val));
                ++curs[i].idx;
            }
        }
    };
    // nextBoundary(): the smallest unconsumed point offset (all <= pos were
    // consumed by applyEventsAt(pos)); INT32_MAX when none remain.
    auto nextBoundary = [&]() -> int32 {
        int32 m = INT32_MAX;
        for (int i = 0; i < nCurs; ++i) {
            IParamValueQueue* q = curs[i].q;
            if (curs[i].idx >= q->getPointCount()) continue;
            int32 off = 0;
            ParamValue val = 0;
            if (q->getPoint(curs[i].idx, off, val) == Steinberg::kResultTrue && off < m) m = off;
        }
        return m;
    };

    // ---- segmentation loop: apply at boundaries, process in between ------
    // Invariant: applyEventsAt(pos) has consumed every point with offset <=
    // pos, so nextBoundary() always returns an offset > pos: every iteration
    // processes at least one sample (or applies the block-end events and
    // exits). Bit-exact equivalence with the core's block-boundary contract
    // is gated by the wrapper test segmentation_equivalence_BITEXACT.
    applyEventsAt(0);

    // ---- R43: the dynamic layer's block tick -------------------------------
    // Apply the block's dynamic targets at the block's START phase, then
    // advance the phase by the block length (the phase law: pinned by the
    // wrapper suite -- same block sequence, bit-identical targets). The
    // tick runs AFTER the offset-0 events (the layer-defining edits land
    // first -- the phase reset in their handlers takes effect, the tick
    // re-applies at the home phase and starts the clock) and BEFORE the
    // audio: in-block events (offset > 0) take precedence for the rest of
    // the block (the precedence law). At the default surface (motion 0,
    // drift 0, wander 0) the tick touches the engine ZERO times -- the
    // master neutrality law. R49: the gate now also covers the WANDER
    // layer (the wander is time-dependent like the drift -- the section
    // walks need the per-block re-application; the morph needs none, its
    // targets are mix positions re-applied by the events themselves).
    if (dynamicsActive() || wanderActive()) {
        applyChordToEngine();
        dynSamplePos_ += static_cast<uint64_t>(n > 0 ? n : 0);
    }

    // R52: the bank layer's per-block sync — the async activation requests,
    // the emission alignment, the mix slew; then the chunk path carries the
    // wet. At the default surface this returns after ONE compare (the
    // zero-touch law: the default output is bit-identical to the R49
    // record).
    banksSync(n);
    // R52: a just-activated bank needs the CURRENT voice surfaces (a
    // one-shot re-apply at the block boundary — the core's pushes are
    // idempotent at unchanged values, the delay push is cache-gated: the
    // R43 spectral neutrality law covers exactly this class).
    if (banksAnyActive_ && banksNeedSurfacePush_) {
        banksNeedSurfacePush_ = false;
        if (chordActive())
            applyChordToEngine();
        else
            banksPushManual();
    }

    int pos = 0;
    while (pos < n) {
        const int32 b = nextBoundary();
        const int segEnd = (b == INT32_MAX || b > n) ? n : b;
        if (segEnd > pos) processChunk(inArr, outArr, pos, segEnd);
        pos = segEnd;
        if (b != INT32_MAX && b <= n) applyEventsAt(b);
    }
    // Defensive drain: a misbehaving host may deliver points with offsets
    // beyond numSamples; apply them now (they take effect for the next
    // block -- same semantics a block-boundary implementation would give).
    applyEventsAt(INT32_MAX);

    // ---- R31: the per-voice block-rate telemetry poll (R30 F2.3-F2.6) -----
    // Once per process() call, AFTER the audio (the frame reflects the
    // engine state at the end of the block). Wait-free + allocation-free;
    // change-detect + atomic dirty-bit fanout inside.
    telemetry_.poll(engine_, chordActive()
                                  ? lastChordVoices_
                                  : static_cast<int>(std::lround(surface_.voices)));

    // We cannot guarantee silence at the output (delay/feedback tails):
    // clear the host's silence hint honestly.
    if (data.outputs && data.numOutputs > 0) data.outputs[0].silenceFlags = 0;
    // R53: the block counter — the retire ring's grace clock (incremented
    // at the END of process(): a retired host parked at counter N is free
    // once the counter exceeds N — the parking block has fully completed,
    // the audio thread's last touch is ordered before this increment).
    bankBlockCounter_.fetch_add(1, std::memory_order_acq_rel);
    return Steinberg::kResultOk;
}

//==========================================================================
// State (IComponent::get/setState = the authoritative full-state blob)
//==========================================================================

tresult PLUGIN_API OctavoxNativeProcessor::getState(IBStream* state) {
    if (!state) return Steinberg::kInvalidArgument;
    StateData st;
    st.cfg = cfg_;
    st.cfg.sample_rate = sampleRate();
    st.channels = channels_;
    st.surface = surface_;
    // R57: the ENGINE-VOICE mode rides the v13 section (the atomics -- a
    // consistent pair is not strictly needed for save; the mode flag is
    // the meaningful bit and the saved-wet is its companion).
    st.engineVoiceMode =
        engineVoiceMode_.load(std::memory_order_acquire) != 0 ? 1.0 : 0.0;
    st.engineVoiceSavedWet = engineVoiceSavedWet_.load(std::memory_order_acquire);
    // R56: the BANK BAG rides the v12 section (main thread; the writer
    // mutex gives the seqlock pair -- a consistent snapshot).
    {
        std::lock_guard<std::mutex> lock(bagMutex_);
        for (int b = 0; b < kBankCount; ++b)
            for (int k = 0; k < bag::kSlotCount; ++k)
                st.bag[b][k] = bankBag_[b][k];
    }
    return writeStateData(state, st) ? Steinberg::kResultOk : Steinberg::kResultFalse;
}

tresult PLUGIN_API OctavoxNativeProcessor::setState(IBStream* state) {
    if (!state) return Steinberg::kInvalidArgument;
    StateData st;
    if (!readStateData(state, st)) return Steinberg::kResultFalse;

    cfg_ = st.cfg;
    // R42: normalise the engine voice capacity (a pre-R42 blob carries
    // max_voices 8; capacity is plumbing, not musical state -- the ACTIVE
    // voice count restores as saved).
    cfg_.max_voices = kEngineVoiceCapacity;
    if (cfg_.voices > cfg_.max_voices) cfg_.voices = cfg_.max_voices;
    // R18-WDB (variant authoritativeness): the compile-time interpolation
    // selection of THIS module build is authoritative on the state-restore
    // path. A state blob saved by the OTHER variant (or by an R16-R18
    // "OctavoxNative" module) still restores every other field verbatim,
    // but the interpolation kernel stays this build's selection -- the
    // variant's DSP difference is a compile-time property, never a
    // host-visible or state-switchable parameter. The blob's own
    // interpolation field (same variant: identical value) round-trips
    // bit-unchanged.
    cfg_.interpolation = build::kDefaultInterpolation;
    // R19/R21 (detector authoritativeness): exactly the same law for the
    // detector architecture -- the module's compile-time selection (R21:
    // DECIMATED | HYBRID | FULLRATE via OCTAVOX_VST3_DETECTOR) is
    // authoritative; a v1 blob (which carries no detector field) restores
    // with the module's selection, and a v2 blob saved by a module with a
    // different detector selection still restores every other field
    // verbatim. Neither the interpolation nor the detector mode is ever
    // silently overridden by saved state.
    cfg_.detector_mode = build::kDefaultDetectorMode;
    // The engine is prepared at the HOST's current rate (a state saved at
    // another rate re-prepares here; the time-domain parameters -- grain,
    // base delay in the Config are sample-domain fields -- are restored
    // verbatim per the core's Config semantics).
    cfg_.sample_rate = sampleRate();
    surface_ = st.surface;
    // R57: THE ENGINE-VOICE MODE restores (the v13 section; a v1..v12
    // blob restores mode OFF with the saved-wet at the default 1.0 --
    // the v13 default-neutrality law, the bag's own precedent). A
    // restored mode-ON session comes back EXACTLY as saved: the surface's
    // WetDry carries the mode-macro's own 0 (the session was saved
    // in-mode), the flag rides the blob, and the OFF macro restores the
    // remembered pre-mode value from the same section.
    engineVoiceMode_.store(
        st.engineVoiceMode > 0.5 ? 1 : 0, std::memory_order_release);
    {
        double sw = st.engineVoiceSavedWet;
        if (!std::isfinite(sw) || sw < 0.0) sw = 1.0;
        if (sw > 1.0) sw = 1.0;
        engineVoiceSavedWet_.store(sw, std::memory_order_release);
    }
    // R56: THE BANK BAG restores (the v12 section; a v1..v11 blob restores
    // with the whole bag at the canonical defaults -- the default-
    // neutrality law, the blob chain's own cut-blob case). A restore is a
    // bag edit: the seqlock pair publishes the rows and the epochs bump
    // where the restored bag differs from the live one (a bank whose bag
    // changed mid-session re-constructs through the swap machinery at
    // the next banksSync; a bank not yet activated reads the LIVE bag at
    // its first requestActivate -- the pre-set law).
    {
        std::lock_guard<std::mutex> lock(bagMutex_);
        for (int b = 0; b < kBankCount; ++b) {
            bool rowChanged = false;
            for (int k = 0; k < bag::kSlotCount; ++k) {
                if (bankBag_[b][k] != st.bag[b][k]) {
                    rowChanged = true;
                    bagSeq_[b].fetch_add(1, std::memory_order_relaxed);
                    bankBag_[b][k] = st.bag[b][k];
                    bagSeq_[b].fetch_add(1, std::memory_order_release);
                }
            }
            if (rowChanged)
                bagEpoch_[b].fetch_add(1, std::memory_order_acq_rel);
        }
    }

    // Adapt the bus arrangement to the saved channel count (a fresh
    // instance defaults to stereo; a restored mono session must come back
    // mono, or the engine would be prepared for the wrong channel count).
    // Only while NOT active (the host pauses processing during state
    // exchange -- documented VST3 contract).
    if (!active_ && (st.channels == 1 || st.channels == 2) && st.channels != channels_) {
        const SpeakerArrangement arr =
            (st.channels == 1) ? SpeakerArr::kMono : SpeakerArr::kStereo;
        if (auto* inBus = Steinberg::FCast<AudioBus>(audioInputs.at(0)))
            inBus->setArrangement(arr);
        if (auto* outBus = Steinberg::FCast<AudioBus>(audioOutputs.at(0)))
            outBus->setArrangement(arr);
        channels_ = st.channels;
    }

    // Sync the host-visible parameter objects (the surface is authoritative
    // now; silent updates -- no performEdit notifications during restore).
    {
        double vals[kNumParams];
        surfaceToPlainArray(surface_, vals);
        for (uint32_t id = 0; id < static_cast<uint32_t>(kNumParams); ++id)
            setParamNormalized(id, normalizedFromPlain(id, vals[id]));
    }

    if (active_) {
        engineReady_ = engine_.prepare(cfg_, channels_);
        if (engineReady_) applyFullSurface();
        // R31: an active state restore may change the sample-domain config
        // (grain/base delay) -> the reported latency may change; the host
        // is told (the R30 U-2 live-update principle).
        notifyLatencyIfChanged();
    }
    return Steinberg::kResultOk;
}

tresult PLUGIN_API OctavoxNativeProcessor::setEditorState(IBStream* state) {
    // Alias of the component state for hosts that use the controller path
    // on a single-component effect (idempotent with setState).
    return setState(state);
}

tresult PLUGIN_API OctavoxNativeProcessor::setComponentState(IBStream* state) {
    // R20-P0 (IEditController::setComponentState): the base implementation
    // (EditController::setComponentState, vsteditcontroller.cpp:74) returns
    // kNotImplemented. For a single-component effect the controller part is
    // the same object as the component, and the VST3 contract documents
    // setComponentState as "receive the component state" -- hosts that drive
    // the controller interface (editor sync before setEditorState, project
    // reload paths that separate the component/controller views of the same
    // object) rely on it to sync the host-visible parameter CURRENT values
    // with the restored DSP state. Aliasing to the authoritative setState
    // (the same 'OVR1' blob, the same surface_/cfg_ overwrite, the same
    // silent parameter-object sync) is the exact correct semantics; the
    // restore is idempotent, so a host calling BOTH IComponent::setState and
    // IEditController::setComponentState just restores twice with identical
    // results.
    return setState(state);
}

tresult PLUGIN_API OctavoxNativeProcessor::getEditorState(IBStream* state) {
    return getState(state);
}

//==========================================================================
// R52: the bank kernel layer
//==========================================================================

bool OctavoxNativeProcessor::bankEngineIdOf(int b, const char** id) const {
    *id = nullptr;
    if (b < 0 || b >= kBankCount) return false;
    if (surface_.bankMaster < 0.5) return false;
    if (surface_.bankEnable[b] < 0.5) return false;
    int idx = bankEngineIdxBySelector(b);
    if (idx < 0) return false;
    *id = exteng::bankEngineIds()[static_cast<std::size_t>(idx)];
    return *id != nullptr;
}

int OctavoxNativeProcessor::bankEngineIdxBySelector(int b) const {
    // R53: the raw choice read (no master/enable gate) — the construct and
    // swap paths read the selector itself, clamped by the append-only law.
    if (b < 0 || b >= kBankCount) return -1;
    int idx = static_cast<int>(std::lround(surface_.bankEngine[b]));
    if (idx < 0) idx = 0;
    const int count = exteng::bankEngineCount();
    if (count < 1) return -1;
    if (idx >= count) idx = count - 1;  // the append-only choice clamp
    return idx;
}

bank::BankConfig OctavoxNativeProcessor::bankConfigFor(int b, const char* engineId) const {
    // R53: the per-engine preset-baked table (the R52 surface law: the
    // engine's own knobs are NOT host parameters — the wrapper bakes the
    // constants; the collector's own defaults, verbatim):
    //   vardelay   E = 0.10 s, W = 1024 (the R52 law, unchanged)
    //   pv.*       N = 2048, H = 512 (the collector defaults)
    //   varispeed  the ±48 st envelope (the engine's own domain — the
    //              no-clamp default; a tighter preset trades reach for Λ)
    // R54: the character banks —
    //   timepitch  mode = pitch_synced (the TD-PSOLA character voice, the
    //              bank preset; the pitch_formant FD axis and the
    //              fixed/adaptive OLA/WSOLA modes are the R56 preset-pack
    //              material through the same BankConfig axis), N = 2048
    //              (the collector default), the envelope the engine domain
    //   signalsmith preset 0 (the library default: block 0.12 s /
    //              interval 0.03 s), preserve_formants ON — the tracked
    //              base (the engine's own streaming pYIN feeds
    //              setFormantBase; the automatic base measured 9.4 dB
    //              mean formant error vs 2.0 dB tracked)
    // R56: THE BANK BAG overrides the baked fields (the canonical
    // defaults ARE the baked constants — the default-neutrality law: the
    // default bag reproduces this table bit-exactly; the surface closure's
    // own coherence). The LIVE bag of bank b is read through the seqlock
    // (the audio thread's initial-activation path reads the LIVE bag, not
    // a stale snapshot — the pre-set law), and the descriptor table's
    // materialisation clamps the hop DOWN into H <= N/2 for the pv pair.
    bank::BankConfig cfg;
    cfg.engineId = engineId != nullptr ? engineId : "native.vardelay";
    cfg.instances = bank::kMaxBankVoices;
    const std::string_view id(cfg.engineId);
    if (id == "native.pv.classic" || id == "native.pv.phaselocked") {
        cfg.fftSize = 2048;
        cfg.hopSize = 512;
    } else if (id == "native.varispeed") {
        cfg.envelopeSemitones = 48.0;
    } else if (id == "native.timepitch") {
        cfg.timepitchMode = 2;          // pitch_synced (the bank preset)
        cfg.timepitchWindowFrames = 2048;
        cfg.envelopeSemitones = 48.0;   // the engine domain caps at 4.0
    } else if (id == "native.signalsmith") {
        cfg.signalsmithPreset = 0;
    } else if (id == "native.world") {
        // R55: the DEEP BANK — DIO (the fast F0 method, the bank preset;
        // Harvest is the R56 preset-pack's accurate axis through the same
        // BankConfig field), formant_ratio 1.0 (the pure pitch axis), the
        // engine's own f0 floor/ceil defaults — and the ADMISSION CAP: the
        // WORLD bank's instances = worldInstanceCap() (the §11.2
        // heavy-class law, class-graded by the machine's pool size; the
        // kernel clamps the same number — the two agree by law; the voices
        // over the cap stay on the frozen core).
        cfg.worldF0Method = 0;
        cfg.instances = bank::worldInstanceCap();
    } else {
        cfg.excursionSeconds = 0.10;
        cfg.crossfadeFrames = 1024.0;
    }
    // R56: the LIVE BAG materialisation (the default row == the table
    // above, bit-exactly; an edited row overrides the fields the engine
    // reads — the bag is the engine-configuration surface).
    double row[bag::kSlotCount];
    bagSnapshot(b, row);
    int engineIdx = 0;
    for (int i = 0; i < exteng::bankEngineCount(); ++i)
        if (id == exteng::bankEngineIds()[static_cast<std::size_t>(i)])
            engineIdx = i;
    double mat[bag::kSlotCount];
    bag::materialiseConfig(engineIdx, row, mat);  // the hop clamp (H <= N/2)
    cfg.excursionSeconds = mat[bag::kExcursion];
    cfg.crossfadeFrames = mat[bag::kCrossfade];
    cfg.fftSize = static_cast<int>(mat[bag::kFftSize]);
    cfg.hopSize = static_cast<int>(mat[bag::kHop]);
    cfg.envelopeSemitones = mat[bag::kEnvelope];
    cfg.timepitchMode = static_cast<int>(mat[bag::kTimepitchMode]);
    cfg.timepitchWindowFrames = static_cast<int>(mat[bag::kTimepitchWindow]);
    cfg.signalsmithPreset = static_cast<int>(mat[bag::kSignalsmithPreset]);
    cfg.worldF0Method = static_cast<int>(mat[bag::kWorldF0]);
    cfg.worldFormantRatio = mat[bag::kWorldFormant];
    return cfg;
}

bool OctavoxNativeProcessor::bankShouldRun(int b) const {
    const char* id = nullptr;
    return bankEngineIdOf(b, &id);
}

void OctavoxNativeProcessor::banksConstruct() {
    // Main thread (setActive). R53 law: each host is constructed for the
    // CURRENT selector choice (the state restore's engine lands via the
    // swap machinery at the first banksSync; the default surface's index 0
    // is vardelay — the R52 record verbatim). The pool threads run idle
    // while no bank is prepared (the async-activation law's cost).
    for (int b = 0; b < kBankCount; ++b) {
        if (bankHosts_[b] == nullptr) {
            const int idx = bankEngineIdxBySelector(b);
            const char* id = idx >= 0 ? exteng::bankEngineIds()[static_cast<std::size_t>(idx)]
                                      : nullptr;
            bankHosts_[b] = bank::makeBank(id != nullptr ? id : "native.vardelay");
            bankActiveEngineIdx_[b] = bankHosts_[b] != nullptr ? idx : -1;
        }
        banksAnyActive_ = banksAnyActive_ || bankHosts_[b] != nullptr;
        bankSwapWanted_[b].store(false, std::memory_order_relaxed);
    }
    for (int b = 0; b < kBankCount; ++b) banksWereReady_[b] = false;
    // R56: the epoch bookkeeping resets with the hosts (a fresh host's
    // first activation records its own epoch at the first request).
    for (int b = 0; b < kBankCount; ++b) {
        bankReqEpochRecorded_[b] = false;
        bankActiveEpoch_[b] = 0;
    }
    banksConfigDirty_ = true;
    for (int b = 0; b < kBankCount; ++b) bankMixCur_[b] = 0.0;
}

void OctavoxNativeProcessor::banksTeardown() {
    // Main thread: the hosts' destructors quiesce (detach + inflight drain).
    // The processing is STOPPED at this point (the setActive contract) —
    // the pending/retiring hosts and the free ring drain HERE too (the
    // swap machinery's teardown).
    for (int b = 0; b < kBankCount; ++b) {
        bankHosts_[b].reset();
        if (bank::IVoiceBank* p = bankPending_[b].exchange(nullptr)) delete p;
        if (bank::IVoiceBank* r = bankRetiring_[b]) {
            bankRetiring_[b] = nullptr;
            delete r;
        }
        bankActiveEngineIdx_[b] = -1;
        bankSwapWanted_[b].store(false, std::memory_order_relaxed);
    }
    // Drain the free ring (processing stopped — safe to free everything).
    while (true) {
        const uint32_t tail = bankFreeTail_.load(std::memory_order_relaxed);
        if (tail == bankFreeHead_.load(std::memory_order_acquire)) break;
        if (bank::IVoiceBank* h = bankFreeRing_[tail % kBankFreeRing].exchange(nullptr))
            delete h;
        bankFreeTail_.store(tail + 1, std::memory_order_release);
    }
    banksAnyActive_ = false;
    banksConfigDirty_ = true;
    bankBlockCounter_.store(0, std::memory_order_relaxed);
    bankLastLatencyAudio_ = -1;
    latencyNotifyPending_.store(false, std::memory_order_relaxed);
}

void OctavoxNativeProcessor::banksSync(int n) {
    // R52: the lane flag propagates to EVERY host EVERY block (a mode
    // switch between blocks reaches the bank at the next block -- the
    // two-lane law's liveness; an atomic store, cheap at 4 hosts).
    // R53: the pending and retiring hosts ride the same propagation.
    for (int b = 0; b < kBankCount; ++b) {
        bank::IVoiceBank* h = bankHosts_[b].get();
        if (h != nullptr) h->setRealtimeLane(banksRealtimeLane_);
        if (bank::IVoiceBank* p = bankPending_[b].load(std::memory_order_acquire))
            p->setRealtimeLane(banksRealtimeLane_);
        if (bank::IVoiceBank* r = bankRetiring_[b])
            r->setRealtimeLane(banksRealtimeLane_);
    }
    if (!banksAnyActive_ && surface_.bankMaster < 0.5) return;
    // (Re)compute the activity cache + issue async activation requests.
    bool any = false;
    if (surface_.bankMaster >= 0.5) {
        for (int b = 0; b < kBankCount; ++b) {
            const char* id = nullptr;
            const bool want = bankEngineIdOf(b, &id);
            any = any || want;
            bank::IVoiceBank* h = bankHosts_[b].get();
            if (want && h != nullptr && !h->activationDone()) {
                // R53: the per-engine preset-baked table. R56: the LIVE bag
                // (the seqlock read inside bankConfigFor -- the pre-set
                // law: a bag edited before the first activation reaches the
                // FIRST host construction; requestActivate is idempotent,
                // the FIRST call's config wins, so the epoch record is
                // taken at the first request and handed to the active
                // bookkeeping at the ready transition).
                h->setRealtimeLane(banksRealtimeLane_);
                h->requestActivate(sampleRate(),
                                   static_cast<int>(processSetup.maxSamplesPerBlock) > 0
                                       ? static_cast<int>(processSetup.maxSamplesPerBlock)
                                       : 4096,
                                   bankConfigFor(b, id));
                if (!bankReqEpochRecorded_[b]) {
                    bankReqEpochRecorded_[b] = true;
                    bankReqEpoch_[b] = bagEpoch_[b].load(std::memory_order_acquire);
                }
            }
            // R53 (the swap detection — the §11.5 retire/fade/adopt law):
            // the bank is ON and the ACTIVE host's engine differs from the
            // selector's -> request the swap (the DUTY TIMER constructs the
            // new host off the audio thread; the adoption is one pointer
            // exchange below). A bank with no swap in flight only.
            // R56: THE CONFIG EPOCH — a bag edit is a config swap at the
            // SAME engine index: the detection compares the bank's live
            // epoch with the active host's ADOPTED epoch (0 = none yet:
            // the first activation has not landed — the epoch arm is
            // SKIPPED until the ready transition adopts the request's
            // epoch; a pre-set edit reached the FIRST construction by the
            // live-bag seqlock already, and a mid-activation edit lands
            // through the adopted-vs-live mismatch after the adoption).
            // [The adoption gate is the fix for the spurious first-block
            // swap: the initialised active epoch 0 always mismatched the
            // live epoch 1, firing a retire/fade/adopt of the SAME engine
            // at the very first block — worker-timing-dependent, the
            // engine-swap determinism failure the suite caught.]
            if (want && h != nullptr && bankRetiring_[b] == nullptr &&
                bankPending_[b].load(std::memory_order_acquire) == nullptr) {
                const int wantIdx = bankEngineIdxBySelector(b);
                if (wantIdx >= 0 &&
                    (wantIdx != bankActiveEngineIdx_[b] ||
                     (bankActiveEpoch_[b] != 0 &&
                      bagEpoch_[b].load(std::memory_order_acquire) !=
                          bankActiveEpoch_[b])))
                    bankSwapWanted_[b].store(true, std::memory_order_release);
            }
        }
    }
    banksAnyActive_ = any;
    // R53: THE ADOPT — a pending host that is prepared AND warm takes the
    // active slot (one pointer exchange; the old host parks in the retire
    // slot and fades over kWetGainRampSeconds while the new fades in).
    // A pending host whose engine is NO LONGER the selector's choice (the
    // user flipped again during the warm-up) is dropped silent (it never
    // contributed: its gain is the construct-time 0).
    for (int b = 0; b < kBankCount; ++b) {
        bank::IVoiceBank* p = bankPending_[b].load(std::memory_order_acquire);
        if (p == nullptr) continue;
        const int wantIdx = bankEngineIdxBySelector(b);
        // The pending host's engine index — recorded by the duty timer at
        // the hand-off (the wrapper's swap record).
        const int pendIdx = bankPendingIdx_[b].load(std::memory_order_acquire);
        if (p->activationDone() && p->warm()) {
            const bool choiceHolds = wantIdx >= 0 && pendIdx == wantIdx;
            const bool bankOn = surface_.bankMaster >= 0.5 &&
                                surface_.bankEnable[b] >= 0.5;
            if (choiceHolds && bankOn) {
                // THE ADOPT: old -> retire (fade out), pending -> active.
                // (A warm pending whose bank went OFF mid-warm-up stays
                // pending — silent by construction; the re-enable adopts
                // it, the teardown frees it. No leak, no gap.)
                bank::IVoiceBank* old = bankHosts_[b].release();
                bankHosts_[b].reset(p);  // adopts the raw pointer
                bankPending_[b].store(nullptr, std::memory_order_release);
                bankActiveEngineIdx_[b] = pendIdx;
                bankActiveEpoch_[b] =
                    bankPendingEpoch_[b].load(std::memory_order_acquire);
                bankSwapWanted_[b].store(false, std::memory_order_relaxed);
                if (old != nullptr) {
                    old->setWetGainTarget(0.0);
                    bankRetiring_[b] = old;
                }
                p->setWetGainTarget(1.0);  // the crossfade's rising side
                banksNeedSurfacePush_ = true;
                banksWereReady_[b] = false;  // the new host's transition
            } else if (!choiceHolds) {
                // The choice moved on: drop the pending host (silent by
                // construction) into the retire ring for the duty free.
                bankPending_[b].store(nullptr, std::memory_order_release);
                pushRetire(p);
                if (wantIdx >= 0) bankSwapWanted_[b].store(true, std::memory_order_release);
            }
        }
    }
    // R53: the retire drain — a retiring host that reached silence stops
    // processing (parked for the duty timer's free) unless the ring is full
    // (impossible in practice at a 50 ms duty; the retry keeps the law).
    for (int b = 0; b < kBankCount; ++b) {
        bank::IVoiceBank* r = bankRetiring_[b];
        if (r != nullptr && r->wetGainSilent()) {
            if (pushRetire(r)) bankRetiring_[b] = nullptr;
        }
    }
    // The activation transitions -> one surface push at the next boundary.
    // R56: the ready transition also ADOPTS the first-activation epoch
    // bookkeeping (the epoch of the config the async worker prepared —
    // the swap detection then sees the live epoch against it).
    for (int b = 0; b < kBankCount; ++b) {
        bank::IVoiceBank* h = bankHosts_[b].get();
        const bool ready = h != nullptr && h->activationDone();
        if (ready && !banksWereReady_[b]) {
            banksNeedSurfacePush_ = true;
            if (bankReqEpochRecorded_[b]) {
                bankActiveEpoch_[b] = bankReqEpoch_[b];
                bankReqEpochRecorded_[b] = false;
            }
        }
        banksWereReady_[b] = ready;
    }
    // The emission alignment (align-all: L = max(core, active banks)).
    const int64_t L = static_cast<int64_t>(getLatencySamples());
    for (int b = 0; b < kBankCount; ++b) {
        bank::IVoiceBank* h = bankHosts_[b].get();
        if (h != nullptr) h->setEmissionLatency(L);
        if (bank::IVoiceBank* p = bankPending_[b].load(std::memory_order_acquire))
            p->setEmissionLatency(L);
        if (bank::IVoiceBank* r = bankRetiring_[b]) r->setEmissionLatency(L);
    }
    // R53 (the L-report deferral law, CLOSED): a mid-stream L change (a
    // bank activating/adopting whose Λ exceeds the core's) raises the flag
    // HERE; the 50 ms duty timer flushes it to restartComponent(
    // kLatencyChanged) on the MAIN thread (the collector's kLatencyPollMs
    // mechanism, inherited verbatim — the R52 deferral is retired).
    if (L != bankLastLatencyAudio_) {
        bankLastLatencyAudio_ = L;
        latencyNotifyPending_.store(true, std::memory_order_release);
    }
    // The mix gates' 10 ms slew (the click-free engage/retire law).
    const double step = sampleRate() > 0.0
                            ? n / (0.010 * sampleRate())
                            : 1.0;
    for (int b = 0; b < kBankCount; ++b) {
        const double target =
            (banksAnyActive_ && bankShouldRun(b)) ? surface_.bankMix[b] : 0.0;
        double cur = bankMixCur_[b];
        if (cur < target) cur = std::min(target, cur + step);
        else if (cur > target) cur = std::max(target, cur - step);
        bankMixCur_[b] = cur;
    }
}

void OctavoxNativeProcessor::banksProcessChunk(const float* in0, int n) {
    if (!banksAnyActive_ || n <= 0) return;
    if (bankWetCap_ < n) return;  // never on the audio path (setActive law)
    float* injL = bankWetInj_[0].data();
    float* injR = bankWetInj_[1].data();
    std::memset(injL, 0, sizeof(float) * static_cast<std::size_t>(n));
    std::memset(injR, 0, sizeof(float) * static_cast<std::size_t>(n));
    // The FIX-ORDER law: bank index ascending (the pinned summation order).
    // [R52 fix -- THE BANK CLOCK LAW: the bank->process call must run from
    // the FIRST post-request block, NOT from the activation. The bank's
    // deterministic gate is a fixed offset from the REQUEST's block (the
    // host's block stream); calling only after activation made the clock
    // start at the worker's timing -- a racy wet start. A not-yet-prepared
    // bank's process() just advances its clock (allocation-free); on the
    // OFFLINE lane it additionally holds the block until the prepare has
    // published (the 5a activation wait) so the gate opens on a prepared
    // bank deterministically. The activationDone() check is gone from
    // here: an unprepared bank contributes zeros (the memset) and the
    // gate zone contributes nothing -- both by law, never by race.]
    // R53: the PENDING host (silent, warming — its clock must advance and
    // its grid must produce before the adoption) and the RETIRING host
    // (fading out — the crossfade's falling side) are processed at the
    // SAME fix-order position: their contributions land in their own
    // scratch and are injected at the SAME bank mix (the crossfade lives
    // in the hosts' own wet-gain ramps — the sum of the two ramps is
    // constant by the linear law).
    for (int b = 0; b < kBankCount; ++b) {
        const double mix = bankMixCur_[b];
        if (mix <= 0.0) continue;
        float* wl = bankWetB_[b][0].data();
        float* wr = bankWetB_[b][1].data();
        bank::IVoiceBank* h = bankHosts_[b].get();
        if (h != nullptr) {
            std::memset(wl, 0, sizeof(float) * static_cast<std::size_t>(n));
            std::memset(wr, 0, sizeof(float) * static_cast<std::size_t>(n));
            h->process(in0, wl, wr, n);
            // [R55: the R53-era WRAP_DEBUG stderr line REMOVED — a
            // debug-leftover fprintf on the AUDIO path every 64 blocks,
            // caught in this round's audit of the delivery line (it
            // survived the R53/R54 deliveries; no test read it — grep
            // WDBG over the tree). The bank telemetry's real surface is
            // the 50 ms duty poll's counters, not stderr.)]
            for (int i = 0; i < n; ++i) {
                injL[i] += static_cast<float>(wl[i] * mix);
                injR[i] += static_cast<float>(wr[i] * mix);
            }
        }
        if (bank::IVoiceBank* p = bankPending_[b].load(std::memory_order_acquire)) {
            std::memset(wl, 0, sizeof(float) * static_cast<std::size_t>(n));
            std::memset(wr, 0, sizeof(float) * static_cast<std::size_t>(n));
            p->process(in0, wl, wr, n);  // gain 0: the scratch stays ~0
            // (the silent pending's contribution is exactly 0 by the
            // construct-time snap; skip the inject entirely)
        }
        if (bank::IVoiceBank* r = bankRetiring_[b]) {
            std::memset(wl, 0, sizeof(float) * static_cast<std::size_t>(n));
            std::memset(wr, 0, sizeof(float) * static_cast<std::size_t>(n));
            r->process(in0, wl, wr, n);
            for (int i = 0; i < n; ++i) {
                injL[i] += static_cast<float>(wl[i] * mix);
                injR[i] += static_cast<float>(wr[i] * mix);
            }
        }
    }
    engine_.setBankWet(injL, injR);
}

bool OctavoxNativeProcessor::pushRetire(bank::IVoiceBank* h) {
    // Audio thread (single producer). SPSC ring push; false = full (the
    // caller retries next block — the host stays owned by its slot).
    if (h == nullptr) return true;
    const uint32_t head = bankFreeHead_.load(std::memory_order_relaxed);
    const uint32_t tail = bankFreeTail_.load(std::memory_order_acquire);
    if (head - tail >= static_cast<uint32_t>(kBankFreeRing)) return false;
    const uint32_t slot = head % static_cast<uint32_t>(kBankFreeRing);
    bankFreeRing_[slot].store(h, std::memory_order_relaxed);
    bankFreeRingBlock_[slot].store(bankBlockCounter_.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
    bankFreeHead_.store(head + 1, std::memory_order_release);
    return true;
}

void OctavoxNativeProcessor::onTimer(Steinberg::Timer* /*timer*/) { banksMainDuty(); }

void OctavoxNativeProcessor::banksMainDuty() {
    // MAIN THREAD (the 50 ms duty timer / the editor's Linux poll fallback
    // — the collector's own mechanism, kLatencyPollMs). Three duties:
    //   1. the L-report flush (restartComponent(kLatencyChanged)) — the
    //      R52 deferral law CLOSED;
    //   2. the swap construction (a wanted swap with no pending host:
    //      construct + silence-snap + async-activate + hand off);
    //   3. the retired hosts' freeing (the ring's grace: the block counter
    //      passed the park block).
    // (1) the L report.
    if (latencyNotifyPending_.exchange(false, std::memory_order_acq_rel))
        notifyLatencyIfChanged();
    // (2) the swap construction.
    if (surface_.bankMaster >= 0.5) {
        for (int b = 0; b < kBankCount; ++b) {
            if (!bankSwapWanted_[b].load(std::memory_order_acquire)) continue;
            if (bankPending_[b].load(std::memory_order_acquire) != nullptr) continue;
            if (bankRetiring_[b] != nullptr) continue;  // one swap cycle at a time
            const int idx = bankEngineIdxBySelector(b);
            if (idx < 0) {
                bankSwapWanted_[b].store(false, std::memory_order_relaxed);
                continue;
            }
            const char* id = exteng::bankEngineIds()[static_cast<std::size_t>(idx)];
            std::unique_ptr<bank::IVoiceBank> host = bank::makeBank(id);
            if (!host) {
                bankSwapWanted_[b].store(false, std::memory_order_relaxed);
                continue;  // unknown engine: the swap is dropped (inert)
            }
            host->setWetGainImmediate(0.0);  // the construct-time silence
            host->setRealtimeLane(banksRealtimeLane_);
            bank::IVoiceBank* raw = host.release();
            raw->requestActivate(sampleRate(),
                                 static_cast<int>(processSetup.maxSamplesPerBlock) > 0
                                     ? static_cast<int>(processSetup.maxSamplesPerBlock)
                                     : 4096,
                                 bankConfigFor(b, id));  // R56: the LIVE bag under the writer lock
            bankPendingIdx_[b].store(idx, std::memory_order_relaxed);
            bankPendingEpoch_[b].store(bagEpoch_[b].load(std::memory_order_acquire),
                                       std::memory_order_relaxed);
            bankPending_[b].store(raw, std::memory_order_release);  // the handoff
            bankSwapWanted_[b].store(false, std::memory_order_relaxed);
        }
    }
    // (3) the retired hosts' free (the grace: one completed block past the
    // park — the audio thread's last touch is ordered before that
    // increment; delete runs the hosts' quiesce: pool detach + drain).
    while (true) {
        const uint32_t tail = bankFreeTail_.load(std::memory_order_relaxed);
        if (tail == bankFreeHead_.load(std::memory_order_acquire)) break;
        const uint32_t slot = tail % static_cast<uint32_t>(kBankFreeRing);
        const uint64_t park = bankFreeRingBlock_[slot].load(std::memory_order_acquire);
        if (bankBlockCounter_.load(std::memory_order_acquire) <= park) break;
        if (bank::IVoiceBank* h = bankFreeRing_[slot].exchange(nullptr)) delete h;
        bankFreeTail_.store(tail + 1, std::memory_order_release);
    }
    // (4) R58: THE MOTOR-LOAD POLL (the stutter made visible): every
    // window, the ACTIVE hosts' BankTelemetry deltas (wet/dry/lane-late)
    // + the admitted instance counts are cached into the atomics the
    // IMotorLoad getters serve — the load line's LIVE numbers (the dry
    // percent of the LAST window, not the cumulative: the audible
    // stutter's own meter). The telemetry read is the interface's own
    // contract ("main thread, after process — counters only").
    for (int b = 0; b < kBankCount; ++b) {
        const bank::IVoiceBank* h = bankHosts_[b].get();
        if (h == nullptr) {
            motorAdmitted_[b].store(0, std::memory_order_release);
            motorDryPct_[b].store(0.0, std::memory_order_release);
            motorStarve_[b].store(0, std::memory_order_release);
            motorPrevWet_[b] = motorPrevDry_[b] = motorPrevLate_[b] = 0;
            continue;
        }
        const bank::BankTelemetry& t = h->telemetry();
        const uint64_t wet = t.wetVoiceFrames;
        const uint64_t dry = t.dryFallbackVoiceFrames;
        const uint64_t late = t.jobsLate;
        const uint64_t served = (wet - motorPrevWet_[b]) + (dry - motorPrevDry_[b]);
        const double pct = served > 0
                               ? 100.0 * static_cast<double>(dry - motorPrevDry_[b]) /
                                     static_cast<double>(served)
                               : 0.0;
        motorAdmitted_[b].store(h->instances(), std::memory_order_release);
        motorDryPct_[b].store(pct, std::memory_order_release);
        motorStarve_[b].store(
            static_cast<int>(late - motorPrevLate_[b]),
            std::memory_order_release);
        motorPrevWet_[b] = wet;
        motorPrevDry_[b] = dry;
        motorPrevLate_[b] = late;
    }
}

void OctavoxNativeProcessor::banksPushSurfaces(const double* semi,
                                               const double* gains,
                                               const double* panPos,
                                               const double* delayMs,
                                               int nActive, double g) {
    if (!banksAnyActive_) return;  // the zero-touch law
    for (int b = 0; b < kBankCount; ++b) {
        // R53: the pending and retiring hosts receive the SAME motor
        // surface (their grids must produce against the live recipe — the
        // pending before its adoption, the retiring through its fade).
        bank::IVoiceBank* hosts[3] = {bankHosts_[b].get(),
                                      bankPending_[b].load(std::memory_order_acquire),
                                      bankRetiring_[b]};
        for (bank::IVoiceBank* h : hosts) {
            if (h == nullptr || !h->activationDone()) continue;
            h->setVoices(nActive);
            for (int v = 0; v < kEngineVoiceCapacity; ++v) {
                bank::VoiceSurface s;
                s.active = v < nActive;
                s.ratio = g * std::pow(2.0, semi[v] / 12.0);
                if (panActive()) {
                    const dynamics::PanGains pg =
                        dynamics::panGainsPos(panPos[v], surface_.chordPan);
                    s.gainL = gains[v] * pg.gainL;
                    s.gainR = gains[v] * pg.gainR;
                } else {
                    s.gainL = gains[v];
                    s.gainR = gains[v];
                }
                s.delaySamples = choirBaseDelaySamples(v, delayMs[v], sampleRate(), cfg_);
                h->applyVoice(v, s);
            }
        }
    }
}

void OctavoxNativeProcessor::banksPushManual() {
    if (!banksAnyActive_) return;
    double semi[kEngineVoiceCapacity];
    double gains[kEngineVoiceCapacity];
    double panPos[kEngineVoiceCapacity];
    double delayMs[kEngineVoiceCapacity];
    int n = static_cast<int>(std::lround(surface_.voices));
    if (n < 1) n = 1;
    if (n > kMaxVoices) n = kMaxVoices;
    for (int v = 0; v < kEngineVoiceCapacity; ++v) {
        const bool live = v < kMaxVoices;
        const bool on = live && v < n && surface_.mute[v] < 0.5;
        semi[v] = live ? surface_.offset[v] : 0.0;
        gains[v] = on ? surface_.gain[v] : 0.0;
        panPos[v] = live ? surface_.pan[v] : 0.0;
        delayMs[v] = live ? surface_.baseMs[v] : 0.0;
    }
    banksPushSurfaces(semi, gains, panPos, delayMs, n, globalRatio());
}

}  // namespace vst3wrap
}  // namespace octavox
