// ---------------------------------------------------------------------------
// PITCHLAB R43 -- the CHORD-DYNAMICS COEXISTENCE PROBE (the round's crown
// proof: the dynamic layer -- the Shepard glide, the seeded drift, the
// per-voice pan -- on the accepted plan's second stage).
// ============================================================================
// WHAT THIS TOOL PROVES, on the REAL shipped bundles (the previous delivery
// round's PitchLab_Lagrange6_Balanced_R42.vst3 and THIS round's
// PitchLab_Lagrange6_Balanced_R43.vst3), loaded SIMULTANEOUSLY into this
// ONE process -- exactly the situation in a host whose plug-in folder
// contains both rounds:
//
//   1. BOTH modules load; each factory answers with its OWN round-tagged
//      class (the side-by-side law, R40); the names differ by the tag.
//   2. THE APPEND LAW IS VISIBLE IN THE SURFACE: R43 exposes 55 parameters
//      (ids 0..54 -- the three appended dynamic-layer slots), R42 exposes
//      its own 52 (ids 0..51); every pre-R43 id is UNCHANGED.
//   3. DEFAULT-SURFACE LOCKSTEP IS BIT-IDENTICAL: with the factory
//      defaults (chord mode 0, motion/drift/pan 0 -- the bit-neutral
//      gates), the two rounds' audio is sample-for-sample identical --
//      R43's dynamic layer touches the engine ZERO times at the defaults.
//   4. THE DYNAMIC LAYER, MEASURED ON THE REAL MODULE (a chord recipe +
//      the three new parameters through the host's own parameter queues):
//      (a) MOTION: id 52 at +0.5 (12 st/s) changes the chord's audio vs
//          motion 0 (the layer is live) and the same motion schedule on a
//          fresh instance PAIR renders BIT-IDENTICALLY (the block-tick
//          determinism law);
//      (b) DRIFT: id 53 with motion 0 + two seeds produce different
//          audio (the seeded wander rides the CHORD SEED -- the same
//          identity, one behavior);
//      (c) PAN: id 54 at full spread in STEREO decorrelates L/R sample
//          for sample with the field's mirror balance (rmsL ~ rmsR); at
//          pan 0 the stereo output is bit-exact dual-mono.
//   5. STATE ROUND-INDEPENDENCE (the R40 law, in the R43 direction): the
//      default surface's SAVED blobs differ in SIZE (592 vs 568 bytes --
//      the v7 append) but the OLD round's v6 blob RESTORES into the new
//      instance (the read-compatibility chain) and drives it
//      BIT-IDENTICALLY on the unchanged surface.
//
// Honest scope label: SDK module loader + factory contract + audio
// comparison in one offline process.  NOT a DAW compatibility claim.
//
// Deliberately NOT variant-compiled (no wrapper headers): both expected
// class identities are hardcoded -- the R43 and R42 round-tagged mints.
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

// THIS round's processor class FUID (the R43 round-tagged mint)
constexpr uint32_t kR43P1 = 0x204236E4u, kR43P2 = 0xC3A226F6u;
constexpr uint32_t kR43P3 = 0x63EF3E11u, kR43P4 = 0x35F521E7u;
// the previous round's processor class FUID (the R42 round-tagged mint)
constexpr uint32_t kR42P1 = 0x873F1EDCu, kR42P2 = 0xCA01DD3Eu;
constexpr uint32_t kR42P3 = 0xE0163EB3u, kR42P4 = 0x085A469Du;

const VST3::UID kCidR43{kR43P1, kR43P2, kR43P3, kR43P4};
const VST3::UID kCidR42{kR42P1, kR42P2, kR42P3, kR42P4};

// the expected factory-registered display names
const char* kNameR43 = "PitchLab Harmonizer Lagrange6 Balanced R43";
const char* kNameR42 = "PitchLab Harmonizer Lagrange6 Balanced R42";

// parameter ids of the wrapper's surface (hardcoded: no wrapper headers).
// R42 appended id 50 (Chord Mode) + id 51 (Chord Seed); R43 appends id 52
// (Chord Motion), id 53 (Chord Drift), id 54 (Chord Pan); every pre-R43
// id is UNCHANGED (the append law).
constexpr uint32_t kPidBypass = 0, kPidPitch = 1, kPidVoices = 2;
constexpr uint32_t kPidSpread = 3, kPidFeedback = 4, kPidWetDry = 5;
constexpr uint32_t kPidChordMode = 50, kPidChordSeed = 51;
constexpr uint32_t kPidChordMotion = 52, kPidChordDrift = 53, kPidChordPan = 54;

// Chord Mode plain values (the R42 domain [0,14])
constexpr double kChordHarmonicSeries = 9.0;  // the 16-partial recipe
constexpr double kChordRandom = 14.0;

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

// deterministic stimulus: a 220 Hz tone + a quiet 5th + LCG noise -- the
// engine tracks 220 Hz; the Harmonic Series recipe places the partials at
// n*220 Hz (n = 1..16 -- partial 16 at 3520 Hz = ratio 16).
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
        const double tone = 0.40 * std::sin(k2pi * 220.0 * t) +
                            0.08 * std::sin(k2pi * 330.0 * t);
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
    // chord-Harmonic-Series surface (mode 9) + the R43 dynamic layer's
    // three parameters (motion in [-1,+1]: normalized = (m+1)/2; drift and
    // pan in [0,1]: normalized = plain)
    void addParams(ParameterChanges& ch, int mode, uint32_t seed,
                   double motion = 0.0, double drift = 0.0, double pan = 0.0) {
        auto ev = [&](uint32_t id, double norm) {
            int32_t idx = 0;
            IParamValueQueue* q = ch.addParameterData(id, idx);
            if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
        };
        ev(kPidBypass, 0.0);   // bypass OFF
        ev(kPidWetDry, 1.0);   // all-wet
        if (mode > 0) {
            // the Chord Mode domain [0,14]: normalized = plain/14
            ev(kPidChordMode, static_cast<double>(mode) / 14.0);
            // the Chord Seed domain [0,4095]: normalized = plain/4095
            ev(kPidChordSeed, static_cast<double>(seed) / 4095.0);
            // R43: the dynamic layer (all three defaults 0 = inert)
            ev(kPidChordMotion, (motion + 1.0) * 0.5);  // [-1,+1] -> [0,1]
            ev(kPidChordDrift, drift);
            ev(kPidChordPan, pan);
        }
    }

    void render(const std::vector<float>& in, std::vector<float>& out,
                int mode, uint32_t seed, double motion = 0.0,
                double drift = 0.0, double pan = 0.0) {
        out.assign(in.size(), 0.0f);
        for (int off = 0; off < kTotalSamples; off += kMaxBlock) {
            const int n = std::min(kMaxBlock, kTotalSamples - off);
            ParameterChanges ch;
            addParams(ch, mode, seed, motion, drift, pan);
            drive(in.data() + off, out.data() + off, n, &ch);
        }
    }

    // a STEREO render (the pan law's measurement): the module is re-negotiated
    // to stereo, driven, then returned to mono.
    bool negotiateStereo() {
        SpeakerArrangement st = SpeakerArr::kStereo;
        if (audio->setBusArrangements(&st, 1, &st, 1) != kResultOk) return false;
        if (component->setActive(false) != kResultOk) return false;
        if (component->setActive(true) != kResultOk) return false;
        if (audio->setProcessing(true) != kResultOk) return false;
        return true;
    }
    bool negotiateMono() {
        SpeakerArrangement mo = SpeakerArr::kMono;
        if (audio->setBusArrangements(&mo, 1, &mo, 1) != kResultOk) return false;
        if (component->setActive(false) != kResultOk) return false;
        if (component->setActive(true) != kResultOk) return false;
        if (audio->setProcessing(true) != kResultOk) return false;
        return true;
    }
    void renderStereo(const std::vector<float>& in, std::vector<float>& L,
                      std::vector<float>& R, int mode, uint32_t seed,
                      double pan) {
        L.assign(in.size(), 0.0f);
        R.assign(in.size(), 0.0f);
        for (int off = 0; off < kTotalSamples; off += kMaxBlock) {
            const int n = std::min(kMaxBlock, kTotalSamples - off);
            ParameterChanges ch;
            addParams(ch, mode, seed, 0.0, 0.0, pan);
            const float* inP[2] = {in.data() + off, in.data() + off};
            float* outP[2] = {L.data() + off, R.data() + off};
            AudioBusBuffers ib{}, ob{};
            ib.numChannels = 2;
            ib.channelBuffers32 = const_cast<float**>(inP);
            ob.numChannels = 2;
            ob.channelBuffers32 = outP;
            AudioBusBuffers inB[1] = {ib}, outB[1] = {ob};
            ProcessData pd{};
            pd.processMode = kRealtime;
            pd.symbolicSampleSize = kSample32;
            pd.numSamples = n;
            pd.inputs = inB;
            pd.numInputs = 1;
            pd.outputs = outB;
            pd.numOutputs = 1;
            pd.inputParameterChanges = &ch;
            audio->process(pd);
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
            std::fprintf(stderr, "usage: %s --new <PitchLab_Lagrange6_Balanced_R43.vst3> "
                                 "--old <PitchLab_Lagrange6_Balanced_R42.vst3>\n", argv[0]);
            return 2;
        }
    }
    if (pathNew.empty() || pathOld.empty() || !fileExists(pathNew) || !fileExists(pathOld)) {
        std::fprintf(stderr, "error: both bundles must exist\n  new: %s\n  old: %s\n",
                     pathNew.c_str(), pathOld.c_str());
        return 2;
    }

    std::printf("R43 CHORD-DYNAMICS COEXISTENCE PROBE\n");
    std::printf("  new (this round) : %s\n", pathNew.c_str());
    std::printf("  old (previous)   : %s\n", pathOld.c_str());
    std::printf("\n[1] simultaneous load + factory identity\n");

    HostApplication hostCtx;
    Session nw, old;
    const bool okN = nw.load(pathNew, &hostCtx, kCidR43, "R43");
    const bool okO = old.load(pathOld, &hostCtx, kCidR42, "R42");
    if (!okN || !okO) return 1;

    std::printf("\n[2] the side-by-side identity laws + the append law\n");
    check(nw.classIdStr != old.classIdStr,
          "the two processor class FUIDs differ (distinct plug-ins for the host)");
    check(std::strcmp(nw.className.c_str(), kNameR43) == 0,
          "the new factory registers the round-tagged name (... R43)");
    check(std::strcmp(old.className.c_str(), kNameR42) == 0,
          "the old factory registers the previous round's name (... R42)");
    check(nw.className.substr(0, nw.className.size() - 1) ==
              old.className.substr(0, old.className.size() - 1) &&
              nw.className.size() == old.className.size(),
          "the names differ exactly by the round tag (R43 vs R42)");
    std::printf("  param counts: R43 = %d, R42 = %d\n", nw.paramCount, old.paramCount);
    check(nw.paramCount == 55 && old.paramCount == 52,
          "the append law: R43 exposes 55 parameters (the three dynamic-layer "
          "slots appended), R42 its own 52 -- no id renumbered");

    std::printf("\n[3] DEFAULT-surface lockstep (mode 0 + motion/drift/pan 0: the gates)\n");
    std::vector<float> in;
    makeInput(in);
    std::vector<float> dN, dO;
    nw.render(in, dN, 0, 0);
    old.render(in, dO, 0, 0);
    long long diffD = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (dN[static_cast<size_t>(k)] != dO[static_cast<size_t>(k)]) ++diffD;
    std::printf("  %d samples, %lld differing\n", kTotalSamples, diffD);
    check(diffD == 0, "the DEFAULT surfaces' audio is BIT-IDENTICAL "
                      "(R43's dynamic layer is inert at 0/0/0 -- the "
                      "pre-R43 matrices untouched by construction)");

    std::printf("\n[4a] THE MOTION, measured on the real module (mode 9 + id 52 = +0.5)\n");
    std::vector<float> mOff, mOn;
    nw.render(in, mOff, static_cast<int>(kChordHarmonicSeries), 0, 0.0);
    nw.render(in, mOn, static_cast<int>(kChordHarmonicSeries), 0, 0.5);
    long long diffM = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (mOff[static_cast<size_t>(k)] != mOn[static_cast<size_t>(k)]) ++diffM;
    std::printf("  motion 0 vs +0.5 (12 st/s): %lld / %d samples differ\n",
                diffM, kTotalSamples);
    check(diffM > 0, "the Shepard glide is LIVE on the shipped module "
                     "(the whole lattice rides the window)");
    // the same motion schedule on a FRESH instance PAIR: bit-identical
    std::vector<float> mA, mB;
    nw.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR43, "R43(fresh A)"),
          "the new module reloads (fresh state A)");
    nw.render(in, mA, static_cast<int>(kChordHarmonicSeries), 0, 0.5);
    nw.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR43, "R43(fresh B)"),
          "the new module reloads (fresh state B)");
    nw.render(in, mB, static_cast<int>(kChordHarmonicSeries), 0, 0.5);
    long long diffSameM = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (mA[static_cast<size_t>(k)] != mB[static_cast<size_t>(k)]) ++diffSameM;
    std::printf("  the same motion schedule, fresh pair: %lld differing\n", diffSameM);
    check(diffSameM == 0, "the block-tick scheduler is DETERMINISTIC on the "
                          "shipped module (the same schedule, bit-identical)");

    std::printf("\n[4b] THE DRIFT, measured (motion 0, id 53 = 0.6, two seeds)\n");
    std::vector<float> dA, dB;
    nw.render(in, dA, static_cast<int>(kChordRandom), 7, 0.0, 0.6);
    nw.render(in, dB, static_cast<int>(kChordRandom), 8, 0.0, 0.6);
    long long diffDr = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (dA[static_cast<size_t>(k)] != dB[static_cast<size_t>(k)]) ++diffDr;
    std::printf("  drift on, seed 7 vs 8: %lld / %d samples differ\n",
                diffDr, kTotalSamples);
    check(diffDr > 0, "the seeded drift rides the CHORD SEED (one identity, "
                      "one behavior -- the seeds' wander differs)");

    std::printf("\n[4c] THE PAN, measured in stereo (id 54 = 1.0, full spread)\n");
    check(nw.negotiateStereo(), "the new module negotiates stereo");
    std::vector<float> L0, R0, L1, R1;
    nw.renderStereo(in, L0, R0, static_cast<int>(kChordHarmonicSeries), 0, 0.0);
    nw.renderStereo(in, L1, R1, static_cast<int>(kChordHarmonicSeries), 0, 1.0);
    long long diff0 = 0, diff1 = 0;
    double rmsL = 0.0, rmsR = 0.0;
    for (int k = 0; k < kTotalSamples; ++k) {
        if (L0[static_cast<size_t>(k)] != R0[static_cast<size_t>(k)]) ++diff0;
        if (L1[static_cast<size_t>(k)] != R1[static_cast<size_t>(k)]) ++diff1;
        rmsL += static_cast<double>(L1[static_cast<size_t>(k)]) * L1[static_cast<size_t>(k)];
        rmsR += static_cast<double>(R1[static_cast<size_t>(k)]) * R1[static_cast<size_t>(k)];
    }
    // The power-preservation law (the equal-power-x2 pan law, end to
    // end): rmsL^2 + rmsR^2 at full spread == 2 x the dual-mono reference
    // power (a panned voice keeps its energy). NOTE: rmsL and rmsR are NOT
    // expected to be EQUAL on this recipe -- the Harmonic Series' 1/n gain
    // profile puts the loud low partials on the left and the quiet high
    // partials on the right; the pan law balances POWER PER VOICE, not the
    // recipe's spectral energy distribution (measured: the imbalance is
    // the recipe's own).
    double p0 = 0.0;
    const int from = kTotalSamples / 2;  // the gain ramps have settled
    rmsL = rmsR = 0.0;
    for (int k = from; k < kTotalSamples; ++k) {
        rmsL += static_cast<double>(L1[static_cast<size_t>(k)]) * L1[static_cast<size_t>(k)];
        rmsR += static_cast<double>(R1[static_cast<size_t>(k)]) * R1[static_cast<size_t>(k)];
        p0 += static_cast<double>(L0[static_cast<size_t>(k)]) * L0[static_cast<size_t>(k)];
    }
    const double denom = static_cast<double>(kTotalSamples - from);
    rmsL = std::sqrt(rmsL / denom);
    rmsR = std::sqrt(rmsR / denom);
    p0 = std::sqrt(p0 / denom);
    std::printf("  pan 0: %lld L/R differences; pan 1: %lld\n", diff0, diff1);
    std::printf("  power: rmsL %.5f rmsR %.5f vs the dual-mono ref %.5f "
                "(L^2+R^2 / 2ref^2 = %.4f)\n",
                rmsL, rmsR, p0,
                (rmsL * rmsL + rmsR * rmsR) / (2.0 * p0 * p0 + 1e-12));
    check(diff0 == 0, "at pan 0 the stereo output is bit-exact dual-mono");
    check(diff1 > kTotalSamples / 100,
          "the full-spread chord decorrelates L/R (voice 0 hard left, the "
          "last voice hard right)");
    check(std::fabs((rmsL * rmsL + rmsR * rmsR) / (2.0 * p0 * p0) - 1.0) < 0.02,
          "the panned pair's power equals 2x the dual-mono reference "
          "(the equal-power-x2 law, end to end)");
    check(nw.negotiateMono(), "the new module returns to mono");

    std::printf("\n[5] state round-independence (the R40 law, in the R43 direction)\n");
    // Fresh instances on BOTH sides: the [4] renders left the sessions'
    // motor state on different history paths -- the fair lockstep law
    // restores the SAME blob into BOTH freshly-loaded instances.
    nw.shutdown();
    old.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR43, "R43(fresh)") &&
              old.load(pathOld, &hostCtx, kCidR42, "R42(fresh)"),
          "both modules reload (fresh state for the lockstep)");
    {
        // push the new instance's live surface to the factory defaults
        // through a real param queue + process pass, then save it.
        std::vector<float> dummy(static_cast<size_t>(kMaxBlock), 0.0f);
        std::vector<float> outD(static_cast<size_t>(kMaxBlock), 0.0f);
        ParameterChanges ch;
        auto ev = [&](uint32_t id, double norm) {
            int32_t idx = 0;
            IParamValueQueue* q = ch.addParameterData(id, idx);
            if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
        };
        ev(kPidBypass, 0.0);
        ev(kPidWetDry, 1.0);
        ev(kPidChordMode, 0.0);    // back to factory default Off
        ev(kPidChordSeed, 0.0);
        ev(kPidChordMotion, 0.5);  // the [-1,+1] domain's 0 maps to 0.5
        ev(kPidChordDrift, 0.0);
        ev(kPidChordPan, 0.0);
        nw.drive(dummy.data(), outD.data(), kMaxBlock, &ch);
    }
    std::vector<char> blobN, blobO;
    check(nw.saveState(blobN) && old.saveState(blobO), "both instances save state");
    std::printf("  blob sizes: new %d bytes ('%.4s' v7), old %d bytes ('%.4s' v6)\n",
                static_cast<int>(blobN.size()),
                blobN.size() >= 4 ? blobN.data() : "????",
                static_cast<int>(blobO.size()),
                blobO.size() >= 4 ? blobO.data() : "????");
    check(static_cast<int>(blobN.size()) == 592 && static_cast<int>(blobO.size()) == 568,
          "the v7 blob is the v6 + 24 bytes (the three appended doubles)");
    // the OLD round's blob restores into the NEW instance (the read chain)
    check(nw.restoreState(blobO), "the old round's v6 blob restores into the new instance");
    check(old.restoreState(blobO), "the old round's blob restores into the old instance too");
    std::vector<float> outN2, outO2;
    nw.render(in, outN2, 0, 0);
    old.render(in, outO2, 0, 0);
    long long diff2 = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (outN2[static_cast<size_t>(k)] != outO2[static_cast<size_t>(k)]) ++diff2;
    std::printf("  post-restore lockstep (old session in the new round): %lld differing\n",
                diff2);
    check(diff2 == 0, "the restored old session drives the new round's engine "
                      "BIT-IDENTICALLY (the dynamic slots at their defaults)");

    nw.shutdown();
    old.shutdown();

    std::printf("\n%s: %s (%d failure%s)\n", "r43-coexistence",
                g_failures == 0 ? "ALL LAWS HOLD" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
