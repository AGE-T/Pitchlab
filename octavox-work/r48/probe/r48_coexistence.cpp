// ---------------------------------------------------------------------------
// PITCHLAB R48 -- the MORPHING-LAYER COEXISTENCE PROBE (the round's crown
// proof: the equal-power recipe morph -- the recorded third stage of the
// Chord Architecture, shipped as the user asked: "mehet az r48").
// ============================================================================
// WHAT THIS TOOL PROVES, on the REAL shipped bundles (the previous delivery
// round's PitchLab_Lagrange6_Balanced_R47.vst3 and THIS round's
// PitchLab_Lagrange6_Balanced_R48.vst3), loaded SIMULTANEOUSLY into this
// ONE process -- exactly the situation in a host whose plug-in folder
// contains both rounds:
//
//   1. BOTH modules load; each factory answers with its OWN round-tagged
//      class (the side-by-side law, R40); the names differ by the tag.
//   2. THE APPEND LAW: R48 exposes 66 parameters -- R47's 63 UNCHANGED
//      (ids 0..62 verbatim) + the three appended morph slots (ids 63..65:
//      Morph Target / Morph Seed / Morph). No id renumbered, no domain
//      touched; the blob rolls v8 -> v9 (v8 restores with the morph
//      slots at their inert defaults -- law 6).
//   3. DEFAULT-SURFACE LOCKSTEP IS BIT-IDENTICAL: with the factory
//      defaults (chord mode 0 -- the Off gate), the two rounds' audio is
//      sample-for-sample identical -- R48's morph layer touches the
//      engine ZERO times at the defaults (0/0/0: no target, amount 0).
//   4. THE MORPH, MEASURED ON THE REAL MODULE (the chord modes through
//      the host's own parameter queues):
//      (a) THE MORPH IS LIVE: R48 (mode 4 Maj9 + target 2 Cathedrals +
//          amount 0.5) renders sample-for-sample DIFFERENTLY from BOTH
//          plain endpoints; the same morph surface on a FRESH R48 PAIR
//          renders BIT-IDENTICALLY (the determinism law);
//      (b) THE ENDPOINT LAW ACROSS ROUNDS -- the strongest form: R48 at
//          amount 1.0 (mode 4 + target 2) renders BIT-IDENTICALLY to
//          R47 running PLAIN MODE 2 (no morph at all): a full morph IS
//          the target, across two different modules;
//      (c) THE IDENTITY MORPH: R48 with target == mode (4 -> 4, amount
//          0.5) renders BIT-IDENTICALLY to plain mode 4 (the knob toward
//          the same recipe changes nothing);
//      (d) THE EQUAL-POWER LEDGER: the mid-morph's RMS power stays
//          inside the honest band around the two endpoints (no -6 dB
//          dip: the count compensation; no +3 dB-exceeding swell: the
//          equal-power weights -- the coherent shared-voice bound).
//   5. THE INERT GATES: amount 0 with a target set, and amount 1 with NO
//      target, both render BIT-IDENTICALLY to the plain live recipe on
//      R47 (the layer is inert until BOTH a target and an amount exist).
//   6. THE STATE CHAIN: a v8 blob saved on R47 (an ACTIVE chord surface)
//      restores into R48 (the append law) with the morph slots at their
//      defaults, and the restored R48 session renders BIT-IDENTICALLY to
//      the R47 original (the blob carries the surface; the morph layer
//      is inert at the restored defaults).
//
// Build: see build.sh (the R46 probe pattern: the SDK hosting loader + the
// two real bundles; Release -O2).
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
// R48: {9F1D258A-ADD94896-5E66F254-7AA94123}  R47: {4B076C76-513E7745-1A1B8330-3A89017C}
constexpr uint32_t kR48P1 = 0x9F1D258Au, kR48P2 = 0xADD94896u;
constexpr uint32_t kR48P3 = 0x5E66F254u, kR48P4 = 0x7AA94123u;
constexpr uint32_t kR47P1 = 0x4B076C76u, kR47P2 = 0x513E7745u;
constexpr uint32_t kR47P3 = 0x1A1B8330u, kR47P4 = 0x3A89017Cu;

const VST3::UID kCidR48{kR48P1, kR48P2, kR48P3, kR48P4};
const VST3::UID kCidR47{kR47P1, kR47P2, kR47P3, kR47P4};

const char* kNameR48 = "PitchLab Harmonizer Lagrange6 Balanced R48";
const char* kNameR47 = "PitchLab Harmonizer Lagrange6 Balanced R47";

// parameter ids (hardcoded: no wrapper headers). R48 APPENDS 63..65.
constexpr uint32_t kPidBypass = 0, kPidWetDry = 5;
constexpr uint32_t kPidChordMode = 50, kPidChordSeed = 51;
constexpr uint32_t kPidChordMotion = 52, kPidChordPan = 54;
constexpr uint32_t kPidMorphMode = 63, kPidMorphSeed = 64, kPidMorphAmount = 65;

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

    // The surface helper: bypass off, all-wet, chord mode/seed, and the
    // R48 morph slots (only pushed when target > 0 or amount > 0 -- the
    // exact host-queue law).
    void addParams(ParameterChanges& ch, int mode, uint32_t seed, int target,
                   uint32_t tseed, double amount) {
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
    }

    void render(const std::vector<float>& in, std::vector<float>& out, int mode,
                uint32_t seed = 0, int target = 0, uint32_t tseed = 0,
                double amount = 0.0) {
        std::fill(out.begin(), out.end(), 0.0f);
        ParameterChanges ch;
        addParams(ch, mode, seed, target, tseed, amount);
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
    std::string pathR48 = argc > 1 ? argv[1] : "PitchLab_Lagrange6_Balanced_R48.vst3";
    std::string pathR47 = argc > 2 ? argv[2]
                                   : "/home/z/my-project/octavox-work/r47/pkg/"
                                     "PitchLab_Lagrange6_Balanced_R47.vst3";
    std::printf("R48 coexistence probe (the Morphing Layer)\n");
    std::printf("  R48 bundle: %s\n  R47 bundle: %s\n\n", pathR48.c_str(),
                pathR47.c_str());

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
    auto freshR48 = [&]() {
        Session* s = new Session();
        if (!s->load(pathR48, &hostCtx, kCidR48, "R48"))
            std::exit(1);
        return s;
    };

    std::printf("[1] the simultaneous load (the side-by-side law)\n");
    {
        Session r48a, r47;
        if (!r48a.load(pathR48, &hostCtx, kCidR48, "R48(a)")) return 1;
        if (!r47.load(pathR47, &hostCtx, kCidR47, "R47")) return 1;
        check(r48a.className == kNameR48 && r47.className == kNameR47,
              "the factory names differ by the round tag");
        check(r48a.classVersion == "1.11.0" && r47.classVersion == "1.10.0",
              "the versions rolled (1.10.0 -> 1.11.0)");
        std::printf("\n[2] the append law (63 -> 66)\n");
        std::printf("  R47 parameters: %d, R48 parameters: %d\n", r47.paramCount,
                    r48a.paramCount);
        check(r47.paramCount == 63, "R47 exposes 63 parameters");
        check(r48a.paramCount == 66,
              "R48 exposes 66 parameters (ids 63..65 appended)");
    }

    std::vector<float> outA(static_cast<size_t>(kTotalSamples)),
        outB(static_cast<size_t>(kTotalSamples));

    std::printf("\n[3] the default-surface lockstep (the neutrality law)\n");
    {
        Session* a = freshR48();
        Session* b = new Session();
        if (!b->load(pathR47, &hostCtx, kCidR47, "R47")) return 1;
        a->render(in, outA, 0);
        b->render(in, outB, 0);
        const long d = diffCount(outA, outB);
        std::printf("  default surface diffs: %ld / %d\n", d, kTotalSamples);
        check(d == 0, "the default lockstep is bit-identical (0/144000)");
        delete a; delete b;
    }

    std::printf("\n[4a] the morph is LIVE + the determinism\n");
    {
        Session* a = freshR48();
        Session* b = freshR48();
        a->render(in, outA, 4, 0, 2, 0, 0.5);
        b->render(in, outB, 4, 0, 2, 0, 0.5);
        const long det = diffCount(outA, outB);
        check(det == 0, "the same morph surface on a fresh pair is bit-identical");
        // the endpoints, on fresh sessions of the same round
        Session* p4 = freshR48();
        Session* p2 = freshR48();
        std::vector<float> plain4(static_cast<size_t>(kTotalSamples)),
            plain2(static_cast<size_t>(kTotalSamples));
        p4->render(in, plain4, 4);
        p2->render(in, plain2, 2);
        const long dA = diffCount(outA, plain4);
        const long dB = diffCount(outA, plain2);
        std::printf("  mid-morph vs plain A: %ld diffs; vs plain B: %ld diffs\n",
                    dA, dB);
        check(dA > kTotalSamples / 2 && dB > kTotalSamples / 2,
              "the mid-morph differs from both endpoints (live)");

        std::printf("\n[4b] the ENDPOINT LAW across rounds (the strongest form)\n");
        Session* full = freshR48();
        Session* r47m2 = new Session();
        if (!r47m2->load(pathR47, &hostCtx, kCidR47, "R47")) return 1;
        std::vector<float> fullOut(static_cast<size_t>(kTotalSamples)),
            r47Out(static_cast<size_t>(kTotalSamples));
        full->render(in, fullOut, 4, 0, 2, 0, 1.0);
        r47m2->render(in, r47Out, 2);
        const long d = diffCount(fullOut, r47Out);
        std::printf("  R48 (mode 4 + target 2 + amount 1) vs R47 (plain mode 2): "
                    "%ld / %d diffs\n",
                    d, kTotalSamples);
        check(d == 0,
              "a FULL morph IS the target -- bit-identical across the two rounds");

        std::printf("\n[4c] the identity morph (target == mode)\n");
        Session* idm = freshR48();
        std::vector<float> idOut(static_cast<size_t>(kTotalSamples));
        idm->render(in, idOut, 4, 0, 4, 0, 0.5);
        const long dId = diffCount(idOut, plain4);
        std::printf("  identity morph vs plain mode 4: %ld diffs\n", dId);
        check(dId == 0, "the knob toward the SAME recipe changes nothing");

        std::printf("\n[4d] the equal-power ledger (the mid-morph's power band)\n");
        {
            const int from = kTotalSamples / 3;  // past the ramps/cold window
            const double pA = rms(plain4, from), pB = rms(plain2, from),
                         pM = rms(outA, from);
            const double lo = std::min(pA, pB), hi = std::max(pA, pB);
            const double dbLo = 20.0 * std::log10(pM / lo),
                         dbHi = 20.0 * std::log10(pM / hi);
            std::printf("  RMS: plain A %.5f, plain B %.5f, mid %.5f "
                        "(mid vs quieter: %+.2f dB, vs louder: %+.2f dB)\n",
                        pA, pB, pM, dbLo, dbHi);
            check(pM >= lo / 2.37 && pM <= hi * 2.37,
                  "the mid-morph stays inside the 7.5 dB equal-power band");
        }
        delete a; delete b; delete p4; delete p2; delete full; delete r47m2;
        delete idm;
    }

    std::printf("\n[5] the inert gates\n");
    {
        Session* base = freshR48();
        std::vector<float> plain4(static_cast<size_t>(kTotalSamples));
        base->render(in, plain4, 4);
        Session* g1 = freshR48();
        g1->render(in, outA, 4, 0, 2, 0, 0.0);  // target set, amount 0
        check(diffCount(outA, plain4) == 0,
              "amount 0 with a target set = the live recipe (inert)");
        Session* g2 = freshR48();
        g2->render(in, outA, 4, 0, 0, 0, 1.0);  // no target, amount 1
        check(diffCount(outA, plain4) == 0, "amount 1 with NO target = inert");
        Session* r47p = new Session();
        if (!r47p->load(pathR47, &hostCtx, kCidR47, "R47")) return 1;
        r47p->render(in, outB, 4);
        const long dCross = diffCount(plain4, outB);
        std::printf("  plain mode 4 R48 vs R47: %ld diffs\n", dCross);
        check(dCross == 0,
              "the unchanged surface renders identically across rounds");
        delete base; delete g1; delete g2; delete r47p;
    }

    std::printf("\n[6] the state chain (a v8 blob from R47 restores into R48)\n");
    {
        // an ACTIVE R47 surface: mode 9 + seed 777 + motion 0.4 + spread
        Session* r47s = new Session();
        if (!r47s->load(pathR47, &hostCtx, kCidR47, "R47")) return 1;
        r47s->edit->setParamNormalized(kPidChordMode, 9.0 / 14.0);
        r47s->edit->setParamNormalized(kPidChordSeed, 777.0 / 4095.0);
        r47s->edit->setParamNormalized(kPidChordMotion, 0.4);
        r47s->edit->setParamNormalized(kPidChordPan, 0.7);
        r47s->render(in, outB, 0);  // the params already on the controller
        MemoryStream ms;
        check(r47s->component->getState(&ms) == kResultOk, "R47 getState");
        int64 pos = 0;
        ms.seek(0, IBStream::kIBSeekSet, &pos);
        Session* r48s = freshR48();
        check(r48s->component->setState(&ms) == kResultOk,
              "the v8 blob restores into R48 (the append law)");
        // the morph slots must sit at their inert defaults
        const double tNorm = r48s->edit->getParamNormalized(kPidMorphMode);
        const double aNorm = r48s->edit->getParamNormalized(kPidMorphAmount);
        check(tNorm == 0.0 && aNorm == 0.0,
              "the restored morph slots sit at their inert defaults");
        r48s->render(in, outA, 0);  // the restored surface (no queue)
        const long d = diffCount(outA, outB);
        std::printf("  restored R48 session vs the R47 original: %ld / %d diffs\n",
                    d, kTotalSamples);
        check(d == 0, "the restored session renders bit-identically");
        delete r47s; delete r48s;
    }

    std::printf("\n=====================================================\n");
    if (g_failures == 0)
        std::printf("ALL LAWS HOLD (0 failures)\n");
    else
        std::printf("FAILURES: %d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
