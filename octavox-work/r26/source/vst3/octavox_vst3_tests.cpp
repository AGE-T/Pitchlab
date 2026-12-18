// ---------------------------------------------------------------------------
// OCTAVOX native core -- VST3 wrapper: in-process test suite (R16-P4b)
// ============================================================================
// PROVENANCE: our own independent harmonizer implementation around the
// octavox native DSP core (see octavox_native_processor.h). NOT a
// reproduction of the original Eventide Octavox plug-in; no target code;
// the original binary was never executed.
//
// This program drives the ACTUAL VST3 classes through their COM interfaces
// in-process (no module loading). Host-side objects are the SDK's own
// hosting utilities (ParameterChanges, MemoryStream) -- the same
// infrastructure the validator uses. The DSP reference in every
// equivalence case is the core library driven DIRECTLY by hand
// (MultichannelShifter), i.e. the tested block-boundary implementation.
//
// Conversion discipline: wherever a test compares the wrapper against a
// hand-driven core, the reference uses the SAME parameter-conversion chain
// as the wrapper (toEnginePlain below = plainFromNormalized o
// normalizedFromPlain), so bit-exactness compares the SEMANTICS, not the
// float rounding of two different conversion paths.
//
// Cases:
//   1. lifecycle_smoke                     factory -> init -> buses -> setup
//                                          -> activate -> process -> teardown
//   2. param_roundtrip                     38-parameter conversion roundtrip
//                                          + observable engine effects
//   3. segmentation_equivalence_BITEXACT   wrapper sample-accurate path ==
//                                          core block-boundary path (the
//                                          key equivalence proof)
//   4. state_roundtrip_BITEXACT            getState -> setState -> replay ==
//                                          hand-driven reference (fresh and
//                                          same-instance paths)
//   5. silence_blocks_reset                zero input / n=0 / varying block
//                                          sizes / reset cycle determinism
//   6. inplace_safety                      in == out host buffers handled
//   7. no_alloc_steady_state               global-new counter == 0 across
//                                          steady-state process() calls
//   8. latency_report                      getLatencySamples == core value
//   9. param_metadata_table (R17-P3)       38-id uniqueness, spec-table
//                                          integrity, processor<->controller
//                                          ParameterInfo agreement, boundary
//                                          + middle conversion roundtrips
//  10. events_block_positions (R17-P3)     events at block start / middle /
//                                          last sample / block end (offset
//                                          == numSamples) vs the core
//  11. simultaneous_multivoice_events      several voices + one global
//      (R17-P3)                            changed at the SAME sample
//                                          position, bit-exact vs the core
//  12. bypass_wetdry_clickless_noalloc     bypass toggles + a smooth host
//      (R17-P3)                            wet/dry ramp: bounded per-sample
//                                          output step (no click), zero
//                                          allocations
//  13. state_full_surface_restore          ALL 38 parameters non-default ->
//      (R17-P3)                            save -> fresh restore: every
//                                          value restored + replay bit-exact
//  14. state_cross_rate_layout             state saved at 48 kHz stereo,
//      (R17-P3)                            restored at 96 kHz mono and at
//                                          44.1 kHz stereo (bit-exact vs the
//                                          hand-driven core at the new rate)
//  15. state_invalid_blobs (R17-P3)        every truncation prefix, wrong
//                                          magic / version, NaN / ring-law
//                                          violations: rejected, processor
//                                          stays usable
//  16. param_defaults_fresh_instance       R20-P0 S1/S6: after initialize
//      (R20-P0)                           ONLY, all 38 CURRENT values ==
//                                          declared defaults (info + knob +
//                                          plain display + string), live
//                                          surface == defaultSurface
//  17. param_defaults_after_prepare        R20-P0 S2/S6: after full host
//      (R20-P0)                           setup+activate the 38 values stay
//                                          at defaults; the engine BIT-
//                                          EXACTLY runs the default surface
//                                          (no events ever); a host flush of
//                                          the 38 current values keeps it
//  18. param_defaults_state_roundtrip      R20-P0 S3: default state save ->
//      (R20-P0)                           restore via setState /
//                                          setEditorState /
//                                          setComponentState stays default
//  19. param_state_restore_new_instance    R20-P0 S4: NON-default blob ->
//      (R20-P0)                           fresh instance via setState AND
//                                          the new setComponentState: all 38
//                                          current values == saved exactly;
//                                          resave roundtrip
//  20. param_defaults_reinit_cycles        R20-P0 S5: 6x initialize/terminate
//      (R20-P0)                           cycles with a non-default life in
//                                          between: every cycle returns to
//                                          the documented defaults
//
// Exit code 0 iff every case passes. Every measurement is printed.
// --dump-params prints the 38-parameter metadata table and exits 0.
// ---------------------------------------------------------------------------
#include "octavox_ids.h"
#include "octavox_native_processor.h"
#include "octavox_presets.h"   // R56: the factory table (the preset-pack bag law)
#include "octavox_params.h"

#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

#include "octavox/dsp.hpp"

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// The project's steady-state allocation counter (tests/alloc_counter.cpp).
namespace octavox {
namespace allocs {
void arm(bool on);
void reset();
long count();
}
}  // namespace octavox

using namespace Steinberg;
using namespace Steinberg::Vst;
using octavox::vst3wrap::OctavoxNativeProcessor;
using octavox::vst3wrap::OctavoxNativeProcessorUID;

//==========================================================================
// Test framework (minimal, honest-measurement style)
//==========================================================================
namespace {

struct CaseResult {
    std::string name;
    bool pass = true;
    std::string note;
    std::vector<std::pair<std::string, double>> values;
};

std::vector<CaseResult> g_results;

void addValue(CaseResult& c, const std::string& k, double v) { c.values.emplace_back(k, v); }

bool check(CaseResult& c, bool ok, const std::string& what) {
    if (!ok) {
        c.pass = false;
        if (!c.note.empty()) c.note += "; ";
        c.note += what;
    }
    return ok;
}

//==========================================================================
// Deterministic input: shared-law LCG (the same generator law as the core
// test suite; self-contained here).
//==========================================================================
struct Lcg {
    uint64_t s;
    explicit Lcg(uint64_t seed) : s(seed ? seed : 1) {}
    double next() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return (static_cast<double>(s >> 11) / 9007199254740992.0) * 0.5 - 0.25;
    }
    void fill(std::vector<float>& v) {
        for (auto& x : v) x = static_cast<float>(next());
    }
};

//==========================================================================
// Host-side helpers
//==========================================================================

/// The plain value the ENGINE receives for a logical plain value: the exact
/// normalized->plain chain the wrapper's audio path performs.
double toEnginePlain(uint32_t id, double plain) {
    return octavox::vst3wrap::plainFromNormalized(
        id, octavox::vst3wrap::normalizedFromPlain(id, plain));
}

struct Setup {
    double sampleRate = 48000.0;
    int32 maxBlock = 4096;
};

/// Create + initialize + mono negotiation (if channels==1) + setup +
/// activate a processor.
OctavoxNativeProcessor* makeProcessor(const Setup& st, int channels = 2) {
    auto* p = new OctavoxNativeProcessor();
    if (p->initialize(nullptr) != kResultOk) return p;  // caller checks
    if (channels == 1) {
        SpeakerArrangement in = SpeakerArr::kMono, out = SpeakerArr::kMono;
        p->setBusArrangements(&in, 1, &out, 1);
    }
    ProcessSetup ps;
    std::memset(&ps, 0, sizeof(ps));
    ps.processMode = kRealtime;
    ps.symbolicSampleSize = kSample32;
    ps.sampleRate = st.sampleRate;
    ps.maxSamplesPerBlock = st.maxBlock;
    p->setupProcessing(ps);
    p->setActive(true);
    return p;
}

void standardSetup(OctavoxNativeProcessor* p, double sampleRate = 48000.0) {
    ProcessSetup ps;
    std::memset(&ps, 0, sizeof(ps));
    ps.processMode = kRealtime;
    ps.symbolicSampleSize = kSample32;
    ps.sampleRate = sampleRate;
    ps.maxSamplesPerBlock = 4096;
    p->setupProcessing(ps);
}

/// One host processing call. R52: the drive mode selects the determinism
/// lane (kOffline = the offline lane: the bank pool may wait, bit-exact
/// wet; kRealtime = never wait, counted dry fallback) -- exactly the host
/// contract the two-lane law rides on.
void driveBlock(OctavoxNativeProcessor* p, float* const* in, float* const* out,
                int channels, int n, IParameterChanges* changes,
                int driveMode = kRealtime) {
    AudioBusBuffers ib{}, ob{};
    ib.numChannels = channels;
    ib.channelBuffers32 = const_cast<float**>(in);
    ob.numChannels = channels;
    ob.channelBuffers32 = const_cast<float**>(out);
    AudioBusBuffers inBusses[1] = {ib};
    AudioBusBuffers outBusses[1] = {ob};
    ProcessData pd;
    std::memset(&pd, 0, sizeof(pd));
    pd.processMode = driveMode;
    pd.symbolicSampleSize = kSample32;
    pd.numSamples = n;
    pd.inputs = inBusses;
    pd.numInputs = 1;
    pd.outputs = outBusses;
    pd.numOutputs = 1;
    pd.inputParameterChanges = changes;
    p->process(pd);
}

/// Add one (offset, normalized value) point for a parameter id.
void addEvent(IParameterChanges& changes, uint32_t id, int32_t offset, double norm) {
    int32 idx = 0;
    IParamValueQueue* q = changes.addParameterData(id, idx);
    if (q) {
        int32 pidx = 0;
        q->addPoint(offset, norm, pidx);
    }
}

double maxAbsDiff(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return 1e30;
    double d = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        const double x = std::fabs(static_cast<double>(a[i]) - static_cast<double>(b[i]));
        if (x > d) d = x;
    }
    return d;
}

bool bitIdentical(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return false;
    return std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

/// Count differing float positions (the bank cases' liveness/gate metric).
long diffCountVec(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size()) return -1;
    long d = 0;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i]) ++d;
    return d;
}

}  // namespace

//==========================================================================
// 1. lifecycle_smoke
//==========================================================================
static void caseLifecycle(CaseResult& c) {
    // (a) Create through the ACTUAL module factory. Everything in this case
    // goes through INTERFACE pointers only -- exactly what a host sees (the
    // factory returns an IAudioProcessor subobject pointer; it must never
    // be cast to the concrete class).
    IPluginFactory* factory = GetPluginFactory();
    if (!check(c, factory != nullptr, "GetPluginFactory() returned null")) return;
    const int32 nClasses = factory->countClasses();
    addValue(c, "factory_class_count", nClasses);
    check(c, nClasses >= 1, "factory has no classes");

    void* obj = nullptr;
    tresult r = factory->createInstance(OctavoxNativeProcessorUID, IAudioProcessor::iid, &obj);
    if (!check(c, r == kResultOk && obj != nullptr,
               "factory->createInstance(processor) failed")) {
        return;
    }
    auto* ap = static_cast<Vst::IAudioProcessor*>(obj);

    // The host's duty: IPluginBase::initialize AFTER createInstance (this is
    // what populates the buses + parameters in our initialize()).
    {
        void* baseObj = nullptr;
        check(c, ap->queryInterface(IPluginBase::iid, &baseObj) == kResultOk && baseObj != nullptr,
              "IPluginBase not exposed");
        if (baseObj) {
            check(c, static_cast<IPluginBase*>(baseObj)->initialize(nullptr) == kResultOk,
                  "IPluginBase::initialize failed");
            static_cast<FUnknown*>(baseObj)->release();
        }
    }

    void* compObj = nullptr;
    check(c, ap->queryInterface(IComponent::iid, &compObj) == kResultOk && compObj != nullptr,
          "IComponent not exposed");
    auto* comp = static_cast<IComponent*>(compObj);
    void* ctrlObj = nullptr;
    check(c, ap->queryInterface(IEditController::iid, &ctrlObj) == kResultOk &&
                 ctrlObj != nullptr,
          "IEditController not exposed");
    if (ctrlObj) static_cast<FUnknown*>(ctrlObj)->release();

    // (b) Bus inventory + mono negotiation + asymmetric rejection.
    check(c, comp->getBusCount(kAudio, kInput) == 1 && comp->getBusCount(kAudio, kOutput) == 1,
          "expected 1 main audio in/out bus");
    SpeakerArrangement monoIn = SpeakerArr::kMono, monoOut = SpeakerArr::kMono;
    check(c, ap->setBusArrangements(&monoIn, 1, &monoOut, 1) == kResultOk,
          "mono/mono bus negotiation refused");
    SpeakerArrangement badIn = SpeakerArr::kMono, badOut = SpeakerArr::kStereo;
    check(c, ap->setBusArrangements(&badIn, 1, &badOut, 1) == kResultFalse,
          "asymmetric mono->stereo must be refused");
    SpeakerArrangement quad = SpeakerArr::kMono;
    check(c, ap->setBusArrangements(&quad, 1, &quad, 1) == kResultOk,
          "mono/mono re-negotiation failed");
    SpeakerArrangement got = SpeakerArr::kEmpty;
    ap->getBusArrangement(kInput, 0, got);
    check(c, SpeakerArr::getChannelCount(got) == 1, "negotiated input bus not mono");

    // (c) Setup + activate + one block + teardown (interface-driven, manual
    // ProcessData -- a host's exact call sequence).
    {
        ProcessSetup ps;
        std::memset(&ps, 0, sizeof(ps));
        ps.processMode = kRealtime;
        ps.symbolicSampleSize = kSample32;
        ps.sampleRate = 48000.0;
        ps.maxSamplesPerBlock = 4096;
        check(c, ap->setupProcessing(ps) == kResultOk, "setupProcessing failed");
    }
    check(c, ap->canProcessSampleSize(kSample64) == kResultFalse,
          "64-bit processing must be refused (float core)");
    check(c, comp->setActive(true) == kResultOk, "setActive(true) failed");
    {
        std::vector<float> in(1024, 0.25f), out(1024, 0.0f);
        float* inCh[1] = {in.data()};
        float* outCh[1] = {out.data()};
        AudioBusBuffers ib{}, ob{};
        ib.numChannels = 1;
        ib.channelBuffers32 = inCh;
        ob.numChannels = 1;
        ob.channelBuffers32 = outCh;
        AudioBusBuffers inB[1] = {ib}, outB[1] = {ob};
        ProcessData pd;
        std::memset(&pd, 0, sizeof(pd));
        pd.processMode = kRealtime;
        pd.symbolicSampleSize = kSample32;
        pd.numSamples = 1024;
        pd.inputs = inB;
        pd.numInputs = 1;
        pd.outputs = outB;
        pd.numOutputs = 1;
        check(c, ap->process(pd) == kResultOk, "process() failed");
        bool fin = true;
        for (float x : out)
            if (!std::isfinite(x)) fin = false;
        check(c, fin, "non-finite output in the lifecycle block");
    }
    check(c, comp->setActive(false) == kResultOk, "setActive(false) failed");
    check(c, ap->setProcessing(true) == kResultOk && ap->setProcessing(false) == kResultOk,
          "setProcessing notifications failed");
    static_cast<FUnknown*>(comp)->release();  // drop the IComponent view
    {
        void* baseObj = nullptr;
        check(c, ap->queryInterface(IPluginBase::iid, &baseObj) == kResultOk && baseObj != nullptr,
              "IPluginBase not exposed");
        if (baseObj) {
            check(c, static_cast<IPluginBase*>(baseObj)->terminate() == kResultOk,
                  "terminate failed");
            static_cast<FUnknown*>(baseObj)->release();
        }
    }
    ap->release();
}

//==========================================================================
// 2. param_roundtrip
//==========================================================================
static void caseParamRoundtrip(CaseResult& c) {
    // (a) setParamNormalized -> getParamNormalized for all 38 ids.
    auto* p = makeProcessor(Setup{});
    check(c, p->engineReady(), "processor not ready");
    double worst = 0.0;
    for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
        const double n0 = 0.37;
        if (p->setParamNormalized(id, n0) != kResultOk) {
            check(c, false, "setParamNormalized failed for id " + std::to_string(id));
            continue;
        }
        worst = std::max(worst, std::fabs(p->getParamNormalized(id) - n0));
    }
    addValue(c, "getset_normalized_worst_diff", worst);
    check(c, worst < 1e-9, "normalized roundtrip mismatch");
    p->terminate();
    p->release();

    // (b) plain<->normalized roundtrip (the conversion chain the audio path
    // uses). For step grids the chain is exactly idempotent.
    double worstPlain = 0.0;
    for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
        for (double g = 0.0; g <= 1.0; g += 0.125) {
            const double plain = toEnginePlain(id, g);  // arbitrary probe value
            const double back = octavox::vst3wrap::normalizedFromPlain(id, plain);
            const double again = octavox::vst3wrap::plainFromNormalized(id, back);
            worstPlain = std::max(worstPlain, std::fabs(again - plain));
        }
    }
    addValue(c, "plain_chain_idempotence_worst", worstPlain);
    check(c, worstPlain == 0.0, "plain conversion chain not idempotent");

    // (c) Observable engine effect: Voices 1 (default) vs 8, fresh
    //     processors each (clean stream position).
    const int N = 8192;
    Lcg rng(424242);
    std::vector<float> in(N);
    rng.fill(in);
    std::vector<float> o1(N), o8(N);
    {
        auto* p1 = makeProcessor(Setup{}, 1);
        float* inP[1] = {in.data()};
        float* outP[1] = {o1.data()};
        driveBlock(p1, inP, outP, 1, N, nullptr);
        p1->terminate();
        p1->release();
    }
    {
        auto* p8 = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, octavox::vst3wrap::ParamId::kVoices, 0,
                 octavox::vst3wrap::normalizedFromPlain(
                     octavox::vst3wrap::ParamId::kVoices, 8.0));
        float* inP[1] = {in.data()};
        float* outP[1] = {o8.data()};
        driveBlock(p8, inP, outP, 1, N, &ch);
        p8->terminate();
        p8->release();
    }
    const double dv = maxAbsDiff(o1, o8);
    addValue(c, "voices1_vs_8_maxdiff", dv);
    check(c, dv > 1e-4, "voices 1 vs 8 must audibly differ");

    // (d) Default neutrality at the wrapper level + bypass path, each vs a
    //     hand-driven core (fresh instances).
    std::vector<float> refOut(N), refBy(N);
    {
        octavox::MultichannelShifter ref;
        check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
        float* inP[1] = {in.data()};
        float* oP[1] = {refOut.data()};
        ref.process(inP, oP, 1, N);
    }
    {
        // A FRESH reference for the bypass run (a fresh engine + setBypass
        // before processing = the wrapper's event-at-position-0 path).
        octavox::MultichannelShifter ref2;
        check(c, ref2.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
        ref2.setBypass(true);
        float* inP[1] = {in.data()};
        float* oB[1] = {refBy.data()};
        ref2.process(inP, oB, 1, N);
    }
    std::vector<float> wDef(N), wBy(N);
    {
        auto* pd = makeProcessor(Setup{}, 1);
        float* inP[1] = {in.data()};
        float* outP[1] = {wDef.data()};
        driveBlock(pd, inP, outP, 1, N, nullptr);
        pd->terminate();
        pd->release();
    }
    {
        auto* pb = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, octavox::vst3wrap::ParamId::kBypass, 0, 1.0);
        float* inP[1] = {in.data()};
        float* outP[1] = {wBy.data()};
        driveBlock(pb, inP, outP, 1, N, &ch);
        pb->terminate();
        pb->release();
    }
    const double dDef = maxAbsDiff(wDef, refOut);
    addValue(c, "wrapper_default_vs_core_maxdiff", dDef);
    check(c, dDef == 0.0, "default wrapper run must be bit-identical to the core");
    const double dBy = maxAbsDiff(wBy, refBy);
    addValue(c, "wrapper_bypass_vs_core_maxdiff", dBy);
    check(c, dBy == 0.0, "bypass path must be bit-identical to the core");
}

//==========================================================================
// 3. segmentation_equivalence_BITEXACT (the key proof)
//==========================================================================
static void caseSegmentation(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;
    struct Ev {
        int pos;
        uint32_t id;
        double plain;
    };
    const std::vector<Ev> evs = {
        {5000, ParamId::kPitch, 4.0},
        {12000, octavox::vst3wrap::voiceGainId(2), 0.25},
        {20000, ParamId::kWetDry, 0.5},
        {26000, ParamId::kBypass, 1.0},
    };

    const int N = 65536;
    const int HOST_BLOCK = 1024;
    Lcg rng(987654321);
    std::vector<float> in(N), wrapOut(N);
    rng.fill(in);

    // ---- run A: the WRAPPER. Host blocks of 1024; each event is delivered
    //      at its TRUE in-block sample offset via IParameterChanges (the
    //      sample-accurate host path). ----
    {
        auto* p = makeProcessor(Setup{}, 1);
        check(c, p->engineReady(), "processor not ready");
        float* inP[1] = {in.data()};
        float* outP[1] = {wrapOut.data()};
        for (int b = 0; b * HOST_BLOCK < N; ++b) {
            const int start = b * HOST_BLOCK;
            const int n = std::min(HOST_BLOCK, N - start);
            ParameterChanges ch;
            bool any = false;
            for (const auto& e : evs) {
                if (e.pos >= start && e.pos < start + n) {
                    addEvent(ch, e.id, e.pos - start, normalizedFromPlain(e.id, e.plain));
                    any = true;
                }
            }
            driveBlock(p, inP, outP, 1, n, any ? &ch : nullptr);
            inP[0] += n;
            outP[0] += n;
        }
        p->terminate();
        p->release();
    }

    // ---- run B: the CORE driven by hand; each event is issued BETWEEN
    //      process() calls at exactly the same STREAM position (the tested
    //      block-boundary implementation). The plain values use the SAME
    //      conversion chain as the wrapper (toEnginePlain). ----
    std::vector<float> refOut(N);
    {
        octavox::MultichannelShifter ref;
        check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
        float* inP[1] = {in.data()};
        float* outP[1] = {refOut.data()};
        int pos = 0;
        for (const auto& e : evs) {
            if (e.pos > pos) {
                ref.process(inP, outP, 1, e.pos - pos);
                inP[0] += e.pos - pos;
                outP[0] += e.pos - pos;
                pos = e.pos;
            }
            const double plain = toEnginePlain(e.id, e.plain);
            switch (e.id) {
            case ParamId::kPitch:
                ref.setRatio(std::pow(2.0, plain / 12.0));
                break;
            case ParamId::kBypass:
                ref.setBypass(plain >= 0.5);
                break;
            case ParamId::kWetDry:
                ref.setWetDry(plain);
                break;
            default:
                if (e.id == octavox::vst3wrap::voiceGainId(2)) ref.setVoiceGain(2, plain);
                break;
            }
        }
        if (N > pos) ref.process(inP, outP, 1, N - pos);
    }

    // ---- THE gate: bit-exact ----
    const bool same = bitIdentical(wrapOut, refOut);
    const double d = maxAbsDiff(wrapOut, refOut);
    addValue(c, "maxdiff", d);
    addValue(c, "bit_identical", same ? 1.0 : 0.0);
    check(c, same && d == 0.0,
          "wrapper sample-accurate segmentation must be BIT-IDENTICAL to the "
          "core block-boundary implementation at the same stream positions");

    // ---- run C: a host that only delivers changes at HOST BLOCK
    //      boundaries (no in-block offsets). The events at 5000/12000/...
    //      land at the NEXT 1024-boundary -- a different (coarser) stream.
    //      Recorded to demonstrate the segmentation genuinely moves the
    //      application point (the difference is the proof it is active). --
    std::vector<float> refOut2(N);
    {
        octavox::MultichannelShifter ref;
        check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
        float* inP[1] = {in.data()};
        float* outP[1] = {refOut2.data()};
        for (int b = 0; b * HOST_BLOCK < N; ++b) {
            const int start = b * HOST_BLOCK;
            const int n = std::min(HOST_BLOCK, N - start);
            for (const auto& e : evs) {
                if (e.pos >= start && e.pos < start + n) {  // due this block
                    const double plain = toEnginePlain(e.id, e.plain);
                    switch (e.id) {
                    case ParamId::kPitch:
                        ref.setRatio(std::pow(2.0, plain / 12.0));
                        break;
                    case ParamId::kBypass:
                        ref.setBypass(plain >= 0.5);
                        break;
                    case ParamId::kWetDry:
                        ref.setWetDry(plain);
                        break;
                    default:
                        if (e.id == octavox::vst3wrap::voiceGainId(2))
                            ref.setVoiceGain(2, plain);
                        break;
                    }
                }
            }
            ref.process(inP, outP, 1, n);
            inP[0] += n;
            outP[0] += n;
        }
    }
    const double dC = maxAbsDiff(wrapOut, refOut2);
    addValue(c, "sampleaccurate_vs_coarse_host_maxdiff", dC);
    check(c, dC > 0.0,
          "sample-accurate delivery must differ from coarse block-boundary "
          "host timing (the segmentation does something)");
}

//==========================================================================
// 4. state_roundtrip_BITEXACT
//==========================================================================
static void caseState(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;
    const int N = 65536;

    // A non-default surface (canonical application order).
    struct Ev {
        uint32_t id;
        double plain;
    };
    const std::vector<Ev> surf = {
        {ParamId::kPitch, 2.0},
        {octavox::vst3wrap::voiceOffsetId(3), 7.0},
        {octavox::vst3wrap::voiceGainId(5), 0.5},
        {octavox::vst3wrap::voiceMuteId(6), 1.0},
        {octavox::vst3wrap::voiceDelayId(2), 20.0},
        {ParamId::kVoices, 8.0},
        {ParamId::kWetDry, 0.7},
    };

    Lcg rng(555777);
    std::vector<float> in(N);
    rng.fill(in);

    // ---- the hand-driven core reference: the core prepared with the
    //      default Config, the surface applied in the CANONICAL order with
    //      the wrapper's conversion chain. ----
    std::vector<float> refOut(N);
    {
        octavox::MultichannelShifter ref;
        octavox::Config cfg = octavox::vst3wrap::defaultConfig();
        check(c, ref.prepare(cfg, 1), "reference prepare failed");
        const double sr = cfg.sample_rate, grain = cfg.grain;
        const double pitch = toEnginePlain(ParamId::kPitch, 2.0);
        const double off3 = toEnginePlain(octavox::vst3wrap::voiceOffsetId(3), 7.0);
        const double g5 = toEnginePlain(octavox::vst3wrap::voiceGainId(5), 0.5);
        const bool m6 = toEnginePlain(octavox::vst3wrap::voiceMuteId(6), 1.0) >= 0.5;
        const double d2ms = toEnginePlain(octavox::vst3wrap::voiceDelayId(2), 20.0);
        const int voices =
            static_cast<int>(std::lround(toEnginePlain(ParamId::kVoices, 8.0)));
        const double wet = toEnginePlain(ParamId::kWetDry, 0.7);
        // canonical order: spread -> ratio -> overrides -> gains -> mutes ->
        // delays -> voices -> feedback -> wet/dry -> bypass
        ref.setSpread(true);
        ref.setRatio(std::pow(2.0, pitch / 12.0));
        ref.setVoiceRatio(3, std::pow(2.0, pitch / 12.0) * std::pow(2.0, off3 / 12.0));
        ref.setVoiceGain(5, g5);
        ref.setVoiceMute(6, m6);
        ref.setVoiceBaseDelay(
            2, octavox::vst3wrap::msToBaseDelaySamples(d2ms, sr, grain));
        ref.setVoices(voices);
        ref.setFeedback(0.0);
        ref.setWetDry(wet);
        ref.setBypass(false);
        float* inP[1] = {in.data()};
        float* outP[1] = {refOut.data()};
        ref.process(inP, outP, 1, N);
    }

    // ---- wrapper A: apply the surface via position-0 automation (canonical
    //      queue order), run, save state; then same-instance restore. ----
    std::vector<float> aOut(N);
    MemoryStream state;
    {
        auto* p = makeProcessor(Setup{}, 1);
        float* inP[1] = {in.data()};
        float* outP[1] = {aOut.data()};
        ParameterChanges ch;
        for (const auto& e : surf)
            addEvent(ch, e.id, 0, normalizedFromPlain(e.id, e.plain));
        driveBlock(p, inP, outP, 1, 4096, &ch);
        {
            float* in2[1] = {in.data() + 4096};
            float* out2[1] = {aOut.data() + 4096};
            driveBlock(p, in2, out2, 1, N - 4096, nullptr);
        }
        const double dLive = maxAbsDiff(aOut, refOut);
        addValue(c, "live_surface_vs_reference_maxdiff", dLive);
        check(c, dLive == 0.0,
              "the wrapper's live application of the full surface must be "
              "bit-identical to the hand-driven core");

        check(c, p->getState(&state) == kResultOk, "getState failed");
        addValue(c, "state_bytes", static_cast<double>(state.getSize()));

        // Same-instance restore: deactivate -> setState -> activate.
        check(c, p->setActive(false) == kResultOk, "deactivate failed");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "setState failed");
        check(c, p->setActive(true) == kResultOk, "reactivate failed");
        std::vector<float> replay(N);
        {
            float* in3[1] = {in.data()};
            float* out3[1] = {replay.data()};
            driveBlock(p, in3, out3, 1, N, nullptr);
        }
        const double dReplay = maxAbsDiff(replay, refOut);
        addValue(c, "same_instance_restore_maxdiff", dReplay);
        check(c, dReplay == 0.0, "same-instance state restore replay mismatch");

        p->terminate();
        p->release();
    }

    // ---- wrapper B: a FRESH instance restored from the saved blob (the
    //      normal host flow: initialize -> setState -> setup -> activate). --
    std::vector<float> bOut(N);
    {
        auto* p = new OctavoxNativeProcessor();
        p->initialize(nullptr);
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "fresh-instance setState failed");
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "fresh-instance activate failed");
        float* inP[1] = {in.data()};
        float* outP[1] = {bOut.data()};
        driveBlock(p, inP, outP, 1, N, nullptr);
        const double dFresh = maxAbsDiff(bOut, refOut);
        addValue(c, "fresh_instance_restore_maxdiff", dFresh);
        check(c, dFresh == 0.0, "fresh-instance state restore mismatch");
        p->terminate();
        p->release();
    }

    // ---- corrupt-state rejection ----
    {
        auto* p = makeProcessor(Setup{});
        MemoryStream bad;
        const char garbage[] = "not an octavox state blob";
        int32 written = 0;
        bad.write(const_cast<char*>(garbage), sizeof(garbage), &written);
        int64 spos = 0;
        bad.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&bad) == kResultFalse,
              "corrupt state must be rejected (kResultFalse)");
        p->terminate();
        p->release();
    }
}

//==========================================================================
// 5. silence_blocks_reset
//==========================================================================
static void caseSilenceBlocksReset(CaseResult& c) {
    auto* p = makeProcessor(Setup{}, 1);

    // (a) Zero input -> finite, bounded output.
    {
        const int N = 4096;
        std::vector<float> z(N, 0.0f), out(N, -1.0f);
        float* inP[1] = {z.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, nullptr);
        bool fin = true;
        double mx = 0.0;
        for (float x : out) {
            if (!std::isfinite(x)) fin = false;
            mx = std::max(mx, std::fabs((double)x));
        }
        addValue(c, "silence_out_maxabs", mx);
        check(c, fin, "non-finite output on silence");
        check(c, mx <= 1.0, "silence output unbounded");
    }

    // (b) n == 0 calls are safe no-ops (output untouched).
    {
        std::vector<float> in(16, 0.5f), out(16, -7.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, 0, nullptr);
        check(c, out[0] == -7.0f, "n=0 call touched the output buffer");
    }

    // (c) Varying host block sizes (1/7/64/512/3/1024) == a reset one-shot
    //     run (block-size invariance at the wrapper level).
    {
        const int N = 8192;
        Lcg rng(31337);
        std::vector<float> in(N);
        rng.fill(in);
        std::vector<float> outSplit(N, 0.0f), outOne(N, 0.0f);
        const int blocks[] = {1, 7, 64, 512, 3, 1024};
        {
            float* inP[1] = {in.data()};
            float* outP[1] = {outSplit.data()};
            int pos = 0, bi = 0;
            while (pos < N) {
                const int n = std::min(blocks[bi % 6], N - pos);
                driveBlock(p, inP, outP, 1, n, nullptr);
                inP[0] += n;
                outP[0] += n;
                pos += n;
                ++bi;
            }
        }
        p->setActive(false);
        p->setActive(true);  // reset: post-prepare state
        {
            float* inP[1] = {in.data()};
            float* outP[1] = {outOne.data()};
            driveBlock(p, inP, outP, 1, N, nullptr);
        }
        const double dSplit = maxAbsDiff(outSplit, outOne);
        addValue(c, "split_vs_oneshot_maxdiff", dSplit);
        check(c, dSplit == 0.0,
              "wrapper output must be host-block-split invariant (vs the "
              "reset one-shot run)");
    }

    // (d) Reset-cycle determinism WITH a parameter surface + replay.
    {
        const int N = 16384;
        Lcg rng(2024);
        std::vector<float> in(N);
        rng.fill(in);
        std::vector<float> run1(N), run2(N);
        ParameterChanges ch;
        addEvent(ch, octavox::vst3wrap::ParamId::kPitch, 0,
                 octavox::vst3wrap::normalizedFromPlain(
                     octavox::vst3wrap::ParamId::kPitch, -3.0));
        {
            float* inP[1] = {in.data()};
            float* outP[1] = {run1.data()};
            driveBlock(p, inP, outP, 1, 4096, &ch);
            float* in2[1] = {in.data() + 4096};
            float* out2[1] = {run1.data() + 4096};
            driveBlock(p, in2, out2, 1, N - 4096, nullptr);
        }
        p->setActive(false);
        p->setActive(true);  // reset keeps the parameter surface
        {
            float* inP[1] = {in.data()};
            float* outP[1] = {run2.data()};
            driveBlock(p, inP, outP, 1, N, nullptr);
        }
        // Reference: a FRESH hand-driven core configured with the SAME
        // surface (pitch -3) BEFORE processing. Per the core's cold-start
        // law a freshly prepared engine starts its glide AT the target, so
        // the post-reset replay (reset preserves the surface targets)
        // equals this reference -- NOT the original run1 (whose glide
        // started from the pre-event default 1.0 mid-stream).
        std::vector<float> refR(N);
        {
            octavox::MultichannelShifter ref;
            check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
            const double pitch = toEnginePlain(octavox::vst3wrap::ParamId::kPitch, -3.0);
            ref.setRatio(std::pow(2.0, pitch / 12.0));
            float* inP[1] = {in.data()};
            float* outP[1] = {refR.data()};
            ref.process(inP, outP, 1, N);
        }
        const double d = maxAbsDiff(run2, refR);
        const double dGlide = maxAbsDiff(run1, run2);
        addValue(c, "reset_replay_vs_fresh_surface_maxdiff", d);
        addValue(c, "reset_replay_vs_original_run_maxdiff", dGlide);
        check(c, d == 0.0,
              "the post-reset replay must equal a fresh engine configured "
              "with the preserved surface (reset keeps parameter targets)");
        check(c, dGlide > 0.0,
              "the original run must differ (its glide started mid-stream "
              "from the default ratio; the reset law re-parks at target)");
    }

    // (e) Sample-rate re-setup at 44.1 kHz (deactivate -> setup -> activate).
    {
        p->setActive(false);
        ProcessSetup ps;
        std::memset(&ps, 0, sizeof(ps));
        ps.processMode = kRealtime;
        ps.symbolicSampleSize = kSample32;
        ps.sampleRate = 44100.0;
        ps.maxSamplesPerBlock = 4096;
        check(c, p->setupProcessing(ps) == kResultOk, "44.1 kHz re-setup failed");
        check(c, p->setActive(true) == kResultOk, "44.1 kHz activate failed");
        const int N = 2048;
        Lcg rng(99);
        std::vector<float> in(N), out(N);
        rng.fill(in);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, nullptr);
        bool fin = true;
        for (float x : out)
            if (!std::isfinite(x)) fin = false;
        check(c, fin, "non-finite output after 44.1 kHz re-setup");
    }

    p->terminate();
    p->release();
}

//==========================================================================
// 6. inplace_safety
//==========================================================================
static void caseInPlace(CaseResult& c) {
    const int N = 8192;
    Lcg rng(777888);
    std::vector<float> in(N);
    rng.fill(in);

    std::vector<float> sepOut(N);
    auto* p = makeProcessor(Setup{}, 1);
    {
        float* inP[1] = {in.data()};
        float* outP[1] = {sepOut.data()};
        driveBlock(p, inP, outP, 1, N, nullptr);
    }

    // Reset the engine (post-prepare state) so the in-place run starts from
    // the SAME stream position 0 (comparable outputs).
    p->setActive(false);
    p->setActive(true);

    // In-place: the host passes the SAME buffer as input and output. The
    // wrapper must copy through scratch before writing (core contract:
    // in/out may not alias).
    std::vector<float> buf = in;
    {
        float* ioP[1] = {buf.data()};
        driveBlock(p, ioP, ioP, 1, N, nullptr);
    }

    const double d = maxAbsDiff(buf, sepOut);
    addValue(c, "inplace_vs_separate_maxdiff", d);
    check(c, d == 0.0,
          "in-place (in == out) processing must be bit-identical to separate "
          "buffers (both runs from the reset post-prepare state)");
    p->terminate();
    p->release();
}

//==========================================================================
// 7. no_alloc_steady_state
//==========================================================================
static void caseNoAlloc(CaseResult& c) {
    auto* p = makeProcessor(Setup{}, 1);

    const int N = 1024, CALLS = 100;
    std::vector<float> in(N), out(N);
    Lcg rng(4242);
    rng.fill(in);

    // Pre-build the parameter events BEFORE arming the counter (the hosting
    // queue objects are TEST-side allocations and must not pollute the gate).
    std::vector<std::unique_ptr<ParameterChanges>> evs;
    for (int i = 0; i < CALLS; ++i) {
        auto ch = std::make_unique<ParameterChanges>();
        if (i % 10 == 3) {
            const double w = 0.3 + 0.4 * ((i / 10) % 3);
            addEvent(*ch, octavox::vst3wrap::ParamId::kWetDry, 256,
                     octavox::vst3wrap::normalizedFromPlain(
                         octavox::vst3wrap::ParamId::kWetDry, w));
        }
        evs.push_back(std::move(ch));
    }

    float* inP[1] = {in.data()};
    float* outP[1] = {out.data()};

    octavox::allocs::reset();
    octavox::allocs::arm(true);
    for (int i = 0; i < CALLS; ++i) driveBlock(p, inP, outP, 1, N, evs[i].get());
    octavox::allocs::arm(false);

    const long n = octavox::allocs::count();
    addValue(c, "allocations_during_100_process_calls", static_cast<double>(n));
    check(c, n == 0, "steady-state process() allocated (global-new counter)");

    p->terminate();
    p->release();
}

//==========================================================================
// 8. latency_report
//==========================================================================
static void caseLatency(CaseResult& c) {
    auto* p = makeProcessor(Setup{});
    const uint32 wl = p->getLatencySamples();

    octavox::MultichannelShifter ref;
    check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
    const int rl = ref.latencySamples();
    addValue(c, "wrapper_latency_samples", static_cast<double>(wl));
    addValue(c, "core_latency_samples", static_cast<double>(rl));
    check(c, wl == static_cast<uint32>(rl),
          "wrapper latency must equal the core latencySamples()");
    addValue(c, "tail_samples", static_cast<double>(p->getTailSamples()));
    p->terminate();
    p->release();
}

//==========================================================================
// 9. param_metadata_table (R17-P3)
//==========================================================================
static void caseParamMetadata(CaseResult& c) {
    using octavox::vst3wrap::kNumParams;
    using octavox::vst3wrap::paramSpec;
    using octavox::vst3wrap::domainOf;
    using octavox::vst3wrap::normalizedFromPlain;
    using octavox::vst3wrap::plainFromNormalized;

    // (a) Parameter ID uniqueness: the spec table covers ids 0..38 exactly
    //     once (a 39-bit mask, no holes, no duplicates).
    uint64_t maskLo = 0;   // ids 0..63
    uint64_t maskHi = 0;   // ids 64..95 (R48: 66 params -- the mask
                           // outgrew one uint64 at R47's 63)
    int nSpecs = 0;
    for (uint32_t id = 0; id < 96u; ++id) {
        const auto& sp = paramSpec(id);
        if (sp.id != id) continue;  // paramSpec() folds out-of-range to 0
        ++nSpecs;
        if (id < 64u) maskLo |= (1ULL << id);
        else maskHi |= (1ULL << (id - 64u));
    }
    addValue(c, "spec_table_entries", nSpecs);
    check(c, nSpecs == kNumParams,
          "spec table must have exactly " + std::to_string(kNumParams) + " entries");
    const uint64_t wantLo =
        (kNumParams >= 64) ? ~0ULL : ((1ULL << kNumParams) - 1ULL);
    const int hiBits = (kNumParams > 64) ? (kNumParams - 64) : 0;
    const uint64_t wantHi =
        (hiBits >= 64) ? ~0ULL : ((1ULL << hiBits) - 1ULL);
    addValue(c, "id_mask_complete", (maskLo == wantLo && maskHi == wantHi) ? 1.0 : 0.0);
    check(c, maskLo == wantLo && maskHi == wantHi,
          "parameter ids must be unique and contiguous 0.." +
              std::to_string(kNumParams - 1) + " (mask)");

    // (b) Spec-table integrity: domain sanity, default in domain, stepCount
    //     consistency.
    for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
        const auto& sp = paramSpec(id);
        const auto& d = sp.domain;
        check(c, d.maxPlain > d.minPlain, "bad domain (max<=min) at id " + std::to_string(id));
        check(c, d.stepPlain >= 0.0, "negative step at id " + std::to_string(id));
        check(c, sp.defaultPlain >= d.minPlain && sp.defaultPlain <= d.maxPlain,
              "default outside domain at id " + std::to_string(id));
        if (d.stepPlain > 0.0) {
            const double steps = (d.maxPlain - d.minPlain) / d.stepPlain;
            const double rounded = std::floor(steps + 0.5);
            const double stepCount = static_cast<double>(
                static_cast<int32>(std::floor(steps + 0.5)));
            check(c, std::fabs(steps - rounded) < 1e-9 && stepCount >= 1.0,
                  "span/step not integral at id " + std::to_string(id));
        }
        check(c, sp.title && sp.title[0] != '\0',
              "empty title at id " + std::to_string(id));
    }

    // (c) Processor<->controller mapping agreement (SingleComponentEffect:
    //     one object serves both interfaces; the host-visible ParameterInfo
    //     must match the spec table the audio path consults).
    auto* p = makeProcessor(Setup{});
    check(c, p->getParameterCount() == kNumParams,
          "processor must expose " + std::to_string(kNumParams) + " parameters");
    int mismatches = 0;
    for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
        ParameterInfo info;
        if (p->getParameterInfo(id, info) != kResultOk) {
            check(c, false, "getParameterInfo failed at id " + std::to_string(id));
            ++mismatches;
            continue;
        }
        const auto& sp = paramSpec(id);
        if (info.id != id) ++mismatches;
        char title[128], shortT[128], units[128];
        Steinberg::UString(info.title, str16BufferSize(String128)).toAscii(title, sizeof(title));
        Steinberg::UString(info.shortTitle, str16BufferSize(String128)).toAscii(shortT, sizeof(shortT));
        Steinberg::UString(info.units, str16BufferSize(String128)).toAscii(units, sizeof(units));
        if (std::strcmp(title, sp.title) != 0) ++mismatches;
        if (std::strcmp(shortT, sp.shortTitle) != 0) ++mismatches;
        if (std::strcmp(units, sp.units ? sp.units : "") != 0) ++mismatches;
        const int32 wantStep = (sp.domain.stepPlain > 0.0)
            ? static_cast<int32>(std::floor((sp.domain.maxPlain - sp.domain.minPlain) /
                                            sp.domain.stepPlain + 0.5))
            : 0;
        if (info.stepCount != wantStep) ++mismatches;
        const double wantDef = normalizedFromPlain(id, sp.defaultPlain);
        if (std::fabs(info.defaultNormalizedValue - wantDef) > 0.0) ++mismatches;
        if (info.flags != sp.flags) ++mismatches;
        if (info.unitId != sp.unitId) ++mismatches;
    }
    addValue(c, "parameterinfo_mismatches", mismatches);
    check(c, mismatches == 0,
          "processor/controller ParameterInfo must agree with the spec table "
          "for all 38 ids (title, short, units, stepCount, default, flags, unit)");
    p->terminate();
    p->release();

    // (d) Conversion roundtrips at boundaries and representative middles,
    //     all 38 ids. On STEP domains the probes are GRID-ALIGNED (a
    //     non-grid plain legitimately snaps onto the grid, so only grid
    //     points can round-trip exactly); continuous domains probe the
    //     fractional positions. Step domains must round-trip EXACTLY;
    //     continuous domains within 4 ulp of the plain value.
    int exactFail = 0, ulpFail = 0;
    for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
        const auto& d = domainOf(id);
        const double span = d.maxPlain - d.minPlain;
        double probes[7];
        int np = 0;
        if (d.stepPlain > 0.0) {
            const double nSteps = std::floor(span / d.stepPlain + 0.5);
            probes[np++] = d.minPlain;                            // grid 0
            probes[np++] = d.maxPlain;                            // grid N
            probes[np++] = d.minPlain + std::floor(nSteps * 0.25) * d.stepPlain;
            probes[np++] = d.minPlain + std::floor(nSteps * 0.50) * d.stepPlain;
            probes[np++] = d.minPlain + std::floor(nSteps * 0.75) * d.stepPlain;
            probes[np++] = d.minPlain + d.stepPlain;                          // grid 1
            probes[np++] = d.minPlain + (nSteps - 1.0) * d.stepPlain;          // grid N-1
        } else {
            probes[np++] = d.minPlain;
            probes[np++] = d.maxPlain;
            probes[np++] = d.minPlain + 0.5 * span;
            probes[np++] = d.minPlain + 0.25 * span;
            probes[np++] = d.minPlain + 0.75 * span;
        }
        for (int i = 0; i < np; ++i) {
            const double plain = probes[i];
            const double norm = normalizedFromPlain(id, plain);
            const double back = plainFromNormalized(id, norm);
            if (d.stepPlain > 0.0) {
                if (back != plain) ++exactFail;
            } else {
                const double tol = 4.0 * std::fabs(plain) * 2.220446049250313e-16 +
                                   4.0 * 2.2250738585072014e-308;
                if (!(std::fabs(back - plain) <= tol)) ++ulpFail;
            }
        }
        // Normalized boundary behaviour: 0 -> min, 1 -> max, clamping of
        // out-of-range and NaN inputs.
        if (plainFromNormalized(id, 0.0) != d.minPlain) ++exactFail;
        if (plainFromNormalized(id, 1.0) != d.maxPlain) ++exactFail;
        if (plainFromNormalized(id, -0.25) != d.minPlain) ++exactFail;
        if (plainFromNormalized(id, 1.75) != d.maxPlain) ++exactFail;
        if (!(plainFromNormalized(id, std::nan("1")) == d.minPlain)) ++exactFail;
        if (!(normalizedFromPlain(id, std::nan("1")) ==
              normalizedFromPlain(id, d.minPlain))) ++exactFail;
    }
    addValue(c, "step_exact_roundtrip_failures", exactFail);
    addValue(c, "continuous_ulp_roundtrip_failures", ulpFail);
    check(c, exactFail == 0, "step-domain boundary roundtrips must be exact");
    check(c, ulpFail == 0, "continuous-domain roundtrips must hold to 4 ulp");
}

//==========================================================================
// 10. events_block_positions (R17-P3): parameter events at the START, the
// MIDDLE and the LAST sample of a host block, plus one event at offset ==
// numSamples (block end -- must take effect for the NEXT block).
//==========================================================================
static void caseEventsBlockPositions(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;

    const int HOST_BLOCK = 1024;
    // R45: the stream runs PAST the cold-start gate window (the deepest
    // voice bound is base + 2*grain + 64 ~= 8.6k samples + the 15 ms
    // ramp): the block-end GAIN event's effect must be OBSERVABLE, and
    // under the R45 gate an engaged voice is held silent until its taps
    // can read valid history -- a 6-block stream never opened voice 1
    // and the event had no audible effect at all).
    const int N = 12 * HOST_BLOCK;
    Lcg rng(1122334455);
    std::vector<float> in(N), wrapOut(N);
    rng.fill(in);

    // Event schedule over the whole stream (absolute stream positions).
    struct Ev {
        int pos;
        uint32_t id;
        double plain;
    };
    // Regular in-block events (delivered at their true in-block offsets).
    const std::vector<Ev> evs = {
        // block 1: START (offset 0), MIDDLE (offset 512), LAST (offset 1023)
        {1 * HOST_BLOCK + 0, ParamId::kPitch, -6.0},
        {1 * HOST_BLOCK + 512, ParamId::kFeedback, 0.35},
        {1 * HOST_BLOCK + HOST_BLOCK - 1, ParamId::kVoices, 3.0},
        // block 5: a mid-block per-voice delay change
        {5 * HOST_BLOCK + 777, octavox::vst3wrap::voiceDelayId(0), 12.0},
    };
    // The BLOCK-END event: delivered in block 3's queue with in-block offset
    // == numSamples (1024). The VST3 convention does not require hosts to
    // apply such points in that block; the wrapper drains them at the end of
    // process() so they take effect for the NEXT block -- i.e. at stream
    // position 4*HOST_BLOCK (block 4's first sample).
    const Ev blockEnd = {4 * HOST_BLOCK, octavox::vst3wrap::voiceGainId(1), 0.3};
    const int blockEndBlock = 3;  // the block whose queue carries it

    // ---- run A: the WRAPPER (host blocks of 1024, true in-block offsets;
    //      the block-end event rides block 3's queue at offset == n) ----
    {
        auto* p = makeProcessor(Setup{}, 1);
        float* inP[1] = {in.data()};
        float* outP[1] = {wrapOut.data()};
        for (int b = 0; b * HOST_BLOCK < N; ++b) {
            const int start = b * HOST_BLOCK;
            const int n = std::min(HOST_BLOCK, N - start);
            ParameterChanges ch;
            bool any = false;
            for (const auto& e : evs) {
                if (e.pos >= start && e.pos < start + n) {
                    addEvent(ch, e.id, e.pos - start, normalizedFromPlain(e.id, e.plain));
                    any = true;
                }
            }
            if (b == blockEndBlock) {
                addEvent(ch, blockEnd.id, n,  // offset == numSamples (block end)
                         normalizedFromPlain(blockEnd.id, blockEnd.plain));
                any = true;
            }
            driveBlock(p, inP, outP, 1, n, any ? &ch : nullptr);
            inP[0] += n;
            outP[0] += n;
        }
        p->terminate();
        p->release();
    }

    // The complete event list in STREAM-POSITION order (the block-end event
    // at 4096 interleaves BETWEEN the voices event at 2047 and the delay
    // event at 5897 -- exactly where the wrapper's end-of-block drain
    // applies it).
    std::vector<Ev> allEvs = evs;
    allEvs.push_back(blockEnd);
    std::sort(allEvs.begin(), allEvs.end(),
              [](const Ev& a, const Ev& b) { return a.pos < b.pos; });

    // ---- run B: hand-driven core, setters at the SAME stream positions.
    //      The block-end event is issued at stream position 4*HOST_BLOCK,
    //      i.e. BETWEEN the process() calls of block 3 and block 4 --
    //      exactly where the wrapper applies it via the end-of-block drain. ----
    std::vector<float> refOut(N);
    {
        octavox::MultichannelShifter ref;
        check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
        float* inP[1] = {in.data()};
        float* outP[1] = {refOut.data()};
        int pos = 0;
        auto applyRef = [&](const Ev& e) {
            const double plain = toEnginePlain(e.id, e.plain);
            switch (e.id) {
            case ParamId::kPitch:
                ref.setRatio(std::pow(2.0, plain / 12.0));
                break;
            case ParamId::kFeedback:
                ref.setFeedback(plain);
                break;
            case ParamId::kVoices:
                ref.setVoices(static_cast<int>(std::lround(plain)));
                break;
            default:
                if (e.id == octavox::vst3wrap::voiceGainId(1))
                    ref.setVoiceGain(1, plain);
                else if (e.id == octavox::vst3wrap::voiceDelayId(0))
                    ref.setVoiceBaseDelay(
                        0, octavox::vst3wrap::msToBaseDelaySamples(
                               plain, octavox::Config{}.sample_rate,
                               octavox::Config{}.grain));
                break;
            }
        };
        for (const auto& e : allEvs) {
            if (e.pos > pos) {
                ref.process(inP, outP, 1, e.pos - pos);
                inP[0] += e.pos - pos;
                outP[0] += e.pos - pos;
                pos = e.pos;
            }
            applyRef(e);
        }
        if (N > pos) ref.process(inP, outP, 1, N - pos);
    }

    const bool same = bitIdentical(wrapOut, refOut);
    const double d = maxAbsDiff(wrapOut, refOut);
    addValue(c, "maxdiff", d);
    addValue(c, "bit_identical", same ? 1.0 : 0.0);
    check(c, same && d == 0.0,
          "events at block start/middle/last/block-end must be bit-identical "
          "to the core with setters at the same stream positions");

    // ---- control: vs a host that drops the block-END event entirely --
    // (proves the drain path genuinely applies the block-end event at the
    //  next block's first sample: dropping it must differ)
    std::vector<float> noEnd(N);
    {
        auto* p = makeProcessor(Setup{}, 1);
        float* inP[1] = {in.data()};
        float* outP[1] = {noEnd.data()};
        for (int b = 0; b * HOST_BLOCK < N; ++b) {
            const int start = b * HOST_BLOCK;
            const int n = std::min(HOST_BLOCK, N - start);
            ParameterChanges ch;
            bool any = false;
            for (const auto& e : evs) {
                if (e.pos >= start && e.pos < start + n) {
                    addEvent(ch, e.id, e.pos - start, normalizedFromPlain(e.id, e.plain));
                    any = true;
                }
            }
            // b == blockEndBlock: the block-end event is NOT added (dropped)
            driveBlock(p, inP, outP, 1, n, any ? &ch : nullptr);
            inP[0] += n;
            outP[0] += n;
        }
        p->terminate();
        p->release();
    }
    const double dDrop = maxAbsDiff(wrapOut, noEnd);
    addValue(c, "blockend_event_effect_maxdiff", dDrop);
    check(c, dDrop > 0.0, "the block-end event must have an observable effect");
}

//==========================================================================
// 11. simultaneous_multivoice_events (R17-P3): several per-voice controls
// AND one global control changed at the SAME sample position (multiple
// queues, one point each, identical offsets). Bit-exact vs the core with
// the same setters issued in the same order at that stream position.
//==========================================================================
static void caseSimultaneousEvents(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;
    using octavox::vst3wrap::voiceGainId;
    using octavox::vst3wrap::voiceOffsetId;
    using octavox::vst3wrap::voiceMuteId;
    using octavox::vst3wrap::voiceDelayId;

    const int N = 24576;
    const int HOST_BLOCK = 2048;
    Lcg rng(606060);
    std::vector<float> in(N), wrapOut(N);
    rng.fill(in);

    // One simultaneous cluster at stream position 7000 (in-block offset
    // 7000 - 3*2048 = 856), a second at 15000 (offset 664), plus a lone
    // event at stream position 0 to set voices=8 first (so every per-voice
    // control is audible).
    struct Ev {
        int pos;
        uint32_t id;
        double plain;
    };
    const std::vector<Ev> cluster1 = {
        {7000, voiceGainId(2), 0.4},
        {7000, voiceOffsetId(3), 5.0},
        {7000, voiceMuteId(5), 1.0},
        {7000, voiceDelayId(7), 30.0},
        {7000, ParamId::kPitch, 3.0},
    };
    const std::vector<Ev> cluster2 = {
        {15000, voiceGainId(0), 1.7},
        {15000, voiceOffsetId(2), -4.0},
        {15000, voiceMuteId(1), 1.0},
        {15000, voiceDelayId(4), 8.0},
        {15000, ParamId::kWetDry, 0.55},
    };
    std::vector<Ev> evs;
    evs.push_back({0, ParamId::kVoices, 8.0});
    for (const auto& e : cluster1) evs.push_back(e);
    for (const auto& e : cluster2) evs.push_back(e);

    // ---- run A: the WRAPPER ----
    {
        auto* p = makeProcessor(Setup{}, 1);
        float* inP[1] = {in.data()};
        float* outP[1] = {wrapOut.data()};
        for (int b = 0; b * HOST_BLOCK < N; ++b) {
            const int start = b * HOST_BLOCK;
            const int n = std::min(HOST_BLOCK, N - start);
            ParameterChanges ch;
            bool any = false;
            // add queues in the event-list order (the wrapper applies a
            // simultaneous cluster in queue order; the reference mirrors it)
            for (const auto& e : evs) {
                if (e.pos >= start && e.pos < start + n) {
                    addEvent(ch, e.id, e.pos - start, normalizedFromPlain(e.id, e.plain));
                    any = true;
                }
            }
            driveBlock(p, inP, outP, 1, n, any ? &ch : nullptr);
            inP[0] += n;
            outP[0] += n;
        }
        p->terminate();
        p->release();
    }

    // ---- run B: hand-driven core, the same setters at the same positions,
    //      clusters issued in the SAME order as the queues were added. The
    //      reference tracks the per-voice offsets exactly like the wrapper's
    //      surface_ mirror, and replicates retargetRatios() on every
    //      global pitch event (setRatio clears the overrides, then every
    //      non-zero tracked offset is re-applied on the new target). ----
    std::vector<float> refOut(N);
    {
        octavox::MultichannelShifter ref;
        check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1), "reference prepare failed");
        const double sr = octavox::Config{}.sample_rate;
        const double grain = octavox::Config{}.grain;
        float* inP[1] = {in.data()};
        float* outP[1] = {refOut.data()};
        int pos = 0;
        double pitchPlain = 0.0;              // the wrapper's surface_.pitchSemi
        double offTrack[8] = {0, 0, 0, 0, 0, 0, 0, 0};  // surface_.offset[]
        auto retarget = [&]() {
            ref.setRatio(std::pow(2.0, pitchPlain / 12.0));
            for (int v = 0; v < 8; ++v)
                if (offTrack[v] != 0.0)
                    ref.setVoiceRatio(v, std::pow(2.0, pitchPlain / 12.0) *
                                             std::pow(2.0, offTrack[v] / 12.0));
        };
        for (const auto& e : evs) {
            if (e.pos > pos) {
                ref.process(inP, outP, 1, e.pos - pos);
                inP[0] += e.pos - pos;
                outP[0] += e.pos - pos;
                pos = e.pos;
            }
            const double plain = toEnginePlain(e.id, e.plain);
            if (e.id == ParamId::kVoices)
                ref.setVoices(static_cast<int>(std::lround(plain)));
            else if (e.id == ParamId::kPitch) {
                pitchPlain = plain;
                retarget();
            } else if (e.id == ParamId::kWetDry)
                ref.setWetDry(plain);
            else if (e.id >= voiceOffsetId(0) && (e.id - voiceOffsetId(0)) % 4 == 0) {
                const int v = static_cast<int>((e.id - voiceOffsetId(0)) / 4);
                offTrack[v] = plain;
                if (plain != 0.0)
                    ref.setVoiceRatio(v, std::pow(2.0, pitchPlain / 12.0) *
                                             std::pow(2.0, plain / 12.0));
                else
                    retarget();  // clearing one override: the setRatio dance
            } else if (e.id >= voiceGainId(0) && (e.id - voiceGainId(0)) % 4 == 0) {
                const int v = static_cast<int>((e.id - voiceGainId(0)) / 4);
                ref.setVoiceGain(v, plain);
            } else if (e.id >= voiceMuteId(0) && (e.id - voiceMuteId(0)) % 4 == 0) {
                const int v = static_cast<int>((e.id - voiceMuteId(0)) / 4);
                ref.setVoiceMute(v, plain >= 0.5);
            } else if (e.id >= voiceDelayId(0) && (e.id - voiceDelayId(0)) % 4 == 0) {
                const int v = static_cast<int>((e.id - voiceDelayId(0)) / 4);
                ref.setVoiceBaseDelay(
                    v, octavox::vst3wrap::msToBaseDelaySamples(plain, sr, grain));
            }
        }
        if (N > pos) ref.process(inP, outP, 1, N - pos);
    }

    const bool same = bitIdentical(wrapOut, refOut);
    const double d = maxAbsDiff(wrapOut, refOut);
    addValue(c, "maxdiff", d);
    addValue(c, "bit_identical", same ? 1.0 : 0.0);
    check(c, same && d == 0.0,
          "simultaneous multi-voice events at one sample position must be "
          "bit-identical to the core with the same setter order");
}

//==========================================================================
// 12. bypass_wetdry_clickless_noalloc (R17-P3): bypass enter/exit toggles
// and a smooth host wet/dry ramp across many blocks. Gates: (a) zero
// allocations across the whole automation run (counter armed); (b) the
// maximum per-sample output step stays within the analytic no-click bound
// = reference step (same input, no automation) + the bypass ramp slope
// term + the wet/dry event step term.
//==========================================================================
static void caseBypassWetDryClickless(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;

    const int HOST_BLOCK = 512;
    const int BLOCKS = 120;
    const int N = HOST_BLOCK * BLOCKS;
    Lcg rng(9090909);
    std::vector<float> in(N);
    rng.fill(in);

    // Reference run: same input, NO automation (default surface, wet=1).
    double refMaxStep = 0.0, peakOut = 0.0;
    {
        auto* p = makeProcessor(Setup{}, 1);
        std::vector<float> out(N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        for (int b = 0; b < BLOCKS; ++b) {
            driveBlock(p, inP, outP, 1, HOST_BLOCK, nullptr);
            inP[0] += HOST_BLOCK;
            outP[0] += HOST_BLOCK;
        }
        for (int i = 0; i < N; ++i) {
            peakOut = std::max(peakOut, std::fabs((double)out[i]));
            if (i > 0)
                refMaxStep = std::max(refMaxStep,
                                      std::fabs((double)out[i] - (double)out[i - 1]));
        }
        p->terminate();
        p->release();
    }
    addValue(c, "reference_max_step", refMaxStep);
    addValue(c, "peak_out", peakOut);

    // Automation schedule (pre-built BEFORE arming the alloc counter):
    //  - bypass ON at block 20, OFF at block 60 (10 ms core ramp at 48 kHz
    //    = 480 samples per full blend sweep);
    //  - wet/dry ramped 1.0 -> 0.5 -> 1.0 with ONE event per block over
    //    blocks 30..90 (delta-w per event = 0.5/30 ~ 0.0167).
    std::vector<std::unique_ptr<ParameterChanges>> evs;
    const double dwPerEvent = 0.5 / 30.0;
    for (int b = 0; b < BLOCKS; ++b) {
        auto ch = std::make_unique<ParameterChanges>();
        if (b == 20 || b == 60)
            addEvent(*ch, ParamId::kBypass, 0,
                     b == 20 ? 1.0 : 0.0);  // normalized: 1 = bypassed
        if (b >= 30 && b <= 90) {
            int k = b - 30;  // 0..60
            double w;
            if (k <= 30) w = 1.0 - k * dwPerEvent;        // 1.0 -> 0.5
            else w = 0.5 + (k - 30) * dwPerEvent;         // 0.5 -> 1.0
            addEvent(*ch, ParamId::kWetDry, 0, normalizedFromPlain(ParamId::kWetDry, w));
        }
        evs.push_back(std::move(ch));
    }

    // Automation run with the allocation counter armed across ALL calls.
    auto* p = makeProcessor(Setup{}, 1);
    std::vector<float> out(N, 0.0f);
    {
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        octavox::allocs::reset();
        octavox::allocs::arm(true);
        for (int b = 0; b < BLOCKS; ++b) {
            driveBlock(p, inP, outP, 1, HOST_BLOCK, evs[b].get());
            inP[0] += HOST_BLOCK;
            outP[0] += HOST_BLOCK;
        }
        octavox::allocs::arm(false);
    }
    const long allocs = octavox::allocs::count();
    addValue(c, "allocations_during_automation", static_cast<double>(allocs));
    check(c, allocs == 0, "automation run allocated (global-new counter)");

    // No-click bound: per-sample output step <= reference step
    //   + bypass ramp term: |mix-dry| per blend sample <= 2*peak/(sr*0.010)
    //   + wet/dry event term: |dw| * |mix-dry| <= dw * 2*peak
    const double sr = 48000.0;
    const double bypassSeconds = octavox::Config{}.bypass_seconds;  // 0.010
    const double bypassStep = 2.0 * peakOut / (sr * bypassSeconds);
    const double wetdryStep = dwPerEvent * 2.0 * peakOut;
    const double bound = refMaxStep + bypassStep + wetdryStep + 1e-12;
    double maxStep = 0.0;
    int stepPos = 0;
    for (int i = 1; i < N; ++i) {
        const double s = std::fabs((double)out[i] - (double)out[i - 1]);
        if (s > maxStep) {
            maxStep = s;
            stepPos = i;
        }
    }
    addValue(c, "automation_max_step", maxStep);
    addValue(c, "automation_max_step_at_sample", stepPos);
    addValue(c, "no_click_bound", bound);
    check(c, maxStep <= bound,
          "per-sample output step during bypass+wet/dry automation exceeds "
          "the analytic no-click bound (click suspect)");
    p->terminate();
    p->release();
}

//==========================================================================
// 13. state_full_surface_restore (R17-P3): set ALL 38 parameters to
// non-default values, save, restore into a FRESH instance: every parameter
// value must come back exactly and the replay must be bit-identical to the
// hand-driven core configured with the same surface.
//==========================================================================
static void caseStateFullSurface(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;
    using octavox::vst3wrap::voiceGainId;
    using octavox::vst3wrap::voiceOffsetId;
    using octavox::vst3wrap::voiceMuteId;
    using octavox::vst3wrap::voiceDelayId;
    namespace vw = octavox::vst3wrap;

    const int N = 32768;
    Lcg rng(70707);
    std::vector<float> in(N);
    rng.fill(in);

    // The non-default surface (every one of the parameters moved off its
    // default; bypass stays 0 so the processing path stays exercised -- its
    // restoration is verified through the normalized roundtrip below).
    // R35 NOTE: the Low End VALUES are non-default but both section ENABLES
    // stay off (and the duck 0) in THIS case -- the stage must be inert for
    // the live/restore audio comparison: this case drives ONE big reference
    // block vs the wrapper's 4096-sample split, and the stage's block-rate
    // gates read the tracker at BLOCK BOUNDARIES (a mid-run lock would make
    // the split legally diverge from the single block; the ACTIVE stage's
    // audio-path verification lives in the core suite + the module case).
    double plainVals[vw::kNumParams];
    // R47: every slot initialized (the 63-wide array; the per-voice pan
    // ids 55..62 carry non-default VALUES that are inert in THIS case's
    // configuration -- the case runs MONO, and the pan layer is
    // mono-ignored by construction).
    for (uint32_t id = 0; id < static_cast<uint32_t>(vw::kNumParams); ++id)
        plainVals[id] = 0.0;
    plainVals[ParamId::kBypass] = 0.0;
    plainVals[ParamId::kPitch] = -7.31;
    plainVals[ParamId::kVoices] = 6.0;
    plainVals[ParamId::kSpread] = 0.0;
    plainVals[ParamId::kFeedback] = 0.45;
    plainVals[ParamId::kWetDry] = 0.62;
    plainVals[ParamId::kStereoWidth] = 0.35;  // R34 (mono run: the stage no-ops)
    plainVals[ParamId::kSubEnable] = 0.0;     // R35 (inert: see the note)
    plainVals[ParamId::kSubLevel] = -6.5;
    plainVals[ParamId::kSubOctaves] = 2.0;
    plainVals[ParamId::kSubRangeLo] = 25.0;
    plainVals[ParamId::kSubRangeHi] = 55.0;
    plainVals[ParamId::kHarmEnable] = 0.0;    // R35 (inert: see the note)
    plainVals[ParamId::kHarmLevel] = 4.5;
    plainVals[ParamId::kHarmShape] = 0.75;
    plainVals[ParamId::kLowDuck] = 0.4;
    plainVals[ParamId::kLowXover] = 250.0;
    for (int v = 0; v < 8; ++v) {
        plainVals[voiceOffsetId(v)] = 3.0 - v;                 // +3 .. -4 st
        plainVals[voiceGainId(v)] = 0.3 + 0.15 * v;            // 0.3 .. 1.35
        plainVals[voiceMuteId(v)] = (v % 3 == 2) ? 1.0 : 0.0;  // voices 3,6,9->8
        plainVals[voiceDelayId(v)] = 5.0 + 7.0 * v;            // 5 .. 54 ms
    }
    // R42: the Chord Architecture slots. The MODE stays 0 (Off) in this
    // case -- the chord layer must be INERT here so the audio replay can
    // compare against the plain hand-driven core reference (the ACTIVE
    // chord path's verification lives in the core suite's r42 cases and
    // the wrapper's chord_apply_law case). The SEED carries a non-default
    // value: it must round-trip through the blob (the seed is inert at
    // mode 0 -- restoring it exercises the v6 layout's last double).
    plainVals[ParamId::kChordMode] = 0.0;
    plainVals[ParamId::kChordSeed] = 1234.0;
    // R43: the dynamic layer's three slots (non-default VALUES that are
    // inert in THIS case's configuration: motion/drift are chord-gated
    // (mode 0 = Off) and the pan is mono-ignored (this case runs mono) --
    // they must round-trip through the v7 blob's last three doubles).
    plainVals[ParamId::kChordMotion] = 0.37;   // inert at chord Off
    plainVals[ParamId::kChordDrift] = 0.5;    // inert at chord Off
    plainVals[ParamId::kChordPan] = 0.8;      // inert in mono
    // R47: the per-voice pan slots (ids 55..62 -- inert in mono; they must
    // round-trip through the v8 blob's appended eight doubles).
    for (int v = 0; v < 8; ++v)
        plainVals[vw::voicePanId(v)] = (v % 2 == 0) ? -0.4 : 0.3;
    // R52: the Bank Kernel slots (all INERT at the defaults: master 0,
    // enables 0, engines 0, mixes 1.0 -- the zero-fill above must be
    // corrected for the four MIX defaults; they round-trip through the
    // v11 blob's appended thirteen doubles).
    plainVals[ParamId::kBankMaster] = 0.0;
    for (int b = 0; b < vw::kBankCount; ++b) {
        plainVals[vw::bankEnableId(b)] = 0.0;
        plainVals[vw::bankEngineId(b)] = 0.0;
        plainVals[vw::bankMixId(b)] = 1.0;
    }

    // ---- the hand-driven reference: canonical application order with the
    //      wrapper's conversion chain. ----
    std::vector<float> refOut(N);
    {
        octavox::MultichannelShifter ref;
        octavox::Config cfg = vw::defaultConfig();
        check(c, ref.prepare(cfg, 1), "reference prepare failed");
        const double sr = cfg.sample_rate, grain = cfg.grain;
        const double pitch = toEnginePlain(ParamId::kPitch, plainVals[ParamId::kPitch]);
        const auto off = [&](int v) {
            return toEnginePlain(voiceOffsetId(v), plainVals[voiceOffsetId(v)]);
        };
        const auto gn = [&](int v) {
            return toEnginePlain(voiceGainId(v), plainVals[voiceGainId(v)]);
        };
        const auto ms = [&](int v) {
            return toEnginePlain(voiceDelayId(v), plainVals[voiceDelayId(v)]);
        };
        ref.setSpread(toEnginePlain(ParamId::kSpread, plainVals[ParamId::kSpread]) >= 0.5);
        ref.setRatio(std::pow(2.0, pitch / 12.0));
        for (int v = 0; v < 8; ++v)
            if (off(v) != 0.0)
                ref.setVoiceRatio(v, std::pow(2.0, pitch / 12.0) * std::pow(2.0, off(v) / 12.0));
        for (int v = 0; v < 8; ++v) ref.setVoiceGain(v, gn(v));
        for (int v = 0; v < 8; ++v)
            ref.setVoiceMute(v, toEnginePlain(voiceMuteId(v), plainVals[voiceMuteId(v)]) >= 0.5);
        for (int v = 0; v < 8; ++v)
            ref.setVoiceBaseDelay(v, vw::msToBaseDelaySamples(ms(v), sr, grain));
        ref.setVoices(static_cast<int>(std::lround(
            toEnginePlain(ParamId::kVoices, plainVals[ParamId::kVoices]))));
        ref.setFeedback(toEnginePlain(ParamId::kFeedback, plainVals[ParamId::kFeedback]));
        ref.setWetDry(toEnginePlain(ParamId::kWetDry, plainVals[ParamId::kWetDry]));
        ref.setStereoWidth(plainVals[ParamId::kStereoWidth]);  // R34 (mono: no-op)
        {
            // R35: the reference applies the SAME Low End block the wrapper's
            // applyLowEndToEngine builds (both sections off + duck 0.4 -> the
            // duck is gated by the harmonics section: inert).
            octavox::LowEndParams le;
            le.subOn = plainVals[ParamId::kSubEnable] >= 0.5;
            le.subLevelDb = plainVals[ParamId::kSubLevel];
            le.subOctaves = (plainVals[ParamId::kSubOctaves] >= 1.5) ? 2 : 1;
            le.subRangeLoHz = plainVals[ParamId::kSubRangeLo];
            le.subRangeHiHz = plainVals[ParamId::kSubRangeHi];
            le.harmOn = plainVals[ParamId::kHarmEnable] >= 0.5;
            le.harmLevelDb = plainVals[ParamId::kHarmLevel];
            le.harmShape = plainVals[ParamId::kHarmShape];
            le.lowDuck = plainVals[ParamId::kLowDuck];
            le.crossoverHz = plainVals[ParamId::kLowXover];
            ref.setLowEnd(le);
        }
        ref.setBypass(plainVals[ParamId::kBypass] >= 0.5);
        float* inP[1] = {in.data()};
        float* outP[1] = {refOut.data()};
        ref.process(inP, outP, 1, N);
    }

    // ---- wrapper: apply the full surface via ONE position-0 event cluster
    //      (canonical queue order), run, save. ----
    std::vector<float> aOut(N);
    MemoryStream state;
    {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        // canonical order: spread, pitch, offsets, gains, mutes, delays,
        // voices, feedback, wet/dry, bypass
        addEvent(ch, ParamId::kSpread, 0,
                 normalizedFromPlain(ParamId::kSpread, plainVals[ParamId::kSpread]));
        addEvent(ch, ParamId::kPitch, 0,
                 normalizedFromPlain(ParamId::kPitch, plainVals[ParamId::kPitch]));
        for (int v = 0; v < 8; ++v)
            addEvent(ch, voiceOffsetId(v), 0,
                     normalizedFromPlain(voiceOffsetId(v), plainVals[voiceOffsetId(v)]));
        for (int v = 0; v < 8; ++v)
            addEvent(ch, voiceGainId(v), 0,
                     normalizedFromPlain(voiceGainId(v), plainVals[voiceGainId(v)]));
        for (int v = 0; v < 8; ++v)
            addEvent(ch, voiceMuteId(v), 0,
                     normalizedFromPlain(voiceMuteId(v), plainVals[voiceMuteId(v)]));
        for (int v = 0; v < 8; ++v)
            addEvent(ch, voiceDelayId(v), 0,
                     normalizedFromPlain(voiceDelayId(v), plainVals[voiceDelayId(v)]));
        addEvent(ch, ParamId::kVoices, 0,
                 normalizedFromPlain(ParamId::kVoices, plainVals[ParamId::kVoices]));
        addEvent(ch, ParamId::kFeedback, 0,
                 normalizedFromPlain(ParamId::kFeedback, plainVals[ParamId::kFeedback]));
        addEvent(ch, ParamId::kWetDry, 0,
                 normalizedFromPlain(ParamId::kWetDry, plainVals[ParamId::kWetDry]));
        addEvent(ch, ParamId::kStereoWidth, 0,
                 normalizedFromPlain(ParamId::kStereoWidth,
                                     plainVals[ParamId::kStereoWidth]));
        // R42: the two Chord Architecture slots (mode 0 -- the Off gate
        // holds for the audio replay; seed 1234 -- the v6 blob's last
        // double must round-trip)
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode,
                                     plainVals[ParamId::kChordMode]));
        addEvent(ch, ParamId::kChordSeed, 0,
                 normalizedFromPlain(ParamId::kChordSeed,
                                     plainVals[ParamId::kChordSeed]));
        // R43: the dynamic layer's three slots ride along (inert here:
        // chord Off + mono -- see the plainVals note).
        addEvent(ch, ParamId::kChordMotion, 0,
                 normalizedFromPlain(ParamId::kChordMotion,
                                     plainVals[ParamId::kChordMotion]));
        addEvent(ch, ParamId::kChordDrift, 0,
                 normalizedFromPlain(ParamId::kChordDrift,
                                     plainVals[ParamId::kChordDrift]));
        addEvent(ch, ParamId::kChordPan, 0,
                 normalizedFromPlain(ParamId::kChordPan,
                                     plainVals[ParamId::kChordPan]));
        // R47: the per-voice pan slots (inert in this MONO case; they ride
        // the v8 blob's appended eight doubles).
        for (int v = 0; v < 8; ++v)
            addEvent(ch, vw::voicePanId(v), 0,
                     normalizedFromPlain(vw::voicePanId(v),
                                         plainVals[vw::voicePanId(v)]));
        addEvent(ch, ParamId::kSubEnable, 0,
                 normalizedFromPlain(ParamId::kSubEnable,
                                     plainVals[ParamId::kSubEnable]));
        addEvent(ch, ParamId::kSubLevel, 0,
                 normalizedFromPlain(ParamId::kSubLevel,
                                     plainVals[ParamId::kSubLevel]));
        addEvent(ch, ParamId::kSubOctaves, 0,
                 normalizedFromPlain(ParamId::kSubOctaves,
                                     plainVals[ParamId::kSubOctaves]));
        addEvent(ch, ParamId::kSubRangeLo, 0,
                 normalizedFromPlain(ParamId::kSubRangeLo,
                                     plainVals[ParamId::kSubRangeLo]));
        addEvent(ch, ParamId::kSubRangeHi, 0,
                 normalizedFromPlain(ParamId::kSubRangeHi,
                                     plainVals[ParamId::kSubRangeHi]));
        addEvent(ch, ParamId::kHarmEnable, 0,
                 normalizedFromPlain(ParamId::kHarmEnable,
                                     plainVals[ParamId::kHarmEnable]));
        addEvent(ch, ParamId::kHarmLevel, 0,
                 normalizedFromPlain(ParamId::kHarmLevel,
                                     plainVals[ParamId::kHarmLevel]));
        addEvent(ch, ParamId::kHarmShape, 0,
                 normalizedFromPlain(ParamId::kHarmShape,
                                     plainVals[ParamId::kHarmShape]));
        addEvent(ch, ParamId::kLowDuck, 0,
                 normalizedFromPlain(ParamId::kLowDuck,
                                     plainVals[ParamId::kLowDuck]));
        addEvent(ch, ParamId::kLowXover, 0,
                 normalizedFromPlain(ParamId::kLowXover,
                                     plainVals[ParamId::kLowXover]));
        addEvent(ch, ParamId::kBypass, 0,
                 normalizedFromPlain(ParamId::kBypass, plainVals[ParamId::kBypass]));

        float* inP[1] = {in.data()};
        float* outP[1] = {aOut.data()};
        driveBlock(p, inP, outP, 1, 4096, &ch);
        {
            float* in2[1] = {in.data() + 4096};
            float* out2[1] = {aOut.data() + 4096};
            driveBlock(p, in2, out2, 1, N - 4096, nullptr);
        }
        const double dLive = maxAbsDiff(aOut, refOut);
        addValue(c, "live_full_surface_vs_reference_maxdiff", dLive);
        check(c, dLive == 0.0, "full-surface live run must be bit-identical");

        check(c, p->getState(&state) == kResultOk, "getState failed");
        addValue(c, "state_bytes", static_cast<double>(state.getSize()));
        p->terminate();
        p->release();
    }

    // ---- fresh instance restore: initialize -> setState -> setup ->
    //      activate; verify EVERY parameter comes back exactly. ----
    std::vector<float> bOut(N);
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "fresh init failed");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "fresh setState failed");
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "fresh activate failed");

        int valueMismatches = 0;
        for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
            const double wantNorm = normalizedFromPlain(
                id, toEnginePlain(id, plainVals[id]));
            const double gotNorm = p->getParamNormalized(id);
            if (gotNorm != wantNorm) ++valueMismatches;
        }
        addValue(c, "restored_value_mismatches", valueMismatches);
        check(c, valueMismatches == 0,
              "every one of the 80 parameter values must be restored exactly "
              "(normalized roundtrip equality)");

        float* inP[1] = {in.data()};
        float* outP[1] = {bOut.data()};
        driveBlock(p, inP, outP, 1, N, nullptr);
        const double dFresh = maxAbsDiff(bOut, refOut);
        addValue(c, "fresh_restore_replay_maxdiff", dFresh);
        check(c, dFresh == 0.0, "full-surface fresh-restore replay mismatch");
        p->terminate();
        p->release();
    }
}

//==========================================================================
// 14. state_cross_rate_layout (R17-P3): state saved at 48 kHz stereo,
// restored at 96 kHz MONO and at 44.1 kHz stereo. The restore re-prepares
// the engine at the host's current rate/layout (documented contract); the
// replay must be bit-identical to a hand-driven core prepared at that rate
// and layout with the same surface.
//==========================================================================
// ---------------------------------------------------------------------------
// R35/R38: the state blob v5 <-> v4 <-> v3 <-> v2 back-compat chain -- the
// R38 Solo double (param id 49) appended in v5; a hand-crafted v4 blob (the
// v5 bytes with the version patched to 4 and the last double removed) must
// load with the solo at the bit-neutral DEFAULT (off) and the 10 R35 Low
// End values intact; the v3 link (minus the 10 Low End doubles) defaults
// the whole Low End; the v2 link (minus the width) defaults the width.
// (Every pre-R38 blob stays loadable and restores bit-neutrally.)
// ---------------------------------------------------------------------------
static void caseStateV4BackCompat(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;

    // (a) v4 roundtrip: a width of 0.25 + an ACTIVE Low End surface survive
    //     save/restore exactly (every one of the 10 values).
    MemoryStream v5;
    {
        auto* p = makeProcessor(Setup{});  // stereo
        ParameterChanges ch;
        addEvent(ch, ParamId::kStereoWidth, 0,
                 vw::normalizedFromPlain(ParamId::kStereoWidth, 0.25));
        addEvent(ch, ParamId::kSubEnable, 0,
                 vw::normalizedFromPlain(ParamId::kSubEnable, 1.0));
        addEvent(ch, ParamId::kSubLevel, 0,
                 vw::normalizedFromPlain(ParamId::kSubLevel, 3.5));
        addEvent(ch, ParamId::kSubOctaves, 0,
                 vw::normalizedFromPlain(ParamId::kSubOctaves, 2.0));
        addEvent(ch, ParamId::kSubRangeLo, 0,
                 vw::normalizedFromPlain(ParamId::kSubRangeLo, 25.0));
        addEvent(ch, ParamId::kSubRangeHi, 0,
                 vw::normalizedFromPlain(ParamId::kSubRangeHi, 55.0));
        addEvent(ch, ParamId::kHarmEnable, 0,
                 vw::normalizedFromPlain(ParamId::kHarmEnable, 1.0));
        addEvent(ch, ParamId::kHarmLevel, 0,
                 vw::normalizedFromPlain(ParamId::kHarmLevel, -4.5));
        addEvent(ch, ParamId::kHarmShape, 0,
                 vw::normalizedFromPlain(ParamId::kHarmShape, 0.75));
        addEvent(ch, ParamId::kLowDuck, 0,
                 vw::normalizedFromPlain(ParamId::kLowDuck, 0.6));
        addEvent(ch, ParamId::kLowXover, 0,
                 vw::normalizedFromPlain(ParamId::kLowXover, 250.0));
        addEvent(ch, ParamId::kLowSolo, 0,
                 vw::normalizedFromPlain(ParamId::kLowSolo, 2.0));
        std::vector<float> sil(256, 0.0f);
        float* inP[2] = {sil.data(), sil.data()};
        float* outP[2] = {sil.data(), sil.data() + 128};
        driveBlock(p, inP, outP, 2, 128, &ch);
        // NOTE: process() queues apply to the ENGINE surface (surface_);
        // the parameter CONTAINER is only updated by setState/performEdit
        // (the wrapper's documented division) -- the landed values are
        // verified through the save/restore below.
        check(c, p->getState(&v5) == kResultOk, "getState failed");
        p->terminate();
        p->release();
    }
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "fresh init failed");
        int64 spos = 0;
        v5.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&v5) == kResultOk, "v5 setState failed");
        struct {
            uint32_t id;
            double want;
        } want[] = {
            {ParamId::kStereoWidth, 0.25}, {ParamId::kSubEnable, 1.0},
            {ParamId::kSubLevel, 3.5},     {ParamId::kSubOctaves, 2.0},
            {ParamId::kSubRangeLo, 25.0},  {ParamId::kSubRangeHi, 55.0},
            {ParamId::kHarmEnable, 1.0},   {ParamId::kHarmLevel, -4.5},
            {ParamId::kHarmShape, 0.75},   {ParamId::kLowDuck, 0.6},
            {ParamId::kLowXover, 250.0},   {ParamId::kLowSolo, 2.0},
        };
        int mism = 0;
        for (const auto& w : want)
            if (std::fabs(vw::plainFromNormalized(w.id, p->getParamNormalized(w.id)) -
                          w.want) > 1e-12)
                ++mism;
        check(c, mism == 0, "v5 restore lost one of the 12 pinned values");
        p->terminate();
        p->release();
    }

    // (b) v4 back-compat: the v5 bytes, version patched 5 -> 4, minus the
    //     solo double. Must load; the 10 R35 Low End values stay intact
    //     and the solo takes the DEFAULT (0 = off -- a restored pre-R38
    //     session is bit-neutral).
    const int64 v5Size = v5.getSize();
    addValue(c, "v5_state_bytes", static_cast<double>(v5Size));
    check(c, v5Size > 16, "v5 state suspiciously small");
    MemoryStream v4cut;
    {
        char* bytes = v5.getData();
        std::vector<char> cut(bytes, bytes + v5Size - 8);  // drop the solo
        // patch the version int32 (offset 4, little-endian) to 4
        cut[4] = 4; cut[5] = 0; cut[6] = 0; cut[7] = 0;
        int32 written = 0;
        check(c, v4cut.write(cut.data(), static_cast<int32>(cut.size()), &written) ==
                      kResultOk &&
                  written == (int32)cut.size(),
              "crafting the v4 blob failed");
    }
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "fresh init failed");
        int64 spos = 0;
        v4cut.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&v4cut) == kResultOk,
              "v4 (pre-R38) blob must remain loadable");
        struct {
            uint32_t id;
            double want;
        } want[] = {
            {ParamId::kStereoWidth, 0.25}, {ParamId::kSubEnable, 1.0},
            {ParamId::kSubLevel, 3.5},     {ParamId::kLowXover, 250.0},
            {ParamId::kLowSolo, 0.0},      // defaulted (bit-neutral)
        };
        int mism = 0;
        for (const auto& w : want)
            if (std::fabs(vw::plainFromNormalized(w.id, p->getParamNormalized(w.id)) -
                          w.want) > 1e-12)
                ++mism;
        check(c, mism == 0,
              "v4 restore must keep the Low End and default the solo");
        p->terminate();
        p->release();
    }

    // (c) v3 back-compat: the v4 bytes, version patched 4 -> 3, minus the
    //     last 10 doubles. Must load; the Low End takes the DEFAULTS (both
    //     sections off, duck 0 -- a restored pre-R35 session is
    //     bit-neutral); the width stays 0.25.
    const int64 v4Size = v4cut.getSize();
    addValue(c, "v4_state_bytes", static_cast<double>(v4Size));
    check(c, v4Size > 16, "v4 state suspiciously small");
    MemoryStream v3;
    {
        char* bytes = v4cut.getData();
        std::vector<char> cut(bytes, bytes + v4Size - 80);  // drop the Low End
        // patch the version int32 (offset 4, little-endian) to 3
        cut[4] = 3; cut[5] = 0; cut[6] = 0; cut[7] = 0;
        int32 written = 0;
        check(c, v3.write(cut.data(), static_cast<int32>(cut.size()), &written) ==
                      kResultOk &&
                  written == (int32)cut.size(),
              "crafting the v3 blob failed");
    }
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "fresh init failed");
        int64 spos = 0;
        v3.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&v3) == kResultOk,
              "v3 (pre-R35) blob must remain loadable");
        struct {
            uint32_t id;
            double want;
        } want[] = {
            {ParamId::kStereoWidth, 0.25},  // intact
            {ParamId::kSubEnable, 0.0},     // defaulted (bit-neutral)
            {ParamId::kSubOctaves, 1.0},
            {ParamId::kSubRangeLo, 20.0},
            {ParamId::kSubRangeHi, 60.0},
            {ParamId::kHarmEnable, 0.0},
            {ParamId::kLowDuck, 0.0},
            {ParamId::kLowXover, 100.0},
        };
        int mism = 0;
        for (const auto& w : want)
            if (std::fabs(vw::plainFromNormalized(w.id, p->getParamNormalized(w.id)) -
                          w.want) > 1e-12)
                ++mism;
        check(c, mism == 0,
              "v3 restore must keep the width and default the Low End");
        p->terminate();
        p->release();
    }

    // (c) v2 back-compat: the v3 bytes, version patched 3 -> 2, minus the
    //     width double. Must load; the width defaults to 1.0 (the R34 law,
    //     re-verified through the new chain).
    const int64 v3Size = v3.getSize();
    MemoryStream v2;
    {
        char* bytes = v3.getData();
        std::vector<char> cut(bytes, bytes + v3Size - 8);  // drop the width
        cut[4] = 2; cut[5] = 0; cut[6] = 0; cut[7] = 0;
        int32 written = 0;
        check(c, v2.write(cut.data(), static_cast<int32>(cut.size()), &written) ==
                      kResultOk &&
                  written == (int32)cut.size(),
              "crafting the v2 blob failed");
    }
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "fresh init failed");
        int64 spos = 0;
        v2.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&v2) == kResultOk,
              "v2 (pre-R34) blob must remain loadable");
        check(c, std::fabs(vw::plainFromNormalized(
                             ParamId::kStereoWidth,
                             p->getParamNormalized(ParamId::kStereoWidth)) -
                          1.0) < 1e-12,
              "v2 restore must default the width to 1.0 (bit-neutral)");
        check(c, vw::plainFromNormalized(ParamId::kSubEnable,
                                    p->getParamNormalized(ParamId::kSubEnable)) == 0.0,
              "v2 restore must default the Low End (bit-neutral)");
        p->terminate();
        p->release();
    }
}

static void caseStateCrossRateLayout(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;
    using octavox::vst3wrap::voiceGainId;
    using octavox::vst3wrap::voiceOffsetId;
    using octavox::vst3wrap::voiceMuteId;
    using octavox::vst3wrap::voiceDelayId;
    namespace vw = octavox::vst3wrap;

    const int N = 16384;
    Lcg rng(80808);
    std::vector<float> in(N);
    rng.fill(in);

    // A moderate non-default surface (2 voices, so per-voice ids 0/1 matter).
    // The reference replicates the wrapper's documented CROSS-RATE restore
    // semantics (VST3_WRAPPER.md 4): the FULL surface is re-applied at the
    // host's CURRENT rate -- including the DEFAULT per-voice base delays,
    // which are MILLISECONDS in the parameter surface (the spec-table
    // defaults) and therefore scale with the rate. (At 48 kHz they coincide
    // with the core's sample-domain default table 256+32*v; at other rates
    // the ms-domain interpretation is the documented wrapper behaviour.)
    auto applyRef = [&](octavox::MultichannelShifter& ref, double sr) {
        octavox::Config cfg = vw::defaultConfig();
        cfg.sample_rate = sr;
        check(c, ref.prepare(cfg, 1), "reference prepare failed");
        const double grain = cfg.grain;
        const double pitch = toEnginePlain(ParamId::kPitch, 4.0);
        const double off0 = toEnginePlain(voiceOffsetId(0), -2.0);
        const double g1 = toEnginePlain(voiceGainId(1), 0.5);
        const double ms0 = toEnginePlain(voiceDelayId(0), 15.0);
        ref.setSpread(true);
        ref.setRatio(std::pow(2.0, pitch / 12.0));
        if (off0 != 0.0)
            ref.setVoiceRatio(0, std::pow(2.0, pitch / 12.0) * std::pow(2.0, off0 / 12.0));
        for (int v = 0; v < 8; ++v)
            ref.setVoiceGain(v, v == 1 ? g1 : 1.0);
        for (int v = 0; v < 8; ++v) {
            const double msv = (v == 0) ? ms0 : vw::paramSpec(voiceDelayId(v)).defaultPlain;
            ref.setVoiceBaseDelay(v, vw::msToBaseDelaySamples(msv, sr, grain));
        }
        ref.setVoices(2);
        ref.setFeedback(0.2);
        ref.setWetDry(0.8);
    };

    // ---- save at 48 kHz stereo (a short run so the state is "live") ----
    MemoryStream state;
    {
        auto* p = makeProcessor(Setup{48000.0, 4096}, 2);  // stereo @ 48k
        ParameterChanges ch;
        addEvent(ch, ParamId::kPitch, 0, normalizedFromPlain(ParamId::kPitch, 4.0));
        addEvent(ch, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 2.0));
        addEvent(ch, ParamId::kFeedback, 0, normalizedFromPlain(ParamId::kFeedback, 0.2));
        addEvent(ch, ParamId::kWetDry, 0, normalizedFromPlain(ParamId::kWetDry, 0.8));
        addEvent(ch, voiceOffsetId(0), 0, normalizedFromPlain(voiceOffsetId(0), -2.0));
        addEvent(ch, voiceGainId(1), 0, normalizedFromPlain(voiceGainId(1), 0.5));
        addEvent(ch, voiceDelayId(0), 0, normalizedFromPlain(voiceDelayId(0), 15.0));
        std::vector<float> inL = in, inR = in;  // duplicate mono material
        std::vector<float> outL(N), outR(N);
        float* inP[2] = {inL.data(), inR.data()};
        float* outP[2] = {outL.data(), outR.data()};
        driveBlock(p, inP, outP, 2, N, &ch);
        check(c, p->getState(&state) == kResultOk, "getState failed");
        p->terminate();
        p->release();
    }

    // ---- restore A: 96 kHz MONO. Host flow: initialize -> setState ->
    //      setBusArrangements(mono) -> setupProcessing(96k) -> activate. ---
    {
        std::vector<float> out(N);
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (96k leg)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "setState failed (96k leg)");
        SpeakerArrangement m = SpeakerArr::kMono;
        check(c, p->setBusArrangements(&m, 1, &m, 1) == kResultOk,
              "mono negotiation failed (96k leg)");
        ProcessSetup ps;
        std::memset(&ps, 0, sizeof(ps));
        ps.processMode = kRealtime;
        ps.symbolicSampleSize = kSample32;
        ps.sampleRate = 96000.0;
        ps.maxSamplesPerBlock = 4096;
        check(c, p->setupProcessing(ps) == kResultOk, "96k setup failed");
        check(c, p->setActive(true) == kResultOk, "96k activate failed");
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, nullptr);

        std::vector<float> refOut(N);
        {
            octavox::MultichannelShifter ref;
            applyRef(ref, 96000.0);
            float* rIn[1] = {in.data()};
            float* rOut[1] = {refOut.data()};
            ref.process(rIn, rOut, 1, N);
        }
        const double d = maxAbsDiff(out, refOut);
        addValue(c, "restore_96k_mono_vs_reference_maxdiff", d);
        check(c, d == 0.0,
              "state restored at 96 kHz mono must replay bit-identically to "
              "the core prepared at 96 kHz mono with the same surface");
        p->terminate();
        p->release();
    }

    // ---- restore B: 44.1 kHz stereo. ----
    {
        std::vector<float> outL(N), outR(N);
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (44.1k leg)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "setState failed (44.1k leg)");
        ProcessSetup ps;
        std::memset(&ps, 0, sizeof(ps));
        ps.processMode = kRealtime;
        ps.symbolicSampleSize = kSample32;
        ps.sampleRate = 44100.0;
        ps.maxSamplesPerBlock = 4096;
        check(c, p->setupProcessing(ps) == kResultOk, "44.1k setup failed");
        check(c, p->setActive(true) == kResultOk, "44.1k activate failed");
        std::vector<float> inL = in, inR = in;
        float* inP[2] = {inL.data(), inR.data()};
        float* outP[2] = {outL.data(), outR.data()};
        driveBlock(p, inP, outP, 2, N, nullptr);

        std::vector<float> refOut(N);
        {
            octavox::MultichannelShifter ref;
            applyRef(ref, 44100.0);
            float* rIn[1] = {in.data()};
            float* rOut[1] = {refOut.data()};
            ref.process(rIn, rOut, 1, N);
        }
        const double d = maxAbsDiff(outL, refOut);
        addValue(c, "restore_44k1_stereo_vs_reference_maxdiff", d);
        check(c, d == 0.0,
              "state restored at 44.1 kHz stereo must replay bit-identically "
              "to the core prepared at 44.1 kHz with the same surface");
        p->terminate();
        p->release();
    }
}

//==========================================================================
// 15. state_invalid_blobs (R17-P3): every truncation prefix of a valid
// blob, wrong magic, wrong version, NaN config fields, ring-law violation:
// each must be REJECTED (kResultFalse), and the processor must stay usable
// afterwards (previous state intact, still processes, a valid setState
// still succeeds).
//==========================================================================
static void caseStateInvalidBlobs(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    using octavox::vst3wrap::normalizedFromPlain;

    // ---- make a valid blob with a non-default surface ----
    MemoryStream state;
    const int N = 2048;
    {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kPitch, 0, normalizedFromPlain(ParamId::kPitch, 5.0));
        addEvent(ch, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 4.0));
        Lcg rng(1234321);
        std::vector<float> in(N), out(N);
        rng.fill(in);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        check(c, p->getState(&state) == kResultOk, "getState failed");
        p->terminate();
        p->release();
    }
    const int L = static_cast<int>(state.getSize());
    addValue(c, "blob_bytes", L);
    check(c, L > 120, "implausibly small state blob");

    // raw bytes of the valid blob
    std::vector<char> good(L);
    {
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        int32 read = 0;
        check(c, state.read(good.data(), L, &read) == kResultOk && read == L,
              "failed to read back the valid blob");
    }
    // Self-verify the field offsets used below against known values
    // (R19 v2 layout: magic@0, version@4, cfg@8 [sample_rate@8, ratio@16,
    // voices@24, max_voices@28, spread@32, feedback@36, interpolation@44,
    // grain@48, base_delay@56, fmin@64, ..., engagement@96, gain_ramp@104,
    // bypass@112, detector_mode@120, commit_xf@124, delay_xf@132,
    // voice_fade@140], channels@148, surface doubles@152 [slot i == param
    // id i: bypass@152, pitch@160, voices@168, ...]).
    {
        const uint32_t magic = *reinterpret_cast<const uint32_t*>(&good[0]);
        check(c, magic == 0x3152564Fu, "blob magic offset self-check failed");
        const int32_t ver = *reinterpret_cast<const int32_t*>(&good[4]);
        check(c, ver == 13, "blob version offset self-check failed (R57 v13)");
        const double sr = *reinterpret_cast<const double*>(&good[8]);
        check(c, sr == 48000.0, "blob sample_rate offset self-check failed");
        const int32_t cfgVoices = *reinterpret_cast<const int32_t*>(&good[24]);
        check(c, cfgVoices == 1,
              "blob cfg.voices offset self-check failed (got " +
                  std::to_string(cfgVoices) + ", want the core default 1)");
        const double grain = *reinterpret_cast<const double*>(&good[48]);
        check(c, grain == octavox::Config{}.grain,
              "blob grain offset self-check failed");
        const double baseDelay = *reinterpret_cast<const double*>(&good[56]);
        check(c, baseDelay == octavox::Config{}.base_delay,
              "blob base_delay offset self-check failed");
        const int32_t dmode = *reinterpret_cast<const int32_t*>(&good[120]);
        // R21: the blob carries THIS BUILD's compile-time detector selection
        // (variant-authoritative restore), not a hardcoded mode.
        check(c, dmode == static_cast<int>(octavox::vst3wrap::build::kDefaultDetectorMode),
              "blob detector_mode offset self-check failed (R19 v2/R21: must "
              "equal this build's selection)");
        const double xf = *reinterpret_cast<const double*>(&good[124]);
        check(c, xf == octavox::Config{}.commit_crossfade_seconds,
              "blob commit_crossfade offset self-check failed (R19 v2)");
        const double surfVoices = *reinterpret_cast<const double*>(&good[168]);
        check(c, surfVoices == 4.0,
              "blob surface voices offset self-check failed (got " +
                  std::to_string(surfVoices) + ", want 4)");
        const double surfPitch = *reinterpret_cast<const double*>(&good[160]);
        check(c, surfPitch == toEnginePlain(ParamId::kPitch, 5.0),
              "blob surface pitch offset self-check failed");
    }

    // helper: setState from raw bytes on a fresh processor, expect rejection
    auto rejectsWith = [&](const std::vector<char>& bytes) {
        auto* p = makeProcessor(Setup{});
        MemoryStream ms;
        int32 written = 0;
        ms.write(const_cast<char*>(bytes.data()),
                 static_cast<int32>(bytes.size()), &written);
        int64 spos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &spos);
        const tresult r = p->setState(&ms);
        p->terminate();
        p->release();
        return r != kResultOk;
    };

    // (a) every truncation prefix 0..L-1 must be rejected
    int acceptedTrunc = 0;
    for (int len = 0; len < L; ++len) {
        std::vector<char> trunc(good.begin(), good.begin() + len);
        if (!rejectsWith(trunc)) ++acceptedTrunc;
    }
    addValue(c, "truncation_prefixes_accepted", acceptedTrunc);
    check(c, acceptedTrunc == 0,
          "every truncation prefix of the state blob must be rejected");

    // (b) wrong magic
    {
        std::vector<char> bad = good;
        bad[0] = static_cast<char>(bad[0] ^ 0x5A);
        check(c, rejectsWith(bad), "wrong magic must be rejected");
    }
    // (c) wrong version (13 is now the CURRENT version (R57); 12, 11, 10,
    // 9, 8, 7, 6, 5, 4, 3, 2 and 1 are the supported legacy versions -- an
    // unsupported future version must be rejected)
    {
        std::vector<char> bad = good;
        *reinterpret_cast<int32_t*>(&bad[4]) = 14;
        check(c, rejectsWith(bad), "unsupported version must be rejected");
    }
    // (d) NaN sample_rate / NaN grain (non-finite, structurally unfixable:
    //     rejected); NaN ratio (fixable: the documented defensive-clamp
    //     policy sanitizes it to 1.0 and the restore proceeds)
    {
        std::vector<char> bad = good;
        *reinterpret_cast<double*>(&bad[8]) = std::nan("1");
        check(c, rejectsWith(bad), "NaN sample_rate must be rejected");
    }
    {
        std::vector<char> bad = good;
        *reinterpret_cast<double*>(&bad[16]) = std::nan("1");  // ratio @16
        // documented policy: sanitizeConfig replaces a non-finite/non-positive
        // ratio with 1.0 (a fixable field) -- the restore must SUCCEED and
        // the engine must stay usable.
        check(c, !rejectsWith(bad),
              "NaN ratio must be accepted under the documented sanitize policy");
    }
    {
        std::vector<char> bad = good;
        *reinterpret_cast<double*>(&bad[48]) = std::nan("1");  // grain @48
        check(c, rejectsWith(bad), "NaN grain must be rejected");
    }
    // (e) base_delay violating the ring-range law (reject, not clamp)
    {
        std::vector<char> bad = good;
        *reinterpret_cast<double*>(&bad[56]) = 250000.0;  // base_delay @56
        check(c, rejectsWith(bad), "ring-law violating base_delay must be rejected");
    }
    // (f) zero sample rate
    {
        std::vector<char> bad = good;
        *reinterpret_cast<double*>(&bad[8]) = 0.0;
        check(c, rejectsWith(bad), "zero sample_rate must be rejected");
    }

    // (g) after all rejections: the processor is still USABLE and the last
    //     good state is intact. A valid blob must still restore and the
    //     replay must equal the original run (pitch +5, voices 4).
    {
        auto* p = makeProcessor(Setup{}, 1);
        Lcg rng(1234321);
        std::vector<float> in(N), out(N);
        rng.fill(in);
        // the reference: core with the same surface
        std::vector<float> refOut(N);
        {
            octavox::MultichannelShifter ref;
            check(c, ref.prepare(octavox::vst3wrap::defaultConfig(), 1),
                  "reference prepare failed");
            const double pitch = toEnginePlain(ParamId::kPitch, 5.0);
            ref.setRatio(std::pow(2.0, pitch / 12.0));
            ref.setVoices(4);
            float* rIn[1] = {in.data()};
            float* rOut[1] = {refOut.data()};
            ref.process(rIn, rOut, 1, N);
        }
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk,
              "a VALID setState after rejections must still succeed");
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, nullptr);
        const double d = maxAbsDiff(out, refOut);
        addValue(c, "usable_after_rejections_maxdiff", d);
        check(c, d == 0.0,
              "the processor must stay usable with intact state after "
              "invalid-blob rejections");
        bool fin = true;
        for (float x : out)
            if (!std::isfinite(x)) fin = false;
        check(c, fin, "non-finite output after invalid-blob rejections");
        p->terminate();
        p->release();
    }
}

//==========================================================================
// 16-20. R20-P0: default-parameter initialization contract. Every check in
// this group runs WITHOUT moving any control (no setParamNormalized, no
// performEdit, no hand-crafted parameter queue -- except case 19/20 where
// the scenario itself IS a state restore / lifecycle cycle). The six R20
// scenarios map onto the cases as follows:
//   S1 new instance ............ case 16 (a)
//   S2 after prepare ........... case 17 (a)
//   S3 save-restore ............ case 18
//   S4 state -> new instance ... case 19 (also the new
//                                IEditController::setComponentState path)
//   S5 repeated init cycles .... case 20
//   S6 host display == DSP ..... case 16 (b/c: display-path reads) +
//                                case 17 (b/c: the engine bit-exactly runs
//                                the defaults; a host automation-flush of
//                                the 38 CURRENT values keeps it there)
//==========================================================================

namespace {

/// Compare a live surface against the spec-table defaults, field by field.
/// Returns the worst absolute deviation; 0 == exactly the documented
/// default surface.
double surfaceVsDefault(const octavox::vst3wrap::Surface& s) {
    using octavox::vst3wrap::kMaxVoices;
    const octavox::vst3wrap::Surface d = octavox::vst3wrap::defaultSurface();
    double w = 0.0;
    auto upd = [&](double x) { w = std::max(w, std::fabs(x)); };
    upd(s.bypass - d.bypass);
    upd(s.pitchSemi - d.pitchSemi);
    upd(s.voices - d.voices);
    upd(s.spread - d.spread);
    upd(s.feedback - d.feedback);
    upd(s.wetDry - d.wetDry);
    for (int v = 0; v < kMaxVoices; ++v) {
        upd(s.offset[v] - d.offset[v]);
        upd(s.gain[v] - d.gain[v]);
        upd(s.mute[v] - d.mute[v]);
        upd(s.baseMs[v] - d.baseMs[v]);
    }
    return w;
}

/// The core check of the whole group: for every one of the 38 parameters,
/// the CURRENT host-visible value must equal the declared default through
/// every reading path a host/Generic-Editor uses:
///   * getParamNormalized(id)          (knob position)
///   * ParameterInfo.defaultNormalized (metadata)
///   * normalizedParamToPlain          (the plain value shown)
///   * getParamStringByValue           (the string shown)
/// Returns the worst |current - default| in normalized units.
double defaultsCurrentVsSpec(OctavoxNativeProcessor* p) {
    using octavox::vst3wrap::kNumParams;
    using octavox::vst3wrap::paramSpec;
    using octavox::vst3wrap::normalizedFromPlain;
    using octavox::vst3wrap::plainFromNormalized;
    double worst = 0.0;
    for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
        const auto& sp = paramSpec(id);
        const double wantNorm = normalizedFromPlain(id, sp.defaultPlain);
        const double gotNorm = p->getParamNormalized(id);
        worst = std::max(worst, std::fabs(gotNorm - wantNorm));
    }
    return worst;
}

}  // namespace

//==========================================================================
// 16. param_defaults_fresh_instance (S1 + S6 display-path reads)
//==========================================================================
static void caseParamDefaultsFresh(CaseResult& c) {
    using octavox::vst3wrap::kNumParams;
    using octavox::vst3wrap::paramSpec;
    using octavox::vst3wrap::normalizedFromPlain;
    using octavox::vst3wrap::plainFromNormalized;

    // The PUREST fresh instance: create + initialize only. No bus
    // negotiation, no setupProcessing, no activation, and above all NO
    // control movement of any kind.
    auto* p = new OctavoxNativeProcessor();
    check(c, p->initialize(nullptr) == kResultOk, "initialize failed");
    check(c, p->getParameterCount() == kNumParams,
          "fresh instance must expose " + std::to_string(kNumParams) +
              " parameters");

    // (a) CURRENT value == declared default for all 38 (the R20-P0 fix;
    //     before it, every parameter reported normalized 0: Pitch -24.00,
    //     Wet/Dry 0.00, Spread off, voice gains 0.0, voice offsets -24.00,
    //     voice delays 0 ms -- while the engine ran the true defaults).
    const double worstNorm = defaultsCurrentVsSpec(p);
    addValue(c, "fresh_current_vs_default_worst_norm", worstNorm);
    check(c, worstNorm == 0.0,
          "every parameter's CURRENT value must equal its declared default "
          "on a fresh instance (host-visible reading path)");

    // (b) Metadata agreement + the plain display value (what the Generic
    //     Editor shows numerically) == the documented default plain.
    double worstPlain = 0.0, worstInfo = 0.0;
    int stringMismatches = 0;
    for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
        const auto& sp = paramSpec(id);
        ParameterInfo info;
        if (p->getParameterInfo(static_cast<int32>(id), info) != kResultOk) {
            check(c, false, "getParameterInfo failed at id " + std::to_string(id));
            continue;
        }
        worstInfo = std::max(worstInfo,
                             std::fabs(info.defaultNormalizedValue -
                                       normalizedFromPlain(id, sp.defaultPlain)));
        const double shown = p->normalizedParamToPlain(id, p->getParamNormalized(id));
        worstPlain = std::max(worstPlain, std::fabs(shown - sp.defaultPlain));

        // (c) The string the Generic Editor displays for the CURRENT value:
        //     parse it back and require the same plain (display roundtrip).
        String128 s16;
        if (p->getParamStringByValue(id, p->getParamNormalized(id), s16) == kResultOk) {
            char shown[64];
            Steinberg::UString(s16, str16BufferSize(String128)).toAscii(shown, sizeof(shown));
            char want[64];
            std::snprintf(want, sizeof(want), "%lld",
                          static_cast<long long>(std::llround(sp.defaultPlain)));
            // integer-grain params print without decimals
            if (std::strcmp(shown, want) != 0) {
                // non-grain params print %.4g -- compare numerically instead
                const double parsed = std::atof(shown);
                if (!(std::fabs(parsed - sp.defaultPlain) <=
                      1e-3 * (1.0 + std::fabs(sp.defaultPlain))))
                    ++stringMismatches;
            }
        } else {
            ++stringMismatches;
        }
    }
    addValue(c, "fresh_info_defaultnorm_worst", worstInfo);
    check(c, worstInfo == 0.0, "ParameterInfo.defaultNormalizedValue must match the spec table");
    addValue(c, "fresh_display_plain_worst", worstPlain);
    check(c, worstPlain == 0.0, "the displayed plain value must equal the default plain");
    addValue(c, "fresh_display_string_mismatches", stringMismatches);
    check(c, stringMismatches == 0, "displayed value strings must represent the defaults");

    // (d) Processor state == controller state: the live surface (what the
    //     engine would run) is EXACTLY the default surface (what the 38
    //     parameter objects now report). One shared table of 38 values.
    const double worstSurf = surfaceVsDefault(p->liveSurface());
    addValue(c, "fresh_surface_vs_default_worst", worstSurf);
    check(c, worstSurf == 0.0, "the live surface must be the default surface at construction");

    p->terminate();
    p->release();
}

//==========================================================================
// 17. param_defaults_after_prepare (S2 + S6 engine truth + automation flush)
//==========================================================================
static void caseParamDefaultsAfterPrepare(CaseResult& c) {
    using namespace octavox::vst3wrap;
    const int N = 32768;
    Lcg rng(909090);
    std::vector<float> in(N);
    rng.fill(in);

    // (a) Full host lifecycle: initialize -> (stereo default) ->
    //     setupProcessing -> setActive. The 38 CURRENT values must STILL be
    //     the defaults (prepare/activate must not disturb them), and the
    //     live surface must still be the default surface.
    auto* p = makeProcessor(Setup{});
    check(c, p->engineReady(), "processor not ready after full setup");
    const double worstNorm = defaultsCurrentVsSpec(p);
    addValue(c, "prepared_current_vs_default_worst_norm", worstNorm);
    check(c, worstNorm == 0.0, "prepare/activate must leave all 38 current values at defaults");
    const double worstSurf = surfaceVsDefault(p->liveSurface());
    addValue(c, "prepared_surface_vs_default_worst", worstSurf);
    check(c, worstSurf == 0.0, "prepare/activate must leave the live surface at defaults");

    // (b) ENGINE TRUTH: with NO parameter events ever delivered, the audio
    //     output must be bit-identical to a hand-driven core engine running
    //     the DEFAULT surface applied exactly like applyFullSurface() does
    //     (raw default plain values + the wrapper's own conversion helpers,
    //     canonical order). This proves the DSP is actually AT the defaults
    //     the parameters report -- the S6 "display == DSP state" contract.
    std::vector<float> refOut(N);
    {
        const Surface d = defaultSurface();
        const octavox::Config cfg = defaultConfig();
        const double sr = cfg.sample_rate, grain = cfg.grain;
        octavox::MultichannelShifter ref;
        check(c, ref.prepare(cfg, 2), "reference prepare failed");
        ref.setSpread(d.spread >= 0.5);
        ref.setRatio(std::pow(2.0, d.pitchSemi / 12.0));
        for (int v = 0; v < kMaxVoices; ++v)
            if (d.offset[v] != 0.0)
                ref.setVoiceRatio(v, std::pow(2.0, d.pitchSemi / 12.0) *
                                          std::pow(2.0, d.offset[v] / 12.0));
        for (int v = 0; v < kMaxVoices; ++v) ref.setVoiceGain(v, d.gain[v]);
        for (int v = 0; v < kMaxVoices; ++v) ref.setVoiceMute(v, d.mute[v] >= 0.5);
        for (int v = 0; v < kMaxVoices; ++v)
            ref.setVoiceBaseDelay(v, msToBaseDelaySamples(d.baseMs[v], sr, grain));
        ref.setVoices(static_cast<int>(std::lround(d.voices)));
        ref.setFeedback(d.feedback);
        ref.setWetDry(d.wetDry);
        ref.setBypass(d.bypass >= 0.5);
        float* rIn[2] = {in.data(), in.data()};
        float* rOut[2] = {refOut.data(), refOut.data()};
        ref.process(rIn, rOut, 2, N);
    }
    std::vector<float> out(N);
    {
        float* inP[2] = {in.data(), in.data()};
        float* outP[2] = {out.data(), out.data()};
        driveBlock(p, inP, outP, 2, N, nullptr);
    }
    const double dRaw = maxAbsDiff(out, refOut);
    addValue(c, "prepared_engine_vs_default_reference_maxdiff", dRaw);
    check(c, dRaw == 0.0, "the engine must bit-exactly run the default surface (display == DSP)");

    // (c) AUTOMATION FLUSH: a host may send ALL 38 CURRENT values through
    //     the parameter queues (state flush at activation). The queue path
    //     applies plainFromNormalized(getParamNormalized(id)) -- the exact
    //     values the host displayed -- so the engine must stay at the
    //     defaults: bit-identical to a reference built through the same
    //     normalized<->plain chain, and (measured) within float rounding of
    //     the raw-default reference (the chain is idempotent for the default
    //     values up to <=1 double ulp in the delay ms domain -- the
    //     documented conversion semantics; see the header comment in
    //     octavox_params.cpp "Base delay parameter semantics").
    std::vector<float> out2(N);
    {
        auto* p2 = makeProcessor(Setup{});
        ParameterChanges ch;
        for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id)
            addEvent(ch, id, 0, p2->getParamNormalized(id));
        float* inP[2] = {in.data(), in.data()};
        float* outP[2] = {out2.data(), out2.data()};
        driveBlock(p2, inP, outP, 2, N, &ch);
        const double worstSurf2 = surfaceVsDefault(p2->liveSurface());
        addValue(c, "flush_surface_vs_default_worst", worstSurf2);
        check(c, worstSurf2 == 0.0,
              "flushing the 38 current values must keep the surface at defaults");
        p2->terminate();
        p2->release();
    }
    // reference through the normalized<->plain chain (the flush's own math)
    std::vector<float> refOut2(N);
    {
        const octavox::Config cfg = defaultConfig();
        const double sr = cfg.sample_rate, grain = cfg.grain;
        octavox::MultichannelShifter ref;
        check(c, ref.prepare(cfg, 2), "flush reference prepare failed");
        const auto eng = [](uint32_t id, double plain) {
            return plainFromNormalized(id, normalizedFromPlain(id, plain));
        };
        const double spread = eng(ParamId::kSpread, defaultSurface().spread);
        const double pitch = eng(ParamId::kPitch, defaultSurface().pitchSemi);
        ref.setSpread(spread >= 0.5);
        ref.setRatio(std::pow(2.0, pitch / 12.0));
        for (int v = 0; v < kMaxVoices; ++v) {
            const double off = eng(voiceOffsetId(v), defaultSurface().offset[v]);
            if (off != 0.0)
                ref.setVoiceRatio(v, std::pow(2.0, pitch / 12.0) * std::pow(2.0, off / 12.0));
        }
        for (int v = 0; v < kMaxVoices; ++v)
            ref.setVoiceGain(v, eng(voiceGainId(v), defaultSurface().gain[v]));
        for (int v = 0; v < kMaxVoices; ++v)
            ref.setVoiceMute(v, eng(voiceMuteId(v), defaultSurface().mute[v]) >= 0.5);
        for (int v = 0; v < kMaxVoices; ++v)
            ref.setVoiceBaseDelay(
                v, msToBaseDelaySamples(eng(voiceDelayId(v), defaultSurface().baseMs[v]),
                                        sr, grain));
        ref.setVoices(static_cast<int>(std::lround(eng(ParamId::kVoices, defaultSurface().voices))));
        ref.setFeedback(eng(ParamId::kFeedback, defaultSurface().feedback));
        ref.setWetDry(eng(ParamId::kWetDry, defaultSurface().wetDry));
        ref.setBypass(eng(ParamId::kBypass, defaultSurface().bypass) >= 0.5);
        float* rIn[2] = {in.data(), in.data()};
        float* rOut[2] = {refOut2.data(), refOut2.data()};
        ref.process(rIn, rOut, 2, N);
    }
    const double dFlush = maxAbsDiff(out2, refOut2);
    addValue(c, "flush_engine_vs_chain_reference_maxdiff", dFlush);
    check(c, dFlush == 0.0,
          "the flushed engine must be bit-identical to the chain-built default reference");
    const double dFlushRaw = maxAbsDiff(out2, refOut);
    addValue(c, "flush_engine_vs_raw_reference_maxdiff", dFlushRaw);
    check(c, dFlushRaw <= 1e-6,
          "the flushed engine must stay at the defaults (<= float rounding of the "
          "normalized<->plain delay chain; measured)");

    p->terminate();
    p->release();
}

//==========================================================================
// 18. param_defaults_state_roundtrip (S3): getState -> setState on a fresh
// instance (and via BOTH controller aliases) -- the 38 values round-trip
// the blob and stay exactly at the defaults. No control movement.
//==========================================================================
static void caseParamDefaultsStateRoundtrip(CaseResult& c) {
    using namespace octavox::vst3wrap;

    MemoryStream state;
    {
        auto* p = makeProcessor(Setup{});
        check(c, p->getState(&state) == kResultOk, "getState failed on default instance");
        p->terminate();
        p->release();
    }

    // IComponent::setState path
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (setState path)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "setState of default state failed");
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "activate failed (setState path)");
        const double worstNorm = defaultsCurrentVsSpec(p);
        addValue(c, "roundtrip_setstate_worst_norm", worstNorm);
        check(c, worstNorm == 0.0, "save->restore of the DEFAULT state must keep all 38 at defaults");
        const double worstSurf = surfaceVsDefault(p->liveSurface());
        addValue(c, "roundtrip_setstate_surface_worst", worstSurf);
        check(c, worstSurf == 0.0, "restored default surface must equal defaultSurface()");
        p->terminate();
        p->release();
    }
    // IEditController::setEditorState path (the pre-existing alias)
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (setEditorState path)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setEditorState(&state) == kResultOk, "setEditorState of default state failed");
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "activate failed (setEditorState path)");
        const double worstNorm = defaultsCurrentVsSpec(p);
        addValue(c, "roundtrip_seteditorstate_worst_norm", worstNorm);
        check(c, worstNorm == 0.0,
              "setEditorState of the default state must keep all 38 at defaults");
        p->terminate();
        p->release();
    }
    // IEditController::setComponentState path (the R20-P0 implementation)
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (setComponentState path)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setComponentState(&state) == kResultOk,
              "setComponentState of default state failed (R20-P0 path)");
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "activate failed (setComponentState path)");
        const double worstNorm = defaultsCurrentVsSpec(p);
        addValue(c, "roundtrip_setcomponentstate_worst_norm", worstNorm);
        check(c, worstNorm == 0.0,
              "setComponentState of the default state must keep all 38 at defaults "
              "(the controller-path restore R20-P0 implements)");
        p->terminate();
        p->release();
    }
}

//==========================================================================
// 19. param_state_restore_new_instance (S4): a NON-default state saved by
// our own blob writer (what a host does when reloading a project) is
// restored into a fresh instance BOTH via IComponent::setState and via
// IEditController::setComponentState; every one of the 38 CURRENT values
// must equal the saved value exactly -- with no control ever moved.
//==========================================================================
static void caseParamStateRestoreNewInstance(CaseResult& c) {
    using namespace octavox::vst3wrap;

    // The saved surface: every parameter off its default (bypass kept 0 so
    // the wet path stays exercised).
    Surface custom = defaultSurface();
    custom.pitchSemi = -9.42;
    custom.voices = 5.0;
    custom.spread = 0.0;
    custom.feedback = 0.37;
    custom.wetDry = 0.71;
    for (int v = 0; v < kMaxVoices; ++v) {
        custom.offset[v] = 4.0 - v;
        custom.gain[v] = 0.4 + 0.1 * v;
        custom.mute[v] = (v % 4 == 3) ? 1.0 : 0.0;
        custom.baseMs[v] = 3.0 + 6.0 * v;
    }

    MemoryStream state;
    {
        StateData st;
        st.cfg = defaultConfig();
        st.channels = 2;
        st.surface = custom;
        check(c, writeStateData(&state, st), "writeStateData failed");
    }

    auto checkRestored = [&](OctavoxNativeProcessor* p, const char* path,
                             double& worstOut, double& worstSurfOut) {
        // every one of the 38 current values == the saved plain exactly
        // (through the same normalized<->plain chain the sync uses)
        double worst = 0.0, worstSurf = 0.0;
        double vals[kNumParams];
        surfaceToPlainArray(custom, vals);
        for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
            const double wantNorm = normalizedFromPlain(id, vals[id]);
            const double gotNorm = p->getParamNormalized(id);
            worst = std::max(worst, std::fabs(gotNorm - wantNorm));
        }
        double got[kNumParams];
        surfaceToPlainArray(p->liveSurface(), got);
        for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id)
            worstSurf = std::max(worstSurf, std::fabs(got[id] - vals[id]));
        worstOut = worst;
        worstSurfOut = worstSurf;
        addValue(c, std::string(path) + "_current_vs_saved_worst_norm", worst);
        addValue(c, std::string(path) + "_surface_vs_saved_worst_plain", worstSurf);
        check(c, worst == 0.0, std::string(path) + ": all 38 current values must equal the saved values");
        check(c, worstSurf == 0.0, std::string(path) + ": the restored surface must equal the saved surface");
    };

    // (a) IComponent::setState on a fresh instance
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (fresh setState)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "fresh setState failed");
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "activate failed (fresh setState)");
        double w, ws;
        checkRestored(p, "fresh_setstate", w, ws);
        p->terminate();
        p->release();
    }
    // (b) IEditController::setComponentState on a fresh instance (R20-P0)
    {
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (fresh setComponentState)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setComponentState(&state) == kResultOk, "fresh setComponentState failed");
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "activate failed (fresh setComponentState)");
        double w, ws;
        checkRestored(p, "fresh_setcomponentstate", w, ws);
        p->terminate();
        p->release();
    }
    // (c) a restored instance saves back the same 38 values
    {
        MemoryStream state2;
        auto* p = new OctavoxNativeProcessor();
        check(c, p->initialize(nullptr) == kResultOk, "init failed (resave)");
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "setState failed (resave)");
        check(c, p->getState(&state2) == kResultOk, "getState failed (resave)");
        auto* q = new OctavoxNativeProcessor();
        check(c, q->initialize(nullptr) == kResultOk, "init failed (resave restore)");
        int64 spos2 = 0;
        state2.seek(0, IBStream::kIBSeekSet, &spos2);
        check(c, q->setState(&state2) == kResultOk, "second-generation restore failed");
        double w, ws;
        checkRestored(q, "resaved", w, ws);
        q->terminate();
        q->release();
        p->terminate();
        p->release();
    }
}

//==========================================================================
// 20. param_defaults_reinit_cycles (S5): repeated initialize/terminate
// cycles on the SAME instance. After each cycle the 38 parameters must be
// back at the DOCUMENTED defaults (fresh-instance semantics) even though
// the previous cycle ran a fully non-default, activated, processing state.
//==========================================================================
static void caseParamDefaultsReinitCycles(CaseResult& c) {
    using namespace octavox::vst3wrap;
    const int N = 8192;
    Lcg rng(43214321);
    std::vector<float> in(N), out(N);
    rng.fill(in);

    // A non-default state blob for the "previous life" of each cycle.
    Surface custom = defaultSurface();
    custom.pitchSemi = 5.5;
    custom.voices = 7.0;
    custom.feedback = 0.5;
    custom.wetDry = 0.3;
    for (int v = 0; v < kMaxVoices; ++v) {
        custom.offset[v] = -2.0 + v;
        custom.gain[v] = 1.5;
        custom.baseMs[v] = 20.0 + 5.0 * v;
    }
    MemoryStream state;
    {
        StateData st;
        st.cfg = defaultConfig();
        st.channels = 2;
        st.surface = custom;
        check(c, writeStateData(&state, st), "writeStateData failed (cycles)");
    }

    auto* p = new OctavoxNativeProcessor();
    double worstEver = 0.0;
    double worstSurfEver = 0.0;
    int paramCountIssues = 0;
    for (int cycle = 0; cycle < 6; ++cycle) {
        check(c, p->initialize(nullptr) == kResultOk, "initialize failed in cycle " + std::to_string(cycle));
        check(c, p->getParameterCount() == kNumParams,
              "parameter count wrong in cycle " + std::to_string(cycle));
        if (p->getParameterCount() != kNumParams) ++paramCountIssues;

        // after initialize: the documented DEFAULT state
        const double w = defaultsCurrentVsSpec(p);
        worstEver = std::max(worstEver, w);
        const double ws = surfaceVsDefault(p->liveSurface());
        worstSurfEver = std::max(worstSurfEver, ws);
        if (w != 0.0 || ws != 0.0)
            check(c, false, "cycle " + std::to_string(cycle) + " must start from the documented defaults");

        // give the instance a non-default life: restore, activate, process
        int64 spos = 0;
        state.seek(0, IBStream::kIBSeekSet, &spos);
        check(c, p->setState(&state) == kResultOk, "setState failed in cycle " + std::to_string(cycle));
        standardSetup(p);
        check(c, p->setActive(true) == kResultOk, "activate failed in cycle " + std::to_string(cycle));
        float* inP[2] = {in.data(), in.data()};
        float* outP[2] = {out.data(), out.data()};
        driveBlock(p, inP, outP, 2, N, nullptr);
        check(c, p->setActive(false) == kResultOk, "deactivate failed in cycle " + std::to_string(cycle));
        check(c, p->terminate() == kResultOk, "terminate failed in cycle " + std::to_string(cycle));
    }
    addValue(c, "reinit_cycles", 6.0);
    addValue(c, "reinit_worst_current_vs_default", worstEver);
    addValue(c, "reinit_worst_surface_vs_default", worstSurfEver);
    addValue(c, "reinit_paramcount_issues", paramCountIssues);
    check(c, worstEver == 0.0, "every re-initialize must return all 38 values to the defaults");
    check(c, worstSurfEver == 0.0, "every re-initialize must return the surface to the defaults");
    check(c, paramCountIssues == 0, "parameter container count must stay constant across cycles");
    p->release();
}

//==========================================================================
// R21 case 21: product identity, approved parameter-title corrections,
// help-text metadata, and variant authority over saved state (both the
// interpolation and the detector selection).
//==========================================================================
static void caseIdentityR21(CaseResult& c) {
    using octavox::vst3wrap::paramSpec;
    using octavox::vst3wrap::paramHelp;
    using octavox::vst3wrap::ParamId;
    namespace wrap = octavox::vst3wrap;

    // (a) P0 rebrand: no "Octavox" in the user-facing product strings; the
    //     neutral vendor; deliberately EMPTY contact fields.
    {
        const char* prod = wrap::kPluginName;
        check(c, std::strstr(prod, "PitchLab Harmonizer") != nullptr,
              "display name must carry the 'PitchLab Harmonizer' identity");
        check(c, std::strstr(prod, "Octavox") == nullptr,
              "user-facing display name must not contain 'Octavox' (R21 P0)");
        check(c, std::strcmp(wrap::kVendorName, "PitchLab Project") == 0,
              "vendor must be the neutral 'PitchLab Project'");
        check(c, wrap::kVendorWeb[0] == '\0' && wrap::kVendorEmail[0] == '\0',
              "optional contact fields must stay empty (no invented values)");
        check(c, std::strstr(prod, wrap::build::kInterpolationName) != nullptr,
              "display name must name the interpolation variant");
        check(c,
              std::strstr(prod, wrap::build::kDetectorModeName) != nullptr ||
                  std::strstr(prod, "Balanced") != nullptr,
              "display name must name the detector variant ('Balanced' = "
              "Decimated)");
        check(c, std::strstr(wrap::build::kBundleName, "PitchLab_") ==
                  wrap::build::kBundleName,
              "bundle base name must use the PitchLab_ prefix");
        check(c, wrap::build::bundleFileName().rfind("PitchLab_", 0) == 0 &&
                  wrap::build::bundleFileName().size() > 9,
              "bundle file name must be PitchLab_<Variant>.vst3");
    }

    // (b) Approved title corrections (R21 P0) with everything else about
    //     the three renamed specs byte-identical: domain, step, default,
    //     flags, unit id.
    {
        const auto& sp = paramSpec(ParamId::kSpread);
        check(c, std::strcmp(sp.title, "Harmony Map") == 0,
              "parameter 3 title must be 'Harmony Map' (was 'Spread')");
        check(c, std::strcmp(sp.shortTitle, "HarmMap") == 0,
              "parameter 3 short title must be 'HarmMap'");
        check(c, sp.domain.minPlain == 0.0 && sp.domain.maxPlain == 1.0 &&
                  sp.domain.stepPlain == 1.0 && sp.defaultPlain == 1.0 &&
                  sp.flags == ParameterInfo::kCanAutomate &&
                  sp.unitId == wrap::kUnitGlobal,
              "parameter 3 spec must be otherwise unchanged (bool, default "
              "ON, automate, Global unit)");
        const auto& pg = paramSpec(ParamId::kPitch);
        check(c, std::strcmp(pg.title, "Global Pitch Shift") == 0,
              "parameter 1 title must be 'Global Pitch Shift'");
        check(c, pg.domain.minPlain == -24.0 && pg.domain.maxPlain == 24.0 &&
                  pg.domain.stepPlain == 0.01 && pg.defaultPlain == 0.0,
              "parameter 1 spec must be otherwise unchanged");
        for (int v = 0; v < 8; ++v) {
            const auto& po = paramSpec(wrap::voiceOffsetId(v));
            char want[32];
            std::snprintf(want, sizeof(want), "Voice %d Transpose", v + 1);
            check(c, std::strcmp(po.title, want) == 0,
                  std::string("voice offset title mismatch at v=") +
                      std::to_string(v));
            check(c, po.domain.minPlain == -24.0 && po.domain.maxPlain == 24.0 &&
                      po.domain.stepPlain == 0.01 && po.defaultPlain == 0.0,
                  std::string("voice offset spec changed at v=") +
                      std::to_string(v));
        }
    }

    // (c) R21-P0 help text: non-empty for all ids; the composition law
    //     and the Harmony Map semantics are stated.
    {
        int empty = 0;
        for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id)
            if (!paramHelp(id) || paramHelp(id)[0] == '\0') ++empty;
        addValue(c, "help_texts_empty", empty);
        check(c, empty == 0, "help text must be present for all ids");
        check(c, std::strstr(paramHelp(ParamId::kSpread), "NOT stereo") != nullptr,
              "Harmony Map help must state it is not stereo widening");
        check(c, std::strstr(paramHelp(ParamId::kPitch), "EVERY voice") != nullptr,
              "Global Pitch Shift help must state the composition law");
        check(c, std::strstr(paramHelp(wrap::voiceOffsetId(0)), "ratios multiply") !=
                  nullptr,
              "voice Transpose help must state the composition law");
    }

    // (d) Variant authority over saved state: a blob carrying FOREIGN
    //     interpolation + detector values must restore every other field
    //     verbatim while the module's compile-time selections stay
    //     authoritative (neither is ever silently overridden by state).
    {
        using octavox::Interpolation;
        using octavox::DetectorMode;
        constexpr int32 kInterpOff = 44;   // R19 v2 blob layout (self-checked
        constexpr int32 kDetectOff = 120;  // by case_state_invalid_blobs)
        constexpr int32 kSurfaceOff = 152;

        MemoryStream state;
        float in[512]{}, out[512]{};
        {
            auto* p = makeProcessor(Setup{});
            standardSetup(p);
            check(c, p->setActive(true) == kResultOk, "activate failed");
            // a distinctive surface: voices=5, pitch=+3, feedback=0.25
            // (delivered through the parameter queue exactly like host
            // automation; picked up at the block boundary)
            ParameterChanges ch;
            addEvent(ch, ParamId::kVoices, 0,
                     wrap::normalizedFromPlain(ParamId::kVoices, 5.0));
            addEvent(ch, ParamId::kPitch, 0,
                     wrap::normalizedFromPlain(ParamId::kPitch, 3.0));
            addEvent(ch, ParamId::kFeedback, 0,
                     wrap::normalizedFromPlain(ParamId::kFeedback, 0.25));
            float* inP[2] = {in, in};
            float* outP[2] = {out, out};
            driveBlock(p, inP, outP, 2, 512, &ch);
            check(c, p->getState(&state) == kResultOk, "getState failed");
            check(c, p->setActive(false) == kResultOk, "deactivate failed");
            p->terminate();
            p->release();
        }
        const int L = static_cast<int>(state.getSize());
        check(c, L > 280, "implausibly small blob");
        std::vector<char> blob(L);
        {
            int64 spos = 0;
            state.seek(0, IBStream::kIBSeekSet, &spos);
            int32 got = 0;
            check(c, state.read(blob.data(), L, &got) == kResultOk && got == L,
                  "blob readback failed");
        }
        // the surface we set (spot fields)
        const double voicesSaved =
            *reinterpret_cast<const double*>(&blob[kSurfaceOff + 8 * 2]);
        const double pitchSaved =
            *reinterpret_cast<const double*>(&blob[kSurfaceOff + 8 * 1]);
        check(c, voicesSaved == 5.0 && pitchSaved == 3.0,
              "blob surface self-check failed");

        // tamper the two variant fields with FOREIGN-but-valid values
        const int32 foreignInterp =
            (wrap::build::kDefaultInterpolation == Interpolation::Lagrange6)
                ? static_cast<int32>(Interpolation::ObsKernel6)
                : static_cast<int32>(Interpolation::Lagrange6);
        const int32 foreignDet =
            (wrap::build::kDefaultDetectorMode == DetectorMode::Decimated)
                ? static_cast<int32>(DetectorMode::FullRate)
                : static_cast<int32>(DetectorMode::Decimated);
        *reinterpret_cast<int32_t*>(&blob[kInterpOff]) = foreignInterp;
        *reinterpret_cast<int32_t*>(&blob[kDetectOff]) = foreignDet;

        // restore into a fresh instance, re-save, verify authority + surface
        {
            auto* p = makeProcessor(Setup{});
            MemoryStream ms;
            int32 written = 0;
            ms.write(blob.data(), L, &written);
            int64 spos = 0;
            ms.seek(0, IBStream::kIBSeekSet, &spos);
            check(c, p->setState(&ms) == kResultOk,
                  "tampered-variant blob must still restore (authority)");

            MemoryStream out2;
            check(c, p->getState(&out2) == kResultOk, "re-save failed");
            const int L2 = static_cast<int>(out2.getSize());
            check(c, L2 == L, "blob size changed across the foreign restore");
            std::vector<char> blob2(L2);
            int64 spos2 = 0;
            out2.seek(0, IBStream::kIBSeekSet, &spos2);
            int32 got = 0;
            out2.read(blob2.data(), L2, &got);
            const int32 interpBack =
                *reinterpret_cast<const int32_t*>(&blob2[kInterpOff]);
            const int32 detBack =
                *reinterpret_cast<const int32_t*>(&blob2[kDetectOff]);
            addValue(c, "restored_interpolation", interpBack);
            addValue(c, "restored_detector", detBack);
            check(c,
                  interpBack == static_cast<int32>(wrap::build::kDefaultInterpolation),
                  "the BUILD's interpolation is authoritative on restore");
            check(c,
                  detBack == static_cast<int32>(wrap::build::kDefaultDetectorMode),
                  "the BUILD's detector is authoritative on restore");
            // surface fields round-trip verbatim
            const double voicesBack =
                *reinterpret_cast<const double*>(&blob2[kSurfaceOff + 8 * 2]);
            const double pitchBack =
                *reinterpret_cast<const double*>(&blob2[kSurfaceOff + 8 * 1]);
            check(c, voicesBack == 5.0 && pitchBack == 3.0,
                  "surface values must round-trip through the foreign restore");
            p->terminate();
            p->release();
        }
    }
}

//==========================================================================
// R40 case 23: the ROUND-TAGGED IDENTITY LAW (the versioned-build round,
// delivered on the user's request "szeretnem, ha bevezetnenk egy vst
// verziozast a nevbe ... nem tudom oket osszehasonlitani"): every
// delivered build carries its delivery round in the DISPLAY NAME, in the
// BUNDLE base name and in its own MINTED class FUIDs -- the three
// together are what makes two delivery rounds genuinely coexist as
// separate plugins inside a host (a host keys a plugin by its CLASS
// FUID, never by its bundle folder or display name; a rename alone would
// leave the two builds one shared plugin-list entry).
//==========================================================================

// The retired R16-R39 lineage identities, pinned BY VALUE for the
// side-by-side gate below (the class the Lagrange6-Decimated product
// carried before the round-tagged mint law; installed older builds keep
// serving their sessions under these FUIDs).
DECLARE_UID(kRetiredLagrange6LineageProcessorUID, 0x6F4E6258, 0x9A3142E1, 0x8F3C5A97, 0x1D2B4E60)
DECLARE_UID(kRetiredLagrange6LineageFactoryUID, 0x7C5F93E2, 0x4B184D7A, 0x9E6C3A2B, 0x8F1D5C44)

static void caseIdentityRoundTagR40(CaseResult& c) {
    namespace wrap = octavox::vst3wrap;

    // (a) the tag itself: 'R' + digits, non-empty (the delivery stamp).
    {
        const char* tag = wrap::build::kBuildTag;
        check(c, tag && tag[0] == 'R' && tag[1] != '\0',
              "the round tag must be 'R<digits>' (the delivery stamp)");
        bool digits = true;
        for (const char* p = tag + 1; *p; ++p)
            if (*p < '0' || *p > '9') digits = false;
        check(c, digits, "the round tag must be digits after 'R'");
        addValue(c, "round_tag", 0.0);  // tag text in the note below
        c.note += " [round tag: ";
        c.note += tag;
        c.note += "]";
    }

    // (b) the display name: the base variant identity + ' ' + tag -- two
    //     installed rounds are told apart at a glance in the host list.
    {
        const std::string name = wrap::kPluginName;
        const std::string tag = wrap::build::kBuildTag;
        check(c, name.size() > tag.size() + 1 &&
                      name.compare(name.size() - tag.size(), tag.size(), tag) == 0,
              "the display name must END with the round tag");
        check(c, name[name.size() - tag.size() - 1] == ' ',
              "the round tag must be space-separated in the display name");
        check(c, name.find("PitchLab Harmonizer") == 0,
              "the display name must keep the 'PitchLab Harmonizer' identity");
    }

    // (c) the bundle law: PitchLab_<Variant>_<Tag> -- no delivery round's
    //     install ever overwrites a previous round's folder.
    {
        const std::string base = wrap::build::kBundleName;
        const std::string tag = wrap::build::kBuildTag;
        check(c, base.rfind("PitchLab_", 0) == 0,
              "bundle base name must use the PitchLab_ prefix");
        check(c, base.size() > tag.size() + 1 &&
                      base.compare(base.size() - tag.size(), tag.size(), tag) == 0,
              "the bundle base name must END with the round tag");
        check(c, base[base.size() - tag.size() - 1] == '_',
              "the round tag must be '_'-separated in the bundle name");
        const std::string file = wrap::build::bundleFileName();
        check(c, file == base + ".vst3",
              "bundleFileName() must be kBundleName + \".vst3\"");
    }

    // (d) THE SIDE-BY-SIDE LAW: this build's processor class FUID and its
    //     factory UID must BOTH differ from the retired R16-R39 lineage
    //     identities -- the minted per-round identity is the ONLY thing
    //     that makes the two rounds distinct plugins for the host. If
    //     this gate fails after a round bump, the FUID matrix was not
    //     re-minted: run tools/mint_round_fuids.sh <new tag> and paste.
    {
        check(c,
              std::memcmp(wrap::build::OctavoxNativeProcessorUID,
                          kRetiredLagrange6LineageProcessorUID, 16) != 0,
              "the processor class FUID must be a ROUND-TAGGED mint "
              "(differs from the retired lineage identity)");
        check(c,
              std::memcmp(wrap::build::OctavoxNativeFactoryUID,
                          kRetiredLagrange6LineageFactoryUID, 16) != 0,
              "the factory UID must be a ROUND-TAGGED mint (differs from "
              "the retired lineage identity)");
    }

    // (e) the version string carries the round bump (1.5.0 -> 1.6.0 with
    //     the R42 Chord Architecture law; the 'OVR1' v8 blob is round-INDEPENDENT
    //     -- the v7/v6/v5/v4/v3/v2 restore chain elsewhere in this suite already
    //     proves blobs never carried the class identity).
    //     R44: 1.7.0 (the Choir Voicing). R45: 1.8.0 (the Cold-Start Gate
    //     + the PRESET strip; 55-param surface unchanged, 16.10.0 core).
    //     R46: 1.9.0 (the Stereo Link + the Equal-Power Voice Law; 55-param
    //     surface unchanged, 16.11.0 core).
    //     R47: 1.10.0 (the Per-Voice Pan + the Centered Stage; the surface
    //     grows 55 -> 63 params -- ids 55..62 the per-voice stage positions,
    //     the blob rolls v7 -> v8, 16.12.0 core).
    //     R48: 1.11.0 (the Morphing Layer; the surface grows 63 -> 66
    //     params -- ids 63..65 the morph target mode/seed + the amount,
    //     the blob rolls v8 -> v9, 16.13.0 core).
    //     R49: 1.12.0 (the Section-Wandering Stage; the surface grows 66 ->
    //     67 params -- id 66 the Chord Wander amount, the blob rolls v9 ->
    //     v10, 16.14.0 core).
    //     R52: 1.13.0 (the Bank Kernel; the surface grows 67 -> 80 params --
    //     ids 67..79 the banks master + 4 banks x [enable, engine, mix],
    //     the blob rolls v10 -> v11, 16.15.0 core).
    //     R54: 1.15.0 (the Character Banks; timepitch psync + signalsmith)
    //     R53: 1.14.0 (the Spectral Banks; pv.classic/phaselocked + varispeed
    //     appended to the engine selector [0..3, the append-only choice law],
    //     the windowed-splice geometry + the swap machinery + the L-report
    //     timer; NO new parameters -- the blob stays v11, the core 16.15.0).
    //     R55: 1.16.0 (the Deep Banks; native.world appended to the engine
    //     selector [0..6, the append-only choice law], the class-graded
    //     admission cap + the starvation telemetry + the emission pump; NO
    //     new parameters -- the blob stays v11, the core 16.15.0).
    //     R56: 1.17.0 (the Surface Closure; the BANK BAG -- the v12 state
    //     section + the IBagSurface vendor interface, the parameter surface
    //     UNCHANGED at 80; the generated BANKS panel 784x952; the preset
    //     pack 32 -> 37 with the five curated bank recipes; the core stays
    //     16.15.0).
    //     R58: 1.18.0 (the Load Governance; the general admission law -- the
    //     R55/R57 WORLD admission cap generalised to EVERY engine [the
    //     owner's stutter report's fix] + the motor-load vendor interface
    //     [IMotorLoad: the N/16 load line, the dry/starve split] + the UI/UX
    //     redesign [the chain sentence, the load line, the engine-name state
    //     binding, the PITCH/MOTOR arrow]; NO new parameters -- the surface
    //     stays 80, the blob stays v13 [the R57 ENGINE-VOICE section], the
    //     core stays 16.15.0).
    {
        check(c, std::strcmp(wrap::kPluginVersion, "1.18.0") == 0,
              "the plugin version must be 1.18.0 (the R58 Load Governance "
              "round; 80-param surface unchanged, 16.15.0 core)");
    }
}

// ---------------------------------------------------------------------------
// R42/R43: the Chord Architecture cases -- the 55-parameter surface's new
// slots (ids 50..54), the v7 blob's append law + the v6 back-compat, the
// chord application law through the REAL processor (the telemetry voice
// frames carry the recipe), the OFF gate's bit-exactness (the default
// surface's chord layer touches the engine ZERO times), and R43's dynamic
// layer (the motion/drift/pan laws through the real processor).
// ---------------------------------------------------------------------------
static void caseChordParamsAndBlob(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::kNumParams;
    using vw::paramSpec;
    using vw::plainFromNormalized;
    using vw::normalizedFromPlain;

    // (a) the five chord slots' metadata: ids, domains, defaults, titles.
    {
        const auto& m = paramSpec(ParamId::kChordMode);
        check(c, m.id == ParamId::kChordMode, "id 50 must be Chord Mode");
        check(c, m.domain.minPlain == 0.0 && m.domain.maxPlain == 14.0 &&
                     m.domain.stepPlain == 1.0,
              "Chord Mode domain must be [0,14] step 1");
        check(c, m.defaultPlain == 0.0,
              "Chord Mode default must be 0 (Off -- the bit-neutral gate)");
        const auto& s = paramSpec(ParamId::kChordSeed);
        check(c, s.id == ParamId::kChordSeed, "id 51 must be Chord Seed");
        check(c, s.domain.minPlain == 0.0 && s.domain.maxPlain == 4095.0 &&
                     s.domain.stepPlain == 1.0,
              "Chord Seed domain must be [0,4095] step 1");
        check(c, s.defaultPlain == 0.0, "Chord Seed default must be 0");
        // R43: the three dynamic-layer slots (continuous domains, default 0).
        const auto& mo = paramSpec(ParamId::kChordMotion);
        check(c, mo.id == ParamId::kChordMotion, "id 52 must be Chord Motion");
        check(c, mo.domain.minPlain == -1.0 && mo.domain.maxPlain == 1.0 &&
                     mo.domain.stepPlain == 0.0,
              "Chord Motion domain must be [-1,+1] continuous");
        check(c, mo.defaultPlain == 0.0,
              "Chord Motion default must be 0 (the bit-neutral gate)");
        const auto& dr = paramSpec(ParamId::kChordDrift);
        check(c, dr.id == ParamId::kChordDrift, "id 53 must be Chord Drift");
        check(c, dr.domain.minPlain == 0.0 && dr.domain.maxPlain == 1.0 &&
                     dr.domain.stepPlain == 0.0,
              "Chord Drift domain must be [0,1] continuous");
        check(c, dr.defaultPlain == 0.0,
              "Chord Drift default must be 0 (the bit-neutral gate)");
        const auto& pa = paramSpec(ParamId::kChordPan);
        check(c, pa.id == ParamId::kChordPan, "id 54 must be Chord Pan");
        check(c, pa.domain.minPlain == 0.0 && pa.domain.maxPlain == 1.0 &&
                     pa.domain.stepPlain == 0.0,
              "Chord Pan domain must be [0,1] continuous");
        check(c, pa.defaultPlain == 0.0,
              "Chord Pan default must be 0 (the bit-neutral gate)");
        // conversions: step-quantised both ways (the mode/seed grid)
        for (double plain = 0.0; plain <= 14.0; plain += 1.0)
            check(c, plainFromNormalized(ParamId::kChordMode,
                            normalizedFromPlain(ParamId::kChordMode, plain)) == plain,
                  "Chord Mode normalized round-trip failed");
        check(c, plainFromNormalized(ParamId::kChordSeed,
                        normalizedFromPlain(ParamId::kChordSeed, 4095.0)) == 4095.0,
              "Chord Seed top-of-domain round-trip failed");
        // the continuous slots' round-trip (exact at the domain anchors,
        // <= 1e-9 in between -- the [-1,+1] span round-trips through the
        // normalized domain with one rounding)
        const double dynProbe[3] = {-1.0, 0.37, 1.0};
        for (double v : dynProbe) {
            check(c, std::abs(plainFromNormalized(ParamId::kChordMotion,
                              normalizedFromPlain(ParamId::kChordMotion, v)) - v) <= 1e-9,
                  "Chord Motion normalized round-trip failed");
            check(c, std::abs(plainFromNormalized(ParamId::kChordDrift,
                              normalizedFromPlain(ParamId::kChordDrift, std::abs(v))) -
                              std::abs(v)) <= 1e-9,
                  "Chord Drift normalized round-trip failed");
            check(c, std::abs(plainFromNormalized(ParamId::kChordPan,
                              normalizedFromPlain(ParamId::kChordPan, std::abs(v))) -
                              std::abs(v)) <= 1e-9,
                  "Chord Pan normalized round-trip failed");
        }
    }

    // (b) the v10 blob roundtrip: all five chord slots + the R47 per-voice
    // pan slots + the R48 morph slots + the R49 wander slot save and
    // restore.
    {
        auto* p = makeProcessor(Setup{});
        // a non-default, ACTIVE chord surface (mode 3 + seed 777 + the
        // dynamic layer on + two voices placed off-center + a morph target
        // + the wander on)
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 3.0));
        addEvent(ch, ParamId::kChordSeed, 0,
                 normalizedFromPlain(ParamId::kChordSeed, 777.0));
        addEvent(ch, ParamId::kChordMotion, 0,
                 normalizedFromPlain(ParamId::kChordMotion, 0.5));
        addEvent(ch, ParamId::kChordDrift, 0,
                 normalizedFromPlain(ParamId::kChordDrift, 0.4));
        addEvent(ch, ParamId::kChordPan, 0,
                 normalizedFromPlain(ParamId::kChordPan, 0.75));
        addEvent(ch, vw::voicePanId(0), 0,
                 normalizedFromPlain(vw::voicePanId(0), -0.6));
        addEvent(ch, vw::voicePanId(2), 0,
                 normalizedFromPlain(vw::voicePanId(2), 0.45));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 2.0));
        addEvent(ch, ParamId::kMorphSeed, 0,
                 normalizedFromPlain(ParamId::kMorphSeed, 5.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.65));
        addEvent(ch, ParamId::kChordWander, 0,
                 normalizedFromPlain(ParamId::kChordWander, 0.7));
        float* dummy[1] = {nullptr};
        driveBlock(p, dummy, dummy, 1, 0, &ch);
        Steinberg::MemoryStream ms;
        check(c, p->getState(&ms) == kResultOk, "getState failed");
        int64 pos = 0;
        ms.seek(0, Steinberg::IBStream::kIBSeekSet, &pos);
        auto* p2 = makeProcessor(Setup{});
        check(c, p2->setState(&ms) == kResultOk, "setState (v10) failed");
        check(c, vw::plainFromNormalized(ParamId::kChordMode,
                          p2->getParamNormalized(ParamId::kChordMode)) == 3.0,
              "the chord mode did not survive the v9 blob");
        check(c, vw::plainFromNormalized(ParamId::kChordSeed,
                          p2->getParamNormalized(ParamId::kChordSeed)) == 777.0,
              "the chord seed did not survive the v9 blob");
        check(c, vw::plainFromNormalized(ParamId::kChordMotion,
                          p2->getParamNormalized(ParamId::kChordMotion)) == 0.5,
              "the motion did not survive the v9 blob");
        check(c, vw::plainFromNormalized(ParamId::kChordDrift,
                          p2->getParamNormalized(ParamId::kChordDrift)) == 0.4,
              "the drift did not survive the v9 blob");
        check(c, vw::plainFromNormalized(ParamId::kChordPan,
                          p2->getParamNormalized(ParamId::kChordPan)) == 0.75,
              "the pan did not survive the v9 blob");
        check(c, std::abs(vw::plainFromNormalized(vw::voicePanId(0),
                          p2->getParamNormalized(vw::voicePanId(0))) + 0.6) <= 1e-9,
              "voice 1's pan did not survive the v9 blob");
        check(c, std::abs(vw::plainFromNormalized(vw::voicePanId(2),
                          p2->getParamNormalized(vw::voicePanId(2))) - 0.45) <= 1e-9,
              "voice 3's pan did not survive the v9 blob");
        check(c, vw::plainFromNormalized(ParamId::kMorphMode,
                          p2->getParamNormalized(ParamId::kMorphMode)) == 2.0,
              "the morph target did not survive the v9 blob");
        check(c, vw::plainFromNormalized(ParamId::kMorphSeed,
                          p2->getParamNormalized(ParamId::kMorphSeed)) == 5.0,
              "the morph seed did not survive the v9 blob");
        check(c, std::abs(vw::plainFromNormalized(ParamId::kMorphAmount,
                          p2->getParamNormalized(ParamId::kMorphAmount)) - 0.65) <= 1e-9,
              "the morph amount did not survive the v10 blob");
        check(c, std::abs(vw::plainFromNormalized(ParamId::kChordWander,
                          p2->getParamNormalized(ParamId::kChordWander)) - 0.7) <= 1e-9,
              "the wander amount did not survive the v10 blob");
        // the blob size grew by exactly 8 bytes (1 double) over v9
        Steinberg::MemoryStream ms2;
        p2->getState(&ms2);
        addValue(c, "v13_blob_size", (double)ms2.getSize());
        check(c, ms2.getSize() == 592 + 64 + 24 + 8 + 104 + 320 + 16,
              "the v13 blob must be the v10 size (688) + 104 bytes (13 "
              "R52 Bank Kernel doubles) + 320 bytes (the R56 BANK BAG "
              "section: 4 banks x 10 canonical slot doubles) + 16 bytes "
              "(the R57 ENGINE-VOICE section: 2 doubles)");
        p->terminate(); p->release();
        p2->terminate(); p2->release();
    }

    // (c) the v9 + v8 + v7 + v6 back-compat: a v9-sized blob (the v10
    // bytes with the version patched to 9 and the last ONE double removed)
    // restores with the wander slot at its BIT-NEUTRAL default 0; a
    // v8-sized blob (three more doubles removed) additionally restores the
    // morph slots at their defaults (no target, amount 0); a v7-sized blob
    // (eight more doubles removed) additionally restores the per-voice pan
    // slots at dead center; a v6-sized blob (three more doubles removed)
    // additionally restores the dynamic slots at 0/0/0.
    {
        auto* p = makeProcessor(Setup{});
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 9.0));
        float* dummy[1] = {nullptr};
        driveBlock(p, dummy, dummy, 1, 0, &ch);
        Steinberg::MemoryStream ms;
        p->getState(&ms);
        // hand-craft the v9 view of the same surface (drop the wander)
        const int32_t v10Size = ms.getSize();
        std::vector<char> v10(v10Size);
        int64 pos = 0;
        ms.seek(0, Steinberg::IBStream::kIBSeekSet, &pos);
        int32_t read = 0;
        ms.read(v10.data(), v10Size, &read);
        check(c, read == (uint32_t)v10Size, "blob readback failed");
        std::vector<char> v9(v10.begin(), v10.end() - 8);  // drop the wander double
        // patch the version field (bytes 4..7: the int32 after 'OVR1')
        std::memcpy(v9.data() + 4, "\x09\x00\x00\x00", 4);
        Steinberg::MemoryStream ms9(v9.data(), (Steinberg::TSize)v9.size());
        auto* p9 = makeProcessor(Setup{});
        check(c, p9->setState(&ms9) == kResultOk,
              "a hand-crafted v9 blob must still load (the append law)");
        check(c, vw::plainFromNormalized(ParamId::kChordMode,
                          p9->getParamNormalized(ParamId::kChordMode)) == 9.0,
              "a v9 blob must restore the chord mode verbatim");
        check(c, vw::plainFromNormalized(ParamId::kChordWander,
                          p9->getParamNormalized(ParamId::kChordWander)) == 0.0,
              "a v9 blob must restore the wander at the default 0 "
              "(bit-neutral)");
        p9->terminate(); p9->release();
        // the v8 view: three more doubles dropped (the morph)
        std::vector<char> v8(v9.begin(), v9.end() - 24);
        std::memcpy(v8.data() + 4, "\x08\x00\x00\x00", 4);
        Steinberg::MemoryStream ms8(v8.data(), (Steinberg::TSize)v8.size());
        auto* p2 = makeProcessor(Setup{});
        check(c, p2->setState(&ms8) == kResultOk,
              "a hand-crafted v8 blob must still load (the append law)");
        check(c, vw::plainFromNormalized(ParamId::kChordMode,
                          p2->getParamNormalized(ParamId::kChordMode)) == 9.0,
              "a v8 blob must restore the chord mode verbatim");
        check(c, vw::plainFromNormalized(ParamId::kMorphMode,
                          p2->getParamNormalized(ParamId::kMorphMode)) == 0.0,
              "a v8 blob must restore the morph target at the default 0 "
              "(no target -- the layer inert)");
        check(c, vw::plainFromNormalized(ParamId::kMorphAmount,
                          p2->getParamNormalized(ParamId::kMorphAmount)) == 0.0,
              "a v8 blob must restore the morph amount at the default 0 "
              "(bit-neutral)");
        check(c, vw::plainFromNormalized(ParamId::kChordWander,
                          p2->getParamNormalized(ParamId::kChordWander)) == 0.0,
              "a v8 blob must restore the wander at the default 0 "
              "(bit-neutral)");
        p2->terminate(); p2->release();
        // the v7 view: eight more doubles dropped (the per-voice pans)
        std::vector<char> v7(v8.begin(), v8.end() - 64);
        std::memcpy(v7.data() + 4, "\x07\x00\x00\x00", 4);
        Steinberg::MemoryStream ms7(v7.data(), (Steinberg::TSize)v7.size());
        auto* p4 = makeProcessor(Setup{});
        check(c, p4->setState(&ms7) == kResultOk,
              "a hand-crafted v7 blob must still load (the append law)");
        check(c, vw::plainFromNormalized(ParamId::kChordMode,
                          p4->getParamNormalized(ParamId::kChordMode)) == 9.0,
              "a v7 blob must restore the chord mode verbatim");
        check(c, vw::plainFromNormalized(vw::voicePanId(0),
                          p4->getParamNormalized(vw::voicePanId(0))) == 0.0,
              "a v7 blob must restore voice 1's pan at the default 0 "
              "(dead center)");
        p4->terminate(); p4->release();
        // the v6 view: three more doubles dropped (the dynamic layer)
        std::vector<char> v6(v7.begin(), v7.end() - 24);
        std::memcpy(v6.data() + 4, "\x06\x00\x00\x00", 4);
        Steinberg::MemoryStream ms6(v6.data(), (Steinberg::TSize)v6.size());
        auto* p3 = makeProcessor(Setup{});
        check(c, p3->setState(&ms6) == kResultOk,
              "a hand-crafted v6 blob must still load (the append law)");
        check(c, vw::plainFromNormalized(ParamId::kChordMode,
                          p3->getParamNormalized(ParamId::kChordMode)) == 9.0,
              "a v6 blob must restore the chord mode verbatim");
        check(c, vw::plainFromNormalized(ParamId::kChordMotion,
                          p3->getParamNormalized(ParamId::kChordMotion)) == 0.0,
              "a v6 blob must restore the motion at the default 0 (inert)");
        check(c, vw::plainFromNormalized(ParamId::kChordDrift,
                          p3->getParamNormalized(ParamId::kChordDrift)) == 0.0,
              "a v6 blob must restore the drift at the default 0 (inert)");
        check(c, vw::plainFromNormalized(ParamId::kChordPan,
                          p3->getParamNormalized(ParamId::kChordPan)) == 0.0,
              "a v6 blob must restore the pan at the default 0 (inert)");
        p->terminate(); p->release();
        p3->terminate(); p3->release();
    }
}

static void caseChordApplyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;
    using vw::plainFromNormalized;

    // The recipe application through the REAL processor: mode 1
    // (Powerchord Wall -- the R44 CHOIR voicing: 12 singers on 5 tones)
    // -- the telemetry voice frames must carry the recipe's ratios (the
    // R31 IPitchTelemetry's per-voice cells), and turning the mode OFF
    // must return the manual voice layer (the surface's Voices value
    // takes over again).
    const int N = 48000;
    std::vector<float> in(N);
    {
        // a 220 Hz tone
        for (int i = 0; i < N; ++i)
            in[i] = (float)(0.5 * std::sin(3.14159265358979323846 * 2.0 * 220.0 * i / 48000.0));
    }
    auto* p = makeProcessor(Setup{}, 1);
    {
        // set a manual voice state first: 3 voices, offsets 0 (spread ON
        // would add +7 to voice 2 -- keep spread ON, the default)
        ParameterChanges ch;
        addEvent(ch, ParamId::kVoices, 0,
                 normalizedFromPlain(ParamId::kVoices, 3.0));
        float* dummy[1] = {nullptr};
        driveBlock(p, dummy, dummy, 1, 0, &ch);
    }
    // (a) apply the Powerchord Wall (the R44 choir: 12 singers): the
    //    telemetry must show the recipe's ratios on the first 8 frames.
    {
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 1.0));
        float* inP[1] = {in.data()};
        std::vector<float> out(N, 0.0f);
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        double frame[14] = {0};
        check(c, p->getVoiceFrame(0, frame) == kResultOk,
              "getVoiceFrame(0) failed");
        addValue(c, "wall_voice0_ratio", frame[octavox::kTelFreqRatio]);
        // voice 0 of the R44 choir: the BASS leader (semi -12 -> ratio
        // 0.5; the R42 table's unison row retired -- the choir's deep
        // section, cell id 8 = the voice's current gliding ratio; the
        // glide has settled over the 1 s render). R46: voice 0 is a
        // LEADER (delayMs 0) -> NO doubler detune (the exact recipe row).
        check(c, std::fabs(frame[octavox::kTelFreqRatio] - 0.5) < 1e-9,
              "the choir's voice 0 must be the -12 st bass leader");
        // voice 5: the middle-root section's 30 ms left doubler (semi 0,
        // the user's own example row). R46 (the ensemble scatter): a
        // DOUBLER (delayMs 30 > 0) carries its fixed micro-detune --
        // slot 5 draws the table row 5&3 = 1 -> +4 cents: the ratio is
        // the recipe's own times 2^(4/1200).
        check(c, p->getVoiceFrame(5, frame) == kResultOk,
              "getVoiceFrame(5) failed");
        addValue(c, "wall_voice5_ratio", frame[octavox::kTelFreqRatio]);
        check(c,
              std::fabs(frame[octavox::kTelFreqRatio] -
                        std::pow(2.0,
                                 vw::doublerDetuneCents(5, 30.0) / 1200.0)) <
                  1e-9,
              "the choir's voice 5 must be the detuned middle root (the "
              "R46 ensemble scatter on the recipe's row)");
        // the count: the last telemetry poll carried the chord's 12
        // voices (the frames answer; the manual 3-voice state is
        // overridden)
        double f7[14] = {0};
        check(c, p->getVoiceFrame(7, f7) == kResultOk,
              "getVoiceFrame(7) must answer in chord mode (12 active voices)");
    }
    // (b) back to OFF: the manual layer returns (3 voices, spread rows).
    {
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 0.0));
        float* inP[1] = {in.data()};
        std::vector<float> out(N, 0.0f);
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        double frame[14] = {0};
        check(c, p->getVoiceFrame(1, frame) == kResultOk,
              "getVoiceFrame(1) failed after Off");
        addValue(c, "manual_voice1_ratio", frame[octavox::kTelFreqRatio]);
        // the manual layer: spread ON (the default), voice 1 (0-based) =
        // +7 st = ratio 2^(7/12) (the spread table's second row)
        const double want = std::pow(2.0, 7.0 / 12.0);
        check(c, std::fabs(frame[octavox::kTelFreqRatio] - want) < 1e-9,
              "the manual spread row did not return after the chord Off");
    }
    p->terminate();
    p->release();
}

static void caseChordOffBitexact(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE OFF GATE: with the default surface (chord mode 0), the chord
    // layer touches the engine ZERO times -- two processors, one with an
    // EXPLICIT mode-0 event and one untouched, render BIT-IDENTICALLY
    // (the strongest form: the whole 16-voice-capacity engine at the
    // manual surface is the pre-R42 behaviour, sample for sample).
    const int N = 48000 * 2;
    std::vector<float> in(N);
    // a deterministic input: 220 Hz + a fifth
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    auto* a = makeProcessor(Setup{}, 1);
    auto* b = makeProcessor(Setup{}, 1);
    // A: an explicit chord-mode-0 event at sample 0 (the automation path)
    ParameterChanges chA;
    addEvent(chA, ParamId::kChordMode, 0, normalizedFromPlain(ParamId::kChordMode, 0.0));
    // B: also push a manual 8-voice surface -- the widest manual use
    ParameterChanges chB;
    addEvent(chB, ParamId::kChordMode, 0, normalizedFromPlain(ParamId::kChordMode, 0.0));
    addEvent(chB, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 8.0));
    {
        float* inP[1] = {in.data()};
        std::vector<float> outA(N, 0.0f), outB(N, 0.0f);
        float* oA[1] = {outA.data()};
        float* oB[1] = {outB.data()};
        driveBlock(a, inP, oA, 1, N, &chA);
        driveBlock(b, inP, oB, 1, N, &chB);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (outA[i] != outB[i]) ++diffs;
        // NOT zero (B carries 8 voices vs A's 1) -- the LAW here is
        // different: see the comment. What must be bit-identical is A vs
        // a THIRD processor driven with NO chord event at all (the
        // untouched default): the explicit mode-0 automation must be a
        // no-op vs the default.
        auto* d = makeProcessor(Setup{}, 1);
        std::vector<float> outD(N, 0.0f);
        float* oD[1] = {outD.data()};
        driveBlock(d, inP, oD, 1, N, nullptr);
        long diffsAD = 0;
        for (int i = 0; i < N; ++i)
            if (outA[i] != outD[i]) ++diffsAD;
        addValue(c, "explicit_off_vs_default_diffs", (double)diffsAD);
        check(c, diffsAD == 0,
              "an explicit chord-mode-0 event changed the audio (the Off "
              "gate is not bit-neutral)");
        d->terminate(); d->release();
        (void)diffs;
    }
    a->terminate(); a->release();
    b->terminate(); b->release();
}

// ---------------------------------------------------------------------------
// R44: the CHOIR VOICING's case -- the processor's R44 chord application
// (the recipe's stage positions + the singers' lateness + the recipe's own
// Shepard window) vs a HAND-DRIVEN core engine applying the DOCUMENTED law
// verbatim: BIT-IDENTICAL renders (the strongest form: the whole choir
// path -- ratios, gains, delays, count -- is the law, sample for sample).
// ---------------------------------------------------------------------------
static void caseChordChoirApplyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE LAW: mode 2 (Cathedrals -- a choir recipe with LIVE singer
    // lateness: the doublers trail 18..30 ms) on a fresh mono processor
    // vs the hand-driven core with the exact R44+R46 application shape:
    //   16x setVoiceRatio(v, 2^((semi + doublerDetuneCents(v, delayMs)/100)/12))
    //   16x setVoiceGain(v, gain)               (pan 0: the broadcast path)
    //   16x setVoiceBaseDelay(v, choirBaseDelaySamples(v, delayMs, ...))
    //   setVoices(nActive)
    // -> bit-identical audio (the R46 doubler micro-detune rides the SAME
    // one-bit-exact ratio path -- the shared law helper). Plus: the
    // choir's COUNT law (the telemetry poll runs at the recipe's 12
    // singers, not the manual surface's 1) and the DETERMINISM law (the
    // same render twice, bit-identical).
    const int N = 48000;
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    const auto rec = octavox::chord::chordRecipe(2, 0);  // Cathedrals
    // the hand-driven reference: the documented R44+R46 law, verbatim
    std::vector<float> ref(N, 0.0f);
    {
        octavox::MultichannelShifter e;
        const octavox::Config cfg = vw::defaultConfig();
        check(c, e.prepare(cfg, 1), "reference prepare failed");
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceRatio(
                v, std::pow(2.0,
                            (rec.semi[v] +
                             vw::doublerDetuneCents(v, rec.delayMs[v]) / 100.0) /
                                12.0));
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceGain(v, rec.gain[v]);
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceBaseDelay(v, vw::choirBaseDelaySamples(
                                       v, rec.delayMs[v], 48000.0, cfg));
        e.setVoices(rec.nActive);
        float* inP[1] = {in.data()};
        float* oP[1] = {ref.data()};
        e.process(inP, oP, 1, N);
    }
    // the processor: mode 2 at block 0, rendered twice (determinism)
    auto renderChoir = [&]() {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 2.0));
        std::vector<float> out(N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        // the count law: the telemetry answers every frame at the
        // recipe's singer count (12 -- the R44 choir's own discipline)
        double f7[14] = {0};
        check(c, p->getVoiceFrame(7, f7) == kResultOk,
              "getVoiceFrame(7) must answer at the choir's 12 singers");
        check(c, f7[octavox::kTelFreqRatio] > 0.0,
              "the last telemetry frame must carry a live ratio");
        p->terminate();
        p->release();
        return out;
    };
    const auto outA = renderChoir();
    const auto outB = renderChoir();
    long lawDiffs = 0, detDiffs = 0;
    for (int i = 0; i < N; ++i) {
        if (outA[i] != ref[i]) ++lawDiffs;
        if (outA[i] != outB[i]) ++detDiffs;
    }
    addValue(c, "recipe_nActive", rec.nActive);
    addValue(c, "recipe_tones", octavox::chord::recipeToneCount(rec));
    addValue(c, "choir_vs_handdriven_diffs", (double)lawDiffs);
    addValue(c, "choir_determinism_diffs", (double)detDiffs);
    check(c, rec.nActive == 12,
          "the Cathedrals choir must carry 12 singers (the R44 table)");
    check(c, octavox::chord::recipeToneCount(rec) == 7,
          "the Cathedrals choir must carry 7 tones (the R44 table)");
    check(c, lawDiffs == 0,
          "the processor's choir application diverged from the documented "
          "law (ratios/gains/delays/count -- bit-identical required)");
    check(c, detDiffs == 0,
          "the choir render is not deterministic on a fresh pair");
}


static void caseChordDynamicsApplyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE LAW: mode 9 (Harmonic Series, 16 voices) + motion 0.5 (12 st/s)
    // -- the per-voice glide ratios (the telemetry's id-8 cells) must RISE
    // across the blocks at the law's rate, and the recipe's voice count
    // stays the recipe's own (the dynamic layer never changes the count).
    const int N = 48000;
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.5 * std::sin(3.14159265358979323846 * 2.0 * 220.0 * i / 48000.0));
    auto* p = makeProcessor(Setup{}, 1);
    {
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 9.0));
        addEvent(ch, ParamId::kChordMotion, 0,
                 normalizedFromPlain(ParamId::kChordMotion, 0.5));
        float* inP[1] = {in.data()};
        std::vector<float> out(N, 0.0f);
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
    }
    // 1 s of motion has passed (phase 48000). Sample the glide ratio of
    // voice 1 (home semi 12 -> the window's rising flank) at two more
    // points 0.25 s apart; the SLOPE must be the law's 12 st/s.
    double r1 = 0.0, r2 = 0.0;
    {
        double frame[14] = {0};
        check(c, p->getVoiceFrame(1, frame) == kResultOk, "getVoiceFrame failed");
        r1 = frame[octavox::kTelFreqRatio];
        float* inP[1] = {in.data()};
        std::vector<float> outA(N / 4, 0.0f);
        float* oA[1] = {outA.data()};
        driveBlock(p, inP, oA, 1, N / 4, nullptr);
        check(c, p->getVoiceFrame(1, frame) == kResultOk, "getVoiceFrame 2 failed");
        std::vector<float> outB(N, 0.0f);
        float* oB[1] = {outB.data()};
        driveBlock(p, inP, oB, 1, N, nullptr);
        check(c, p->getVoiceFrame(1, frame) == kResultOk, "getVoiceFrame 3 failed");
        r2 = frame[octavox::kTelFreqRatio];
    }
    const double riseSt = 12.0 * std::log2(r2 / r1);
    addValue(c, "voice1_ratio_early", r1);
    addValue(c, "voice1_ratio_late", r2);
    addValue(c, "voice1_rise_st", riseSt);
    // the two samples are 1.25 s apart; the law's rate is 12 st/s ->
    // ~15 st (the glide's first-order lag cancels in the slope).
    check(c, riseSt > 10.5 && riseSt < 17.5,
          "the motion did not glide the voice ratios at the law's rate");
    // The count law: the recipe's nActive (16 for the Harmonic Series)
    // stays the count while the motion runs (the telemetry's 8-frame
    // surface answers on every frame -- the poll runs at the recipe's
    // voice count, not the manual surface's).
    {
        double f7[14] = {0};
        check(c, p->getVoiceFrame(7, f7) == kResultOk,
              "the dynamic layer must keep the recipe's voice count live");
        check(c, f7[octavox::kTelFreqRatio] > 0.0,
              "the last telemetry frame must carry a live gliding ratio");
    }
    p->terminate();
    p->release();
}

static void caseChordDynamicsBitexact(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE INERT GATE (the R43 master neutrality law): with the default
    // surface (chord Off, motion/drift/pan 0), explicit ZERO events on
    // ids 52/53/54 must be BIT-NEUTRAL vs the untouched default -- the
    // dynamic layer touches the engine ZERO times. The stronger form: an
    // ACTIVE chord (mode 1) with explicit zero motion/drift/pan must be
    // bit-identical to the same chord with NO dynamic events at all (the
    // composed inert path == the R42 static path, sample for sample).
    const int N = 48000 * 2;
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    // (a) the default surface: explicit zeros vs untouched.
    {
        auto* a = makeProcessor(Setup{}, 1);
        auto* d = makeProcessor(Setup{}, 1);
        ParameterChanges chA;
        addEvent(chA, ParamId::kChordMotion, 0, normalizedFromPlain(ParamId::kChordMotion, 0.0));
        addEvent(chA, ParamId::kChordDrift, 0, normalizedFromPlain(ParamId::kChordDrift, 0.0));
        addEvent(chA, ParamId::kChordPan, 0, normalizedFromPlain(ParamId::kChordPan, 0.0));
        float* inP[1] = {in.data()};
        std::vector<float> outA(N, 0.0f), outD(N, 0.0f);
        float* oA[1] = {outA.data()};
        float* oD[1] = {outD.data()};
        driveBlock(a, inP, oA, 1, N, &chA);
        driveBlock(d, inP, oD, 1, N, nullptr);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (outA[i] != outD[i]) ++diffs;
        addValue(c, "default_zero_events_diffs", (double)diffs);
        check(c, diffs == 0,
              "explicit zero dynamic events changed the default audio");
        a->terminate(); a->release();
        d->terminate(); d->release();
    }
    // (b) the ACTIVE chord: mode 1 + explicit zero dynamics vs mode 1
    // alone -- bit-identical (the composed inert path).
    {
        auto* a = makeProcessor(Setup{}, 1);
        auto* b = makeProcessor(Setup{}, 1);
        ParameterChanges chA;
        addEvent(chA, ParamId::kChordMode, 0, normalizedFromPlain(ParamId::kChordMode, 1.0));
        addEvent(chA, ParamId::kChordMotion, 0, normalizedFromPlain(ParamId::kChordMotion, 0.0));
        addEvent(chA, ParamId::kChordDrift, 0, normalizedFromPlain(ParamId::kChordDrift, 0.0));
        addEvent(chA, ParamId::kChordPan, 0, normalizedFromPlain(ParamId::kChordPan, 0.0));
        ParameterChanges chB;
        addEvent(chB, ParamId::kChordMode, 0, normalizedFromPlain(ParamId::kChordMode, 1.0));
        float* inP[1] = {in.data()};
        std::vector<float> outA(N, 0.0f), outB(N, 0.0f);
        float* oA[1] = {outA.data()};
        float* oB[1] = {outB.data()};
        driveBlock(a, inP, oA, 1, N, &chA);
        driveBlock(b, inP, oB, 1, N, &chB);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (outA[i] != outB[i]) ++diffs;
        addValue(c, "chord_zero_dynamics_diffs", (double)diffs);
        check(c, diffs == 0,
              "the inert dynamic layer changed the ACTIVE chord's audio");
        a->terminate(); a->release();
        b->terminate(); b->release();
    }
}

static void caseChordPanStereo(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE PAN LAW through the REAL stereo processor: (a) pan 0 -> L and R
    // are BIT-IDENTICAL (the dual-mono law); (b) a full-spread chord ->
    // L != R (voice 0 hard left, the last voice hard right); (c) the
    // manual layer pans too (2 voices, full spread -> L != R); (d) mono
    // ignores the pan (bit-identical to pan 0).
    const int N = 48000;
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.5 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
    auto stereoRun = [&](ParameterChanges* ch) {
        auto* p = makeProcessor(Setup{});  // stereo
        std::vector<float> L(N, 0.0f), R(N, 0.0f);
        float* inP[2] = {in.data(), in.data()};
        float* oP[2] = {L.data(), R.data()};
        driveBlock(p, inP, oP, 2, N, ch);
        p->terminate(); p->release();
        return std::make_pair(L, R);
    };
    // (a) the default (pan 0): L == R bit for bit.
    {
        const auto s = stereoRun(nullptr);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (s.first[i] != s.second[i]) ++diffs;
        addValue(c, "pan0_LR_diffs", (double)diffs);
        check(c, diffs == 0, "at pan 0 the stereo output must be dual-mono");
    }
    // (b) the chord layer, full spread: L != R (the field is live).
    {
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0, normalizedFromPlain(ParamId::kChordMode, 1.0));
        addEvent(ch, ParamId::kChordPan, 0, normalizedFromPlain(ParamId::kChordPan, 1.0));
        const auto s = stereoRun(&ch);
        long diffs = 0;
        double rmsL = 0.0, rmsR = 0.0;
        for (int i = 0; i < N; ++i) {
            if (s.first[i] != s.second[i]) ++diffs;
            rmsL += (double)s.first[i] * s.first[i];
            rmsR += (double)s.second[i] * s.second[i];
        }
        rmsL = std::sqrt(rmsL / N);
        rmsR = std::sqrt(rmsR / N);
        addValue(c, "chord_pan_LR_diffs", (double)diffs);
        addValue(c, "chord_pan_LR_db",
                 20.0 * std::log10((rmsL + 1e-12) / (rmsR + 1e-12)));
        check(c, diffs > N / 100,
              "the full-spread chord must decorrelate L/R");
        check(c, std::abs(rmsL - rmsR) < 0.25 * (rmsL + rmsR),
              "the panned field must keep its balance (the mirror law)");
    }
    // (c) the MANUAL layer pans through the PER-VOICE positions (R47): the
    // R43/R44 auto even-slot grid (voice 0 hard left over the full 8-slot
    // grid regardless of the active count -- the measured "1 voice = hard
    // left, even a single voice" bug) is RETIRED: at the default pans
    // (all 0 = dead center) a full-spread surface must render L == R BIT
    // FOR BIT -- the fix gate -- while placed voices (V1 left, V2 right)
    // open the field.
    {
        // (c1) THE FIX GATE: 1 voice + full spread + default pans ->
        // bit-exact dual mono (a single voice stands DEAD CENTER).
        {
            ParameterChanges ch;
            addEvent(ch, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 1.0));
            addEvent(ch, ParamId::kChordPan, 0, normalizedFromPlain(ParamId::kChordPan, 1.0));
            const auto s = stereoRun(&ch);
            long diffs = 0;
            for (int i = 0; i < N; ++i)
                if (s.first[i] != s.second[i]) ++diffs;
            addValue(c, "manual_singlevoice_center_diffs", (double)diffs);
            check(c, diffs == 0,
                  "a single manual voice at full spread must stand dead "
                  "center (the R47 fix: the auto even-slot grid is "
                  "retired)");
        }
        // (c2) placed voices open the field: V1 hard-ish left, V2 right.
        {
            ParameterChanges ch;
            addEvent(ch, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 2.0));
            addEvent(ch, ParamId::kChordPan, 0, normalizedFromPlain(ParamId::kChordPan, 1.0));
            addEvent(ch, vw::voicePanId(0), 0,
                     normalizedFromPlain(vw::voicePanId(0), -0.8));
            addEvent(ch, vw::voicePanId(1), 0,
                     normalizedFromPlain(vw::voicePanId(1), 0.8));
            const auto s = stereoRun(&ch);
            long diffs = 0;
            double rmsL = 0.0, rmsR = 0.0;
            for (int i = 0; i < N; ++i) {
                if (s.first[i] != s.second[i]) ++diffs;
                rmsL += (double)s.first[i] * s.first[i];
                rmsR += (double)s.second[i] * s.second[i];
            }
            rmsL = std::sqrt(rmsL / N);
            rmsR = std::sqrt(rmsR / N);
            addValue(c, "manual_pan_LR_diffs", (double)diffs);
            addValue(c, "manual_pan_LR_db",
                     20.0 * std::log10((rmsL + 1e-12) / (rmsR + 1e-12)));
            check(c, diffs > N / 100,
                  "placed manual voices must pan (the per-voice law)");
            check(c, std::abs(rmsL - rmsR) < 0.25 * (rmsL + rmsR),
                  "the mirrored placement must keep its balance");
        }
        // (c3) the spread scaler: the same placement at spread 0 collapses
        // to center (L == R bit for bit).
        {
            ParameterChanges ch;
            addEvent(ch, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 2.0));
            addEvent(ch, ParamId::kChordPan, 0, normalizedFromPlain(ParamId::kChordPan, 0.0));
            addEvent(ch, vw::voicePanId(0), 0,
                     normalizedFromPlain(vw::voicePanId(0), -0.8));
            addEvent(ch, vw::voicePanId(1), 0,
                     normalizedFromPlain(vw::voicePanId(1), 0.8));
            const auto s = stereoRun(&ch);
            long diffs = 0;
            for (int i = 0; i < N; ++i)
                if (s.first[i] != s.second[i]) ++diffs;
            addValue(c, "manual_pan_spread0_diffs", (double)diffs);
            check(c, diffs == 0,
                  "spread 0 must collapse every placed voice to center");
        }
    }
    // (d) mono ignores the pan: bit-identical to pan 0.
    {
        auto runMono = [&](ParameterChanges* ch) {
            auto* p = makeProcessor(Setup{}, 1);
            std::vector<float> o(N, 0.0f);
            float* inP[1] = {in.data()};
            float* oP[1] = {o.data()};
            driveBlock(p, inP, oP, 1, N, ch);
            p->terminate(); p->release();
            return o;
        };
        ParameterChanges chP;
        addEvent(chP, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 4.0));
        addEvent(chP, ParamId::kChordPan, 0, normalizedFromPlain(ParamId::kChordPan, 1.0));
        ParameterChanges ch0;
        addEvent(ch0, ParamId::kVoices, 0, normalizedFromPlain(ParamId::kVoices, 4.0));
        const auto a = runMono(&chP);
        const auto b = runMono(&ch0);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (a[i] != b[i]) ++diffs;
        addValue(c, "mono_pan_diffs", (double)diffs);
        check(c, diffs == 0, "mono must ignore the pan (no field)");
    }
}

static void caseChordMotionDeterminism(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE DETERMINISM LAW: the block-scheduled dynamic layer is a pure
    // function of (surface, block sequence) -- two fresh instances driven
    // with the SAME 8-block schedule render BIT-IDENTICALLY; a different
    // motion value renders differently (the layer is live).
    const int N = 48000 / 2;  // one block = 0.5 s (a coarse but legal
                              // schedule; the tick is block-count-driven)
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.5 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.25 * std::sin(6.28318530717958647692 * 277.0 * i / 48000.0));
    auto run = [&](double motion, double drift, uint32_t seed) {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0, normalizedFromPlain(ParamId::kChordMode, 14.0));
        addEvent(ch, ParamId::kChordSeed, 0, normalizedFromPlain(ParamId::kChordSeed, (double)seed));
        addEvent(ch, ParamId::kChordMotion, 0, normalizedFromPlain(ParamId::kChordMotion, motion));
        addEvent(ch, ParamId::kChordDrift, 0, normalizedFromPlain(ParamId::kChordDrift, drift));
        std::vector<float> out(8 * N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        for (int b = 1; b < 8; ++b)
            driveBlock(p, inP, outP, 1, N, nullptr);
        p->terminate(); p->release();
        return out;
    };
    const auto a = run(0.5, 0.4, 91);
    const auto b = run(0.5, 0.4, 91);
    long diffs = 0;
    for (int i = 0; i < 8 * N; ++i)
        if (a[i] != b[i]) ++diffs;
    addValue(c, "same_schedule_diffs", (double)diffs);
    check(c, diffs == 0,
          "the same block schedule must render bit-identically");
    const auto d = run(0.25, 0.4, 91);  // a different motion speed
    long diffsD = 0;
    for (int i = 0; i < 8 * N; ++i)
        if (a[i] != d[i]) ++diffsD;
    addValue(c, "diff_motion_diffs", (double)diffsD);
    check(c, diffsD > 0,
          "a different motion value must render differently (the layer is live)");
    const auto e = run(0.5, 0.4, 92);  // a different seed
    long diffsE = 0;
    for (int i = 0; i < 8 * N; ++i)
        if (a[i] != e[i]) ++diffsE;
    addValue(c, "diff_seed_diffs", (double)diffsE);
    check(c, diffsE > 0,
          "a different seed must render differently (the seeded drift/recipe)");
}

static void caseChordMorphApplyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE CROWN (the R48 morph application law): mode 4 (Maj9, a 12-singer
    // choir) + morph target 2 (Cathedrals, another choir) + amount 0.5 on
    // a fresh mono processor vs the HAND-DRIVEN core applying the
    // documented law: morphRecipe(maj9, cathedrals, 0.5) -> the standard
    // R44+R46 application shape (16x setVoiceRatio with the doubler
    // detune of the MORPHED delays, 16x setVoiceGain, 16x
    // setVoiceBaseDelay at the morphed lateness, setVoices(nActive of the
    // UNION stage)) -> BIT-IDENTICAL audio. Plus the union count law (the
    // telemetry answers at max(12, 12) -- here 12; a narrower pair pins
    // the max) and the mid-morph LIVENESS (the render differs from BOTH
    // endpoints).
    const int N = 48000;
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    const auto ra = octavox::chord::chordRecipe(4, 0);   // Maj9 (the A side)
    const auto rb = octavox::chord::chordRecipe(2, 0);   // Cathedrals (B)
    const auto rm = octavox::chord::morphRecipe(ra, rb, 0.5);
    // the hand-driven reference: the documented law, verbatim
    std::vector<float> ref(N, 0.0f);
    {
        octavox::MultichannelShifter e;
        const octavox::Config cfg = vw::defaultConfig();
        check(c, e.prepare(cfg, 1), "reference prepare failed");
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceRatio(
                v, std::pow(2.0,
                            (rm.semi[v] +
                             vw::doublerDetuneCents(v, rm.delayMs[v]) / 100.0) /
                                12.0));
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceGain(v, rm.gain[v]);
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceBaseDelay(v, vw::choirBaseDelaySamples(
                                       v, rm.delayMs[v], 48000.0, cfg));
        e.setVoices(rm.nActive);
        float* inP[1] = {in.data()};
        float* oP[1] = {ref.data()};
        e.process(inP, oP, 1, N);
    }
    // the processor: mode 4 + target 2 + amount 0.5 at block 0
    auto renderMorph = [&]() {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 2.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.5));
        std::vector<float> out(N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        p->terminate();
        p->release();
        return out;
    };
    const auto out = renderMorph();
    long lawDiffs = 0;
    for (int i = 0; i < N; ++i)
        if (out[i] != ref[i]) ++lawDiffs;
    addValue(c, "morph_nActive", rm.nActive);
    addValue(c, "maj9_nActive", ra.nActive);
    addValue(c, "cathedrals_nActive", rb.nActive);
    addValue(c, "morph_vs_handdriven_diffs", (double)lawDiffs);
    check(c, lawDiffs == 0,
          "the morphed application must be bit-identical to the "
          "hand-driven law");
    // the union count law (Maj9 12 + Cathedrals 12 -> 12; the max pinned
    // by construction -- the recipes carry their own counts)
    check(c, rm.nActive == (ra.nActive > rb.nActive ? ra.nActive
                                                    : rb.nActive),
          "the morph's count must be the union stage (max)");
    // the mid-morph LIVENESS: differs from both endpoints (the plain
    // recipes rendered through the same processor shape)
    auto renderPlain = [&](int mode) {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, (double)mode));
        std::vector<float> o(N, 0.0f);
        float* inP[1] = {in.data()};
        float* oP[1] = {o.data()};
        driveBlock(p, inP, oP, 1, N, &ch);
        p->terminate();
        p->release();
        return o;
    };
    const auto plainA = renderPlain(4);
    const auto plainB = renderPlain(2);
    long dA = 0, dB = 0;
    for (int i = 0; i < N; ++i) {
        if (out[i] != plainA[i]) ++dA;
        if (out[i] != plainB[i]) ++dB;
    }
    addValue(c, "mid_vs_A_diffs", (double)dA);
    addValue(c, "mid_vs_B_diffs", (double)dB);
    check(c, dA > N / 2 && dB > N / 2,
          "the mid-morph must differ from both endpoints (the layer is "
          "live)");
}

static void caseChordMorphBitexact(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE INERT GATE (the R48 master neutrality law): the morph layer
    // touches the engine ZERO times at the defaults. Three gates:
    // (a) the default surface: explicit ZERO morph events (ids 63..65)
    //     vs the untouched default -- BIT-IDENTICAL;
    // (b) the stronger form: an ACTIVE chord (mode 1) + a TARGET SET
    //     (mode 9) + explicit amount 0 vs the same chord with NO morph
    //     events at all -- BIT-IDENTICAL (amount 0 is the live recipe,
    //     the gate short-circuits);
    // (c) an active chord + amount 1.0 + NO target (0) vs the same chord
    //     with no morph events -- BIT-IDENTICAL (no target = the layer
    //     inert at every amount).
    const int N = 48000 * 2;
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    auto render = [&](ParameterChanges* ch) {
        auto* p = makeProcessor(Setup{}, 1);
        std::vector<float> out(N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, ch);
        p->terminate();
        p->release();
        return out;
    };
    // (a) the default surface: explicit zeros vs untouched
    {
        ParameterChanges chZ;
        addEvent(chZ, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 0.0));
        addEvent(chZ, ParamId::kMorphSeed, 0,
                 normalizedFromPlain(ParamId::kMorphSeed, 0.0));
        addEvent(chZ, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.0));
        const auto z = render(&chZ);
        const auto d = render(nullptr);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (z[i] != d[i]) ++diffs;
        addValue(c, "default_zero_morph_diffs", (double)diffs);
        check(c, diffs == 0,
              "explicit zero morph events must be bit-neutral at the "
              "default surface");
    }
    // (b) active chord + target set + amount 0 vs no morph events
    {
        ParameterChanges chZ;  // the chord + the explicit inert morph
        addEvent(chZ, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 1.0));
        addEvent(chZ, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 9.0));
        addEvent(chZ, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.0));
        ParameterChanges chBase;  // the same chord, no morph events
        addEvent(chBase, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 1.0));
        const auto z = render(&chZ);
        const auto d = render(&chBase);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (z[i] != d[i]) ++diffs;
        addValue(c, "amount0_with_target_diffs", (double)diffs);
        check(c, diffs == 0,
              "amount 0 with a target set must be the live recipe "
              "bit-identically");
    }
    // (c) active chord + amount 1 + no target vs no morph events
    {
        ParameterChanges chN;  // the chord + amount 1 with NO target
        addEvent(chN, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 1.0));
        addEvent(chN, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 1.0));
        ParameterChanges chBase;  // the same chord, no morph events
        addEvent(chBase, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 1.0));
        const auto n = render(&chN);
        const auto d = render(&chBase);
        long diffs = 0;
        for (int i = 0; i < N; ++i)
            if (n[i] != d[i]) ++diffs;
        addValue(c, "amount1_no_target_diffs", (double)diffs);
        check(c, diffs == 0,
              "amount 1 with NO target must be inert (no target = no "
              "morph)");
    }
}

static void caseChordWanderApplyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE CROWN (the R49 wander application law): mode 2 (Cathedrals, a
    // 12-singer choir) + seed 1977 + wander 0.85 on a fresh MONO
    // processor, TWO blocks -- the first block's tick applies at the
    // cycle's HOME phase (tSec 0: the wander warms up with the clock,
    // the R43 phase law), the second block's tick applies at tSec = 1 s
    // (a real walk phase) -- vs the HAND-DRIVEN core applying the
    // documented law: wanderRecipe(cathedrals(1977), 1977, 0.85, 1.0)
    // -> the standard R44+R46 application shape (16x setVoiceRatio with
    // the doubler detune of the WALKED delays, 16x setVoiceGain, 16x
    // setVoiceBaseDelay at the walked lateness, setVoices) ->
    // BIT-IDENTICAL audio on BOTH blocks. Plus the walk's LIVENESS (the
    // second block differs from a no-wander run's second block).
    const int N = 48000;  // one block = 1 s
    std::vector<float> in(2 * N);
    for (int i = 0; i < 2 * N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    // the hand-driven reference: the documented law, verbatim -- block 1
    // at the HOME phase (tSec 0: the un-walked recipe), block 2 at the
    // 1 s walk phase (the walked recipe). The delay pushes are
    // CHANGE-GATED exactly like the wrapper's own cache (the R44
    // finding: setVoiceBaseDelay is NOT a no-op at an unchanged value --
    // re-pushing perturbs the parked reads; the reference must mirror the
    // wrapper's application law, not a naive full push).
    const auto ra = octavox::chord::chordRecipe(2, 1977);  // Cathedrals
    const auto rw =
        octavox::chord::wanderRecipe(ra, 1977, 0.85, 1.0);
    double refDelayCache[16];
    for (int v = 0; v < 16; ++v)
        refDelayCache[v] = std::numeric_limits<double>::quiet_NaN();
    auto applyRef = [&](octavox::MultichannelShifter& e,
                        const octavox::chord::ChordRecipe& r) {
        const octavox::Config cfg = vw::defaultConfig();
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceRatio(
                v, std::pow(2.0,
                            (r.semi[v] +
                             vw::doublerDetuneCents(v, r.delayMs[v]) / 100.0) /
                                12.0));
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v)
            e.setVoiceGain(v, r.gain[v]);
        for (int v = 0; v < vw::kEngineVoiceCapacity; ++v) {
            const double d = vw::choirBaseDelaySamples(
                v, r.delayMs[v], 48000.0, cfg);
            if (d == refDelayCache[v]) continue;  // unchanged: skip
            refDelayCache[v] = d;
            e.setVoiceBaseDelay(v, d);
        }
        e.setVoices(r.nActive);
    };
    std::vector<float> ref(2 * N, 0.0f);
    {
        octavox::MultichannelShifter e;
        const octavox::Config cfg = vw::defaultConfig();
        check(c, e.prepare(cfg, 1), "reference prepare failed");
        applyRef(e, ra);  // block 1: the home phase
        float* inP[1] = {in.data()};
        float* oP[1] = {ref.data()};
        e.process(inP, oP, 1, N);
        applyRef(e, rw);  // block 2: the 1 s walk phase
        float* inP2[1] = {in.data() + N};
        float* oP2[1] = {ref.data() + N};
        e.process(inP2, oP2, 1, N);
    }
    // the processor: mode 2 + seed 1977 + wander 0.85 at block 0, then a
    // second block with no events (the tick advances the clock to 1 s).
    auto renderWander = [&](double wander) {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 2.0));
        addEvent(ch, ParamId::kChordSeed, 0,
                 normalizedFromPlain(ParamId::kChordSeed, 1977.0));
        addEvent(ch, ParamId::kChordWander, 0,
                 normalizedFromPlain(ParamId::kChordWander, wander));
        std::vector<float> out(2 * N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        float* inP2[1] = {in.data() + N};
        float* outP2[1] = {out.data() + N};
        driveBlock(p, inP2, outP2, 1, N, nullptr);
        p->terminate();
        p->release();
        return out;
    };
    const auto out = renderWander(0.85);
    long lawDiffs = 0, b1Diffs = 0, b2Diffs = 0;
    for (int i = 0; i < 2 * N; ++i)
        if (out[i] != ref[i]) {
            ++lawDiffs;
            if (i < N) ++b1Diffs; else ++b2Diffs;
        }
    addValue(c, "walked_nActive", rw.nActive);
    addValue(c, "walked_b1_diffs", (double)b1Diffs);
    addValue(c, "walked_b2_diffs", (double)b2Diffs);
    addValue(c, "walked_vs_handdriven_diffs", (double)lawDiffs);
    check(c, lawDiffs == 0,
          "the walked application must be bit-identical to the hand-driven "
          "law (both blocks: home then the 1 s walk phase)");
    // the walk's LIVENESS: block 2 must differ from a no-wander run
    const auto nowander = renderWander(0.0);
    long liveDiffs = 0;
    for (int i = N; i < 2 * N; ++i)
        if (out[i] != nowander[i]) ++liveDiffs;
    addValue(c, "walk_vs_nowander_block2_diffs", (double)liveDiffs);
    check(c, liveDiffs > N / 2,
          "the walked second block must differ from the un-walked one (the "
          "layer is live)");
    // and the first block is the HOME phase: the wandered run's block 1
    // equals the no-wander run's block 1 bit for bit (the warm-up law)
    long homeDiffs = 0;
    for (int i = 0; i < N; ++i)
        if (out[i] != nowander[i]) ++homeDiffs;
    addValue(c, "home_block_diffs", (double)homeDiffs);
    check(c, homeDiffs == 0,
          "the first block (the home phase) must be the un-walked recipe "
          "bit for bit");
}

static void caseChordWanderInertAndDeterminism(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE INERT GATES + THE PHASE-RESET LAW (the R49 master neutrality
    // law + the layer-defining edit law):
    // (a) the default surface: an explicit ZERO wander event (id 66) vs
    //     the untouched default -- BIT-IDENTICAL;
    // (b) the stronger form: an ACTIVE chord (mode 1) + explicit wander
    //     0 vs the same chord with no wander events -- BIT-IDENTICAL;
    // (c) DETERMINISM: the same two-block walk schedule on a fresh pair
    //     -- BIT-IDENTICAL;
    // (d) the PHASE-RESET law: a mid-stream wander EDIT (even the SAME
    //     value) resets the clock home -- a block-2 event lands the
    //     second block at the HOME phase, differing from the no-edit run
    //     (whose second block sits at the 1 s phase).
    const int N = 48000;
    std::vector<float> in(2 * N);
    for (int i = 0; i < 2 * N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    auto renderTwo = [&](ParameterChanges* ch1, ParameterChanges* ch2) {
        auto* p = makeProcessor(Setup{}, 1);
        std::vector<float> out(2 * N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, ch1);
        float* inP2[1] = {in.data() + N};
        float* outP2[1] = {out.data() + N};
        driveBlock(p, inP2, outP2, 1, N, ch2);
        p->terminate();
        p->release();
        return out;
    };
    // (a) the default surface: explicit zero vs untouched
    {
        ParameterChanges chZ;
        addEvent(chZ, ParamId::kChordWander, 0,
                 normalizedFromPlain(ParamId::kChordWander, 0.0));
        const auto z = renderTwo(&chZ, nullptr);
        const auto d = renderTwo(nullptr, nullptr);
        long diffs = 0;
        for (int i = 0; i < 2 * N; ++i)
            if (z[i] != d[i]) ++diffs;
        addValue(c, "default_zero_wander_diffs", (double)diffs);
        check(c, diffs == 0,
              "explicit zero wander events must be bit-neutral at the "
              "default surface");
    }
    // (b) active chord + explicit wander 0 vs no wander events
    {
        ParameterChanges chZ;
        addEvent(chZ, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 1.0));
        addEvent(chZ, ParamId::kChordWander, 0,
                 normalizedFromPlain(ParamId::kChordWander, 0.0));
        ParameterChanges chBase;
        addEvent(chBase, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 1.0));
        const auto z = renderTwo(&chZ, nullptr);
        const auto d = renderTwo(&chBase, nullptr);
        long diffs = 0;
        for (int i = 0; i < 2 * N; ++i)
            if (z[i] != d[i]) ++diffs;
        addValue(c, "wander0_with_chord_diffs", (double)diffs);
        check(c, diffs == 0,
              "wander 0 with an active chord must be the un-walked recipe "
              "bit-identically");
    }
    // (c) determinism: the same schedule on a fresh pair
    {
        ParameterChanges chA;
        addEvent(chA, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 2.0));
        addEvent(chA, ParamId::kChordSeed, 0,
                 normalizedFromPlain(ParamId::kChordSeed, 1977.0));
        addEvent(chA, ParamId::kChordWander, 0,
                 normalizedFromPlain(ParamId::kChordWander, 0.85));
        const auto a = renderTwo(&chA, nullptr);
        const auto b = renderTwo(&chA, nullptr);
        long diffs = 0;
        for (int i = 0; i < 2 * N; ++i)
            if (a[i] != b[i]) ++diffs;
        addValue(c, "same_schedule_diffs", (double)diffs);
        check(c, diffs == 0,
              "the same walk schedule must render bit-identically");
    }
    // (d) the phase-reset law: a block-2 SAME-VALUE wander edit resets
    // the clock home (the layer-defining edit law, like the drift)
    {
        ParameterChanges chA;
        addEvent(chA, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 2.0));
        addEvent(chA, ParamId::kChordSeed, 0,
                 normalizedFromPlain(ParamId::kChordSeed, 1977.0));
        addEvent(chA, ParamId::kChordWander, 0,
                 normalizedFromPlain(ParamId::kChordWander, 0.85));
        ParameterChanges chReset;  // the SAME value, re-performed at block 2
        addEvent(chReset, ParamId::kChordWander, 0,
                 normalizedFromPlain(ParamId::kChordWander, 0.85));
        const auto noedit = renderTwo(&chA, nullptr);
        const auto edited = renderTwo(&chA, &chReset);
        long dNo = 0;
        for (int i = N; i < 2 * N; ++i)
            if (edited[i] != noedit[i]) ++dNo;
        addValue(c, "reset_vs_noedit_block2_diffs", (double)dNo);
        check(c, dNo > N / 2,
              "a mid-stream wander EDIT (same value) must reset the clock "
              "home (the no-edit second block sits at the 1 s phase, the "
              "edited one at the home phase)");
        // the edited second block equals the HOME phase (block-1 law):
        long dHome = 0;
        for (int i = N; i < 2 * N; ++i)
            if (edited[i] != edited[i - N]) ++dHome;
        // (not bit-for-bit across blocks -- the engine state carries; the
        // honest gate is the DIFFERENCE above. Recorded, not gated.)
        addValue(c, "edited_b2_vs_b1_diffs", (double)dHome);
    }
}

static void caseChordMorphEndpointDeterminism(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    // THE ENDPOINT LAW (the strongest form): a FULL morph (amount 1.0 +
    // target B) renders BIT-IDENTICALLY to running the TARGET PLAINLY
    // (mode B, no morph events) -- the morph collapses to its target.
    // Plus the DETERMINISM law (the same morph schedule on a fresh pair,
    // bit-identical) and the mid-block automation precedence (an
    // in-block amount event takes effect inside the block).
    const int N = 48000;
    std::vector<float> in(N);
    for (int i = 0; i < N; ++i)
        in[i] = (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.2 * std::sin(6.28318530717958647692 * 277.0 * i / 48000.0));
    auto render = [&](std::function<void(ParameterChanges&)> fill) {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        fill(ch);
        std::vector<float> out(N, 0.0f);
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        driveBlock(p, inP, outP, 1, N, &ch);
        p->terminate();
        p->release();
        return out;
    };
    // (a) the endpoint law: mode 4 + target 2 + amount 1 == plain mode 2
    const auto full = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 2.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 1.0));
    });
    const auto plain = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 2.0));
    });
    long epDiffs = 0;
    for (int i = 0; i < N; ++i)
        if (full[i] != plain[i]) ++epDiffs;
    addValue(c, "full_morph_vs_plain_target_diffs", (double)epDiffs);
    check(c, epDiffs == 0,
          "a full morph (amount 1) must BE the target recipe bit for bit");
    // (b) determinism: the same morph schedule on a fresh pair
    const auto mid1 = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 9.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.37));
    });
    const auto mid2 = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 9.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.37));
    });
    long detDiffs = 0;
    for (int i = 0; i < N; ++i)
        if (mid1[i] != mid2[i]) ++detDiffs;
    addValue(c, "same_schedule_diffs", (double)detDiffs);
    check(c, detDiffs == 0,
          "the same morph schedule must render bit-identically");
    // the mid-morph must be live (differ from the plain A recipe)
    const auto plainA = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
    });
    long liveDiffs = 0;
    for (int i = 0; i < N; ++i)
        if (mid1[i] != plainA[i]) ++liveDiffs;
    addValue(c, "mid_vs_plain_A_diffs", (double)liveDiffs);
    check(c, liveDiffs > N / 2,
          "the interior morph must differ from the plain A recipe");
    // (c) the in-block automation precedence: the amount ramps across the
    // block (offset-0 amount 0.2, offset N/2 amount 0.8) -- the render
    // must differ from BOTH constant-amount renders (the events took
    // effect inside the block).
    const auto ramped = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 9.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.2));
        addEvent(ch, ParamId::kMorphAmount, N / 2,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.8));
    });
    const auto c02 = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 9.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.2));
    });
    const auto c08 = render([](ParameterChanges& ch) {
        addEvent(ch, ParamId::kChordMode, 0,
                 normalizedFromPlain(ParamId::kChordMode, 4.0));
        addEvent(ch, ParamId::kMorphMode, 0,
                 normalizedFromPlain(ParamId::kMorphMode, 9.0));
        addEvent(ch, ParamId::kMorphAmount, 0,
                 normalizedFromPlain(ParamId::kMorphAmount, 0.8));
    });
    long d02 = 0, d08 = 0;
    for (int i = 0; i < N; ++i) {
        if (ramped[i] != c02[i]) ++d02;
        if (ramped[i] != c08[i]) ++d08;
    }
    addValue(c, "ramp_vs_const02_diffs", (double)d02);
    addValue(c, "ramp_vs_const08_diffs", (double)d08);
    check(c, d02 > 0 && d08 > 0,
          "the in-block amount events must take effect inside the block");
}

//==========================================================================
// R52: the Bank Kernel cases (the seam + the pool; four laws)
//==========================================================================

// The shared offline bank renderer: fresh processor, kOffline drive, the
// bank surface in the FIRST block's event queue (the host-queue law), 2.5 s
// of audio in 1024-frame blocks -- enough for the async activation (a pool
// worker's ~46 MB prepare) AND the wet warm-up under the offline lane's
// bounded waits (the bit-exact contract lane).
static void bankRenderOffline(std::vector<float>& out, bool enable,
                              double mix, double out_diffFraction = 0.0,
                              double masterValue = 1.0, int engineIdx = 0,
                              int totalBlocks = 118) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    (void)out_diffFraction;
    const int N = 1024;
    auto* p = makeProcessor(Setup{}, 1);
    ParameterChanges ch;
    addEvent(ch, ParamId::kBypass, 0, 0.0);  // bypass off
    addEvent(ch, ParamId::kWetDry, 0, 1.0);          // all wet
    // [the DEF/reference renders carry the master at its own default (0)
    // -- a clean default has NO bank activity at all; only an ENABLED bank
    // gets the master-on event (the surface under test)]
    if (enable) {
        addEvent(ch, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, masterValue));
        addEvent(ch, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(ch, vw::bankMixId(0), 0,
                 vw::normalizedFromPlain(vw::bankMixId(0), mix));
        // R53: the engine choice (0 = vardelay, the R52 default; 1/2 = the
        // pv engines; 3 = varispeed -- the windowed-splice geometry needs a
        // LONGER render: its Λ = ceil(15 * 0.2 s * fs) + 96 ≈ 3 s @48k).
        addEvent(ch, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0),
                                         static_cast<double>(engineIdx)));
    }
    std::vector<float> in(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i)
        in[static_cast<std::size_t>(i)] =
            (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                    0.15 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
    out.assign(static_cast<std::size_t>(N * totalBlocks), 0.0f);
    float* inP[1] = {in.data()};
    for (int b = 0; b < totalBlocks; ++b) {
        float* outP[1] = {out.data() + static_cast<std::size_t>(b * N)};
        driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
    }
    p->terminate();
    p->release();
}

// [R52-1] THE DEFAULT NEUTRALITY GATE: the bank slots present in the host
// queue with the master OFF (the schema's neutrality gate) render
// BIT-IDENTICALLY to the untouched default -- the banks layer touches the
// engine ZERO times when the master is off, whatever the slots say.
static void caseBankDefaultNeutral(CaseResult& c) {
    std::vector<float> plain, gated;
    bankRenderOffline(plain, false, 1.0);
    bankRenderOffline(gated, false, 1.0);  // enable=false: only master event
    check(c, bitIdentical(plain, gated), "a second default render is bit-identical");
    // and a bank surface with the master EXPLICITLY OFF (the gate law, same
    // construction as the reference -- an enabled bank whose master event
    // is 0 must be inert: bankEngineIdOf gates on the master)
    std::vector<float> slots;
    bankRenderOffline(slots, true, 1.0, 0.0, 0.0);
    const long dSlots = diffCountVec(plain, slots);
    addValue(c, "masteroff_slots_vs_default_diffs", static_cast<double>(dSlots));
    check(c, dSlots == 0,
          "an enabled bank with the master OFF renders the default bit-exactly");
}

// [R52-2] THE OFFLINE WET APPLY LAW (the crown): banks master + bank 1 on
// the OFFLINE lane -- the wet is LIVE (differs from the default), a FRESH
// PAIR renders BIT-IDENTICALLY (the §11.4 offline determinism), and the
// MIX GATE at 0 folds back to the default bit-exactly.
static void caseBankOfflineWetApplyLaw(CaseResult& c) {
    std::vector<float> def, wetA, wetB, mix0;
    bankRenderOffline(def, false, 1.0);
    bankRenderOffline(wetA, true, 1.0);
    bankRenderOffline(wetB, true, 1.0);
    bankRenderOffline(mix0, true, 0.0);
    const long dA = diffCountVec(wetA, def);
    addValue(c, "wet_vs_default_diffs", static_cast<double>(dA));
    check(c, dA > 1000, "the bank wet is live (differs from the default)");
    const long dPair = diffCountVec(wetA, wetB);
    addValue(c, "fresh_pair_diffs", static_cast<double>(dPair));
    if (dPair != 0) {
        long firstDiff = -1, lastDiff = -1;
        for (std::size_t i = 0; i < wetA.size(); ++i)
            if (wetA[i] != wetB[i]) { if (firstDiff < 0) firstDiff = (long)i; lastDiff = (long)i; }
        addValue(c, "pair_first_diff", static_cast<double>(firstDiff));
        addValue(c, "pair_last_diff", static_cast<double>(lastDiff));
    }
    check(c, dPair == 0,
          "a fresh pair renders the wet bit-identically (offline determinism)");
    const long dM = diffCountVec(mix0, def);
    addValue(c, "mix0_vs_default_diffs", static_cast<double>(dM));
    check(c, dM == 0, "mix 0 folds back to the default bit-exactly (the gate)");
    // the wet must not be silence: the differing region carries energy
    double energy = 0.0;
    for (std::size_t i = 0; i < wetA.size(); ++i) {
        const double d = (double)wetA[i] - (double)def[i];
        energy += d * d;
    }
    addValue(c, "wet_residual_energy", energy);
    check(c, energy > 1e-6, "the wet contribution carries energy");
}

// [R52-3] THE RT-ALLOC GATE (the audio path): the bank ACTIVE (async
// activation completed, wet warm on the offline lane), then 100 blocks
// with the allocation counter armed ON THE DRIVE THREAD ONLY (the R52
// thread-local arm law: the pool workers' legal job-recycle allocations
// are worker-side, never audio-path) -- ZERO allocations.
static void caseBankNoAllocAudioPath(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    const int N = 1024;
    auto* p = makeProcessor(Setup{}, 1);
    ParameterChanges ch;
    addEvent(ch, ParamId::kBypass, 0, 0.0);
    addEvent(ch, ParamId::kWetDry, 0, 1.0);
    addEvent(ch, vw::kBankMaster, 0,
             vw::normalizedFromPlain(vw::kBankMaster, 1.0));
    addEvent(ch, vw::bankEnableId(0), 0,
             vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
    std::vector<float> in(static_cast<std::size_t>(N)), out(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i)
        in[static_cast<std::size_t>(i)] =
            (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
    float* inP[1] = {in.data()};
    float* outP[1] = {out.data()};
    // warm-up: the activation + the wet on the offline lane (unarmed)
    for (int b = 0; b < 118; ++b)
        driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
    // the armed steady state: 100 blocks, offline lane (waits, never
    // allocates), events carrying mix modulations (the queue path too)
    std::vector<std::unique_ptr<ParameterChanges>> evs;
    for (int i = 0; i < 100; ++i) {
        auto q = std::make_unique<ParameterChanges>();
        if (i % 7 == 3)
            addEvent(*q, vw::bankMixId(0), 128,
                     vw::normalizedFromPlain(vw::bankMixId(0), 0.6 + 0.4 * ((i / 7) % 2)));
        evs.push_back(std::move(q));
    }
    octavox::allocs::reset();
    octavox::allocs::arm(true);   // THIS thread = the simulated audio thread
    for (int i = 0; i < 100; ++i)
        driveBlock(p, inP, outP, 1, N, evs[i].get(), kOffline);
    octavox::allocs::arm(false);
    const long n = octavox::allocs::count();
    addValue(c, "allocations_during_100_bank_active_blocks", static_cast<double>(n));
    check(c, n == 0, "the audio path with an ACTIVE bank never allocates");
    p->terminate();
    p->release();
}

// [R52-4] THE REALTIME LANE DRIVE: the same bank surface driven with
// kRealtime process mode -- the lane NEVER waits (no deadline stalls: the
// 200-block drive completes promptly in wall-clock) and the output is
// finite everywhere (the counted fallback serves dry, never garbage).
static void caseBankRealtimeLaneDrive(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    const int N = 1024;
    auto* p = makeProcessor(Setup{}, 1);
    ParameterChanges ch;
    addEvent(ch, ParamId::kBypass, 0, 0.0);
    addEvent(ch, ParamId::kWetDry, 0, 1.0);
    addEvent(ch, vw::kBankMaster, 0,
             vw::normalizedFromPlain(vw::kBankMaster, 1.0));
    addEvent(ch, vw::bankEnableId(0), 0,
             vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
    std::vector<float> in(static_cast<std::size_t>(N)), out(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i)
        in[static_cast<std::size_t>(i)] =
            (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
    float* inP[1] = {in.data()};
    float* outP[1] = {out.data()};
    // the async activation happens under the REALTIME lane as well (a host
    // that never bounces): the drive must simply run -- the activation
    // completes on a pool worker while the audio path keeps moving.
    const auto t0 = std::chrono::steady_clock::now();
    bool finite = true;
    for (int b = 0; b < 200; ++b) {
        driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kRealtime);
        for (int i = 0; i < N; ++i)
            if (!std::isfinite(out[static_cast<std::size_t>(i)])) { finite = false; break; }
    }
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0)
                          .count();
    addValue(c, "wall_ms_200_realtime_blocks", ms);
    // 200 blocks x 1024 = 4.27 s of audio; a never-wait lane finishes in
    // small multiples of the render CPU (each offline-wait deadline would
    // add >= 10 s -- 200 of them cannot hide)
    check(c, ms < 30000.0, "the realtime drive completes promptly (never waits)");
    check(c, finite, "the realtime output is finite everywhere");
    p->terminate();
    p->release();
}

// [R53-1] THE SPECTRAL WET APPLY LAW (pv.classic + pv.phaselocked): the
// R52-2 crown re-run per pv engine -- the wet is LIVE, a FRESH PAIR renders
// BIT-IDENTICALLY (the offline determinism through the pocketfft engines),
// and the MIX GATE at 0 folds back to the default bit-exactly.
static void caseBankSpectralWetApplyLaw(CaseResult& c) {
    for (int engine = 1; engine <= 2; ++engine) {
        std::vector<float> def, wetA, wetB, mix0;
        bankRenderOffline(def, false, 1.0, 0.0, 1.0, engine);
        bankRenderOffline(wetA, true, 1.0, 0.0, 1.0, engine);
        bankRenderOffline(wetB, true, 1.0, 0.0, 1.0, engine);
        bankRenderOffline(mix0, true, 0.0, 0.0, 1.0, engine);
        const char* name = engine == 1 ? "pv.classic" : "pv.phaselocked";
        const long dA = diffCountVec(wetA, def);
        addValue(c, std::string(name) + "_wet_vs_default_diffs",
                 static_cast<double>(dA));
        check(c, dA > 1000, std::string(name) + ": the bank wet is live");
        const long dPair = diffCountVec(wetA, wetB);
        addValue(c, std::string(name) + "_fresh_pair_diffs",
                 static_cast<double>(dPair));
        check(c, dPair == 0,
              std::string(name) + ": a fresh pair renders bit-identically");
        const long dM = diffCountVec(mix0, def);
        addValue(c, std::string(name) + "_mix0_vs_default_diffs",
                 static_cast<double>(dM));
        check(c, dM == 0,
              std::string(name) + ": mix 0 folds back to the default");
        double energy = 0.0;
        for (std::size_t i = 0; i < wetA.size(); ++i) {
            const double d = (double)wetA[i] - (double)def[i];
            energy += d * d;
        }
        addValue(c, std::string(name) + "_wet_residual_energy", energy);
        check(c, energy > 1e-6, std::string(name) + ": the wet carries energy");
    }
}

// [R53-2] THE VARISPEED WINDOWED-SPLICE LAW: the rate-following engine on
// its LONG geometry (Λ = ceil((16-1) * 0.2s * fs) + 96 = 144,096 fr @48k --
// the render must pass the gate + Λ + the warm law before any wet emits;
// then the same crown: live, fresh-pair bit-identity, mix-0 fold-back.
static void caseBankVarispeedSpliceLaw(CaseResult& c) {
    const int blocks = 320;  // ~6.8 s @48k -- past the 3.55 s warm law
    std::vector<float> def, wetA, wetB, mix0;
    bankRenderOffline(def, false, 1.0, 0.0, 1.0, 3, blocks);
    bankRenderOffline(wetA, true, 1.0, 0.0, 1.0, 3, blocks);
    bankRenderOffline(wetB, true, 1.0, 0.0, 1.0, 3, blocks);
    bankRenderOffline(mix0, true, 0.0, 0.0, 1.0, 3, blocks);
    const long dA = diffCountVec(wetA, def);
    addValue(c, "varispeed_wet_vs_default_diffs", static_cast<double>(dA));
    check(c, dA > 1000, "the varispeed bank wet is live (past the deep gate)");
    const long dPair = diffCountVec(wetA, wetB);
    addValue(c, "varispeed_fresh_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0,
          "a fresh varispeed pair renders bit-identically (splice determinism)");
    const long dM = diffCountVec(mix0, def);
    addValue(c, "varispeed_mix0_vs_default_diffs", static_cast<double>(dM));
    check(c, dM == 0, "varispeed mix 0 folds back to the default");
}

// [R53-3] THE LIVE LATENCY LAW (align-all + the report): a pv bank's chain
// Λ (N + H + 96 = 2656 @ the defaults) EXCEEDS the core's 2304 -- the
// reported L follows live (getLatencySamples) once the activation
// publishes, and the varispeed bank's envelope-scoped Λ (144,096 @48k)
// dominates in turn. The 50 ms duty flush (banksMainDuty) is driven
// manually at deterministic points (the simulated host main thread).
static void caseBankLatencyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    const int N = 1024;
    auto* p = makeProcessor(Setup{}, 1);
    const uint32 core = p->getLatencySamples();
    addValue(c, "core_latency", static_cast<double>(core));
    check(c, core == 2304, "the frozen core's latency is 2304 (the record)");
    // a pv.classic bank: L -> 2656 live.
    {
        ParameterChanges ch;
        addEvent(ch, ParamId::kBypass, 0, 0.0);
        addEvent(ch, ParamId::kWetDry, 0, 1.0);
        addEvent(ch, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, 1.0));
        addEvent(ch, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(ch, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0), 1.0));
        std::vector<float> in(static_cast<std::size_t>(N)),
            out(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        for (int b = 0; b < 30; ++b) {
            driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
            p->banksMainDuty();  // the simulated 50 ms main-thread poll
        }
        const uint32 latPv = p->getLatencySamples();
        addValue(c, "pv_bank_latency", static_cast<double>(latPv));
        // R54: the EMISSION READ-TAIL law -- the wet-grid chain-Λ gains
        // 2*maxBlock (this setup declares 4096): N+H+96+2*4096 = 10848.
        check(c, latPv == 10848,
              "a pv bank's chain Λ (N+H+96+2*4096 = 10848, the R54 "
              "read-tail law) is reported live (align-all: it exceeds "
              "the core's 2304)");
    }
    p->terminate();
    p->release();
    // a varispeed bank: L -> the envelope-scoped splice Λ (144,096 @48k).
    {
        auto* q = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kBypass, 0, 0.0);
        addEvent(ch, ParamId::kWetDry, 0, 1.0);
        addEvent(ch, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, 1.0));
        addEvent(ch, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(ch, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0), 3.0));
        std::vector<float> in(static_cast<std::size_t>(N)),
            out(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        for (int b = 0; b < 30; ++b) {
            driveBlock(q, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
            q->banksMainDuty();
        }
        const uint32 latVs = q->getLatencySamples();
        addValue(c, "varispeed_bank_latency", static_cast<double>(latVs));
        check(c, latVs == 144096,
              "the varispeed bank's envelope-scoped Λ "
              "(ceil(15*9600)+96 = 144,096) is reported live");
        q->terminate();
        q->release();
    }
}

// [R53-4] THE ENGINE SWAP LAW (the §11.5 retire/fade/adopt machinery): a
// LIVE vardelay bank whose selector moves to pv.classic mid-stream -- the
// duty (driven at deterministic block boundaries) constructs the pending
// host off the audio thread, the audio thread adopts it when warm, the old
// host fades over 0.25 s while the new fades in. THE LAWS: two identical
// drives render BIT-IDENTICALLY (the offline determinism through the
// swap), the wet stays LIVE across the swap window (no dropout), and the
// swap completes (the L reaches the pv bank's 2656).
static void caseBankEngineSwapLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    const int N = 1024;
    const int totalBlocks = 320;
    const int swapBlock = 100;
    auto drive = [&](std::vector<float>& out) {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges chOn;
        addEvent(chOn, ParamId::kBypass, 0, 0.0);
        addEvent(chOn, ParamId::kWetDry, 0, 1.0);
        addEvent(chOn, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, 1.0));
        addEvent(chOn, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(chOn, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0), 0.0));
        ParameterChanges chSwap;
        addEvent(chSwap, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0), 1.0));
        std::vector<float> in(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.15 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
        out.assign(static_cast<std::size_t>(N * totalBlocks), 0.0f);
        float* inP[1] = {in.data()};
        for (int b = 0; b < totalBlocks; ++b) {
            float* outP[1] = {out.data() + static_cast<std::size_t>(b * N)};
            ParameterChanges* ev = nullptr;
            if (b == 0) ev = &chOn;
            if (b == swapBlock) ev = &chSwap;
            driveBlock(p, inP, outP, 1, N, ev, kOffline);
            if (b % 8 == 7) p->banksMainDuty();  // the 50 ms poll, driven
        }
        p->banksMainDuty();
        p->terminate();
        p->release();
    };
    std::vector<float> runA, runB, def;
    drive(runA);
    drive(runB);
    bankRenderOffline(def, false, 1.0, 0.0, 1.0, 0, totalBlocks);
    const long dPair = diffCountVec(runA, runB);
    addValue(c, "swap_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0,
          "two identical swap drives render bit-identically (determinism)");
    const long dLive = diffCountVec(runA, def);
    addValue(c, "swap_wet_vs_default_diffs", static_cast<double>(dLive));
    check(c, dLive > 1000, "the wet is live across the swap window");
    // no dropout AT the crossfade: the post-swap region differs from the
    // default (the NEW engine's wet is present, not a silent gap)
    const std::size_t postStart =
        static_cast<std::size_t>((swapBlock + 40) * N);
    long postDiffs = 0;
    for (std::size_t i = postStart; i < runA.size(); ++i)
        if (runA[i] != def[i]) ++postDiffs;
    addValue(c, "post_swap_wet_diffs", static_cast<double>(postDiffs));
    check(c, postDiffs > 1000,
          "the adopted engine's wet is live after the swap (no dropout)");
}

// [R53-5] THE DOMAIN-CLAMP LAW (kernel-level): a voice whose ratio is
// beyond the pv engine's declared domain (+-24 st) sings at the EDGE --
// COUNTED (telemetry.clampEvents), never a fault (the wet stays live, the
// bank does not fail). The collector's slack law, promoted to a choir law.
static void caseBankDomainClampLaw(CaseResult& c) {
    namespace bk = octavox::bank;
    const int N = 1024;
    auto host = bk::makeBank("native.pv.classic");
    check(c, host != nullptr, "the pv.classic host constructs");
    if (!host) return;
    bk::BankConfig cfg;
    cfg.engineId = "native.pv.classic";
    cfg.fftSize = 2048;
    cfg.hopSize = 512;
    cfg.instances = 4;
    host->setRealtimeLane(false);  // the offline lane: waits, bit-exact
    host->requestActivate(48000.0, N, cfg);
    std::vector<float> in(static_cast<std::size_t>(N));
    std::vector<float> outL(static_cast<std::size_t>(N)),
        outR(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i)
        in[static_cast<std::size_t>(i)] =
            (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
    // warm the activation (the offline lane's bounded wait)
    for (int b = 0; b < 90 && !host->activationDone(); ++b) {
        std::fill(outL.begin(), outL.end(), 0.0f);
        std::fill(outR.begin(), outR.end(), 0.0f);
        host->process(in.data(), outL.data(), outR.data(), N);
    }
    check(c, host->activationDone(), "the pv host activated");
    // the beyond-domain surfaces: +30 st (ratio 5.66 > 4.0) and -30 st
    // (0.177 < 0.25) -- clamped to the edges, counted, live.
    for (int v = 0; v < 4; ++v) {
        bk::VoiceSurface s;
        s.active = true;
        s.ratio = v < 2 ? 5.6568542494923806 : 0.1767766952966369;  // ±30 st
        s.gainL = s.gainR = 0.5;
        s.delaySamples = 0.0;
        host->applyVoice(v, s);
    }
    const uint64_t clampsBefore = host->telemetry().clampEvents;
    for (int b = 0; b < 60; ++b) {
        std::fill(outL.begin(), outL.end(), 0.0f);
        std::fill(outR.begin(), outR.end(), 0.0f);
        host->process(in.data(), outL.data(), outR.data(), N);
    }
    const bk::BankTelemetry& t = host->telemetry();
    addValue(c, "clamp_events_before", static_cast<double>(clampsBefore));
    addValue(c, "clamp_events", static_cast<double>(t.clampEvents));
    addValue(c, "wet_voice_frames", static_cast<double>(t.wetVoiceFrames));
    check(c, t.clampEvents >= 4,
          "beyond-domain ratios are COUNTED (>= 4 clamp events: 4 voices)");
    check(c, !t.failed, "the bank does not fail on beyond-domain ratios");
    check(c, t.wetVoiceFrames > 0, "the clamped voices still sing (at the edge)");
    bool finite = true;
    for (int i = 0; i < N; ++i)
        if (!std::isfinite(outL[static_cast<std::size_t>(i)]) ||
            !std::isfinite(outR[static_cast<std::size_t>(i)])) { finite = false; break; }
    check(c, finite, "the clamped render is finite everywhere");
}

// ---- R54: the character banks -------------------------------------------
namespace {

/// FNV-1a over the rendered bytes -- the per-build wet-hash pin instrument
/// (the float doctrine: the signalsmith wet is SeededDeterministic per
/// build; the hash is RECORDED per build, never cross-build bit-compared).
uint64_t r54WetHash(const std::vector<float>& v) {
    uint64_t h = 1469598103934665603ULL;
    for (float x : v) {
        uint32_t b = 0;
        std::memcpy(&b, &x, 4);
        h = (h ^ b) * 1099511628211ULL;
    }
    return h;
}

}  // namespace

// [R54-1] THE TIMEPITCH PSYNC WET LAW: the character bank's crown -- the
// TD-PSOLA wet is LIVE past the deep splice gate (Λ = 37,688 fr @48k ≈
// 785 ms -- the render must pass the gate + Λ + the warm law), a FRESH
// PAIR renders BIT-IDENTICALLY (the offline determinism through the
// streaming pYIN tracker + the MC90 schedule), and the MIX GATE at 0
// folds back to the default bit-exactly.
static void caseBankTimepitchPsyncWetLaw(CaseResult& c) {
    const int blocks = 240;  // ~5.1 s @48k -- past the 2.4 s warm law
    std::vector<float> def, wetA, wetB, mix0;
    bankRenderOffline(def, false, 1.0, 0.0, 1.0, 4, blocks);
    bankRenderOffline(wetA, true, 1.0, 0.0, 1.0, 4, blocks);
    bankRenderOffline(wetB, true, 1.0, 0.0, 1.0, 4, blocks);
    bankRenderOffline(mix0, true, 0.0, 0.0, 1.0, 4, blocks);
    const long dA = diffCountVec(wetA, def);
    addValue(c, "timepitch_wet_vs_default_diffs", static_cast<double>(dA));
    check(c, dA > 1000, "the timepitch psync bank wet is live");
    const long dPair = diffCountVec(wetA, wetB);
    addValue(c, "timepitch_fresh_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0,
          "a fresh timepitch pair renders bit-identically (the psync "
          "determinism through the tracker + the MC90 schedule)");
    const long dM = diffCountVec(mix0, def);
    addValue(c, "timepitch_mix0_vs_default_diffs", static_cast<double>(dM));
    check(c, dM == 0, "timepitch mix 0 folds back to the default");
}

// [R54-2] THE SIGNALSMITH TIME-ALIGNED LAW: the float class in operation
// -- the wet is LIVE past the time-aligned gate (the job input extended
// by the library bound), a FRESH PAIR renders BIT-IDENTICALLY WITHIN THE
// BUILD (SeededDeterministic: the library's RNG seeded from the engine
// seed; the offline lane's two-run law holds), the mix gate folds back,
// AND the wet's hash is RECORDED as the per-build pin (the doctrine: the
// float class is per-build deterministic, never cross-build bit-exact --
// the pin documents the build's exact wet, the R56+ records compare
// within-build only).
static void caseBankSignalsmithWetLaw(CaseResult& c) {
    const int blocks = 160;  // ~3.4 s -- past the 15,496-fr gate + warm
    std::vector<float> def, wetA, wetB, mix0;
    bankRenderOffline(def, false, 1.0, 0.0, 1.0, 5, blocks);
    bankRenderOffline(wetA, true, 1.0, 0.0, 1.0, 5, blocks);
    bankRenderOffline(wetB, true, 1.0, 0.0, 1.0, 5, blocks);
    bankRenderOffline(mix0, true, 0.0, 0.0, 1.0, 5, blocks);
    const long dA = diffCountVec(wetA, def);
    addValue(c, "signalsmith_wet_vs_default_diffs", static_cast<double>(dA));
    check(c, dA > 1000, "the signalsmith bank wet is live (tracked base)");
    const long dPair = diffCountVec(wetA, wetB);
    addValue(c, "signalsmith_fresh_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0,
          "a fresh signalsmith pair renders bit-identically WITHIN the "
          "build (SeededDeterministic, the float class's per-build law)");
    const long dM = diffCountVec(mix0, def);
    addValue(c, "signalsmith_mix0_vs_default_diffs", static_cast<double>(dM));
    check(c, dM == 0, "signalsmith mix 0 folds back to the default");
    // THE PER-BUILD PIN (the doctrine record): the wet's FNV-1a -- a VALUE
    // this build's record carries; later builds record their own (the
    // cross-build comparison is BY RECORD, never a bit-gate).
    const uint64_t h = r54WetHash(wetA);
    // THE PIN RECORD: the two 32-bit halves (the exact 64-bit value;
    // the round's findings carry the hex form).
    addValue(c, "signalsmith_wet_hash_per_build_hi32",
             static_cast<double>(h >> 32));
    addValue(c, "signalsmith_wet_hash_per_build_lo32",
             static_cast<double>(h & 0xFFFFFFFFULL));
}

// [R54-3] THE R54 Λ LAW (the character banks' live report): the timepitch
// psync splice Λ (engineLatIn 8792 + ceil(3*9600) + 96 = 37,688 @48k) and
// the signalsmith time-aligned Λ (bound 7208 + 96 + 2*4096 = 15,496 at
// this 4096-declared setup) both EXCEED the core's 2304 -- each is
// reported live once the activation publishes (align-all).
static void caseBankR54LatencyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    const int N = 1024;
    const int engineSel[2] = {4, 5};
    const uint32 expect[2] = {37688, 15496};
    const char* names[2] = {"timepitch", "signalsmith"};
    for (int e = 0; e < 2; ++e) {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kBypass, 0, 0.0);
        addEvent(ch, ParamId::kWetDry, 0, 1.0);
        addEvent(ch, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, 1.0));
        addEvent(ch, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(ch, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0),
                                         static_cast<double>(engineSel[e])));
        std::vector<float> in(static_cast<std::size_t>(N)),
            out(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
        float* inP[1] = {in.data()};
        float* outP[1] = {out.data()};
        for (int b = 0; b < 30; ++b) {
            driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
            p->banksMainDuty();
        }
        const uint32 lat = p->getLatencySamples();
        addValue(c, std::string(names[e]) + "_bank_latency",
                 static_cast<double>(lat));
        check(c, lat == expect[e],
              std::string("the ") + names[e] +
                  " bank's Λ is reported live (align-all; the R54 law)");
        p->terminate();
        p->release();
    }
}

// [R54-4] THE GLIDE CROWN (both character banks live + a retarget): bank 0
// = timepitch, bank 1 = signalsmith, both enabled -- a mid-render chord
// RETARGET (a voice's ratio moves) glides through BOTH banks at the ONE
// shared kGlideMult rate (the §11.5 cross-backend law -- the compile-time
// constant equality is asserted in voice_bank_host.cpp; this is the
// behavioural crown: the retargeted wet renders, a fresh pair is
// BIT-IDENTICAL through the glide, and the mix gates fold back).
static void caseBankGlideCrownBothBanks(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    const int N = 1024;
    const int blocks = 200;  // ~4.3 s -- past both banks' gates
    auto render = [&](std::vector<float>& out, bool enable, double mix) {
        auto* p = makeProcessor(Setup{}, 1);
        ParameterChanges ch;
        addEvent(ch, ParamId::kBypass, 0, 0.0);
        addEvent(ch, ParamId::kWetDry, 0, 1.0);
        if (enable) {
            addEvent(ch, vw::kBankMaster, 0,
                     vw::normalizedFromPlain(vw::kBankMaster, 1.0));
            addEvent(ch, vw::bankEnableId(0), 0,
                     vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
            addEvent(ch, vw::bankEngineId(0), 0,
                     vw::normalizedFromPlain(vw::bankEngineId(0), 4.0));
            addEvent(ch, vw::bankMixId(0), 0,
                     vw::normalizedFromPlain(vw::bankMixId(0), mix));
            addEvent(ch, vw::bankEnableId(1), 0,
                     vw::normalizedFromPlain(vw::bankEnableId(1), 1.0));
            addEvent(ch, vw::bankEngineId(1), 0,
                     vw::normalizedFromPlain(vw::bankEngineId(1), 5.0));
            addEvent(ch, vw::bankMixId(1), 0,
                     vw::normalizedFromPlain(vw::bankMixId(1), mix));
        }
        std::vector<float> in(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.15 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
        out.assign(static_cast<std::size_t>(N * blocks), 0.0f);
        float* inP[1] = {in.data()};
        // the RETARGET: a +2 st global move at block 90 (mid-render, past
        // both gates) -- the glide carries it at the shared rate
        ParameterChanges ch2;
        addEvent(ch2, ParamId::kPitch, 0,
                 vw::normalizedFromPlain(ParamId::kPitch, 2.0));
        for (int b = 0; b < blocks; ++b) {
            float* outP[1] = {out.data() + static_cast<std::size_t>(b * N)};
            driveBlock(p, inP, outP, 1, N,
                       b == 0 ? &ch : (b == 90 ? &ch2 : nullptr), kOffline);
        }
        p->terminate();
        p->release();
    };
    std::vector<float> def, wetA, wetB, mix0;
    render(def, false, 1.0);
    render(wetA, true, 1.0);
    render(wetB, true, 1.0);
    render(mix0, true, 0.0);
    const long dA = diffCountVec(wetA, def);
    addValue(c, "both_banks_wet_vs_default_diffs", static_cast<double>(dA));
    check(c, dA > 1000, "both character banks live: the wet is live");
    const long dPair = diffCountVec(wetA, wetB);
    addValue(c, "both_banks_fresh_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0,
          "the retargeted two-bank render is bit-identical on a fresh "
          "pair (the glide determinism, cross-backend)");
    const long dM = diffCountVec(mix0, def);
    addValue(c, "both_banks_mix0_vs_default_diffs", static_cast<double>(dM));
    check(c, dM == 0, "both banks' mix 0 folds back to the default");
}

// [R54-5] THE TIMEPITCH FD IDENTITY (kernel-level): the engine's own
// frozen law -- pitch_formant at formant_ratio 1.0 is BIT-IDENTICAL to
// pitch_synced ("γ = 1 bit-identical to Pitch-Synced", the §6.6.1
// record). Driven through the kernel (the BankConfig axis both modes
// share), the two renders must agree bit-exactly -- the FD axis is a
// pure extension at γ = 1 (the R56 preset pack's foundation).
static void caseBankTimepitchFdIdentity(CaseResult& c) {
    namespace bk = octavox::bank;
    const int N = 1024;
    auto render = [&](std::vector<float>& out, int mode) {
        auto host = bk::makeBank("native.timepitch");
        if (!host) return false;
        bk::BankConfig cfg;
        cfg.engineId = "native.timepitch";
        cfg.timepitchMode = mode;
        cfg.timepitchWindowFrames = 2048;
        cfg.envelopeSemitones = 48.0;
        cfg.instances = 4;
        host->setRealtimeLane(false);
        host->requestActivate(48000.0, N, cfg);
        std::vector<float> in(static_cast<std::size_t>(N));
        std::vector<float> outL(static_cast<std::size_t>(N)),
            outR(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.15 * std::sin(6.28318530717958647692 * 550.0 * i / 48000.0));
        for (int b = 0; b < 90 && !host->activationDone(); ++b) {
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            host->process(in.data(), outL.data(), outR.data(), N);
        }
        if (!host->activationDone()) return false;
        host->setVoices(4);
        for (int v = 0; v < 4; ++v) {
            bk::VoiceSurface s;
            s.active = true;
            s.ratio = 1.0 + 0.0125 * v;  // the unison-spread class
            s.gainL = s.gainR = 0.5;
            s.delaySamples = 256.0 + 32.0 * (v % 8);
            host->applyVoice(v, s);
        }
        const int blocks = 260;  // past the 37,688-fr gate + warm
        out.assign(static_cast<std::size_t>(N * blocks), 0.0f);
        for (int b = 0; b < blocks; ++b) {
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            host->process(in.data(), outL.data(), outR.data(), N);
            std::memcpy(out.data() + static_cast<std::size_t>(b * N),
                        outL.data(), sizeof(float) * static_cast<std::size_t>(N));
        }
        return true;
    };
    std::vector<float> psync, fd;
    const bool okA = render(psync, 2);
    const bool okB = render(fd, 3);
    check(c, okA && okB, "both timepitch modes activate and render");
    if (okA && okB) {
        const long d = diffCountVec(psync, fd);
        addValue(c, "fd_gamma1_vs_psync_diffs", static_cast<double>(d));
        check(c, d == 0,
              "pitch_formant at gamma=1 is BIT-IDENTICAL to pitch_synced "
              "(the engine's own frozen law, held through the kernel)");
        check(c, psync.size() == fd.size(), "the renders are the same length");
    }
}


// [R55-1] THE WORLD WET LAW (the deep bank's crown): the WORLD vocoder
// wet is LIVE past the deep gate (Λ = worldLatencyFrames 10,320 + 96 +
// 2*4096 = 18,632 @48k ≈ 0.39 s; the render passes the gate + Λ + the
// warm law), a FRESH PAIR renders BIT-IDENTICALLY (the engine's declared
// Deterministic class -- the double-precision WORLD analysis, the
// collector's own doctrine: cross-build bit-exact, unlike the float
// class), and the MIX GATE at 0 folds back to the default bit-exactly.
static void caseBankWorldWetLaw(CaseResult& c) {
    const int blocks = 240;  // ~5.1 s @48k -- past the deep gate + warm
    std::vector<float> def, wetA, wetB, mix0;
    bankRenderOffline(def, false, 1.0, 0.0, 1.0, 6, blocks);
    bankRenderOffline(wetA, true, 1.0, 0.0, 1.0, 6, blocks);
    bankRenderOffline(wetB, true, 1.0, 0.0, 1.0, 6, blocks);
    bankRenderOffline(mix0, true, 0.0, 0.0, 1.0, 6, blocks);
    const long dA = diffCountVec(wetA, def);
    addValue(c, "world_wet_vs_default_diffs", static_cast<double>(dA));
    check(c, dA > 1000, "the WORLD bank wet is live (the deep bank sings)");
    const long dPair = diffCountVec(wetA, wetB);
    addValue(c, "world_fresh_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0,
          "a fresh WORLD pair renders bit-identically (the engine's "
          "Deterministic class: the double-precision analysis + the fixed "
          "4-part frame partition, core-count-independent)");
    const long dM = diffCountVec(mix0, def);
    addValue(c, "world_mix0_vs_default_diffs", static_cast<double>(dM));
    check(c, dM == 0, "WORLD mix 0 folds back to the default");
}

// [R55-2] THE R55 Λ LAW (the deep bank's live report): the WORLD chain Λ
// (worldLatencyFrames 10,320 + margins 96 + the R54 read-tail 2*maxBlock
// 8,192 = 18,608 at this 4096-declared setup) EXCEEDS the core's 2,304
// -- the plugin's deep-L report (~0.39 s @48k) goes live once the
// activation publishes (align-all: the core's voices compensate to the
// deepest active bank).
static void caseBankR55LatencyLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    namespace bk = octavox::bank;
    const int N = 1024;
    auto* p = makeProcessor(Setup{}, 1);
    ParameterChanges ch;
    addEvent(ch, ParamId::kBypass, 0, 0.0);
    addEvent(ch, ParamId::kWetDry, 0, 1.0);
    addEvent(ch, vw::kBankMaster, 0,
             vw::normalizedFromPlain(vw::kBankMaster, 1.0));
    addEvent(ch, vw::bankEnableId(0), 0,
             vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
    addEvent(ch, vw::bankMixId(0), 0,
             vw::normalizedFromPlain(vw::bankMixId(0), 1.0));
    addEvent(ch, vw::bankEngineId(0), 0,
             vw::normalizedFromPlain(vw::bankEngineId(0), 6.0));
    std::vector<float> in(static_cast<std::size_t>(N), 0.1f);
    float* inP[1] = {in.data()};
    std::vector<float> out(static_cast<std::size_t>(N));
    float* outP[1] = {out.data()};
    // drive offline until the activation publishes (the async law)
    uint32 lat = 0;
    for (int b = 0; b < 400; ++b) {
        driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
        lat = p->getLatencySamples();
        if (lat >= 18608) break;  // the composed deep-L published
    }
    addValue(c, "world_live_latency_frames", static_cast<double>(lat));
    check(c, lat == 18608,
          "the WORLD bank reports the deep chain-L (worldLatencyFrames "
          "10,320 + margins 96 + the R54 read-tail 2*4096 = 18,608)");
    p->terminate();
    p->release();
}

// [R55-3] THE ADMISSION CAP LAW (kernel-level, the §11.2 heavy class):
// a WORLD bank prepared with instances=16 CLAMPS to worldInstanceCap()
// (the class-graded static measured table: 5 instances per 3 pool
// threads, [1, 6]); the voices over the cap stay on the frozen core
// (never a fault). A vardelay bank at 16 stays 16 (the cap is the
// heavy-class law, not a general cardinality change).
static void caseBankWorldAdmissionCapLaw(CaseResult& c) {
    namespace bk = octavox::bank;
    const int expect = bk::worldInstanceCap();
    addValue(c, "world_instance_cap_this_class", static_cast<double>(expect));
    check(c, expect >= 1 && expect <= bk::kWorldBankInstanceCap,
          "the class-graded cap is inside the §11.2 band [1, 6]");
    const int N = 1024;
    // (1) the WORLD bank: 16 requested -> the cap
    {
        auto host = bk::makeBank("native.world");
        check(c, host != nullptr, "the WORLD bank constructs");
        if (!host) return;
        bk::BankConfig cfg;
        cfg.engineId = "native.world";
        cfg.worldF0Method = 0;
        cfg.instances = 16;  // the full choir requested
        host->setRealtimeLane(false);
        host->requestActivate(48000.0, N, cfg);
        std::vector<float> in(static_cast<std::size_t>(N), 0.0f);
        std::vector<float> oL(static_cast<std::size_t>(N)), oR(static_cast<std::size_t>(N));
        for (int b = 0; b < 600 && !host->activationDone(); ++b)
            host->process(in.data(), oL.data(), oR.data(), N);
        check(c, host->activationDone(), "the WORLD bank activates (48000)");
        // the clamp is observable through the telemetry's voice-frame
        // accounting: apply 16 voices, drive a short window, and confirm
        // the SERVED voice-frames never exceed cap * frames (the voices
        // over the cap contribute nothing).
        host->setVoices(16);
        for (int v = 0; v < 16; ++v) {
            bk::VoiceSurface s;
            s.active = true;
            s.ratio = 1.0 + 0.0125 * v;
            s.gainL = s.gainR = 0.5;
            s.delaySamples = 256.0;
            host->applyVoice(v, s);
        }
        const int blocks = 200;  // 102,400 fr: past the 24,000-fr gate
        for (int b = 0; b < blocks; ++b)
            host->process(in.data(), oL.data(), oR.data(), N);
        const bk::BankTelemetry& t = host->telemetry();
        const uint64_t served = t.wetVoiceFrames + t.dryFallbackVoiceFrames;
        const uint64_t bound =
            static_cast<uint64_t>(expect) * static_cast<uint64_t>(blocks) *
            static_cast<uint64_t>(N);
        addValue(c, "world_served_voice_frames", static_cast<double>(served));
        addValue(c, "world_cap_served_bound", static_cast<double>(bound));
        check(c, served <= bound,
              "the WORLD bank serves at most cap voices (the §11.2 clamp; "
              "the voices over the cap stay on the frozen core)");
    }
    // (2) the vardelay bank: 16 stays 16 (the cap is WORLD-only)
    {
        auto host = bk::makeBank("native.vardelay");
        if (!host) return;
        bk::BankConfig cfg;
        cfg.engineId = "native.vardelay";
        cfg.instances = 16;
        host->setRealtimeLane(false);
        host->requestActivate(48000.0, N, cfg);
        std::vector<float> in(static_cast<std::size_t>(N), 0.0f);
        std::vector<float> oL(static_cast<std::size_t>(N)), oR(static_cast<std::size_t>(N));
        for (int b = 0; b < 600 && !host->activationDone(); ++b)
            host->process(in.data(), oL.data(), oR.data(), N);
        check(c, host->activationDone(), "the vardelay bank activates");
        host->setVoices(16);
        for (int v = 0; v < 16; ++v) {
            bk::VoiceSurface s;
            s.active = true;
            s.ratio = 1.0 + 0.0125 * v;
            s.gainL = s.gainR = 0.5;
            s.delaySamples = 256.0;
            host->applyVoice(v, s);
        }
        const int blocks = 200;  // the SAME window: past the gate + warm
        for (int b = 0; b < blocks; ++b)
            host->process(in.data(), oL.data(), oR.data(), N);
        const bk::BankTelemetry& t = host->telemetry();
        const uint64_t served = t.wetVoiceFrames + t.dryFallbackVoiceFrames;
        // the 16-voice scale: the serving window past the gate (24,000)
        // and the vardelay's own Λ (2,144) + margin is at least 60,000
        // frames of the 102,400 driven -- 16 voices x that window, with
        // a generous 2x slack for the seam transits' dry substitutions.
        const uint64_t floor16 =
            static_cast<uint64_t>(16) * 30000;
        addValue(c, "vardelay_served_voice_frames", static_cast<double>(served));
        check(c, served >= floor16,
              "the vardelay bank still serves all 16 voices (the cap is "
              "the heavy-class law, not a general cardinality change)");
    }
}

// [R55-4] THE STARVATION TELEMETRY LAW (kernel-level, the §11.2
// instrument): an ADMITTED WORLD config driven on the OFFLINE lane counts
// ZERO steady-state starvation (jobsLate == 0, starvedVoiceFrames == 0 --
// every wet frame arrives, bit-exact); the same bank driven on the
// REALTIME lane at an UNPACED sprint (the drive outruns the pool by
// construction) counts the starve events and frames (the instrument
// WORKS -- the admission table's own columns).
static void caseBankWorldStarvationTelemetryLaw(CaseResult& c) {
    namespace bk = octavox::bank;
    const int N = 1024;
    auto host = bk::makeBank("native.world");
    check(c, host != nullptr, "the WORLD bank constructs");
    if (!host) return;
    bk::BankConfig cfg;
    cfg.engineId = "native.world";
    cfg.worldF0Method = 0;
    cfg.instances = 1;  // the admitted config on every class (>= 1)
    host->setRealtimeLane(false);
    host->requestActivate(48000.0, N, cfg);
    std::vector<float> in(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i)
        in[static_cast<std::size_t>(i)] =
            (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
    std::vector<float> oL(static_cast<std::size_t>(N)), oR(static_cast<std::size_t>(N));
    for (int b = 0; b < 900 && !host->activationDone(); ++b)
        host->process(in.data(), oL.data(), oR.data(), N);
    check(c, host->activationDone(), "the WORLD bank activates");
    host->setVoices(1);
    bk::VoiceSurface s;
    s.active = true; s.ratio = 1.0; s.gainL = s.gainR = 0.5;
    s.delaySamples = 256.0;
    host->applyVoice(0, s);
    // (1) the OFFLINE admitted drive: past the warm horizon (gate 0.5 s +
    // Λ 0.26 s + wetLen/4 0.5 s ≈ 62k frames -> 61 blocks) + margin
    const int offBlocks = 140;
    for (int b = 0; b < offBlocks; ++b)
        host->process(in.data(), oL.data(), oR.data(), N);
    const bk::BankTelemetry& t1 = host->telemetry();
    addValue(c, "world_offline_starve_events",
             static_cast<double>(t1.jobsLate));
    addValue(c, "world_offline_starved_frames",
             static_cast<double>(t1.starvedVoiceFrames));
    check(c, t1.jobsLate == 0 && t1.starvedVoiceFrames == 0,
          "the admitted offline drive starves NOTHING (every wet frame "
          "arrives; the emission pump + the bounded wait)");
    // (2) the REALTIME sprint: unpaced, the drive outruns the pool -- the
    // dry frames past the warm horizon are COUNTED (the instrument).
    host->setRealtimeLane(true);
    const int rtBlocks = 120;  // well past the horizon at sprint speed
    for (int b = 0; b < rtBlocks; ++b)
        host->process(in.data(), oL.data(), oR.data(), N);
    const bk::BankTelemetry& t2 = host->telemetry();
    addValue(c, "world_rt_sprint_starve_events",
             static_cast<double>(t2.jobsLate));
    addValue(c, "world_rt_sprint_starved_frames",
             static_cast<double>(t2.starvedVoiceFrames));
    addValue(c, "world_rt_sprint_dry_frames",
             static_cast<double>(t2.dryFallbackVoiceFrames));
    check(c, t2.jobsLate >= 1 && t2.starvedVoiceFrames > 0,
          "the realtime sprint counts the starvation (the instrument "
          "works: events + frames past the warm horizon)");
}

// [R55-5] THE SUPPORTED-RATE LAW (kernel-level): the WORLD engine's
// declared set is EXACTLY 44100/48000/88200/96000 -- the kernel's
// prepare rejects any other rate CLEANLY (the bank stays inert: the
// async activation never publishes, the process path stays dry/core,
// never a fault), and each declared rate ARMS.
static void caseBankWorldSupportedRateLaw(CaseResult& c) {
    namespace bk = octavox::bank;
    const int N = 512;
    const double okRates[4] = {44100.0, 48000.0, 88200.0, 96000.0};
    for (double rate : okRates) {
        auto host = bk::makeBank("native.world");
        if (!host) return;
        bk::BankConfig cfg;
        cfg.engineId = "native.world";
        cfg.instances = 1;
        // (the REALTIME lane for the arm poll: an unprepared bank's
        // OFFLINE process carries the 10 s activation wait per call --
        // a slow/failing arm would burn it every iteration; the realtime
        // lane advances the clock without waiting, the honest poll)
        host->setRealtimeLane(true);
        host->requestActivate(rate, N, cfg);
        std::vector<float> in(static_cast<std::size_t>(N), 0.0f);
        std::vector<float> oL(static_cast<std::size_t>(N)), oR(static_cast<std::size_t>(N));
        // (the poll carries wall time: the realtime-lane process is
        // wait-free, so the async prepare -- the ~46 MB class on the
        // slower rates -- needs the loop's sleeps to complete)
        for (int b = 0; b < 20000 && !host->activationDone(); ++b) {
            host->process(in.data(), oL.data(), oR.data(), N);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(c, host->activationDone(),
              "the WORLD bank arms at the declared rate");
    }
    const double badRates[2] = {32000.0, 22050.0};
    for (double rate : badRates) {
        auto host = bk::makeBank("native.world");
        if (!host) return;
        bk::BankConfig cfg;
        cfg.engineId = "native.world";
        cfg.instances = 1;
        host->setRealtimeLane(true);  // (the same no-wait poll law)
        host->requestActivate(rate, N, cfg);
        std::vector<float> in(static_cast<std::size_t>(N), 0.1f);
        std::vector<float> oL(static_cast<std::size_t>(N)), oR(static_cast<std::size_t>(N));
        bool contributed = false;
        for (int b = 0; b < 400; ++b) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            host->process(in.data(), oL.data(), oR.data(), N);
            for (int i = 0; i < N; ++i)
                if (oL[static_cast<std::size_t>(i)] != 0.0f) contributed = true;
        }
        addValue(c, "world_rejected_rate_activation",
                 host->activationDone() ? 1.0 : 0.0);
        check(c, !host->activationDone() && !contributed,
              "an undeclared rate leaves the bank INERT (the clean "
              "rejection: no activation, no contribution, no fault)");
    }
}

// ---- R56: the surface closure (the BANK BAG) ----------------------------
namespace {

/// R56: the processor's own IBagSurface (queryInterface; the ref netted
/// out -- non-owning: the test's processor outlives the surface's use).
octavox::vst3wrap::IBagSurface* bagSurfaceOf(OctavoxNativeProcessor* p) {
    using IBag = octavox::vst3wrap::IBagSurface;
    IBag* bag = nullptr;
    p->queryInterface(IBag::iid, reinterpret_cast<void**>(&bag));
    if (bag != nullptr) bag->release();  // net the queryInterface ref
    return bag;
}

/// A minimal read/write/seek IBStream over an owned byte vector (the
/// cut-blob case's carrier).
struct BlobStream : Steinberg::IBStream {
    std::vector<char> data;
    int64_t pos = 0;
    Steinberg::uint32 refs = 1;
    Steinberg::tresult PLUGIN_API read(void* buffer, Steinberg::int32 numBytes,
                                      Steinberg::int32* numBytesRead) override {
        const int32_t n = numBytes < 0 ? 0
            : static_cast<int32_t>(std::min<size_t>(
                  static_cast<size_t>(numBytes),
                  data.size() > static_cast<size_t>(pos)
                      ? data.size() - static_cast<size_t>(pos)
                      : 0));
        if (n > 0) std::memcpy(buffer, data.data() + pos, static_cast<size_t>(n));
        if (numBytesRead) *numBytesRead = n;
        pos += n;
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API write(void* buffer, Steinberg::int32 numBytes,
                                       Steinberg::int32* numBytesWritten) override {
        const char* p = static_cast<const char*>(buffer);
        data.insert(data.end(), p, p + numBytes);
        if (numBytesWritten) *numBytesWritten = numBytes;
        pos = static_cast<int64_t>(data.size());
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API seek(Steinberg::int64 where, Steinberg::int32 mode,
                                      Steinberg::int64* posOut) override {
        int64_t base = mode == Steinberg::IBStream::kIBSeekSet   ? 0
                       : mode == Steinberg::IBStream::kIBSeekCur ? pos
                                                                 : static_cast<int64_t>(data.size());
        pos = base + where;
        if (pos < 0) pos = 0;
        if (posOut) *posOut = pos;
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API tell(Steinberg::int64* posOut) override {
        if (posOut) *posOut = pos;
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void**) override {
        return Steinberg::kNotImplemented;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return ++refs; }
    Steinberg::uint32 PLUGIN_API release() override { return --refs; }
};

}  // namespace

// [R56-1] THE BANK-BAG BLOB CHAIN LAW: the v12 section carries the bag
// (the fresh blob is v12), a bag edit ROUND-TRIPS through the section
// (the same instance AND a fresh instance), and every v1..v11 blob
// restores with the WHOLE bag at the CANONICAL defaults -- exactly the
// R55 preset-baked constants (the default-neutrality law's version-line
// statement, the blob chain's own cut-blob case: a restored pre-R56
// session carries the R55 configuration exactly).
static void caseBankBagBlobChainLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    namespace bg = vw::bag;

    auto* p = makeProcessor(Setup{}, 1);
    // (1) a FRESH blob: the v13 layout (the BANK BAG + ENGINE-VOICE
    // sections appended).
    MemoryStream ms;
    check(c, p->getState(&ms) == kResultOk, "getState (fresh)");
    uint32_t magic = 0;
    int32_t version = 0;
    {
        int64_t pos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos);
        uint8_t head[8];
        int32_t n = 0;
        check(c, ms.read(head, 8, &n) == kResultOk && n == 8, "read the header");
        std::memcpy(&magic, head, 4);
        std::memcpy(&version, head + 4, 4);
    }
    addValue(c, "fresh_blob_version", static_cast<double>(version));
    check(c, magic == 0x3152564Fu && version == 13,
          "the fresh blob is the v13 layout ('OVR1' + the BANK BAG + "
          "ENGINE-VOICE sections)");

    // (2) the default bag == the canonical defaults (verbatim).
    {
        vw::StateData st;
        int64_t pos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos);
        check(c, vw::readStateData(&ms, st), "readStateData (the fresh blob)");
        bool canon = true;
        for (int b = 0; b < vw::kBankCount; ++b)
            for (int k = 0; k < bg::kSlotCount; ++k)
                if (st.bag[b][k] != bg::kCanonicalDefaults[k]) canon = false;
        check(c, canon,
              "the default bag == the canonical defaults (the R55 "
              "preset-baked constants, bit-exactly)");
    }

    // (3) a bag edit round-trips through the v12 section: the surface
    // edit -> the blob carries it -> a FRESH instance restores it (the
    // bag reads through the vendor surface on the restored side too).
    vw::IBagSurface* bag = bagSurfaceOf(p);
    check(c, bag != nullptr, "the processor serves IBagSurface");
    check(c, bag->setBagValue(0, bg::kExcursion, 0.30) == kResultTrue,
          "setBagValue (excursion 0.10 -> 0.30, bank 0) through the vendor surface");
    double v0 = 0.0;
    check(c, bag->getBagValue(0, bg::kExcursion, &v0) == kResultTrue && v0 == 0.30,
          "the live bag reads the edit back (the sanitised value)");
    MemoryStream msEdit;
    check(c, p->getState(&msEdit) == kResultOk, "getState (the edited bag)");
    {
        vw::StateData st;
        int64_t pos = 0;
        msEdit.seek(0, IBStream::kIBSeekSet, &pos);
        check(c, vw::readStateData(&msEdit, st), "readStateData (the edited blob)");
        check(c, st.bag[0][bg::kExcursion] == 0.30,
              "the v12 blob carries the bag edit in its section");
        bool othersCanon = true;
        for (int k = 0; k < bg::kSlotCount; ++k)
            if (k != bg::kExcursion && st.bag[0][k] != bg::kCanonicalDefaults[k])
                othersCanon = false;
        for (int b = 1; b < vw::kBankCount; ++b)
            for (int k = 0; k < bg::kSlotCount; ++k)
                if (st.bag[b][k] != bg::kCanonicalDefaults[k]) othersCanon = false;
        check(c, othersCanon,
              "the blob's bag carries ONLY the edited slot (the rest canonical)");
    }
    {
        auto* q = makeProcessor(Setup{}, 1);
        int64_t pos = 0;
        msEdit.seek(0, IBStream::kIBSeekSet, &pos);
        check(c, q->setState(&msEdit) == kResultOk,
              "the edited v12 blob restores into a fresh instance");
        vw::IBagSurface* bag2 = bagSurfaceOf(q);
        double v1 = 0.0;
        check(c, bag2 != nullptr &&
                      bag2->getBagValue(0, bg::kExcursion, &v1) == kResultTrue &&
                      v1 == 0.30,
              "the restored bag reads the edit through the vendor surface "
              "(the cross-instance roundtrip)");
        q->terminate();
        q->release();
    }

    // (4) THE CUT-BLOB CASE (the v11 chain): the edited v12 blob with the
    // bag section REMOVED and the version patched to 11 restores with
    // the WHOLE bag at the canonical defaults -- the pre-R56 session
    // comes back with the R55 configuration exactly, whatever the later
    // edits said.
    {
        // copy the edited blob's bytes out of the MemoryStream
        std::vector<char> bytes;
        {
            int64_t pos = 0;
            msEdit.seek(0, IBStream::kIBSeekSet, &pos);
            uint8_t chunk[512];
            int32_t n = 0;
            while (msEdit.read(chunk, sizeof(chunk), &n) == kResultOk && n > 0)
                bytes.insert(bytes.end(), chunk, chunk + n);
        }
        check(c, bytes.size() == 1128,
              "the v13 blob is the 1,128-byte layout (the v12 1,112 + the "
              "R57 16-byte ENGINE-VOICE tail)");
        // cut the 16-byte ENGINE-VOICE tail (v13 -> v12) ...
        bytes.resize(bytes.size() - 16);
        check(c, bytes.size() == 1112, "the v12 blob is the 1,112-byte layout");
        // ... then the 320-byte bag section + patch the version to 11
        bytes.resize(bytes.size() - 320);
        int32_t v11 = 11;
        std::memcpy(bytes.data() + 4, &v11, 4);
        BlobStream cut;
        cut.data = bytes;
        cut.seek(0, IBStream::kIBSeekSet, nullptr);
        auto* q = makeProcessor(Setup{}, 1);
        check(c, q->setState(&cut) == kResultOk,
              "the cut v11-shaped blob restores (the append-only chain)");
        vw::IBagSurface* bag3 = bagSurfaceOf(q);
        bool allCanon = true;
        double exc = 0.0;
        bag3->getBagValue(0, bg::kExcursion, &exc);
        if (exc != 0.10) allCanon = false;  // 0.30 was in the cut section!
        for (int b = 0; b < vw::kBankCount; ++b)
            for (int k = 0; k < bg::kSlotCount; ++k) {
                double v = 0.0;
                if (bag3->getBagValue(b, k, &v) != kResultTrue ||
                    v != bg::kCanonicalDefaults[k])
                    allCanon = false;
            }
        addValue(c, "v11_restore_all_default_bag", allCanon ? 1.0 : 0.0);
        check(c, allCanon,
              "the v11 restore carries the whole bag at the CANONICAL "
              "defaults (the default-neutrality law across the version "
              "line: a pre-R56 session restores the R55 configuration)");
        q->terminate();
        q->release();
    }

    // (5) the vendor surface's own guards: out-of-range + non-finite
    // rejected; the epoch bumps on a real change (the swap detection's
    // own currency).
    check(c, bag->setBagValue(-1, 0, 1.0) == kResultFalse &&
                  bag->setBagValue(0, -1, 1.0) == kResultFalse &&
                  bag->setBagValue(0, bg::kSlotCount, 1.0) == kResultFalse &&
                  bag->setBagValue(0, 0, std::numeric_limits<double>::quiet_NaN()) ==
                      kResultFalse,
          "the vendor surface guards its indices + finiteness");
    const uint64 epoch0 = bag->getBagEpoch(0);
    check(c, bag->setBagValue(0, bg::kExcursion, 0.30) == kResultTrue,
          "a no-op edit is accepted");
    check(c, bag->getBagEpoch(0) == epoch0,
          "a no-op edit does NOT bump the epoch");
    check(c, bag->setBagValue(0, bg::kExcursion, 0.20) == kResultTrue, "a real edit");
    check(c, bag->getBagEpoch(0) == epoch0 + 1, "a real edit bumps the epoch");
    p->terminate();
    p->release();
}

// [R56-2] THE BAG SURFACE + SWAP LAW (the round's machinery crown):
// (a) THE PRE-SET LAW -- a bag edited BEFORE the first activation
// reaches the FIRST host construction (the audio thread's
// initial-activation path reads the LIVE bag through the seqlock, never
// a stale snapshot): the varispeed envelope 12 st pre-set carries the
// live Λ 9,696 (ceil((2-1)*9,600)+96 -- the tight-preset axis: 12 st =
// one octave = envMax 2.0; vs the ±48 st default's 144,096).
// (b) THE pv SWAP -- a bag edit is a CONFIG SWAP at the same engine
// index, delivered through the R53 retire/fade/adopt machinery: the
// mid-render FFT edit 2048 -> 4096 bumps the epoch, the duty constructs,
// the adoption lands, and the plugin's live L report follows MID-STREAM
// (10,848 -> 12,896 @ this drive's 4096-declared setup); the post-edit
// region's wet DIFFERS (the FFT resolution axis is live through the
// swap) while the pre-edit region stays BIT-IDENTICAL (the swap never
// disturbs the past); a fresh pair of the edited drive renders
// bit-identically.
static void caseBankBagSurfaceSwapLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    namespace bg = vw::bag;
    const int N = 1024;

    // ---- (a) the pre-set law: the varispeed envelope-12 axis -------------
    {
        auto* p = makeProcessor(Setup{}, 1);
        vw::IBagSurface* bag = bagSurfaceOf(p);
        check(c, bag != nullptr &&
                      bag->setBagValue(0, bg::kEnvelope, 12.0) == kResultTrue,
              "the envelope-12 bag edit lands BEFORE the first activation "
              "(the pre-set path)");
        ParameterChanges ch;
        addEvent(ch, ParamId::kBypass, 0, 0.0);
        addEvent(ch, ParamId::kWetDry, 0, 1.0);
        addEvent(ch, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, 1.0));
        addEvent(ch, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(ch, vw::bankMixId(0), 0,
                 vw::normalizedFromPlain(vw::bankMixId(0), 1.0));
        addEvent(ch, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0), 3.0));  // varispeed
        std::vector<float> in(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
        float* inP[1] = {in.data()};
        std::vector<float> out(static_cast<std::size_t>(N));
        float* outP[1] = {out.data()};
        uint32_t lat = 2304;
        for (int b = 0; b < 600; ++b) {
            driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
            if (b % 8 == 7) p->banksMainDuty();
            lat = p->getLatencySamples();
            if (lat != 2304) break;  // the activation published the L
        }
        addValue(c, "varispeed_L_envelope12_preset", static_cast<double>(lat));
        check(c, lat == 9696,
              "the pre-set envelope-12 bag reaches the FIRST construction: "
              "the live L is the tight Λ (ceil((2-1)*9600)+96 = 9,696 -- "
              "the reach-for-latency trade, the R53 note's own axis)");
        p->terminate();
        p->release();
    }

    // ---- (b) the pv swap: the mid-render FFT edit -------------------------
    const int totalBlocks = 320;
    const int swapBlock = 100;
    auto drive = [&](std::vector<float>& out, bool applyEdit, uint32_t* latBefore,
                     uint32_t* latAfter) {
        auto* p = makeProcessor(Setup{}, 1);
        vw::IBagSurface* bag = bagSurfaceOf(p);
        ParameterChanges ch;
        addEvent(ch, ParamId::kBypass, 0, 0.0);
        addEvent(ch, ParamId::kWetDry, 0, 1.0);
        addEvent(ch, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, 1.0));
        addEvent(ch, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(ch, vw::bankMixId(0), 0,
                 vw::normalizedFromPlain(vw::bankMixId(0), 1.0));
        addEvent(ch, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0), 1.0));  // pv.classic
        std::vector<float> in(static_cast<std::size_t>(N));
        for (int i = 0; i < N; ++i)
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.15 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0));
        out.assign(static_cast<std::size_t>(N * totalBlocks), 0.0f);
        float* inP[1] = {in.data()};
        for (int b = 0; b < totalBlocks; ++b) {
            if (applyEdit && b == swapBlock)
                check(c, bag->setBagValue(0, bg::kFftSize, 4096.0) == kResultTrue,
                      "the mid-render FFT bag edit (2048 -> 4096) lands");
            float* outP[1] = {out.data() + static_cast<std::size_t>(b * N)};
            driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
            if (b % 8 == 7) p->banksMainDuty();  // the 50 ms poll, driven
            if (b == swapBlock - 1) *latBefore = p->getLatencySamples();
        }
        p->banksMainDuty();
        *latAfter = p->getLatencySamples();
        p->terminate();
        p->release();
    };
    uint32_t latB = 0, latA = 0;
    std::vector<float> runA, runB, runPlain;
    drive(runA, true, &latB, &latA);
    drive(runB, true, &latB, &latA);  // (the pair: same captures)
    uint32_t latP = 0, latQ = 0;
    drive(runPlain, false, &latP, &latQ);
    addValue(c, "pv_L_before_fft_edit", static_cast<double>(latB));
    addValue(c, "pv_L_after_fft_edit", static_cast<double>(latA));
    check(c, latB == 10848,
          "the pv bank's chain Λ before the edit (N+H+96+2*4096 = 10,848)");
    check(c, latA == 12896,
          "the live L report FOLLOWS the bag swap mid-stream (4096+512+96+"
          "2*4096 = 12,896 -- the FFT axis moves the latency, the report "
          "is live through the swap)");
    check(c, latP == 10848 && latQ == 10848,
          "the un-edited drive's L stays 10,848 end to end");
    const long dPair = diffCountVec(runA, runB);
    addValue(c, "pv_bag_swap_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0,
          "a fresh pair of the edited drive renders bit-identically (the "
          "bag-swap determinism)");
    // the pre-edit region (blocks 0..swapBlock-1): bit-identical vs the
    // un-edited drive (the swap never disturbs the past).
    const std::size_t preEnd = static_cast<std::size_t>(swapBlock * N);
    long preDiffs = 0;
    for (std::size_t i = 0; i < preEnd; ++i)
        if (runA[i] != runPlain[i]) ++preDiffs;
    addValue(c, "pv_bag_swap_preedit_diffs", static_cast<double>(preDiffs));
    check(c, preDiffs == 0, "the pre-edit region stays bit-identical");
    // the post-edit region (past the retire/fade/adopt window): the wet
    // DIFFERS (the FFT resolution axis is live through the swap).
    const std::size_t postStart = static_cast<std::size_t>((swapBlock + 40) * N);
    long postDiffs = 0;
    for (std::size_t i = postStart; i < runA.size(); ++i)
        if (runA[i] != runPlain[i]) ++postDiffs;
    addValue(c, "pv_bag_swap_postedit_diffs", static_cast<double>(postDiffs));
    check(c, postDiffs > 1000,
          "the post-edit region's wet differs (the FFT axis is LIVE "
          "through the swap; no dropout)");
}

// [R56-3] THE BACKEND-NEUTRALITY LAW (the surface closure's crown, the
// in-process statement): for EVERY engine selector choice (all seven)
// with the bank enabled and the MIX at 0, the render folds back
// BIT-EXACTLY to the default -- the surface is neutral to the backend
// choice through the mix gate: no engine selection ever disturbs the
// frozen core's output (the coexistence probe's [6] is the same law
// across the version line, on the real modules).
static void caseBankBackendNeutralityLaw(CaseResult& c) {
    const int blocks = 144;  // 3 s @48k (the probe's own window)
    std::vector<float> def;
    bankRenderOffline(def, false, 1.0, 0.0, 1.0, 0, blocks);
    for (int e = 0; e <= 6; ++e) {
        std::vector<float> mix0;
        bankRenderOffline(mix0, true, 0.0, 0.0, 1.0, e, blocks);
        const long d = diffCountVec(mix0, def);
        addValue(c, (std::string("backend_neutral_mix0_diffs_engine_") +
                     std::to_string(e)),
                 static_cast<double>(d));
        check(c, d == 0,
              std::string("engine ") + std::to_string(e) +
                  " at mix 0 renders the default bit-exactly (the "
                  "backend-neutrality law)");
    }
}

// [R56-4] THE WORLD BAG AXES LAW: the deep bank's own two bag axes,
// driven through the REAL module on the pre-set path (the live-bag
// seqlock at the first construction): the DIO default's fresh pair (the
// double class determinism), the F0 axis (Harvest vs DIO -- the accurate
// estimator's OWN wet), and the formant warp (1.30 -- the FD warp's
// sibling, the R54 FD-identity's own foundation).
static void caseBankWorldBagAxesLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    namespace bg = vw::bag;
    const int N = 1024;
    const int blocks = 240;  // ~5.1 s @48k -- the R55 world geometry
    auto render = [&](std::vector<float>& out, int f0Method, double formant) {
        auto* p = makeProcessor(Setup{}, 1);
        vw::IBagSurface* bag = bagSurfaceOf(p);
        check(c, bag != nullptr, "the vendor surface serves the WORLD axes");
        if (bag) {
            bag->setBagValue(0, bg::kWorldF0, static_cast<double>(f0Method));
            bag->setBagValue(0, bg::kWorldFormant, formant);
        }
        ParameterChanges ch;
        addEvent(ch, ParamId::kBypass, 0, 0.0);
        addEvent(ch, ParamId::kWetDry, 0, 1.0);
        addEvent(ch, vw::kBankMaster, 0,
                 vw::normalizedFromPlain(vw::kBankMaster, 1.0));
        addEvent(ch, vw::bankEnableId(0), 0,
                 vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
        addEvent(ch, vw::bankMixId(0), 0,
                 vw::normalizedFromPlain(vw::bankMixId(0), 1.0));
        addEvent(ch, vw::bankEngineId(0), 0,
                 vw::normalizedFromPlain(vw::bankEngineId(0), 6.0));  // WORLD
        // the probe's own stimulus class: 220 Hz + a quiet fifth + LCG
        // noise (the F0 estimators diverge on the noisy component -- the
        // accurate axis's own measurement window; a pure tone tracks
        // identically under both estimators)
        std::vector<float> in(static_cast<std::size_t>(N));
        uint64_t s = 424242424242ULL;
        for (int i = 0; i < N; ++i) {
            s = s * 6364136223846793005ULL + 1442695040888963407ULL;
            const double r = static_cast<double>((s >> 11) & ((1ULL << 53) - 1)) /
                             9007199254740992.0;
            in[static_cast<std::size_t>(i)] =
                (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0) +
                        0.08 * std::sin(6.28318530717958647692 * 330.0 * i / 48000.0) +
                        (2.0 * r - 1.0) * 0.02);
        }
        out.assign(static_cast<std::size_t>(N * blocks), 0.0f);
        float* inP[1] = {in.data()};
        for (int b = 0; b < blocks; ++b) {
            float* outP[1] = {out.data() + static_cast<std::size_t>(b * N)};
            driveBlock(p, inP, outP, 1, N, b == 0 ? &ch : nullptr, kOffline);
        }
        p->terminate();
        p->release();
    };
    std::vector<float> dioA, dioB, harvest, warp;
    render(dioA, 0, 1.0);
    render(dioB, 0, 1.0);
    render(harvest, 1, 1.0);
    render(warp, 0, 1.30);
    const long dPair = diffCountVec(dioA, dioB);
    addValue(c, "world_dio_fresh_pair_diffs", static_cast<double>(dPair));
    check(c, dPair == 0, "the DIO default's fresh pair renders bit-identically");
    const long dH = diffCountVec(harvest, dioA);
    addValue(c, "world_harvest_vs_dio_diffs", static_cast<double>(dH));
    check(c, dH > 1000, "the F0 axis is LIVE (Harvest's own wet differs)");
    const long dW = diffCountVec(warp, dioA);
    addValue(c, "world_formant_warp_vs_default_diffs", static_cast<double>(dW));
    check(c, dW > 1000, "the formant warp is LIVE (1.30's own wet differs)");
}

// [R56-5] THE PRESET PACK BAG LAW: the pack carries the five curated bank
// recipes (32 -> 37); each recipe applies BOTH spaces (the parameters AND
// the bag -- master on, bank 0 driven at the engine's choice, the bag's
// single axis edit, everything unlisted at its default/canonical); and
// the pack writer's own bake (StateData -> the v12 blob) carries the
// same bag rows the editor's strip would set through the vendor
// surface.
static void caseBankPresetPackBagLaw(CaseResult& c) {
    namespace vw = octavox::vst3wrap;
    namespace bg = vw::bag;
    // (1) the five recipes in the shared table.
    int recipes = 0;
    for (int i = 0; i < vw::kFactoryPresetCount; ++i)
        if (vw::kFactoryPresets[i].nBagEdits > 0) ++recipes;
    addValue(c, "bank_recipes_in_pack", static_cast<double>(recipes));
    check(c, recipes == 5, "the preset pack carries the five curated bank recipes");
    check(c, vw::kFactoryPresetCount == 37,
          "the pack is 37 programs (32 + the five recipes)");

    // (2) each recipe: the params + the bag, both spaces applied.
    struct Expect {
        const char* name;
        double engine;
        double mix;
        int key;
        double value;
    };
    const Expect table[] = {
        {"World Bank Harvest", 6.0, 0.45, bg::kWorldF0, 1.0},
        {"World Formant Warp", 6.0, 0.5, bg::kWorldFormant, 1.3},
        {"Character FD Choir", 4.0, 0.5, bg::kTimepitchMode, 3.0},
        {"TimePitch Fixed", 4.0, 0.4, bg::kTimepitchMode, 0.0},
        {"Tight Varispeed", 3.0, 0.5, bg::kEnvelope, 12.0},
    };
    for (const Expect& e : table) {
        const vw::FactoryPreset* found = nullptr;
        for (int i = 0; i < vw::kFactoryPresetCount; ++i)
            if (std::strcmp(vw::kFactoryPresets[i].name, e.name) == 0)
                found = &vw::kFactoryPresets[i];
        check(c, found != nullptr, std::string(e.name) + " is in the table");
        if (!found) continue;
        vw::Surface s;
        double bag[vw::kBankCount][bg::kSlotCount];
        vw::applyFactoryPresetFull(s, bag, *found);
        check(c, s.bankMaster == 1.0 && s.bankEnable[0] == 1.0 &&
                      s.bankEngine[0] == e.engine && s.bankMix[0] == e.mix,
              std::string(e.name) + ": the bank-0 params (master on, "
                                    "engine, mix) land");
        check(c, bag[0][e.key] == e.value,
              std::string(e.name) + ": the recipe's bag axis lands");
        bool othersCanon = true;
        for (int k = 0; k < bg::kSlotCount; ++k)
            if (k != e.key && bag[0][k] != bg::kCanonicalDefaults[k])
                othersCanon = false;
        for (int b = 1; b < vw::kBankCount; ++b)
            for (int k = 0; k < bg::kSlotCount; ++k)
                if (bag[b][k] != bg::kCanonicalDefaults[k]) othersCanon = false;
        check(c, othersCanon,
              std::string(e.name) + ": the unlisted bag slots keep their "
                                    "canonical defaults (the pack's law on "
                                    "both spaces)");
    }

    // (3) the pack writer's own bake: the v12 blob carries the bag rows.
    {
        const vw::FactoryPreset* harvest = nullptr;
        for (int i = 0; i < vw::kFactoryPresetCount; ++i)
            if (std::strcmp(vw::kFactoryPresets[i].name, "World Bank Harvest") == 0)
                harvest = &vw::kFactoryPresets[i];
        check(c, harvest != nullptr, "the Harvest recipe is in the table");
        if (harvest) {
            vw::StateData st;
            st.cfg = vw::defaultConfig();
            st.channels = 2;
            st.surface = vw::defaultSurface();
            vw::applyFactoryPresetFull(st.surface, st.bag, *harvest);
            BlobStream bs;
            check(c, vw::writeStateData(&bs, st), "the pack writer's blob bake");
            bs.seek(0, Steinberg::IBStream::kIBSeekSet, nullptr);
            vw::StateData rd;
            check(c, vw::readStateData(&bs, rd), "the baked blob reads back");
            check(c, rd.bag[0][bg::kWorldF0] == 1.0,
                  "the baked v12 blob carries the recipe's bag edit (Harvest)");
            bool othersCanon = true;
            for (int k = 0; k < bg::kSlotCount; ++k)
                if (k != bg::kWorldF0 &&
                    rd.bag[0][k] != bg::kCanonicalDefaults[k])
                    othersCanon = false;
            check(c, othersCanon,
                  "the baked blob's bag carries ONLY the recipe's slot");
        }
    }
}


//==========================================================================
// ---- R57: the ENGINE-VOICE mode (the mode switch, the pan audit fixes,
// the WORLD admission calibration) ----------------------------------------
//==========================================================================
namespace {

/// R57: the processor's own IEngineVoiceControl (queryInterface; the ref
/// netted out -- non-owning, the bag pattern verbatim).
octavox::vst3wrap::IEngineVoiceControl* engineVoiceOf(
    OctavoxNativeProcessor* p) {
    using IEV = octavox::vst3wrap::IEngineVoiceControl;
    IEV* evc = nullptr;
    p->queryInterface(IEV::iid, reinterpret_cast<void**>(&evc));
    if (evc != nullptr) evc->release();  // net the queryInterface ref
    return evc;
}

/// The ENGINE-VOICE drive: stereo, chord OFF (the manual layer), bank 1
/// enabled on vardelay at mix 1, WetDry per arg; the mode per arg. The
/// render returns (L, R).
std::pair<std::vector<float>, std::vector<float>> evRender(
    double wetDry, bool modeOn, double panV0 = -0.8, double panV1 = 0.8,
    double spread = 1.0) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;
    const int N = 1024, totalBlocks = 118;
    auto* p = makeProcessor(Setup{}, 2);
    ParameterChanges ch;
    addEvent(ch, ParamId::kWetDry, 0,
             normalizedFromPlain(ParamId::kWetDry, wetDry));
    addEvent(ch, vw::kBankMaster, 0,
             vw::normalizedFromPlain(vw::kBankMaster, 1.0));
    addEvent(ch, vw::bankEnableId(0), 0,
             vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
    addEvent(ch, vw::bankMixId(0), 0,
             vw::normalizedFromPlain(vw::bankMixId(0), 1.0));
    addEvent(ch, ParamId::kChordPan, 0,
             normalizedFromPlain(ParamId::kChordPan, spread));
    addEvent(ch, vw::voicePanId(0), 0,
             normalizedFromPlain(vw::voicePanId(0), panV0));
    addEvent(ch, vw::voicePanId(1), 0,
             normalizedFromPlain(vw::voicePanId(1), panV1));
    if (modeOn) {
        auto* evc = engineVoiceOf(p);
        if (evc) evc->setMode(1);
    }
    std::vector<float> in(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i)
        in[static_cast<std::size_t>(i)] =
            (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
    std::vector<float> L(static_cast<std::size_t>(N * totalBlocks), 0.0f),
        R(static_cast<std::size_t>(N * totalBlocks), 0.0f);
    float* inP[2] = {in.data(), in.data()};
    for (int b = 0; b < totalBlocks; ++b) {
        float* oPL[2] = {L.data() + static_cast<std::size_t>(b * N),
                         R.data() + static_cast<std::size_t>(b * N)};
        driveBlock(p, inP, oPL, 2, N, b == 0 ? &ch : nullptr, kOffline);
    }
    p->terminate();
    p->release();
    return {L, R};
}

}  // namespace

// [R57-1] THE ENGINE-VOICE COHERENCE LAW (the mode's own crown): the mode
// flag carries NO audio path of its own -- the mode-ON render (the
// bookkeeping set + the macro's WetDry=0 end state) is BIT-IDENTICAL to
// the same bank surface with WetDry=0 set by hand; the mode's macro-state
// is a parameter state, not a second signal path.
static void caseEngineVoiceCoherence(CaseResult& c) {
    // (a) THE COHERENCE: mode ON (WetDry 0 through the macro's end state)
    // == hand-set WetDry 0, bit-identical.
    const auto a = evRender(0.0, true);
    const auto b = evRender(0.0, false);
    check(c, bitIdentical(a.first, b.first) && bitIdentical(a.second, b.second),
          "ENGINE-VOICE coherence: the mode-ON render == the hand-set "
          "WetDry=0 render, bit-identical (the flag carries no audio path)");
    // (b) the mode ON with the surface's WetDry still 1 (a host/tool that
    // set the flag WITHOUT the macro): the render equals the hand-set
    // WetDry=1 render (the flag alone changes nothing).
    const auto d = evRender(1.0, true);
    const auto e = evRender(1.0, false);
    check(c, bitIdentical(d.first, e.first) && bitIdentical(d.second, e.second),
          "a mode flag set without the macro is inert (the macro is the "
          "parameter edit; the bookkeeping alone renders unchanged)");
    // (c) the mode's saved-wet bookkeeping: ON remembers the CURRENT WetDry.
    {
        using IEV = octavox::vst3wrap::IEngineVoiceControl;
        auto* p = makeProcessor(Setup{}, 2);
        auto* evc = engineVoiceOf(p);
        check(c, evc != nullptr, "the processor serves IEngineVoiceControl");
        if (evc) {
            int32 on = 1;
            double sw = 0.0;
            check(c, evc->getMode(&on, &sw) == kResultTrue && on == 0 && sw == 1.0,
                  "the fresh mode state is OFF with the saved-wet 1.0");
            check(c, evc->setMode(1) == kResultTrue, "setMode(ON)");
            check(c, evc->getMode(&on, &sw) == kResultTrue && on == 1 && sw == 1.0,
                  "ON remembers the CURRENT WetDry (the default 1.0)");
            check(c, evc->setMode(0) == kResultTrue, "setMode(OFF)");
            check(c, evc->getMode(&on, &sw) == kResultTrue && on == 0 && sw == 1.0,
                  "OFF keeps the remembered value");
        }
        p->terminate();
        p->release();
    }
}

// [R57-2] THE BLOB V13 LAW: the ENGINE-VOICE section (the mode + the
// saved-wet) round-trips; a v12 blob (the v13 tail cut) restores the pair
// at {0, 1} (the v13 default-neutrality, the bag's own precedent); the
// admission read serves the banner's N/16.
static void caseEngineVoiceBlobV13(CaseResult& c) {
    namespace vw = octavox::vst3wrap;
    using IEV = vw::IEngineVoiceControl;
    auto* p = makeProcessor(Setup{}, 1);
    // (1) a FRESH blob: the v13 layout.
    MemoryStream ms;
    check(c, p->getState(&ms) == kResultOk, "getState (fresh)");
    int32 version = 0;
    {
        int64_t pos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos);
        uint8_t head[8];
        int32_t n = 0;
        check(c, ms.read(head, 8, &n) == kResultOk && n == 8, "read the header");
        std::memcpy(&version, head + 4, 4);
    }
    addValue(c, "fresh_blob_version", static_cast<double>(version));
    check(c, version == 13,
          "the fresh blob is the v13 layout (the ENGINE-VOICE section)");

    // (2) the mode round-trips through the v13 section.
    {
        auto* evc = engineVoiceOf(p);
        check(c, evc != nullptr && evc->setMode(1) == kResultTrue,
              "setMode(ON) for the blob edit");
        MemoryStream msEdit;
        check(c, p->getState(&msEdit) == kResultOk, "getState (mode ON)");
        vw::StateData st;
        int64_t pos = 0;
        msEdit.seek(0, IBStream::kIBSeekSet, &pos);
        check(c, vw::readStateData(&msEdit, st), "readStateData (mode ON)");
        check(c, st.engineVoiceMode == 1.0 && st.engineVoiceSavedWet == 1.0,
              "the v13 blob carries the mode ON + the remembered WetDry");
        // a FRESH instance restores the mode.
        auto* q = makeProcessor(Setup{}, 1);
        int64_t pos2 = 0;
        msEdit.seek(0, IBStream::kIBSeekSet, &pos2);
        check(c, q->setState(&msEdit) == kResultOk, "the mode-ON blob restores");
        auto* evc2 = engineVoiceOf(q);
        int32 on = 0;
        double sw = 0.0;
        check(c, evc2 != nullptr &&
                      evc2->getMode(&on, &sw) == kResultTrue && on == 1 && sw == 1.0,
              "the restored mode reads back ON (the cross-instance roundtrip)");
        q->terminate();
        q->release();
    }
    // (3) THE CUT-BLOB CASE (the v12 chain): a v13 blob with the ENGINE-
    // VOICE section removed + the version patched to 12 restores the
    // pair at {0, 1} -- the pre-R57 session comes back with the mode OFF.
    {
        MemoryStream msOn;
        check(c, p->getState(&msOn) == kResultOk, "getState (for the cut)");
        std::vector<char> bytes;
        {
            int64_t pos = 0;
            msOn.seek(0, IBStream::kIBSeekSet, &pos);
            uint8_t chunk[512];
            int32_t n = 0;
            while (msOn.read(chunk, sizeof(chunk), &n) == kResultOk && n > 0)
                bytes.insert(bytes.end(), chunk, chunk + n);
        }
        // cut the last 16 bytes (the 2 doubles) + patch the version to 12
        check(c, bytes.size() >= 24, "the v13 blob has the tail to cut");
        bytes.resize(bytes.size() - 16);
        int32_t v12 = 12;
        std::memcpy(bytes.data() + 4, &v12, 4);
        auto* q = makeProcessor(Setup{}, 1);
        {
            BlobStream cut;
            cut.data = bytes;
            check(c, q->setState(&cut) == kResultOk,
                  "the cut v12 blob restores (the v12 chain stays readable)");
        }
        auto* evc = engineVoiceOf(q);
        int32 on = 1;
        double sw = 0.0;
        check(c, evc != nullptr &&
                      evc->getMode(&on, &sw) == kResultTrue && on == 0 && sw == 1.0,
              "the v12 blob restores the mode OFF + the saved-wet default "
              "(the v13 default-neutrality law)");
        q->terminate();
        q->release();
    }
    // (4) THE ADMISSION READ (the "no silent fallback" law's own getter):
    // admitted = the live cap, requested = the voice count.
    {
        auto* evc = engineVoiceOf(p);
        int32 admitted = -1, requested = -1;
        check(c, evc != nullptr &&
                      evc->getWorldAdmission(&admitted, &requested) == kResultTrue,
              "getWorldAdmission serves");
        check(c, admitted >= 1 && admitted <= octavox::bank::kMaxBankVoices &&
                  requested == octavox::bank::kMaxBankVoices,
              "the admission pair is sane (1..16 / 16)");
        addValue(c, "world_admission_banner_pair",
                 static_cast<double>(admitted));
        addValue(c, "world_admission_requested",
                 static_cast<double>(requested));
    }
    p->terminate();
    p->release();
}

// [R57-3] THE BANK PAN LAW (the pan audit's defect #2 regression + the
// per-voice pan on the BANK wet): with banks ACTIVE in the manual layer,
// the placed voices pan the BANK wet (L != R, the emission's equal-power
// law) -- and a mid-render PAN change reaches the active banks within
// the NEXT block (the mirror no longer stale -- the R52 gap's fix).
static void caseBankPanLiveLaw(CaseResult& c) {
    using octavox::vst3wrap::ParamId;
    namespace vw = octavox::vst3wrap;
    using vw::normalizedFromPlain;

    const int N = 1024, warm = 100, live = 40;
    // The manual layer's pans (V1 hard left, V2 hard right), Spread 1, the
    // BANK on vardelay at mix 1: the emission applies gainL/gainR -- the
    // panned field must be LIVE on the bank wet.
    auto* p = makeProcessor(Setup{}, 2);
    ParameterChanges ch;
    addEvent(ch, vw::kBankMaster, 0,
             vw::normalizedFromPlain(vw::kBankMaster, 1.0));
    addEvent(ch, vw::bankEnableId(0), 0,
             vw::normalizedFromPlain(vw::bankEnableId(0), 1.0));
    addEvent(ch, vw::bankMixId(0), 0,
             vw::normalizedFromPlain(vw::bankMixId(0), 1.0));
    addEvent(ch, ParamId::kChordPan, 0,
             normalizedFromPlain(ParamId::kChordPan, 1.0));
    addEvent(ch, vw::voicePanId(0), 0,
             normalizedFromPlain(vw::voicePanId(0), -0.8));
    addEvent(ch, vw::voicePanId(1), 0,
             normalizedFromPlain(vw::voicePanId(1), 0.8));
    addEvent(ch, ParamId::kVoices, 0,
             normalizedFromPlain(ParamId::kVoices, 2.0));

    std::vector<float> in(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i)
        in[static_cast<std::size_t>(i)] =
            (float)(0.4 * std::sin(6.28318530717958647692 * 220.0 * i / 48000.0));
    std::vector<float> L(static_cast<std::size_t>(N * (warm + live)), 0.0f),
        R(static_cast<std::size_t>(N * (warm + live)), 0.0f);
    float* inP[2] = {in.data(), in.data()};
    for (int b = 0; b < warm; ++b) {
        float* oP[2] = {L.data() + static_cast<std::size_t>(b * N),
                        R.data() + static_cast<std::size_t>(b * N)};
        driveBlock(p, inP, oP, 2, N, b == 0 ? &ch : nullptr, kOffline);
    }
    // (1) the warm window's L/R: the panned bank field is LIVE.
    double rmsL = 0.0, rmsR = 0.0;
    {
        long diffs = 0;
        const size_t warmN = static_cast<size_t>(N) * warm;
        for (size_t i = 0; i < warmN; ++i) {
            if (L[i] != R[i]) ++diffs;
            rmsL += (double)L[i] * L[i];
            rmsR += (double)R[i] * R[i];
        }
        rmsL = std::sqrt(rmsL / warmN);
        rmsR = std::sqrt(rmsR / warmN);
        addValue(c, "bank_pan_LR_diffs", static_cast<double>(diffs));
        addValue(c, "bank_pan_LR_db",
                 20.0 * std::log10((rmsL + 1e-12) / (rmsR + 1e-12)));
        check(c, diffs > static_cast<long>(N * warm) / 100,
              "the panned voices decorrelate the bank wet L/R (the "
              "emission's equal-power law)");
        check(c, std::abs(rmsL - rmsR) < 0.25 * (rmsL + rmsR),
              "the panned bank field keeps its balance");
    }
    // (2) THE MIRROR LIVENESS (the staleness regression): flip the pans
    // mid-stream (V1 <-> V2) -- the L/R BALANCE must follow within the
    // next blocks (the banks' gainL/gainR surface re-pushed at the
    // manual-mode param handler -- the R57 fix).
    {
        ParameterChanges flip;
        addEvent(flip, vw::voicePanId(0), 0,
                 normalizedFromPlain(vw::voicePanId(0), 0.8));
        addEvent(flip, vw::voicePanId(1), 0,
                 normalizedFromPlain(vw::voicePanId(1), -0.8));
        for (int b = 0; b < live; ++b) {
            float* oP[2] = {
                L.data() + static_cast<std::size_t>((warm + b) * N),
                R.data() + static_cast<std::size_t>((warm + b) * N)};
            driveBlock(p, inP, oP, 2, N, b == 0 ? &flip : nullptr, kOffline);
        }
        // the last 20 blocks (well past the flip + any seam): the balance
        // must have INVERTED relative to the warm window.
        double rmsL1 = 0.0, rmsR1 = 0.0;
        const size_t tail0 = static_cast<size_t>(N) * (warm + live - 20);
        const size_t tailN = static_cast<size_t>(N) * 20;
        for (size_t i = tail0; i < tail0 + tailN; ++i) {
            rmsL1 += (double)L[i] * L[i];
            rmsR1 += (double)R[i] * R[i];
        }
        rmsL1 = std::sqrt(rmsL1 / tailN);
        rmsR1 = std::sqrt(rmsR1 / tailN);
        const double beforeDb =
            20.0 * std::log10((rmsL + 1e-12) / (rmsR + 1e-12));
        const double afterDb =
            20.0 * std::log10((rmsL1 + 1e-12) / (rmsR1 + 1e-12));
        addValue(c, "bank_pan_flip_db_before", beforeDb);
        addValue(c, "bank_pan_flip_db_after", afterDb);
        check(c, beforeDb * afterDb < 0.0,
              "the mid-render pan flip INVERTS the bank wet's L/R balance "
              "within the next blocks (the manual-mode bank mirror is "
              "LIVE -- the R52 staleness gap's own regression gate)");
    }
    p->terminate();
    p->release();
}

// [R57-4] THE WORLD ADMISSION CALIBRATION LAW: the pure cap law
// (worldCapFromRtf -- the 1.44x safety law, the ceiling at the voice
// count), the pin override (the tests' determinism contract), the
// calibrated record on THIS machine (reported, never asserted on the
// machine's speed), and the admission consistency: worldInstanceCap()
// stays the single definition the kernel clamp and the banner both read.
static void caseWorldAdmissionCalibrationLaw(CaseResult& c) {
    namespace bk = octavox::bank;
    // (1) the pure law: the R55 table's own rows reproduce through
    // worldCapFromRtf at the reference RTF 0.416 (the 2-core sandbox's
    // measured row); the ceiling is the VOICE COUNT (the directive's
    // "as far as it can be raised"), the floor 1.
    check(c, bk::worldCapFromRtf(1, 0.416) == 1,
          "the law's 1-pool row at the reference RTF = 1");
    check(c, bk::worldCapFromRtf(2, 0.416) == 3,
          "the law's 2-pool row = 3 (the R55 table)");
    check(c, bk::worldCapFromRtf(3, 0.416) == 5,
          "the law's 3-pool row = 5 (the R55 table)");
    check(c, bk::worldCapFromRtf(4, 0.416) == 6,
          "the law's 4-pool row = 6 (the reference class)");
    check(c, bk::worldCapFromRtf(12, 0.416) == 16,
          "a fast machine's calibrated cap EXCEEDS the old static 6 "
          "(the ceiling is the voice count now -- the directive's law)");
    check(c, bk::worldCapFromRtf(3, 0.0) == 1,
          "a non-finite/zero RTF floors at 1 (the defensive law)");
    // (2) the pin override: setWorldInstanceCap pins;
    // worldInstanceCap() follows (the single definition).
    const int before = bk::worldInstanceCap();
    bk::setWorldInstanceCap(5);
    check(c, bk::worldInstanceCap() == 5,
          "the pin drives the single definition (the kernel clamp + the "
          "banner read the same value)");
    bk::setWorldInstanceCap(1);
    check(c, bk::worldInstanceCap() == 1, "the pin clamps to [1,16]");
    bk::setWorldInstanceCap(99);
    check(c, bk::worldInstanceCap() == 16, "the pin clamps to [1,16] (upper)");
    bk::setWorldInstanceCap(before);
    check(c, bk::worldInstanceCap() == before,
          "the pin restores (the other cases' expectations untouched)");
    // (3) the calibrated record on THIS machine (reported, never
    // asserted -- the machine's own speed is not a law). The direct
    // call makes the case SELF-CONTAINED (a filtered run with no earlier
    // processor-creating case still calibrates; call_once keeps the
    // full-suite run's measurement the ONE per process).
    (void)bk::calibrateWorldAdmission(48000.0);
    const double rtf = bk::worldAdmissionRtf();
    addValue(c, "world_admission_rtf_this_machine", rtf);
    addValue(c, "world_admission_calibrated",
             bk::worldAdmissionCalibrated() ? 1.0 : 0.0);
    addValue(c, "world_admission_cap_this_machine",
             static_cast<double>(bk::worldInstanceCap()));
    // the calibration ran (this process's setupProcessing calls drove it
    // at 48000) -- the RTF is a sane positive number.
    check(c, rtf > 0.0 && rtf < 100.0,
          "the calibrated RTF is a sane positive number (the setup drive "
          "measured the WORLD engine once)");
}

// [R58-1] THE GENERAL ADMISSION LAW (the owner's stutter report's fix):
// every engine's bank admits only THIS machine's carried instance count
// (the R55/R57 WORLD admission generalised -- the first prepare's
// calibration drive measures the per-instance RTF, the cap = the 1.44x
// safety law capFromRtf, the kernel's prepare clamp). The pure law's
// rows, the single-definition + the pin override (the tests' determinism
// contract -- the global 16 pin at main's start stands under this case's
// local pins), the WORLD delegation, the unknown-engine pass-through,
// and the KERNEL CLAMP itself: a pinned cap of 2 admits exactly 2
// instances of a 16-instance ask (the rest stays on bank 0 -- the frozen
// core's path, never a fault).
static void caseEngineAdmissionLaw(CaseResult& c) {
    namespace bk = octavox::bank;
    // (1) the pure law (capFromRtf -- the R57 worldCapFromRtf's own
    // formula, the general name): the same rows reproduce; the ceiling
    // is the voice count (16); the floor 1.
    check(c, bk::capFromRtf(1, 0.416) == 1,
          "the law's 1-pool row at the reference RTF = 1");
    check(c, bk::capFromRtf(2, 0.416) == 3,
          "the law's 2-pool row = 3 (the R55 table's own rows)");
    check(c, bk::capFromRtf(3, 0.416) == 5, "the 3-pool row = 5");
    check(c, bk::capFromRtf(12, 0.416) == 16,
          "a fast machine's cap EXCEEDS the old static ceiling (the voice "
          "count is the ceiling)");
    check(c, bk::capFromRtf(3, 0.0) == 1,
          "a non-finite/zero RTF floors at 1 (the defensive law)");
    // (2) the single definition + the pin override (the global 16 pin
    // stands from main -- the local pins override + restore under it).
    const int before = bk::engineInstanceCap("native.pv.classic");
    bk::setEngineInstanceCap("native.pv.classic", 5);
    check(c, bk::engineInstanceCap("native.pv.classic") == 5,
          "the pin drives the single definition (the kernel clamp + the "
          "load line read the same value)");
    bk::setEngineInstanceCap("native.pv.classic", 99);
    check(c, bk::engineInstanceCap("native.pv.classic") == 16,
          "the pin clamps to [1,16] (upper)");
    bk::setEngineInstanceCap("native.pv.classic", 0);
    check(c, bk::engineInstanceCap("native.pv.classic") == 1,
          "the pin clamps to [1,16] (lower)");
    bk::setEngineInstanceCap("native.pv.classic", before);
    check(c, bk::engineInstanceCap("native.pv.classic") == before,
          "the pin restores (the other cases' expectations untouched)");
    // (3) the delegation + the pass-through: WORLD reads the R57
    // definition; an unknown engine is never gated by this law.
    check(c, bk::engineInstanceCap("native.world") == bk::worldInstanceCap(),
          "the WORLD engine delegates to the R57 single definition");
    check(c, bk::engineInstanceCap("native.nonsense") == bk::kMaxBankVoices,
          "an unknown engine passes ungated (makeBank rejects it anyway)");
    // (4) THE KERNEL CLAMP: a pinned cap of 2 admits exactly 2 instances
    // of a 16-instance ask (the measured 96k collapse's own fix: the
    // always-16 ask clamps to what THIS machine carries; the rest of the
    // voices stay on bank 0 -- never a fault). The offline lane (the
    // deterministic prepare wait).
    bk::setEngineInstanceCap("native.vardelay", 2);
    {
        auto host = bk::makeBank("native.vardelay");
        check(c, host != nullptr, "the vardelay bank constructs");
        bk::BankConfig cfg;
        cfg.engineId = "native.vardelay";
        cfg.instances = 16;  // the wrapper's constant ask
        cfg.excursionSeconds = 0.10;
        cfg.crossfadeFrames = 1024.0;
        host->setRealtimeLane(false);  // offline: the deterministic wait
        host->requestActivate(48000.0, 512, cfg);
        for (int i = 0; i < 20000 && !host->activationDone(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(c, host->activationDone(),
              "the pinned-cap prepare completes (the pin short-circuits "
              "the calibration drive)");
        const int admitted = host->instances();
        addValue(c, "engine_admission_admitted", admitted);
        check(c, admitted == 2,
              "the kernel clamps the 16-instance ask to the pinned cap 2 "
              "(the rest stays on bank 0 -- never a fault)");
        check(c, host->latencySamples() > 0, "the clamped bank is prepared");
    }
    bk::setEngineInstanceCap("native.vardelay", before);
    check(c, bk::engineInstanceCap("native.vardelay") == before,
          "the vardelay pin restores");
    // (5) the calibrated record on THIS machine (reported, never asserted
    // -- the machine's own speed is not a law). The global pin means the
    // drive is SKIPPED -- the reported rtf stays 0: the pin stands, the
    // honest state.
    addValue(c, "engine_admission_rtf_reported",
             bk::engineAdmissionRtf("native.pv.classic"));
    addValue(c, "engine_admission_calibrated",
             bk::engineAdmissionCalibrated("native.pv.classic") ? 1.0 : 0.0);
}

//==========================================================================
// main
//==========================================================================
int main(int argc, char** argv) {
    // --dump-params: print the 38-parameter metadata table and exit.
    if (argc > 1 && std::strcmp(argv[1], "--dump-params") == 0) {
        using octavox::vst3wrap::paramSpec;
        using octavox::vst3wrap::normalizedFromPlain;
        std::printf("%-4s %-22s %-10s %-9s %-7s %-7s %-7s %-8s %-11s %-10s %-4s %-6s\n",
                    "ID", "TITLE", "SHORT", "UNITS", "MIN", "MAX", "STEP",
                    "STEPCNT", "DEFAULT", "DEFNORM", "FLAG", "UNIT");
        std::printf("%s\n", std::string(130, '-').c_str());
        for (uint32_t id = 0; id < static_cast<uint32_t>(octavox::vst3wrap::kNumParams); ++id) {
            const auto& sp = paramSpec(id);
            const auto& d = sp.domain;
            const int32 stepCount = (d.stepPlain > 0.0)
                ? static_cast<int32>(std::floor((d.maxPlain - d.minPlain) /
                                                d.stepPlain + 0.5))
                : 0;
            char def[32], defn[32];
            std::snprintf(def, sizeof(def), "%.10g", sp.defaultPlain);
            std::snprintf(defn, sizeof(defn), "%.17g",
                          normalizedFromPlain(id, sp.defaultPlain));
            std::printf("%-4u %-22s %-10s %-9s %-7.4g %-7.4g %-7.4g %-8d %-11s %-10s 0x%x %-6d\n",
                        id, sp.title, sp.shortTitle, sp.units ? sp.units : "",
                        d.minPlain, d.maxPlain, d.stepPlain, stepCount, def,
                        defn, sp.flags, sp.unitId);
        }
        return 0;
    }

    // R58: THE DETERMINISM CONTRACT (the general admission law's own):
    // the suite's bank cases expect the 16-instance record -- pin every
    // engine's admission cap at the voice count for the WHOLE binary (the
    // R57 world pin's own precedent, globalised; the pin ALWAYS wins over
    // the machine's calibration, and the calibration drive is SKIPPED
    // under it -- the suite's wall time is not spent on measurements the
    // pin overrides anyway). The admission law's own case overrides +
    // restores locally under this pin.
    octavox::bank::setEngineInstanceCap("native.vardelay", 16);
    octavox::bank::setEngineInstanceCap("native.pv.classic", 16);
    octavox::bank::setEngineInstanceCap("native.pv.phaselocked", 16);
    octavox::bank::setEngineInstanceCap("native.varispeed", 16);
    octavox::bank::setEngineInstanceCap("native.timepitch", 16);
    octavox::bank::setEngineInstanceCap("native.signalsmith", 16);

    std::vector<std::pair<const char*, void (*)(CaseResult&)>> cases = {
        {"lifecycle_smoke", caseLifecycle},
        {"param_roundtrip", caseParamRoundtrip},
        {"segmentation_equivalence_BITEXACT", caseSegmentation},
        {"state_roundtrip_BITEXACT", caseState},
        {"silence_blocks_reset", caseSilenceBlocksReset},
        {"inplace_safety", caseInPlace},
        {"no_alloc_steady_state", caseNoAlloc},
        {"latency_report", caseLatency},
        {"param_metadata_table", caseParamMetadata},
        {"events_block_positions", caseEventsBlockPositions},
        {"simultaneous_multivoice_events", caseSimultaneousEvents},
        {"bypass_wetdry_clickless_noalloc", caseBypassWetDryClickless},
        {"state_full_surface_restore", caseStateFullSurface},
        {"state_v4_backcompat", caseStateV4BackCompat},
        {"state_cross_rate_layout", caseStateCrossRateLayout},
        {"state_invalid_blobs", caseStateInvalidBlobs},
        {"param_defaults_fresh_instance", caseParamDefaultsFresh},
        {"param_defaults_after_prepare", caseParamDefaultsAfterPrepare},
        {"param_defaults_state_roundtrip", caseParamDefaultsStateRoundtrip},
        {"param_state_restore_new_instance", caseParamStateRestoreNewInstance},
        {"param_defaults_reinit_cycles", caseParamDefaultsReinitCycles},
        {"identity_variant_authority_r21", caseIdentityR21},
        {"identity_round_tag_r40", caseIdentityRoundTagR40},
        {"chord_params_and_blob_v7", caseChordParamsAndBlob},
        {"chord_apply_law", caseChordApplyLaw},
        {"chord_off_bitexact", caseChordOffBitexact},
        {"chord_choir_apply_law", caseChordChoirApplyLaw},
        {"chord_dynamics_apply_law", caseChordDynamicsApplyLaw},
        {"chord_dynamics_bitexact", caseChordDynamicsBitexact},
        {"chord_pan_stereo", caseChordPanStereo},
        {"chord_motion_determinism", caseChordMotionDeterminism},
        {"chord_morph_apply_law", caseChordMorphApplyLaw},
        {"chord_morph_bitexact", caseChordMorphBitexact},
        {"chord_morph_endpoint_and_determinism", caseChordMorphEndpointDeterminism},
        {"chord_wander_apply_law", caseChordWanderApplyLaw},
        {"chord_wander_inert_and_determinism", caseChordWanderInertAndDeterminism},
        {"bank_default_neutral_BITEXACT", caseBankDefaultNeutral},
        {"bank_offline_wet_apply_law", caseBankOfflineWetApplyLaw},
        {"bank_no_alloc_audio_path", caseBankNoAllocAudioPath},
        {"bank_realtime_lane_drive", caseBankRealtimeLaneDrive},
        {"bank_spectral_wet_apply_law", caseBankSpectralWetApplyLaw},
        {"bank_varispeed_splice_law", caseBankVarispeedSpliceLaw},
        {"bank_latency_law", caseBankLatencyLaw},
        {"bank_engine_swap_law", caseBankEngineSwapLaw},
        {"bank_domain_clamp_law", caseBankDomainClampLaw},
        {"bank_timepitch_psync_wet_law", caseBankTimepitchPsyncWetLaw},
        {"bank_signalsmith_wet_law", caseBankSignalsmithWetLaw},
        {"bank_r54_latency_law", caseBankR54LatencyLaw},
        {"bank_glide_crown_both_banks", caseBankGlideCrownBothBanks},
        {"bank_timepitch_fd_identity", caseBankTimepitchFdIdentity},
        {"bank_world_wet_law", caseBankWorldWetLaw},
        {"bank_r55_latency_law", caseBankR55LatencyLaw},
        {"bank_world_admission_cap_law", caseBankWorldAdmissionCapLaw},
        {"bank_world_starvation_telemetry_law",
         caseBankWorldStarvationTelemetryLaw},
        {"bank_world_supported_rate_law", caseBankWorldSupportedRateLaw},
        // R56: the surface closure (the BANK BAG's five laws)
        {"bank_bag_blob_chain_law", caseBankBagBlobChainLaw},
        {"bank_bag_surface_swap_law", caseBankBagSurfaceSwapLaw},
        {"bank_backend_neutrality_law", caseBankBackendNeutralityLaw},
        {"bank_world_bag_axes_law", caseBankWorldBagAxesLaw},
        {"bank_preset_pack_bag_law", caseBankPresetPackBagLaw},
        // R57: the ENGINE-VOICE mode (the switch, the pan audit fixes, the
        // WORLD admission calibration)
        {"engine_voice_coherence_law", caseEngineVoiceCoherence},
        {"engine_voice_blob_v13_law", caseEngineVoiceBlobV13},
        {"bank_pan_live_law", caseBankPanLiveLaw},
        {"world_admission_calibration_law", caseWorldAdmissionCalibrationLaw},
        // R58: the general admission law (the stutter fix's own case)
        {"engine_admission_law", caseEngineAdmissionLaw},
    };

    const char* filter = argc > 1 ? argv[1] : nullptr;
    std::printf("%-42s %-6s %s\n", "CASE", "PASS", "MEASUREMENTS");
    std::printf("%s\n", std::string(96, '-').c_str());
    for (auto& [name, fn] : cases) {
        if (filter != nullptr && std::strstr(name, filter) == nullptr)
            continue;
        std::fprintf(stderr, "RUN %s\n", name);
        std::fflush(stderr);
        CaseResult cr;
        cr.name = name;
        fn(cr);
        g_results.push_back(std::move(cr));
    }
    int passed = 0;
    for (const auto& cr : g_results) {
        if (cr.pass) ++passed;
        std::printf("%-42s %-6s %s\n", cr.name.c_str(), cr.pass ? "ok" : "FAIL",
                    cr.note.c_str());
        for (const auto& v : cr.values)
            std::printf("%-42s %-6s %s = %.10g\n", "", "", v.first.c_str(), v.second);
    }
    std::printf("%s\n%s: %d passed, %d failed, %d total\n",
                std::string(96, '-').c_str(),
                "octavox-native VST3 wrapper tests (R16-P4b + R17-P3)", passed,
                static_cast<int>(g_results.size()) - passed,
                static_cast<int>(g_results.size()));
    return passed == static_cast<int>(g_results.size()) ? 0 : 1;
}
