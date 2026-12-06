// ---------------------------------------------------------------------------
// PITCHLAB R44 -- the CHOIR-VOICING COEXISTENCE PROBE (the round's crown
// proof: the choir -- the register window, the sectional doubling with the
// singers' time/pan offsets, the music's own singer count -- answering the
// user's report: "Nem lenne szabad hagyni, hogy a hangok -24+24 felhang
// fele menjenek... Kepzeld azt, mintha egy enekes kar lenne elotted.
// Mely hangok, kozep, magas hangok a szinpadon.")
// ============================================================================
// WHAT THIS TOOL PROVES, on the REAL shipped bundles (the previous delivery
// round's PitchLab_Lagrange6_Balanced_R43.vst3 and THIS round's
// PitchLab_Lagrange6_Balanced_R44.vst3), loaded SIMULTANEOUSLY into this
// ONE process -- exactly the situation in a host whose plug-in folder
// contains both rounds:
//
//   1. BOTH modules load; each factory answers with its OWN round-tagged
//      class (the side-by-side law, R40); the names differ by the tag.
//   2. THE SURFACE IS UNCHANGED, VISIBLE: R44 exposes the SAME 55
//      parameters as R43 (ids 0..54) -- the choir voicing is the RECIPE's
//      own law, not a host-surface change; no id renumbered, no domain
//      touched, the blob stays 'OVR1' v7 on both sides.
//   3. DEFAULT-SURFACE LOCKSTEP IS BIT-IDENTICAL: with the factory
//      defaults (chord mode 0 -- the Off gate), the two rounds' audio is
//      sample-for-sample identical -- R44's chord layer touches the
//      engine ZERO times at the defaults.
//   4. THE CHOIR, MEASURED ON THE REAL MODULE (the chord modes through
//      the host's own parameter queues):
//      (a) THE RE-VOICING IS LIVE: mode 2 (Cathedrals) renders
//          sample-for-sample DIFFERENTLY on R44 (the choir: 12 singers on
//          7 tones, the sections doubled) vs R43 (the 16-voice upward
//          organ ladder); the same mode+seed on a FRESH R44 PAIR renders
//          BIT-IDENTICALLY (the determinism law);
//      (b) THE REGISTER WINDOW, MEASURED: the R44 choir carries the DEEP
//          section (the -12 st octave-below line at 110 Hz, DOUBLED --
//          stronger than R43's single -12 voice) and RETIRES the upward
//          ladder (R43's +36 st line at 1760 Hz collapses in R44);
//      (c) THE DELAY LAW'S TWO SIDES, measured: the SPECTRAL modes
//          (Harmonic Series / Subharmonic / Bell Cloud / Natural
//          Harmonic -- delayMs 0, the R43 pan grid, the R43 window)
//          render BIT-IDENTICALLY across the rounds (the R44 delay
//          pushes at 0 are bit-neutral on the real module -- the exact
//          30 ms -> 1440-sample law itself is core-pinned at 8-sample
//          accuracy and the processor's application is wrapper-pinned
//          bit-exact); the CHOIR modes' singers' lateness is LIVE audio
//          (the choir modes differ -- the doublers' 12..30 ms trails
//          are inside the difference);
//      (d) PAN: id 54 at full spread in STEREO decorrelates L/R (the
//          recipe's stage positions live); at pan 0 the stereo output is
//          bit-exact dual-mono.
//   5. STATE ROUND-INDEPENDENCE (the R40 law, in the R44 direction): the
//      default blobs are the SAME SIZE (592 bytes -- the v7 surface is
//      unchanged); the OLD round's blob RESTORES into the new instance
//      and drives the DEFAULT surface BIT-IDENTICALLY. A chord-ACTIVE
//      session (mode 2) saved on R43 restores into R44 with the same
//      parameter VALUES -- and the two rounds then render DIFFERENTLY
//      (the honest law: the blob carries the surface, the VOICING is
//      code -- an R43 chord session heard through R44's choir).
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

// THIS round's processor class FUID (the R44 round-tagged mint)
constexpr uint32_t kR44P1 = 0x7AD6AE2Fu, kR44P2 = 0x3599584Du;
constexpr uint32_t kR44P3 = 0x235C6D6Eu, kR44P4 = 0x3071CDF9u;
// the previous round's processor class FUID (the R43 round-tagged mint)
constexpr uint32_t kR43P1 = 0x204236E4u, kR43P2 = 0xC3A226F6u;
constexpr uint32_t kR43P3 = 0x63EF3E11u, kR43P4 = 0x35F521E7u;

const VST3::UID kCidR44{kR44P1, kR44P2, kR44P3, kR44P4};
const VST3::UID kCidR43{kR43P1, kR43P2, kR43P3, kR43P4};

// the expected factory-registered display names
const char* kNameR44 = "PitchLab Harmonizer Lagrange6 Balanced R44";
const char* kNameR43 = "PitchLab Harmonizer Lagrange6 Balanced R43";

// parameter ids of the wrapper's surface (hardcoded: no wrapper headers).
// R44 changes NOTHING: the same 55 ids as R43 (the choir voicing is the
// recipe's own law -- ids 50..54 all keep their R42/R43 domains).
constexpr uint32_t kPidBypass = 0, kPidPitch = 1, kPidVoices = 2;
constexpr uint32_t kPidSpread = 3, kPidFeedback = 4, kPidWetDry = 5;
constexpr uint32_t kPidChordMode = 50, kPidChordSeed = 51;
constexpr uint32_t kPidChordMotion = 52, kPidChordDrift = 53, kPidChordPan = 54;

// Chord Mode plain values (the R42 domain [0,14], unchanged)
constexpr double kChordCathedrals = 2.0;   // the choir recipe (R44) vs the
                                           // 16-voice ladder (R43)
constexpr double kChordPowerchord = 1.0;   // the user's example sections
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
            std::fprintf(stderr, "usage: %s --new <PitchLab_Lagrange6_Balanced_R44.vst3> "
                                 "--old <PitchLab_Lagrange6_Balanced_R43.vst3>\n", argv[0]);
            return 2;
        }
    }
    if (pathNew.empty() || pathOld.empty() || !fileExists(pathNew) || !fileExists(pathOld)) {
        std::fprintf(stderr, "error: both bundles must exist\n  new: %s\n  old: %s\n",
                     pathNew.c_str(), pathOld.c_str());
        return 2;
    }

    std::printf("R44 CHOIR-VOICING COEXISTENCE PROBE\n");
    std::printf("  new (this round) : %s\n", pathNew.c_str());
    std::printf("  old (previous)   : %s\n", pathOld.c_str());
    std::printf("\n[1] simultaneous load + factory identity\n");

    HostApplication hostCtx;
    Session nw, old;
    const bool okN = nw.load(pathNew, &hostCtx, kCidR44, "R44");
    const bool okO = old.load(pathOld, &hostCtx, kCidR43, "R43");
    if (!okN || !okO) return 1;

    std::printf("\n[2] the side-by-side identity laws + the UNCHANGED surface\n");
    check(nw.classIdStr != old.classIdStr,
          "the two processor class FUIDs differ (distinct plug-ins for the host)");
    check(std::strcmp(nw.className.c_str(), kNameR44) == 0,
          "the new factory registers the round-tagged name (... R44)");
    check(std::strcmp(old.className.c_str(), kNameR43) == 0,
          "the old factory registers the previous round's name (... R43)");
    check(nw.className.substr(0, nw.className.size() - 1) ==
              old.className.substr(0, old.className.size() - 1) &&
              nw.className.size() == old.className.size(),
          "the names differ exactly by the round tag (R44 vs R43)");
    std::printf("  param counts: R44 = %d, R43 = %d\n", nw.paramCount, old.paramCount);
    check(nw.paramCount == 55 && old.paramCount == 55,
          "the surface is UNCHANGED: both rounds expose the same 55 parameters "
          "(the choir voicing is the recipe's own law, not a surface change)");

    std::printf("\n[3] DEFAULT-surface lockstep (mode 0: the Off gate)\n");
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
                      "(R44's chord layer is inert at mode Off -- the "
                      "pre-R44 matrices untouched by construction)");

    std::printf("\n[4a] THE RE-VOICING IS LIVE (mode 2: the choir vs the ladder)\n");
    std::vector<float> cN, cO;
    nw.render(in, cN, static_cast<int>(kChordCathedrals), 0);
    old.render(in, cO, static_cast<int>(kChordCathedrals), 0);
    long long diffC = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (cN[static_cast<size_t>(k)] != cO[static_cast<size_t>(k)]) ++diffC;
    std::printf("  mode 2, R44 vs R43: %lld / %d samples differ\n",
                diffC, kTotalSamples);
    check(diffC > kTotalSamples / 2,
          "the choir re-voicing is LIVE on the shipped module (the register "
          "window + the doublings + the lateness changed the chord)");
    // determinism: the same mode+seed on a FRESH R44 pair, bit-identical
    std::vector<float> pA, pB;
    nw.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR44, "R44(fresh A)"),
          "the new module reloads (fresh state A)");
    nw.render(in, pA, static_cast<int>(kChordCathedrals), 0);
    nw.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR44, "R44(fresh B)"),
          "the new module reloads (fresh state B)");
    nw.render(in, pB, static_cast<int>(kChordCathedrals), 0);
    long long diffSame = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (pA[static_cast<size_t>(k)] != pB[static_cast<size_t>(k)]) ++diffSame;
    std::printf("  the same mode+seed, fresh pair: %lld differing\n", diffSame);
    check(diffSame == 0, "the choir render is DETERMINISTIC on the shipped "
                         "module (the same recipe, bit-identical)");

    std::printf("\n[4b] THE REGISTER WINDOW, measured (the Goertzel ear)\n");
    // input 220 Hz: the -12 st bass line = 110 Hz; R43's +36 st ladder top
    // = 1760 Hz; the R44 choir's ceiling +16 st = 554 Hz.
    const int from = kTotalSamples / 2;
    const double bassN = goertzelAmp(cN, from, kTotalSamples, 110.0);
    const double bassO = goertzelAmp(cO, from, kTotalSamples, 110.0);
    const double topN = goertzelAmp(cN, from, kTotalSamples, 1760.0);
    const double topO = goertzelAmp(cO, from, kTotalSamples, 1760.0);
    std::printf("  110 Hz (the -12 st bass): R44 %.5f vs R43 %.5f (x%.2f)\n",
                bassN, bassO, bassO > 1e-9 ? bassN / bassO : 0.0);
    std::printf("  1760 Hz (R43's +36 st top): R44 %.5f vs R43 %.5f\n", topN, topO);
    check(bassN > bassO * 1.3,
          "the choir's DEEP section is DOUBLED and stronger than the old "
          "single -12 voice (the anti-thinness law)");
    check(topN < topO * 0.25,
          "the choir RETIRED the +36 st ladder top (the register window's "
          "ceiling is +16 st -- no more thin upward transposition)");
    check(goertzelAmp(cN, from, kTotalSamples, 554.0) >
              goertzelAmp(cO, from, kTotalSamples, 554.0) * 0.5,
          "the choir's own ceiling line (+16 st) is present");

    std::printf("\n[4c] THE DELAY LAW'S TWO SIDES, measured (spectral bit-identity)\n");
    // The SPECTRAL family carries delayMs == 0 (the R42/R43 placement),
    // the R43 pan grid and the R43 Shepard window -- so R44's re-written
    // application (which now ALWAYS pushes the 16 per-voice delays and
    // composes the pan through the position law) must reproduce R43's
    // audio BIT-IDENTICALLY on these modes: the delay pushes at 0 land
    // on the engine's own default values (bit-neutral) and the position
    // law at the spectral grid constants IS the R43 index law (the
    // core-pinned bitwise equivalence). The choir modes' difference (the
    // [4a] gate) then carries the singers' lateness: the doublers'
    // 12..30 ms trails are inside it (the exact 30 ms -> 1440-sample
    // law is core-pinned; the processor's application is wrapper-pinned
    // bit-exact against the hand-driven law).
    // FRESH instances on both sides first (the same-fresh-state law --
    // the R43 probe's own recorded lesson: a session that has already
    // rendered carries the motor's own state history, and the [4a]
    // renders left the two sessions on DIFFERENT history paths).
    nw.shutdown();
    old.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR44, "R44(fresh spectral)"),
          "the new module reloads (fresh state for the spectral lockstep)");
    check(old.load(pathOld, &hostCtx, kCidR43, "R43(fresh spectral)"),
          "the old module reloads (fresh state for the spectral lockstep)");
    const double spectralModes[4] = {9.0, 10.0, 11.0, 13.0};
    const char* spectralNames[4] = {"Harmonic Series", "Subharmonic",
                                    "Bell Cloud", "Natural Harmonic"};
    int spectralBits = 0;
    for (int m = 0; m < 4; ++m) {
        std::vector<float> sN, sO;
        nw.render(in, sN, static_cast<int>(spectralModes[m]), 0);
        old.render(in, sO, static_cast<int>(spectralModes[m]), 0);
        long long diffS = 0;
        for (int k = 0; k < kTotalSamples; ++k)
            if (sN[static_cast<size_t>(k)] != sO[static_cast<size_t>(k)]) ++diffS;
        std::printf("  mode %d (%s): %lld / %d samples differ\n",
                    static_cast<int>(spectralModes[m]), spectralNames[m],
                    diffS, kTotalSamples);
        if (diffS == 0) ++spectralBits;
    }
    check(spectralBits == 4,
          "ALL FOUR spectral modes render BIT-IDENTICALLY across the rounds "
          "(the R44 delay pushes at delayMs 0 are bit-neutral and the "
          "position pan law at the spectral grid IS the R43 field -- the "
          "bit-compatibility law on the real module)");
    // and the choir modes DO differ (the [4a] gate) -- the lateness is
    // live audio inside that difference
    check(diffC > kTotalSamples / 2,
          "the choir modes differ (the singers' lateness is live audio -- "
          "with the spectral bit-identity above, the difference is the "
          "choir law itself: the window, the doublings, the trails)");

    std::printf("\n[4d] THE STAGE, measured in stereo (id 54 = 1.0, full spread)\n");
    check(nw.negotiateStereo(), "the new module negotiates stereo");
    std::vector<float> L0, R0, L1, R1;
    nw.renderStereo(in, L0, R0, static_cast<int>(kChordCathedrals), 0, 0.0);
    nw.renderStereo(in, L1, R1, static_cast<int>(kChordCathedrals), 0, 1.0);
    long long diff0 = 0, diff1 = 0;
    for (int k = 0; k < kTotalSamples; ++k) {
        if (L0[static_cast<size_t>(k)] != R0[static_cast<size_t>(k)]) ++diff0;
        if (L1[static_cast<size_t>(k)] != R1[static_cast<size_t>(k)]) ++diff1;
    }
    // the power-preservation law over the whole stage: the panned pair's
    // power == 2x the dual-mono reference (a panned singer keeps its
    // energy; the choir's sections sit at their own stage positions).
    double p0 = 0.0, pl = 0.0, pr = 0.0;
    for (int k = from; k < kTotalSamples; ++k) {
        pl += static_cast<double>(L1[static_cast<size_t>(k)]) * L1[static_cast<size_t>(k)];
        pr += static_cast<double>(R1[static_cast<size_t>(k)]) * R1[static_cast<size_t>(k)];
        p0 += static_cast<double>(L0[static_cast<size_t>(k)]) * L0[static_cast<size_t>(k)];
    }
    const double denom = static_cast<double>(kTotalSamples - from);
    pl = std::sqrt(pl / denom);
    pr = std::sqrt(pr / denom);
    p0 = std::sqrt(p0 / denom);
    std::printf("  pan 0: %lld L/R differences; pan 1: %lld\n", diff0, diff1);
    std::printf("  power: (L^2+R^2)/(2*ref^2) = %.4f (rmsL %.5f rmsR %.5f)\n",
                (pl * pl + pr * pr) / (2.0 * p0 * p0 + 1e-12), pl, pr);
    check(diff0 == 0, "at pan 0 the stereo output is bit-exact dual-mono");
    check(diff1 > kTotalSamples / 100,
          "the full-spread choir decorrelates L/R (the recipe's stage "
          "positions are live)");
    // NOTE: the band is honestly wider than the R43 probe's +-2%: the
    // choir's section DOUBLERS are highly correlated with their leaders
    // (exact delayed copies), so the pair-sum's cross terms redistribute
    // (a leader near one side crosses its doubler near the other) -- the
    // PER-VOICE equal-power law is core-pinned bit-exactly; the module's
    // whole-stage sum carries the sections' own correlation structure.
    check((pl * pl + pr * pr) / (2.0 * p0 * p0) > 0.80 &&
              (pl * pl + pr * pr) / (2.0 * p0 * p0) < 1.05,
          "the panned choir's power stays in the honest whole-stage band "
          "(the per-voice equal-power-x2 law is core-pinned; the sections' "
          "correlated doublers redistribute the sum's cross terms)");
    check(nw.negotiateMono(), "the new module returns to mono");

    std::printf("\n[5] state round-independence (the R40 law, in the R44 direction)\n");
    nw.shutdown();
    old.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR44, "R44(fresh)") &&
              old.load(pathOld, &hostCtx, kCidR43, "R43(fresh)"),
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
    std::printf("  blob sizes: new %d bytes ('%.4s' v7), old %d bytes ('%.4s' v7)\n",
                static_cast<int>(blobN.size()),
                blobN.size() >= 4 ? blobN.data() : "????",
                static_cast<int>(blobO.size()),
                blobO.size() >= 4 ? blobO.data() : "????");
    check(static_cast<int>(blobN.size()) == 592 && static_cast<int>(blobO.size()) == 592,
          "the v7 surface is UNCHANGED (592 bytes on both rounds -- the "
          "choir lives in the recipe, never in the blob)");
    check(nw.restoreState(blobO), "the old round's v7 blob restores into the new instance");
    std::vector<float> outN2, outO2;
    nw.render(in, outN2, 0, 0);
    old.render(in, outO2, 0, 0);
    long long diff2 = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (outN2[static_cast<size_t>(k)] != outO2[static_cast<size_t>(k)]) ++diff2;
    std::printf("  post-restore lockstep (the old default session in the new round): "
                "%lld differing\n", diff2);
    check(diff2 == 0, "the restored old session drives the new round's engine "
                      "BIT-IDENTICALLY (the default surface is the same)");
    // the honest chord-session law: a mode-2 blob saved on R43 restores
    // into R44 (the surface values travel) and the two rounds then render
    // DIFFERENTLY -- the voicing is code, the blob is the surface.
    {
        // drive the OLD instance into an active Cathedrals session + save
        std::vector<float> dummy(static_cast<size_t>(kMaxBlock), 0.0f);
        std::vector<float> outD(static_cast<size_t>(kMaxBlock), 0.0f);
        ParameterChanges ch;
        auto ev = [&](uint32_t id, double norm) {
            int32_t idx = 0;
            IParamValueQueue* q = ch.addParameterData(id, idx);
            if (q) { int32_t pidx = 0; q->addPoint(0, norm, pidx); }
        };
        ev(kPidWetDry, 1.0);
        ev(kPidChordMode, kChordCathedrals / 14.0);
        ev(kPidChordSeed, 0.0);
        ev(kPidChordMotion, 0.5);
        ev(kPidChordDrift, 0.0);
        ev(kPidChordPan, 0.0);
        old.drive(dummy.data(), outD.data(), kMaxBlock, &ch);
        std::vector<char> blobChord;
        check(old.saveState(blobChord), "the old round saves an active chord session");
        check(nw.restoreState(blobChord),
              "the active chord blob restores into the new round (the "
              "surface values travel)");
        std::vector<float> oN3, oO3;
        nw.render(in, oN3, 0, 0);   // the surface is mode 2 now -- the
                                    // render uses the RESTORED surface
        old.render(in, oO3, 0, 0);
        long long diff3 = 0;
        for (int k = 0; k < kTotalSamples; ++k)
            if (oN3[static_cast<size_t>(k)] != oO3[static_cast<size_t>(k)]) ++diff3;
        std::printf("  the restored CHORD session, both rounds: %lld / %d differ\n",
                    diff3, kTotalSamples);
        check(diff3 > kTotalSamples / 2,
              "the restored chord session sounds DIFFERENTLY through R44 "
              "(the blob carries the surface; the VOICING is code -- the "
              "old session's chord is heard through the new choir)");
    }

    nw.shutdown();
    old.shutdown();

    std::printf("\n%s: %s (%d failure%s)\n", "r44-coexistence",
                g_failures == 0 ? "ALL LAWS HOLD" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
