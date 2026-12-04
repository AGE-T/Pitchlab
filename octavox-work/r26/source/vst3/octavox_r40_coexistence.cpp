// ---------------------------------------------------------------------------
// PITCHLAB R40 -- the ROUND-TAGGED COEXISTENCE PROBE (the versioned-build
// round's crown proof, delivered on the user's request: "mindig felul kell
// irjam a regit es a vst sem jelenik meg ugyanazzal a nevvel, nem tudom
// oket osszehasonlitani").
// ============================================================================
// WHAT THIS TOOL PROVES, on the REAL shipped bundles (the previous delivery
// round's PitchLab_Lagrange6_Balanced.vst3 and THIS round's
// PitchLab_Lagrange6_Balanced_R40.vst3), loaded SIMULTANEOUSLY into this
// ONE process -- exactly the situation in a host whose plug-in folder
// contains both rounds after the versioned-build law:
//
//   1. BOTH modules load (two real dlopen()s of distinct .so files that
//      export identical symbol names); each live factory answers with its
//      OWN class -- the round-tagged FUID differs from the retired
//      lineage FUID (the side-by-side law: a host keys a plug-in by its
//      processor CLASS FUID, so distinct FUIDs = two distinct plug-ins).
//   2. The two factory-registered DISPLAY NAMES differ exactly by the
//      round tag ("PitchLab Harmonizer Lagrange6 Balanced" vs
//      "... Balanced R40") -- told apart at a glance in the host list.
//   3. One processor instance is created from EACH factory at the same
//      time, driven in lockstep with byte-identical input + parameters
//      (pitch -5 st, all-wet): the DSP core is UNCHANGED this round, so
//      the two versions' audio is BIT-IDENTICAL -- the round changed the
//      identity, not the sound.
//   4. STATE ROUND-INDEPENDENCE: the state blob saved by the OLD round's
//      instance is BYTE-IDENTICAL to the one saved by the NEW round's
//      instance ('OVR1' v5), and restoring the OLD blob into the NEW
//      instance drives it identically (the lockstep outputs stay
//      bit-identical) -- old sessions' settings carry into the new round.
//
// Honest scope label: SDK module loader + factory contract + audio
// comparison in one offline process.  NOT a DAW compatibility claim.
//
// This tool is deliberately NOT variant-compiled (no wrapper headers): both
// expected class identities are hardcoded below -- the R40 round-tagged
// mint and the R16-R39 lineage it retires.
// ---------------------------------------------------------------------------
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/common/memorystream.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/base/funknown.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

//==========================================================================
// fixed constants + the two hardcoded class identities
//==========================================================================
namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kDurationSeconds = 3;
constexpr int kTotalSamples = static_cast<int>(kSampleRate) * kDurationSeconds;
constexpr int kMaxBlock = 4096;

// THIS round's processor class FUID (the R40 round-tagged mint)
constexpr uint32_t kR40P1 = 0x2463B082u, kR40P2 = 0x0D3ABAADu;
constexpr uint32_t kR40P3 = 0x5CB5B374u, kR40P4 = 0xA4A5F9BEu;
// the retired R16-R39 lineage processor class FUID (the previous rounds)
constexpr uint32_t kLinP1 = 0x6F4E6258u, kLinP2 = 0x9A3142E1u;
constexpr uint32_t kLinP3 = 0x8F3C5A97u, kLinP4 = 0x1D2B4E60u;

const VST3::UID kCidR40{kR40P1, kR40P2, kR40P3, kR40P4};
const VST3::UID kCidLineage{kLinP1, kLinP2, kLinP3, kLinP4};

// the expected factory-registered display names
const char* kNameR40 = "PitchLab Harmonizer Lagrange6 Balanced R40";
const char* kNameLineage = "PitchLab Harmonizer Lagrange6 Balanced";

// parameter ids of the wrapper's global surface (hardcoded: no wrapper
// headers in this tool) + normalization from the published domains
constexpr uint32_t kPidBypass = 0, kPidPitch = 1, kPidVoices = 2;
constexpr uint32_t kPidSpread = 3, kPidFeedback = 4, kPidWetDry = 5;

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++g_failures;
}

bool fileExists(const std::string& p) {
    FILE* f = std::fopen(p.c_str(), "rb");
    if (f) { std::fclose(f); return true; }
    return false;
}

// deterministic stimulus: 220 Hz * 0.35 + 330 Hz * 0.2 + LCG noise * 0.05
struct NoiseLcg {
    uint64_t s;
    explicit NoiseLcg(uint64_t seed) : s(seed ? seed : 1) {}
    double next01() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint64_t r = (s >> 11) & ((1ULL << 53) - 1ULL);
        return static_cast<double>(r) / 9007199254740992.0;
    }
};

void makeInput(std::vector<float>& in) {
    in.assign(static_cast<size_t>(kTotalSamples), 0.0f);
    NoiseLcg rng(987654321ULL);
    const double k2pi = 6.283185307179586476925286766559;
    for (int k = 0; k < kTotalSamples; ++k) {
        const double t = static_cast<double>(k) / kSampleRate;
        const double tone = 0.35 * std::sin(k2pi * 220.0 * t) +
                            0.20 * std::sin(k2pi * 330.0 * t);
        const double noise = (2.0 * rng.next01() - 1.0) * 0.05;
        in[static_cast<size_t>(k)] = static_cast<float>(tone + noise);
    }
}

//--------------------------------------------------------------------------
// one loaded module + one live processor instance (the host side)
//--------------------------------------------------------------------------
struct Session {
    VST3::Hosting::Module::Ptr module;
    IPtr<IComponent> component;
    IPtr<IAudioProcessor> audio;
    IPtr<IEditController> edit;
    std::string path, className, classIdStr, classVersion, category;
    int paramCount = -1;
    bool instantiated = false;

    bool load(const std::string& p, HostApplication* ctx, const VST3::UID& expectCid,
              const char* label) {
        std::string err;
        module = VST3::Hosting::Module::create(p, err);
        if (!module) {
            std::printf("  [FAIL] %s: Module::create failed: %s\n", label, err.c_str());
            ++g_failures;
            return false;
        }
        const auto factory = module->getFactory();
        const auto infos = factory.classInfos();
        int audioClasses = 0;
        bool found = false;
        for (const auto& ci : infos) {
            if (ci.category().find("Audio Module Class") == std::string::npos) continue;
            ++audioClasses;
            className = ci.name();
            classIdStr = ci.ID().toString();
            classVersion = ci.version();
            category = ci.category();
            if (ci.ID() == expectCid) found = true;
        }
        std::printf("  %s factory: %d class(es); audio class \"%s\" id %s version %s\n",
                    label, static_cast<int>(infos.size()), className.c_str(),
                    classIdStr.c_str(), classVersion.c_str());
        check(audioClasses == 1 && found,
              (std::string(label) + ": exactly one Audio Module Class with the expected id")
                  .c_str());
        component = factory.createInstance<IComponent>(expectCid);
        if (!component) { check(false, "createInstance by class id"); return false; }
        IAudioProcessor* ap = nullptr;
        if (component->queryInterface(IAudioProcessor::iid,
                                      reinterpret_cast<void**>(&ap)) == kResultTrue && ap)
            audio = IPtr<IAudioProcessor>(ap);
        IEditController* ec = nullptr;
        if (component->queryInterface(IEditController::iid,
                                      reinterpret_cast<void**>(&ec)) == kResultTrue && ec)
            edit = IPtr<IEditController>(ec);
        if (component->initialize(ctx) != kResultOk) {
            check(false, "initialize(host context)"); return false;
        }
        if (edit) paramCount = edit->getParameterCount();
        SpeakerArrangement mono = SpeakerArr::kMono;
        if (audio->setBusArrangements(&mono, 1, &mono, 1) != kResultOk) {
            check(false, "mono bus negotiation"); return false;
        }
        ProcessSetup ps;
        std::memset(&ps, 0, sizeof(ps));
        ps.processMode = kRealtime;
        ps.symbolicSampleSize = kSample32;
        ps.sampleRate = kSampleRate;
        ps.maxSamplesPerBlock = kMaxBlock;
        if (audio->setupProcessing(ps) != kResultOk || component->setActive(true) != kResultOk ||
            audio->setProcessing(true) != kResultOk) {
            check(false, "activate"); return false;
        }
        instantiated = true;
        return true;
    }

    // one block through the live instance (planar mono, separate in/out)
    void drive(const float* in, float* out, int n, IParameterChanges* ch) {
        AudioBusBuffers ib{}, ob{};
        ib.numChannels = 1;
        ib.channelBuffers32 = const_cast<float**>(&in);
        ob.numChannels = 1;
        ob.channelBuffers32 = &out;
        AudioBusBuffers inB[1] = {ib}, outB[1] = {ob};
        ProcessData pd{};
        pd.processMode = kRealtime;
        pd.symbolicSampleSize = kSample32;
        pd.numSamples = n;
        pd.inputs = inB;
        pd.numInputs = 1;
        pd.outputs = outB;
        pd.numOutputs = 1;
        pd.inputParameterChanges = ch;
        audio->process(pd);
    }

    void addParams(ParameterChanges& ch, double pitchSt) {
        auto ev = [&](uint32_t id, double norm) {
            int32_t idx = 0;
            IParamValueQueue* q = ch.addParameterData(id, idx);
            if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
        };
        ev(kPidBypass, 0.0);                     // bypass OFF
        ev(kPidPitch, (pitchSt + 24.0) / 48.0);  // [-24,+24]
        ev(kPidVoices, 0.0);                     // 1 voice
        ev(kPidSpread, 0.0);                     // OFF
        ev(kPidFeedback, 0.0);                   // 0
        ev(kPidWetDry, 1.0);                     // all-wet
    }

    // full-stream render (fresh engine state is NOT reset here: the caller
    // controls activation; used for the lockstep comparisons)
    void render(const std::vector<float>& in, std::vector<float>& out, double pitchSt,
                bool withParams) {
        out.assign(in.size(), 0.0f);
        for (int off = 0; off < kTotalSamples; off += kMaxBlock) {
            const int n = std::min(kMaxBlock, kTotalSamples - off);
            ParameterChanges ch;
            if (withParams) addParams(ch, pitchSt);
            drive(in.data() + off, out.data() + off, n, &ch);
        }
    }

    bool saveState(std::vector<char>& blob) {
        MemoryStream ms;
        if (component->getState(&ms) != kResultOk) return false;
        const int n = static_cast<int>(ms.getSize());
        blob.assign(static_cast<size_t>(n), 0);
        int64 pos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos);
        int32 got = 0;
        ms.read(blob.data(), n, &got);
        return got == n;
    }

    bool restoreState(const std::vector<char>& blob) {
        MemoryStream ms(const_cast<char*>(blob.data()),
                        static_cast<TSize>(blob.size()));
        return component->setState(&ms) == kResultOk;
    }

    void shutdown() {
        if (audio) audio->setProcessing(false);
        if (component) { if (instantiated) component->terminate(); }
        edit = nullptr; audio = nullptr; component = nullptr; module = nullptr;
    }
};

}  // namespace

//==========================================================================
// main
//==========================================================================
int main(int argc, char** argv) {
    std::string pathNew, pathOld;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--new" && i + 1 < argc) pathNew = argv[++i];
        else if (a == "--old" && i + 1 < argc) pathOld = argv[++i];
        else {
            std::fprintf(stderr, "usage: %s --new <PitchLab_Lagrange6_Balanced_R40.vst3> "
                                 "--old <PitchLab_Lagrange6_Balanced.vst3>\n", argv[0]);
            return 2;
        }
    }
    if (pathOld.empty()) {
        // default: the R38 delivery reference next to this tool's outputs
        const char* env = std::getenv("OCTAVOX_R38_REFERENCE");
        pathOld = env ? env : "";
    }
    if (pathNew.empty() || pathOld.empty() || !fileExists(pathNew) || !fileExists(pathOld)) {
        std::fprintf(stderr, "error: both bundles must exist\n  new: %s\n  old: %s\n",
                     pathNew.c_str(), pathOld.c_str());
        return 2;
    }

    std::printf("R40 ROUND-TAGGED COEXISTENCE PROBE\n");
    std::printf("  new (this round) : %s\n", pathNew.c_str());
    std::printf("  old (previous)   : %s\n", pathOld.c_str());
    std::printf("\n[1] simultaneous load + factory identity\n");

    HostApplication hostCtx;  // one host context shared by both instances
    Session nw, old;
    const bool okN = nw.load(pathNew, &hostCtx, kCidR40, "R40");
    const bool okO = old.load(pathOld, &hostCtx, kCidLineage, "R38/lineage");
    if (!okN || !okO) return 1;

    std::printf("\n[2] the side-by-side identity laws\n");
    check(nw.classIdStr != old.classIdStr,
          "the two processor class FUIDs differ (distinct plug-ins for the host)");
    check(std::strcmp(nw.className.c_str(), kNameR40) == 0,
          "the new factory registers the round-tagged name");
    check(std::strcmp(old.className.c_str(), kNameLineage) == 0,
          "the old factory registers the untagged lineage name");
    check(nw.className == std::string(kNameLineage) + " R40",
          "the names differ exactly by the round tag");
    check(nw.paramCount == old.paramCount && nw.paramCount == 50,
          "both expose the identical 50-parameter host surface (ids 0..49)");

    std::printf("\n[3] lockstep audio (pitch -5 st, all-wet; the DSP is unchanged)\n");
    std::vector<float> in, outN, outO;
    makeInput(in);
    nw.render(in, outN, -5.0, true);
    old.render(in, outO, -5.0, true);
    long long diff = 0;
    double maxD = 0.0;
    for (int k = 0; k < kTotalSamples; ++k) {
        const double d = std::fabs(static_cast<double>(outN[static_cast<size_t>(k)]) -
                                   static_cast<double>(outO[static_cast<size_t>(k)]));
        if (d > 0.0) ++diff;
        if (d > maxD) maxD = d;
    }
    std::printf("  %d samples, %lld differing, max |diff| = %.9g\n",
                kTotalSamples, diff, maxD);
    check(diff == 0, "the two rounds' audio is BIT-IDENTICAL (identity changed, not sound)");

    std::printf("\n[4] state round-independence\n");
    std::vector<char> blobN, blobO;
    check(nw.saveState(blobN) && old.saveState(blobO), "both instances save state");
    std::printf("  blob sizes: new %d bytes, old %d bytes; magic '%.4s' / '%.4s'\n",
                static_cast<int>(blobN.size()), static_cast<int>(blobO.size()),
                blobN.size() >= 4 ? blobN.data() : "????",
                blobO.size() >= 4 ? blobO.data() : "????");
    check(blobN.size() == blobO.size() &&
              std::memcmp(blobN.data(), blobO.data(), blobN.size()) == 0,
          "the saved state blobs are BYTE-IDENTICAL across the two rounds");
    // Cross-round restore, apples to apples: setState while ACTIVE is the
    // documented full engine re-prepare (octavox_native_processor.cpp: the
    // engine resets its grain history), so the fair comparison restores the
    // SAME old-round blob into BOTH instances (both go through the identical
    // reset+surface path) and renders both WITHOUT parameter queues -- the
    // restored session must drive the two rounds' engines IDENTICALLY.
    check(nw.restoreState(blobO), "the old round's blob restores into the new instance");
    check(old.restoreState(blobO), "the old round's blob restores into the old instance");
    std::vector<float> outN2, outO2;
    nw.render(in, outN2, -5.0, false);
    old.render(in, outO2, -5.0, false);
    long long diff2 = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (outN2[static_cast<size_t>(k)] != outO2[static_cast<size_t>(k)]) ++diff2;
    std::printf("  post-restore lockstep: %lld differing samples\n", diff2);
    check(diff2 == 0, "the restored old session drives both rounds' engines "
                      "BIT-IDENTICALLY");

    nw.shutdown();
    old.shutdown();

    std::printf("\n%s: %s (%d failure%s)\n", "r40-coexistence",
                g_failures == 0 ? "ALL LAWS HOLD" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
