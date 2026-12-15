// ---------------------------------------------------------------------------
// PITCHLAB R56 coexistence probe -- THE SURFACE CLOSURE (R49 vs R56)
// ============================================================================
// The R4x/R52-R55 pattern, re-minted for the round: the R49 and R56 bundles
// load SIDE BY SIDE in one process (hosts key plugins by the processor class
// FUID -- the R40 per-round mint law) and the frozen core's output is
// compared across the rounds. The R56 laws:
//   1. THE SIDE-BY-SIDE LOAD (the scan-conflict law, R40)
//   2. THE APPEND LAW: R56 exposes 80 parameters -- R49's 67 UNCHANGED
//      (the R52 iron rule 3: only the engine-choice domain ever appends;
//      the R56 bag rides the v12 STATE SECTION, never the parameter count)
//   3. THE DEFAULT-SURFACE LOCKSTEP: the R56 default renders bit-identically
//      to the R49 default (0/144000) -- the default bag = the R55
//      preset-baked constants (the default-neutrality law's cross-round
//      statement)
//   4. THE BANK WET live + deterministic; the mix/master gates fold back
//   5. THE STATE CHAIN: a v10 blob from R49 restores into R56 (the v12
//      blob's bag section takes the canonical defaults -- every v1..v11
//      blob restores with the R55 configuration exactly)
//   6. THE BACKEND-NEUTRALITY LAW (R56, the surface closure's crown): for
//      EVERY engine selector choice (all seven, 0..6) with the bank enabled
//      and the MIX at 0, the R56 module renders bit-identically to the R49
//      module's default -- the surface is neutral to the backend choice
//      through the mix gate: no engine selection ever disturbs the frozen
//      core's output, on either side of the version line.
//
// Usage: r56_coexistence <r56-bundle> <r49-bundle>
// ---------------------------------------------------------------------------
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace Steinberg;
using namespace Steinberg::Vst;

//--------------------------------------------------------------------------
// the two rounds' processor class FUIDs (the round-tagged mints)
// R56: {EB753197-B455F3A9-2B815477-F5A81ACE}  R49: {39D5EB3E-140662C1-4CF51779-8EC99CDD}
constexpr uint32_t kR56P1 = 0xEB753197u, kR56P2 = 0xB455F3A9u;
constexpr uint32_t kR56P3 = 0x2B815477u, kR56P4 = 0xF5A81ACEu;
constexpr uint32_t kR49P1 = 0x39D5EB3Eu, kR49P2 = 0x140662C1u;
constexpr uint32_t kR49P3 = 0x4CF51779u, kR49P4 = 0x8EC99CDDu;

const VST3::UID kCidR56{kR56P1, kR56P2, kR56P3, kR56P4};
const VST3::UID kCidR49{kR49P1, kR49P2, kR49P3, kR49P4};

const char* kNameR56 = "PitchLab Harmonizer Lagrange6 Balanced R56";
const char* kNameR49 = "PitchLab Harmonizer Lagrange6 Balanced R49";

// parameter ids (hardcoded: no wrapper headers). R52 APPENDS ids 67..79.
constexpr uint32_t kPidBypass = 0, kPidWetDry = 5;
constexpr uint32_t kPidChordMode = 50, kPidChordSeed = 51;
constexpr uint32_t kPidBanksMaster = 67, kPidBank1Enable = 68, kPidBank1Mix = 70;

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("  [%s] %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++g_failures;
}

struct NoiseLcg {
    uint64_t s;
    explicit NoiseLcg(uint64_t seed) : s(seed ? seed : 1) {}
    double next01() {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        const uint64_t r = (s >> 11) & ((1ULL << 53) - 1ULL);
        return static_cast<double>(r) / 9007199254740992.0;
    }
};

constexpr int kSampleRate = 48000;
constexpr int kMaxBlock = 1024;
constexpr int kSeconds = 3;
constexpr int kTotalSamples = kSampleRate * kSeconds;

//--------------------------------------------------------------------------
// one loaded module + one live processor instance (the host side)
//--------------------------------------------------------------------------
struct Session {
    VST3::Hosting::Module::Ptr module;
    IPtr<IComponent> component;
    IPtr<IAudioProcessor> audio;
    IPtr<IEditController> edit;
    std::string path, className, classIdStr, classVersion;
    int paramCount = -1;
    bool instantiated = false;

    bool load(const std::string& p, HostApplication* ctx, const VST3::UID& expectCid,
              const char* label, int processMode = kRealtime) {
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
        ps.processMode = processMode;   // R52: the two-lane law rides here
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

    void drive(const float* in, float* out, int n, IParameterChanges* ch, int mode) {
        AudioBusBuffers ib{}, ob{};
        ib.numChannels = 1;
        ib.channelBuffers32 = const_cast<float**>(&in);
        ob.numChannels = 1;
        ob.channelBuffers32 = &out;
        AudioBusBuffers inB[1] = {ib}, outB[1] = {ob};
        ProcessData pd{};
        pd.processMode = mode;
        pd.symbolicSampleSize = kSample32;
        pd.numSamples = n;
        pd.inputs = inB;
        pd.numInputs = 1;
        pd.outputs = outB;
        pd.numOutputs = 1;
        pd.inputParameterChanges = ch;
        audio->process(pd);
    }

    // The bank surface helper: the R55 slots pushed through the HOST QUEUE
    // (the law the wrapper tests also drive); the R49 ignores the ids it
    // does not know (append-only -- an R49 host never sends them, an R52
    // host may; the R49 module must not choke on extras it simply never
    // receives because the queue is per-instance).
    void addParams(ParameterChanges& ch, double master, double enable1, double mix1) {
        auto ev = [&](uint32_t id, double norm) {
            int32_t idx = 0;
            IParamValueQueue* q = ch.addParameterData(id, idx);
            if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
        };
        ev(kPidBypass, 0.0);
        ev(kPidWetDry, 1.0);
        ev(kPidBanksMaster, master);
        ev(kPidBank1Enable, enable1);
        ev(kPidBank1Mix, mix1);
    }

    void renderBank(std::vector<float>& out, const std::vector<float>& in,
                    double master, double enable1, double mix1, int mode) {
        std::fill(out.begin(), out.end(), 0.0f);
        ParameterChanges ch;
        addParams(ch, master, enable1, mix1);
        for (int off = 0; off < kTotalSamples; off += kMaxBlock)
            drive(in.data() + off, out.data() + off,
                  std::min(kMaxBlock, kTotalSamples - off),
                  off == 0 ? static_cast<IParameterChanges*>(&ch) : nullptr, mode);
    }
};

long diffCount(const std::vector<float>& a, const std::vector<float>& b) {
    long d = 0;
    for (int i = 0; i < kTotalSamples; ++i)
        if (a[static_cast<size_t>(i)] != b[static_cast<size_t>(i)]) ++d;
    return d;
}

int main(int argc, char** argv) {
    std::string pathR56 = argc > 1 ? argv[1] : "PitchLab_Lagrange6_Balanced_R56.vst3";
    std::string pathR49 = argc > 2 ? argv[2]
                                   : "/home/z/my-project/octavox-work/r49/pkg/"
                                     "PitchLab_Lagrange6_Balanced_R49.vst3";
    std::printf("R56 coexistence probe (the Surface Closure: the bag + the backend-neutrality law)\n");
    std::printf("  R56 bundle: %s\n  R49 bundle: %s\n\n", pathR56.c_str(),
                pathR49.c_str());

    // the shared stimulus: 220 Hz + a quiet fifth + LCG noise
    std::vector<float> in(static_cast<size_t>(kTotalSamples), 0.0f);
    {
        NoiseLcg rng(424242424242ULL);
        const double k2pi = 6.283185307179586476925286766559;
        for (int k = 0; k < kTotalSamples; ++k) {
            const double t = static_cast<double>(k) / kSampleRate;
            const double tone = 0.40 * std::sin(k2pi * 220.0 * t) +
                                0.08 * std::sin(k2pi * 330.0 * t);
            const double noise = (2.0 * rng.next01() - 1.0) * 0.02;
            in[static_cast<size_t>(k)] = static_cast<float>(tone + noise);
        }
    }

    HostApplication hostCtx;
    // THE DISCIPLINE (the R43/R45 probes' recorded lesson): a session that
    // has already rendered carries its own motor history -- every audio
    // comparison below runs on FRESH sessions.
    auto freshR56 = [&](int mode = kOffline) {
        Session* s = new Session();
        if (!s->load(pathR56, &hostCtx, kCidR56, "R56", mode))
            std::exit(1);
        return s;
    };

    std::printf("[1] the simultaneous load (the side-by-side law)\n");
    {
        Session r56a, r49a;
        if (!r56a.load(pathR56, &hostCtx, kCidR56, "R56(a)")) return 1;
        if (!r49a.load(pathR49, &hostCtx, kCidR49, "R49(a)")) return 1;
        check(r56a.className == kNameR56 && r49a.className == kNameR49,
              "the factory names differ by the round tag");
        check(r56a.classVersion == "1.17.0" && r49a.classVersion == "1.12.0",
              "the versions rolled (1.12.0 -> 1.17.0)");
        std::printf("\n[2] the append law (67 -> 80)\n");
        std::printf("  R49 parameters: %d, R56 parameters: %d\n", r49a.paramCount,
                    r56a.paramCount);
        check(r49a.paramCount == 67, "R49 exposes 67 parameters");
        check(r56a.paramCount == 80,
              "R56 exposes 80 parameters (ids 67..79 appended: the bank schema; the bag rides the v12 state section)");
    }

    std::vector<float> outA(static_cast<size_t>(kTotalSamples)),
        outB(static_cast<size_t>(kTotalSamples));

    std::printf("\n[3] the default-surface lockstep (the neutrality crown)\n");
    {
        Session* a = freshR56();
        Session* b = new Session();
        if (!b->load(pathR49, &hostCtx, kCidR49, "R49")) return 1;
        a->renderBank(outA, in, 0.0, 0.0, 1.0, kOffline);
        b->renderBank(outB, in, 0.0, 0.0, 1.0, kOffline);
        const long d = diffCount(outA, outB);
        std::printf("  default surface diffs: %ld / %d\n", d, kTotalSamples);
        check(d == 0, "the default lockstep is bit-identical (0/144000)");
        delete a; delete b;
    }

    std::printf("\n[4a] the bank wet is LIVE + DETERMINISTIC (the crown)\n");
    {
        Session* def = freshR56();
        def->renderBank(outA, in, 0.0, 0.0, 1.0, kOffline);  // default (master off)
        Session* w1 = freshR56();
        w1->renderBank(outB, in, 1.0, 1.0, 1.0, kOffline);   // master + bank 1
        const long dLive = diffCount(outA, outB);
        std::printf("  bank-on vs default: %ld diffs / %d\n", dLive, kTotalSamples);
        check(dLive > 1000, "the bank wet is live (differs from the default)");
        Session* w2 = freshR56();
        w2->renderBank(outB, in, 1.0, 1.0, 1.0, kOffline);
        const long dDet = diffCount(outA, outB);  // reuse: w2 vs default again
        Session* w3 = freshR56();
        std::vector<float> outC(static_cast<size_t>(kTotalSamples));
        w3->renderBank(outC, in, 1.0, 1.0, 1.0, kOffline);
        const long dPair = diffCount(outB, outC);
        std::printf("  fresh pair determinism: %ld diffs\n", dPair);
        check(dPair == 0, "a fresh pair renders the wet bit-identically");
        check(dDet == dLive, "the wet renders reproducibly (same diff count twice)");
        delete def; delete w1; delete w2; delete w3;
    }

    std::printf("\n[4b] the gates: mix 0 and master 0 (on the real module)\n");
    {
        Session* def = freshR56();
        def->renderBank(outA, in, 0.0, 0.0, 1.0, kOffline);
        Session* m0 = freshR56();
        m0->renderBank(outB, in, 1.0, 1.0, 0.0, kOffline);  // master on, mix 0
        const long dMix = diffCount(outA, outB);
        std::printf("  mix-0 vs default: %ld diffs\n", dMix);
        check(dMix == 0, "mix 0 folds back to the default bit-exactly");
        Session* g2 = freshR56();
        g2->renderBank(outB, in, 0.0, 1.0, 1.0, kOffline);  // master 0, bank on
        const long dMaster = diffCount(outA, outB);
        std::printf("  master-0 vs default: %ld diffs\n", dMaster);
        check(dMaster == 0,
              "an enabled bank under a closed master renders the default bit-exactly");
        delete def; delete m0; delete g2;
    }

    std::printf("\n[4d] THE WORLD BANK (the deep bank, selector 6, live + deterministic)\n");
    {
        // the engine selector event: bank 1 engine = 6 (native.world) --
        // the append-only choice law's newest value; the R49 module never
        // sees it (the probe drives only the R55 session).
        auto renderWorld = [&](std::vector<float>& o, double mix) {
            Session* st = freshR56();
            std::fill(o.begin(), o.end(), 0.0f);
            ParameterChanges ch;
            st->addParams(ch, 1.0, 1.0, mix);
            {   // bank 1 engine = 6 (native.world): plain 6 -> normalized
                // 1.0 on the 0..6 choice domain (the append-only law's
                // newest value)
                int32_t idx = 0;
                IParamValueQueue* q = ch.addParameterData(69, idx);
                if (q) { int32_t pidx = 0; q->addPoint(0, 1.0, pidx); }
            }
            for (int off = 0; off < kTotalSamples; off += kMaxBlock)
                st->drive(in.data() + off, o.data() + off,
                          std::min(kMaxBlock, kTotalSamples - off),
                          off == 0 ? static_cast<IParameterChanges*>(&ch) : nullptr,
                          kOffline);
            delete st;
        };
        std::vector<float> wA(static_cast<size_t>(kTotalSamples)),
            wB(static_cast<size_t>(kTotalSamples)), wM(static_cast<size_t>(kTotalSamples));
        renderWorld(wA, 1.0);
        renderWorld(wB, 1.0);
        renderWorld(wM, 0.0);
        Session* def = freshR56();
        def->renderBank(outA, in, 0.0, 0.0, 1.0, kOffline);
        delete def;
        const long dLive = diffCount(wA, outA);
        std::printf("  WORLD-on vs default: %ld diffs / %d\n", dLive, kTotalSamples);
        check(dLive > 1000, "the WORLD bank wet is live (the deep bank sings beside the frozen core)");
        const long dPair = diffCount(wA, wB);
        std::printf("  WORLD fresh pair: %ld diffs\n", dPair);
        check(dPair == 0, "a fresh WORLD pair renders bit-identically (the double class)");
        const long dMix = diffCount(wM, outA);
        check(dMix == 0, "the WORLD bank at mix 0 folds back to the default");
    }

    std::printf("\n[5] the state chain (a v10 blob from R49 restores into R55)\n");
    {
        // an ACTIVE R49 surface: chord mode 9 + seed 777 (landed through
        // the HOST QUEUE -- the R49 probe's own recorded lesson)
        Session* r49s = new Session();
        if (!r49s->load(pathR49, &hostCtx, kCidR49, "R49")) return 1;
        {
            ParameterChanges ch;
            int32 idx = 0;
            auto ev = [&](uint32_t id, double norm) {
                IParamValueQueue* q = ch.addParameterData(id, idx);
                if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
            };
            ev(kPidBypass, 0.0);
            ev(kPidWetDry, 1.0);
            ev(kPidChordMode, 9.0 / 14.0);
            ev(kPidChordSeed, 777.0 / 4095.0);
            for (int off = 0; off < kTotalSamples; off += kMaxBlock)
                r49s->drive(in.data() + off, outB.data() + off,
                            std::min(kMaxBlock, kTotalSamples - off),
                            off == 0 ? static_cast<IParameterChanges*>(&ch) : nullptr,
                            kRealtime);
        }
        MemoryStream ms;
        check(r49s->component->getState(&ms) == kResultOk, "R49 getState");
        int64 pos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos);
        Session* r52s = freshR56();
        check(r52s->component->setState(&ms) == kResultOk,
              "the v10 blob restores into R55 (the append law)");
        const double masterNorm = r52s->edit->getParamNormalized(kPidBanksMaster);
        const double mixNorm = r52s->edit->getParamNormalized(kPidBank1Mix);
        const double modeNorm = r52s->edit->getParamNormalized(kPidChordMode);
        const double seedNorm = r52s->edit->getParamNormalized(kPidChordSeed);
        std::printf("  restored: banks master %.3f, bank1 mix %.3f, mode %.3f, seed %.3f\n",
                    masterNorm, mixNorm, modeNorm, seedNorm);
        check(masterNorm == 0.0,
              "the restored banks master sits at its inert default 0");
        check(mixNorm == 1.0, "the restored bank mix sits at its default 1");
        check(modeNorm == 9.0 / 14.0 && seedNorm == 777.0 / 4095.0,
              "the chord surface survives the v10 restore verbatim");
        // the honest chain law (the R49 probe's recorded discipline): the
        // ONE blob, restored into a fresh R49 AND a fresh R52, must drive
        // the two rounds BIT-IDENTICALLY.
        r52s->renderBank(outA, in, 0.0, 0.0, 1.0, kOffline);  // the restored surface
        Session* r49r = new Session();
        if (!r49r->load(pathR49, &hostCtx, kCidR49, "R49")) return 1;
        int64 pos2 = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos2);
        check(r49r->component->setState(&ms) == kResultOk,
              "the same v10 blob restores into a fresh R49");
        std::vector<float> r49rOut(static_cast<size_t>(kTotalSamples));
        r49r->renderBank(r49rOut, in, 0.0, 0.0, 1.0, kOffline);
        const long d = diffCount(outA, r49rOut);
        std::printf("  restored R56 session vs restored R49 session: %ld / %d diffs\n",
                    d, kTotalSamples);
        check(d == 0, "the restored blob drives both rounds bit-identically");
        delete r49s; delete r52s; delete r49r;
    }

    std::printf("\n[6] THE BACKEND-NEUTRALITY LAW (R56, the surface closure's crown)\n");
    {
        // For EVERY engine selector choice (all seven, 0..6) with the bank
        // enabled and the MIX at 0: the R56 module renders bit-identically
        // to the R49 module's default -- the surface is neutral to the
        // backend choice through the mix gate: no engine selection ever
        // disturbs the frozen core's output, on either side of the
        // version line. (The R56 bag-driven per-engine configs exist on
        // the R56 side; the R49 side never sees the appended domain.)
        Session* r49def = new Session();
        if (!r49def->load(pathR49, &hostCtx, kCidR49, "R49(def)")) return 1;
        r49def->renderBank(outA, in, 0.0, 0.0, 1.0, kOffline);
        bool allNeutral = true;
        for (int eng = 0; eng <= 6; ++eng) {
            Session* st = freshR56();
            std::fill(outB.begin(), outB.end(), 0.0f);
            ParameterChanges ch;
            st->addParams(ch, 1.0, 1.0, 0.0);  // master on, bank on, MIX 0
            {   // bank 1's engine selector = eng (plain -> normalized on
                // the 0..6 choice domain, the append-only law)
                int32_t idx = 0;
                IParamValueQueue* q = ch.addParameterData(69, idx);
                if (q) q->addPoint(0, static_cast<double>(eng) / 6.0, idx);
            }
            for (int off = 0; off < kTotalSamples; off += kMaxBlock)
                st->drive(in.data() + off, outB.data() + off,
                          std::min(kMaxBlock, kTotalSamples - off),
                          off == 0 ? static_cast<IParameterChanges*>(&ch) : nullptr,
                          kOffline);
            const long d = diffCount(outA, outB);
            std::printf("  engine %d at mix 0 vs the R49 default: %ld / %d diffs\n",
                        eng, d, kTotalSamples);
            if (d != 0) allNeutral = false;
            delete st;
        }
        check(allNeutral,
              "every engine choice at mix 0 folds back bit-exactly (the "
              "backend-neutrality law: the surface never depends on the "
              "backend through the mix gate, across the version line)");
        delete r49def;
    }

    std::printf("\n=====================================================\n");
    if (g_failures == 0)
        std::printf("ALL LAWS HOLD (0 failures)\n");
    else
        std::printf("FAILURES: %d\n", g_failures);
    // [R52: the immediate-exit law -- a multi-module host process that
    // carried the R52 bank pool: at the normal static-teardown the module
    // dlclose and the process-wide pool's thread lifetimes interleave in
    // an order this 20-second evidence tool does not own (the wrapper's
    // own lifecycle tests own the in-process laws). _Exit skips the
    // static destructors entirely: every law above is measured, printed
    // and flushed BEFORE this point.]
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(g_failures == 0 ? 0 : 1);
}
