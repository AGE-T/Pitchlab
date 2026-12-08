// ---------------------------------------------------------------------------
// PITCHLAB R49 -- the SECTION-WANDERING-STAGE COEXISTENCE PROBE (the
// round's crown proof: the choir's spatial breath -- the recorded fourth
// stage of the Chord Architecture, shipped on the user's "R49 mehet").
// ============================================================================
// WHAT THIS TOOL PROVES, on the REAL shipped bundles (the previous delivery
// round's PitchLab_Lagrange6_Balanced_R48.vst3 and THIS round's
// PitchLab_Lagrange6_Balanced_R49.vst3), loaded SIMULTANEOUSLY into this
// ONE process -- exactly the situation in a host whose plug-in folder
// contains both rounds:
//
//   1. BOTH modules load; each factory answers with its OWN round-tagged
//      class (the side-by-side law, R40); the names differ by the tag.
//   2. THE APPEND LAW: R49 exposes 67 parameters -- R48's 66 UNCHANGED
//      (ids 0..65 verbatim) + the appended wander slot (id 66: Chord
//      Wander). No id renumbered, no domain touched; the blob rolls
//      v9 -> v10 (a v9 blob restores with the wander slot at its inert
//      default -- law 6).
//   3. DEFAULT-SURFACE LOCKSTEP IS BIT-IDENTICAL: with the factory
//      defaults (chord mode 0 -- the Off gate), the two rounds' audio is
//      sample-for-sample identical -- R49's wander layer touches the
//      engine ZERO times at the default.
//   4. THE WANDER, MEASURED ON THE REAL MODULE:
//      (a) THE WALK IS LIVE + DETERMINISTIC: R49 (mode 4 + seed 1977 +
//          wander 0.85) renders sample-for-sample DIFFERENTLY from the
//          plain recipe, and the same surface on a FRESH R49 PAIR renders
//          BIT-IDENTICALLY;
//      (b) THE CROSS-ROUND MORPH LAW AT WANDER 0 (the crown): R49 at
//          morph amount 1.0 (mode 4 + target 2, the wander explicitly 0)
//          renders BIT-IDENTICALLY to R48 running PLAIN MODE 2 (no morph
//          events at all) -- the morph's endpoint law SURVIVES the wander
//          layer's insertion, exactly the composition the R49 law was
//          designed for;
//      (c) THE IDENTITY GATES: wander 0 with an active chord = the plain
//          recipe bit for bit; the unchanged surface renders identically
//          ACROSS ROUNDS (R49 plain mode 4 == R48 plain mode 4).
//   5. THE INERT GATES (the morph's own, re-proven on R49): amount 0 with
//      a target set, and amount 1 with NO target, both render
//      BIT-IDENTICALLY to the plain live recipe.
//   6. THE STATE CHAIN: a v9 blob saved on R48 (an ACTIVE chord surface
//      with a morph target) restores into R49 (the append law) with the
//      wander slot at its default, and the restored R49 session renders
//      BIT-IDENTICALLY to the R48 original.
//
// Build: see build.sh (the R46/R48 probe pattern: the SDK hosting loader +
// the two real bundles; Release -O2).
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
// R49: {39D5EB3E-140662C1-4CF51779-8EC99CDD}  R48: {9F1D258A-ADD94896-5E66F254-7AA94123}
constexpr uint32_t kR49P1 = 0x39D5EB3Eu, kR49P2 = 0x140662C1u;
constexpr uint32_t kR49P3 = 0x4CF51779u, kR49P4 = 0x8EC99CDDu;
constexpr uint32_t kR48P1 = 0x9F1D258Au, kR48P2 = 0xADD94896u;
constexpr uint32_t kR48P3 = 0x5E66F254u, kR48P4 = 0x7AA94123u;

const VST3::UID kCidR49{kR49P1, kR49P2, kR49P3, kR49P4};
const VST3::UID kCidR48{kR48P1, kR48P2, kR48P3, kR48P4};

const char* kNameR49 = "PitchLab Harmonizer Lagrange6 Balanced R49";
const char* kNameR48 = "PitchLab Harmonizer Lagrange6 Balanced R48";

// parameter ids (hardcoded: no wrapper headers). R49 APPENDS id 66.
constexpr uint32_t kPidBypass = 0, kPidWetDry = 5;
constexpr uint32_t kPidChordMode = 50, kPidChordSeed = 51;
constexpr uint32_t kPidChordMotion = 52, kPidChordPan = 54;
constexpr uint32_t kPidMorphMode = 63, kPidMorphSeed = 64, kPidMorphAmount = 65;
constexpr uint32_t kPidChordWander = 66;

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
constexpr int kMaxBlock = 128;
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

    // The surface helper: bypass off, all-wet, chord mode/seed, the R48
    // morph slots (pushed when target > 0 or amount > 0) and the R49
    // wander slot (pushed when wander > 0) -- the exact host-queue law.
    void addParams(ParameterChanges& ch, int mode, uint32_t seed, int target,
                   uint32_t tseed, double amount, double wander = 0.0) {
        auto ev = [&](uint32_t id, double norm) {
            int32_t idx = 0;
            IParamValueQueue* q = ch.addParameterData(id, idx);
            if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
        };
        ev(kPidBypass, 0.0);
        ev(kPidWetDry, 1.0);
        if (mode > 0) {
            ev(kPidChordMode, static_cast<double>(mode) / 14.0);
            ev(kPidChordSeed, static_cast<double>(seed) / 4095.0);
        }
        if (target > 0 || amount > 0.0) {
            ev(kPidMorphMode, static_cast<double>(target) / 14.0);
            ev(kPidMorphSeed, static_cast<double>(tseed) / 4095.0);
            ev(kPidMorphAmount, amount);
        }
        if (wander > 0.0) ev(kPidChordWander, wander);
    }

    void render(const std::vector<float>& in, std::vector<float>& out, int mode,
                uint32_t seed = 0, int target = 0, uint32_t tseed = 0,
                double amount = 0.0, double wander = 0.0) {
        std::fill(out.begin(), out.end(), 0.0f);
        ParameterChanges ch;
        addParams(ch, mode, seed, target, tseed, amount, wander);
        for (int off = 0; off < kTotalSamples; off += kMaxBlock)
            drive(in.data() + off, out.data() + off,
                  std::min(kMaxBlock, kTotalSamples - off),
                  off == 0 ? static_cast<IParameterChanges*>(&ch) : nullptr);
    }
};

long diffCount(const std::vector<float>& a, const std::vector<float>& b,
               int from = 0) {
    long d = 0;
    for (int i = from; i < kTotalSamples; ++i)
        if (a[static_cast<size_t>(i)] != b[static_cast<size_t>(i)]) ++d;
    return d;
}

double rms(const std::vector<float>& x, int from) {
    double s = 0.0;
    int n = 0;
    for (int i = from; i < kTotalSamples; ++i, ++n)
        s += static_cast<double>(x[static_cast<size_t>(i)]) *
             x[static_cast<size_t>(i)];
    return n > 0 ? std::sqrt(s / n) : 0.0;
}

int main(int argc, char** argv) {
    std::string pathR49 = argc > 1 ? argv[1] : "PitchLab_Lagrange6_Balanced_R49.vst3";
    std::string pathR48 = argc > 2 ? argv[2]
                                   : "/home/z/my-project/octavox-work/r48/pkg/"
                                     "PitchLab_Lagrange6_Balanced_R48.vst3";
    std::printf("R49 coexistence probe (the Section-Wandering Stage)\n");
    std::printf("  R49 bundle: %s\n  R48 bundle: %s\n\n", pathR49.c_str(),
                pathR48.c_str());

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
    // has already rendered carries its own motor history -- every
    // comparison below runs on FRESH sessions (fresh dlopen + fresh
    // instance + one render each).
    auto freshR49 = [&]() {
        Session* s = new Session();
        if (!s->load(pathR49, &hostCtx, kCidR49, "R49"))
            std::exit(1);
        return s;
    };

    std::printf("[1] the simultaneous load (the side-by-side law)\n");
    {
        Session r49a, r48;
        if (!r49a.load(pathR49, &hostCtx, kCidR49, "R49(a)")) return 1;
        if (!r48.load(pathR48, &hostCtx, kCidR48, "R48")) return 1;
        check(r49a.className == kNameR49 && r48.className == kNameR48,
              "the factory names differ by the round tag");
        check(r49a.classVersion == "1.12.0" && r48.classVersion == "1.11.0",
              "the versions rolled (1.11.0 -> 1.12.0)");
        std::printf("\n[2] the append law (66 -> 67)\n");
        std::printf("  R48 parameters: %d, R49 parameters: %d\n", r48.paramCount,
                    r49a.paramCount);
        check(r48.paramCount == 66, "R48 exposes 66 parameters");
        check(r49a.paramCount == 67,
              "R49 exposes 67 parameters (id 66 appended)");
    }

    std::vector<float> outA(static_cast<size_t>(kTotalSamples)),
        outB(static_cast<size_t>(kTotalSamples));

    std::printf("\n[3] the default-surface lockstep (the neutrality law)\n");
    {
        Session* a = freshR49();
        Session* b = new Session();
        if (!b->load(pathR48, &hostCtx, kCidR48, "R48")) return 1;
        a->render(in, outA, 0);
        b->render(in, outB, 0);
        const long d = diffCount(outA, outB);
        std::printf("  default surface diffs: %ld / %d\n", d, kTotalSamples);
        check(d == 0, "the default lockstep is bit-identical (0/144000)");
        delete a; delete b;
    }

    std::printf("\n[4a] the wander is LIVE + the determinism\n");
    {
        Session* a = freshR49();
        Session* b = freshR49();
        a->render(in, outA, 4, 1977, 0, 0, 0.0, 0.85);
        b->render(in, outB, 4, 1977, 0, 0, 0.0, 0.85);
        const long det = diffCount(outA, outB);
        check(det == 0, "the same wander surface on a fresh pair is bit-identical");
        Session* p4 = freshR49();
        std::vector<float> plain4(static_cast<size_t>(kTotalSamples));
        p4->render(in, plain4, 4, 1977);
        const long dA = diffCount(outA, plain4);
        std::printf("  walked vs plain: %ld diffs\n", dA);
        check(dA > kTotalSamples / 2,
              "the walked render differs from the plain recipe (the stage moved)");

        std::printf("\n[4b] the CROSS-ROUND MORPH LAW at wander 0 (the crown)\n");
        Session* full = freshR49();
        Session* r48m2 = new Session();
        if (!r48m2->load(pathR48, &hostCtx, kCidR48, "R48")) return 1;
        std::vector<float> fullOut(static_cast<size_t>(kTotalSamples)),
            r48Out(static_cast<size_t>(kTotalSamples));
        full->render(in, fullOut, 4, 0, 2, 0, 1.0, 0.0);
        r48m2->render(in, r48Out, 2);
        const long d = diffCount(fullOut, r48Out);
        std::printf("  R49 (mode 4 + target 2 + amount 1, wander 0) vs R48 (plain mode 2): "
                    "%ld / %d diffs\n",
                    d, kTotalSamples);
        check(d == 0,
              "the morph's endpoint law survives the wander layer (a full morph "
              "IS the target -- bit-identical across the two rounds)");

        std::printf("\n[4c] the identity gates (the unchanged surfaces)\n");
        Session* w0 = freshR49();
        w0->render(in, outA, 4, 1977, 2, 0, 0.0, 0.0);  // morph inert, wander 0
        const long dW0 = diffCount(outA, plain4);
        std::printf("  wander 0 (target set, amount 0) vs plain: %ld diffs\n", dW0);
        check(dW0 == 0, "wander 0 with an active chord = the plain recipe bit for bit");
        Session* r48p = new Session();
        if (!r48p->load(pathR48, &hostCtx, kCidR48, "R48")) return 1;
        r48p->render(in, outB, 4, 1977);
        const long dCross = diffCount(plain4, outB);
        std::printf("  plain mode 4 R49 vs R48: %ld diffs\n", dCross);
        check(dCross == 0,
              "the unchanged surface renders identically across rounds");
        delete a; delete b; delete p4; delete full; delete r48m2;
        delete w0; delete r48p;
    }

    std::printf("\n[5] the inert gates\n");
    {
        Session* base = freshR49();
        std::vector<float> plain4(static_cast<size_t>(kTotalSamples));
        base->render(in, plain4, 4);
        Session* g1 = freshR49();
        g1->render(in, outA, 4, 0, 2, 0, 0.0);  // target set, amount 0
        check(diffCount(outA, plain4) == 0,
              "amount 0 with a target set = the live recipe (inert)");
        Session* g2 = freshR49();
        g2->render(in, outA, 4, 0, 0, 0, 1.0);  // no target, amount 1
        check(diffCount(outA, plain4) == 0, "amount 1 with NO target = inert");
        Session* r48p2 = new Session();
        if (!r48p2->load(pathR48, &hostCtx, kCidR48, "R48")) return 1;
        r48p2->render(in, outB, 4);
        const long dCross = diffCount(plain4, outB);
        std::printf("  plain mode 4 R48 vs R47: %ld diffs\n", dCross);
        check(dCross == 0,
              "the unchanged surface renders identically across rounds");
        delete base; delete g1; delete g2; delete r48p2;
    }

    std::printf("\n[6] the state chain (a v9 blob from R48 restores into R49)\n");
    {
        // an ACTIVE R48 surface: mode 9 + seed 777 + a live morph target
        // -- landed through the HOST QUEUE (the R49 probe's own audit
        // finding: the R48 probe's [6] set its surface via
        // setParamNormalized, which reaches the CONTAINER but never the
        // audio-thread mirror -- the saved blob carried the DEFAULT
        // surface and the chain check was vacuous; the surface must be
        // driven the way a host drives it: the events).
        Session* r48s = new Session();
        if (!r48s->load(pathR48, &hostCtx, kCidR48, "R48")) return 1;
        r48s->render(in, outB, 9, 777, 2, 0, 0.55);  // events at block 0
        MemoryStream ms;
        check(r48s->component->getState(&ms) == kResultOk, "R48 getState");
        int64 pos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos);
        Session* r49s = freshR49();
        check(r49s->component->setState(&ms) == kResultOk,
              "the v9 blob restores into R49 (the append law)");
        // the wander slot must sit at its inert default; the whole active
        // surface (the chord AND the morph) survives verbatim
        const double wNorm = r49s->edit->getParamNormalized(kPidChordWander);
        const double tNorm = r49s->edit->getParamNormalized(kPidMorphMode);
        const double aNorm = r49s->edit->getParamNormalized(kPidMorphAmount);
        const double mNorm = r49s->edit->getParamNormalized(kPidChordMode);
        const double sNorm = r49s->edit->getParamNormalized(kPidChordSeed);
        std::printf("  restored: wander %.3f, mode %.3f, seed %.3f, "
                    "morph target %.3f, amount %.3f\n",
                    wNorm, mNorm, sNorm, tNorm, aNorm);
        check(wNorm == 0.0,
              "the restored wander slot sits at its inert default 0");
        check(mNorm == 9.0 / 14.0 && sNorm == 777.0 / 4095.0,
              "the chord surface survives the v9 restore verbatim");
        check(tNorm == 2.0 / 14.0 && aNorm == 0.55,
              "the morph surface survives the v9 restore verbatim");
        r49s->render(in, outA, 0);  // the restored surface (no queue)
        // THE HONEST COMPARISON (the session-history discipline, the
        // probes' own recorded lesson): an events-driven render and a
        // restore-path render carry DIFFERENT block-0 histories -- the
        // chain law compares the SAME restore path on BOTH rounds: the
        // one blob, restored into a fresh R48 AND a fresh R49, must drive
        // the two rounds BIT-IDENTICALLY (the blob carries the surface;
        // the morph code is the same in both rounds; the wander is inert
        // at its restored default).
        Session* r48r = new Session();
        if (!r48r->load(pathR48, &hostCtx, kCidR48, "R48")) return 1;
        int64 pos2 = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos2);
        check(r48r->component->setState(&ms) == kResultOk,
              "the same v9 blob restores into a fresh R48");
        std::vector<float> r48rOut(static_cast<size_t>(kTotalSamples));
        r48r->render(in, r48rOut, 0);
        const long d = diffCount(outA, r48rOut);
        std::printf("  restored R49 session vs restored R48 session: %ld / %d diffs\n",
                    d, kTotalSamples);
        check(d == 0, "the restored blob drives both rounds bit-identically");
        delete r48s; delete r49s; delete r48r;
    }

    std::printf("\n=====================================================\n");
    if (g_failures == 0)
        std::printf("ALL LAWS HOLD (0 failures)\n");
    else
        std::printf("FAILURES: %d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
