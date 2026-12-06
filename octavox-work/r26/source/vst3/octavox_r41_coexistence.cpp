// ---------------------------------------------------------------------------
// PITCHLAB R41 -- the DEEP-HARMONICS COEXISTENCE PROBE (the round's crown
// proof, on the user's report: "a harmonikus generátor 5-6 harmonikust
// generál E3 feletti zónában; egy mély hangot kellene generálnia").
// ============================================================================
// WHAT THIS TOOL PROVES, on the REAL shipped bundles (the previous delivery
// round's PitchLab_Lagrange6_Balanced_R40.vst3 and THIS round's
// PitchLab_Lagrange6_Balanced_R41.vst3), loaded SIMULTANEOUSLY into this
// ONE process -- exactly the situation in a host whose plug-in folder
// contains both rounds:
//
//   1. BOTH modules load; each factory answers with its OWN round-tagged
//      class (the side-by-side law, R40); the names differ by the tag.
//   2. DEFAULT-SURFACE LOCKSTEP IS BIT-IDENTICAL: with the factory
//      defaults (harmonics OFF -- the bit-neutral law), the two rounds'
//      audio is sample-for-sample identical -- R41 changed the ACTIVE
//      harmonics path ONLY.
//   3. THE FIX, MEASURED ON THE REAL MODULES: with Harmonics ON and a
//      65 Hz bass input (tracked by the engine), the generated layers
//      (out(harmOn) - out(harmOff)) of the two rounds DIFFER, and the
//      spectra split exactly at the E3 line:
//        - R40's layer carries the 2f..6f stack 130..390 Hz (the
//          reported mid-range buzz: 195/260/325/390 all above E3);
//        - R41's layer carries ONLY the deep 130 Hz octave line; every
//          probe above the 165 Hz ceiling measures at the noise floor.
//   4. STATE ROUND-INDEPENDENCE (the R40 law unchanged): the default
//      blobs are byte-identical; the old round's blob restores into the
//      new instance and drives it identically.
//
// Honest scope label: SDK module loader + factory contract + audio
// comparison in one offline process.  NOT a DAW compatibility claim.
//
// Deliberately NOT variant-compiled (no wrapper headers): both expected
// class identities are hardcoded -- the R41 and R40 round-tagged mints.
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
// fixed constants + the two hardcoded round-tagged class identities
//==========================================================================
namespace {

constexpr double kSampleRate = 48000.0;
constexpr int kDurationSeconds = 3;
constexpr int kTotalSamples = static_cast<int>(kSampleRate) * kDurationSeconds;
constexpr int kMaxBlock = 4096;
constexpr double kE3LineHz = 165.0;  // the R41 deep ceiling

// THIS round's processor class FUID (the R41 round-tagged mint)
constexpr uint32_t kR41P1 = 0xEA63B8B2u, kR41P2 = 0xD8DA4EDDu;
constexpr uint32_t kR41P3 = 0x9D0F147Fu, kR41P4 = 0x84126DBDu;
// the previous round's processor class FUID (the R40 round-tagged mint)
constexpr uint32_t kR40P1 = 0x2463B082u, kR40P2 = 0x0D3ABAADu;
constexpr uint32_t kR40P3 = 0x5CB5B374u, kR40P4 = 0xA4A5F9BEu;

const VST3::UID kCidR41{kR41P1, kR41P2, kR41P3, kR41P4};
const VST3::UID kCidR40{kR40P1, kR40P2, kR40P3, kR40P4};

// the expected factory-registered display names
const char* kNameR41 = "PitchLab Harmonizer Lagrange6 Balanced R41";
const char* kNameR40 = "PitchLab Harmonizer Lagrange6 Balanced R40";

// parameter ids of the wrapper's surface (hardcoded: no wrapper headers)
constexpr uint32_t kPidBypass = 0, kPidPitch = 1, kPidVoices = 2;
constexpr uint32_t kPidSpread = 3, kPidFeedback = 4, kPidWetDry = 5;
constexpr uint32_t kPidHarmOn = 44, kPidHarmLevel = 45, kPidHarmShape = 46;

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

// deterministic stimulus: a 65 Hz bass tone + a quiet 5th + LCG noise --
// the engine tracks 65 Hz (inside [f0_min, E2]: the R41 bank's single
// deep octave line at 130 Hz; the R40 bank's full 130..390 stack).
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
    NoiseLcg rng(424242424242ULL);
    const double k2pi = 6.283185307179586476925286766559;
    for (int k = 0; k < kTotalSamples; ++k) {
        const double t = static_cast<double>(k) / kSampleRate;
        const double tone = 0.40 * std::sin(k2pi * 65.0 * t) +
                            0.08 * std::sin(k2pi * 97.5 * t);
        const double noise = (2.0 * rng.next01() - 1.0) * 0.02;
        in[static_cast<size_t>(k)] = static_cast<float>(tone + noise);
    }
}

// Goertzel amplitude of a frequency in a float buffer (the probe's ear)
double goertzelAmp(const std::vector<float>& x, int from, int to, double f) {
    const double w = 6.28318530717958647692 * f / kSampleRate;
    const double coeff = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (int i = from; i < to; ++i) {
        const double s0 = x[static_cast<size_t>(i)] + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double p = s1 * s1 + s2 * s2 - coeff * s1 * s2;
    return 2.0 * std::sqrt(p > 0.0 ? p : 0.0) / (to - from);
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

    // the default surface (everything at factory defaults) or the
    // harmonics-ON surface (level 0 dB, shape 0.5)
    void addParams(ParameterChanges& ch, bool harmOn) {
        auto ev = [&](uint32_t id, double norm) {
            int32_t idx = 0;
            IParamValueQueue* q = ch.addParameterData(id, idx);
            if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
        };
        ev(kPidBypass, 0.0);   // bypass OFF
        ev(kPidWetDry, 1.0);   // all-wet
        if (harmOn) {
            ev(kPidHarmOn, 1.0);           // Harmonics Enable ON
            ev(kPidHarmLevel, 24.0 / 36.0); // 0 dB ([-24,+12])
            ev(kPidHarmShape, 0.5);         // mid shape
        }
    }

    void render(const std::vector<float>& in, std::vector<float>& out, bool harmOn) {
        out.assign(in.size(), 0.0f);
        for (int off = 0; off < kTotalSamples; off += kMaxBlock) {
            const int n = std::min(kMaxBlock, kTotalSamples - off);
            ParameterChanges ch;
            addParams(ch, harmOn);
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
            std::fprintf(stderr, "usage: %s --new <PitchLab_Lagrange6_Balanced_R41.vst3> "
                                 "--old <PitchLab_Lagrange6_Balanced_R40.vst3>\n", argv[0]);
            return 2;
        }
    }
    if (pathNew.empty() || pathOld.empty() || !fileExists(pathNew) || !fileExists(pathOld)) {
        std::fprintf(stderr, "error: both bundles must exist\n  new: %s\n  old: %s\n",
                     pathNew.c_str(), pathOld.c_str());
        return 2;
    }

    std::printf("R41 DEEP-HARMONICS COEXISTENCE PROBE\n");
    std::printf("  new (this round) : %s\n", pathNew.c_str());
    std::printf("  old (previous)   : %s\n", pathOld.c_str());
    std::printf("\n[1] simultaneous load + factory identity\n");

    HostApplication hostCtx;
    Session nw, old;
    const bool okN = nw.load(pathNew, &hostCtx, kCidR41, "R41");
    const bool okO = old.load(pathOld, &hostCtx, kCidR40, "R40");
    if (!okN || !okO) return 1;

    std::printf("\n[2] the side-by-side identity laws\n");
    check(nw.classIdStr != old.classIdStr,
          "the two processor class FUIDs differ (distinct plug-ins for the host)");
    check(std::strcmp(nw.className.c_str(), kNameR41) == 0,
          "the new factory registers the round-tagged name (... R41)");
    check(std::strcmp(old.className.c_str(), kNameR40) == 0,
          "the old factory registers the previous round's name (... R40)");
    check(nw.className.substr(0, nw.className.size() - 1) ==
              old.className.substr(0, old.className.size() - 1) &&
              nw.className.size() == old.className.size(),
          "the names differ exactly by the round tag (R41 vs R40)");
    check(nw.paramCount == old.paramCount && nw.paramCount == 50,
          "both expose the identical 50-parameter host surface (ids 0..49)");

    std::printf("\n[3] DEFAULT-surface lockstep (harmonics OFF: the bit-neutral law)\n");
    std::vector<float> in;
    makeInput(in);
    std::vector<float> dN, dO;
    nw.render(in, dN, false);
    old.render(in, dO, false);
    long long diffD = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (dN[static_cast<size_t>(k)] != dO[static_cast<size_t>(k)]) ++diffD;
    std::printf("  %d samples, %lld differing\n", kTotalSamples, diffD);
    check(diffD == 0, "the DEFAULT surfaces' audio is BIT-IDENTICAL "
                      "(R41 touched only the ACTIVE harmonics path)");

    std::printf("\n[4] THE FIX, measured on both real modules (65 Hz bass, harm ON)\n");
    std::vector<float> hN, hO;
    nw.render(in, hN, true);
    old.render(in, hO, true);
    std::vector<float> layerN(kTotalSamples), layerO(kTotalSamples);
    for (int k = 0; k < kTotalSamples; ++k) {
        layerN[static_cast<size_t>(k)] = hN[static_cast<size_t>(k)] - dN[static_cast<size_t>(k)];
        layerO[static_cast<size_t>(k)] = hO[static_cast<size_t>(k)] - dO[static_cast<size_t>(k)];
    }
    long long diffL = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (layerN[static_cast<size_t>(k)] != layerO[static_cast<size_t>(k)]) ++diffL;
    std::printf("  the generated layers differ in %lld / %d samples\n",
                diffL, kTotalSamples);
    check(diffL > 0, "the harmonics layers DIFFER (the fix is audible-path real)");
    // the spectral split at the E3 line (the settled last 2 s)
    const int from = kTotalSamples / 3;
    struct Probe { double hz; const char* tag; };
    const Probe probes[] = {
        {130.0, "2f0 (the deep octave line)"},
        {195.0, "3f0 (ABOVE E3)"},
        {260.0, "4f0 (ABOVE E3)"},
        {325.0, "5f0 (ABOVE E3)"},
        {390.0, "6f0 (ABOVE E3)"},
    };
    double minDeepN = 1e9, maxAboveN = 0.0, maxAboveO = 0.0;
    for (const Probe& pb : probes) {
        const double aN = goertzelAmp(layerN, from, kTotalSamples, pb.hz);
        const double aO = goertzelAmp(layerO, from, kTotalSamples, pb.hz);
        std::printf("  %6.1f Hz  %-26s  R41: %8.5f   R40: %8.5f\n",
                    pb.hz, pb.tag, aN, aO);
        if (pb.hz <= kE3LineHz) minDeepN = std::min(minDeepN, aN);
        else {
            maxAboveN = std::max(maxAboveN, aN);
            maxAboveO = std::max(maxAboveO, aO);
        }
    }
    check(minDeepN > 0.005, "R41: the deep 130 Hz octave line is present");
    check(maxAboveN < minDeepN / 10.0,
          "R41: NOTHING above the E3 line (the deep-ceiling law)");
    check(maxAboveO > 0.005,
          "R40: the mid-range stack above E3 is present (the reported bug, "
          "measured on the shipped R40 module)");

    std::printf("\n[5] state round-independence (the R40 law, on the UNCHANGED "
                "default surface)\n");
    // [4]'s harmonics-ON queues are live processor surface; a DSP-changed
    // round's fair lockstep claim is the DEFAULT surface ([4] just proved
    // the changed path differs BY DESIGN). Return both instances to the
    // factory defaults through a real param queue + process pass, then
    // save / cross-restore / compare on that surface.
    {
        std::vector<float> dummy(static_cast<size_t>(kMaxBlock), 0.0f);
        std::vector<float> outD(static_cast<size_t>(kMaxBlock), 0.0f);
        for (Session* s : {&nw, &old}) {
            ParameterChanges ch;
            auto ev = [&](uint32_t id, double norm) {
                int32_t idx = 0;
                IParamValueQueue* q = ch.addParameterData(id, idx);
                if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
            };
            ev(kPidBypass, 0.0);
            ev(kPidWetDry, 1.0);
            ev(kPidHarmOn, 0.0);              // back to factory default OFF
            ev(kPidHarmLevel, 24.0 / 36.0);   // 0 dB default
            ev(kPidHarmShape, 0.0);           // 0 default
            s->drive(dummy.data(), outD.data(), kMaxBlock, &ch);
        }
    }
    std::vector<char> blobN, blobO;
    check(nw.saveState(blobN) && old.saveState(blobO), "both instances save state");
    std::printf("  blob sizes: new %d bytes, old %d bytes; magic '%.4s' / '%.4s'\n",
                static_cast<int>(blobN.size()), static_cast<int>(blobO.size()),
                blobN.size() >= 4 ? blobN.data() : "????",
                blobO.size() >= 4 ? blobO.data() : "????");
    check(blobN.size() == blobO.size() &&
              std::memcmp(blobN.data(), blobO.data(), blobN.size()) == 0,
          "the saved default state blobs are BYTE-IDENTICAL across the rounds");
    check(nw.restoreState(blobO), "the old round's blob restores into the new instance");
    check(old.restoreState(blobO), "the old round's blob restores into the old instance");
    std::vector<float> outN2, outO2;
    nw.render(in, outN2, false);
    old.render(in, outO2, false);
    long long diff2 = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (outN2[static_cast<size_t>(k)] != outO2[static_cast<size_t>(k)]) ++diff2;
    std::printf("  post-restore lockstep: %lld differing samples\n", diff2);
    check(diff2 == 0, "the restored old session drives both rounds' engines "
                      "BIT-IDENTICALLY");

    nw.shutdown();
    old.shutdown();

    std::printf("\n%s: %s (%d failure%s)\n", "r41-coexistence",
                g_failures == 0 ? "ALL LAWS HOLD" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
