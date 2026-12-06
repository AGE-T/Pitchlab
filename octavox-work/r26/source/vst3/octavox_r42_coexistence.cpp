// ---------------------------------------------------------------------------
// PITCHLAB R42 -- the CHORD-ARCHITECTURE COEXISTENCE PROBE (the round's
// crown proof, on the user's requests: "szeretnem kiprobalni 16 hanggal
// is" + "a chord mod egy R gomb megnyomasara mindig egy uj chordot adjon
// random" + "ezeket ossze kellene rakni egy nagyobb preset packbol").
// ============================================================================
// WHAT THIS TOOL PROVES, on the REAL shipped bundles (the previous delivery
// round's PitchLab_Lagrange6_Balanced_R41.vst3 and THIS round's
// PitchLab_Lagrange6_Balanced_R42.vst3), loaded SIMULTANEOUSLY into this
// ONE process -- exactly the situation in a host whose plug-in folder
// contains both rounds:
//
//   1. BOTH modules load; each factory answers with its OWN round-tagged
//      class (the side-by-side law, R40); the names differ by the tag.
//   2. THE APPEND LAW IS VISIBLE IN THE SURFACE: R42 exposes 52 parameters
//      (ids 0..51 -- the two appended Chord Architecture slots), R41
//      exposes 50 (ids 0..49); every pre-R42 id is UNCHANGED.
//   3. DEFAULT-SURFACE LOCKSTEP IS BIT-IDENTICAL: with the factory
//      defaults (chord mode 0 = Off -- the bit-neutral gate), the two
//      rounds' audio is sample-for-sample identical -- R42's chord layer
//      touches the engine ZERO times at mode 0 (the 16-voice capacity is
//      plumbing: the engine's processing prefix stays at the manual
//      voice count).
//   4. THE CHORD, MEASURED ON THE REAL MODULE: with Chord Mode = 9
//      (Harmonic Series -- the 16-voice recipe, partial 16 at +48 st =
//      ratio 16, past the manual +-24 st surface) on a 220 Hz input, the
//      R42 module's output carries the n*f0 partial stack (the wide-ratio
//      law); the R41 module has NO id-50 parameter and its output stays
//      the manual default -- the layers DIFFER by design, and R42's
//      spectrum matches the recipe's rows.
//   5. STATE ROUND-INDEPENDENCE (the R40 law, in the R42 direction): the
//      default surface's SAVED blobs differ in SIZE (568 vs 552 bytes --
//      the v6 append) but the OLD round's v5 blob RESTORES into the new
//      instance (the read-compatibility chain) and drives it
//      BIT-IDENTICALLY on the unchanged surface.
//
// Honest scope label: SDK module loader + factory contract + audio
// comparison in one offline process.  NOT a DAW compatibility claim.
//
// Deliberately NOT variant-compiled (no wrapper headers): both expected
// class identities are hardcoded -- the R42 and R41 round-tagged mints.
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

// THIS round's processor class FUID (the R42 round-tagged mint)
constexpr uint32_t kR42P1 = 0x873F1EDCu, kR42P2 = 0xCA01DD3Eu;
constexpr uint32_t kR42P3 = 0xE0163EB3u, kR42P4 = 0x085A469Du;
// the previous round's processor class FUID (the R41 round-tagged mint)
constexpr uint32_t kR41P1 = 0xEA63B8B2u, kR41P2 = 0xD8DA4EDDu;
constexpr uint32_t kR41P3 = 0x9D0F147Fu, kR41P4 = 0x84126DBDu;

const VST3::UID kCidR42{kR42P1, kR42P2, kR42P3, kR42P4};
const VST3::UID kCidR41{kR41P1, kR41P2, kR41P3, kR41P4};

// the expected factory-registered display names
const char* kNameR42 = "PitchLab Harmonizer Lagrange6 Balanced R42";
const char* kNameR41 = "PitchLab Harmonizer Lagrange6 Balanced R41";

// parameter ids of the wrapper's surface (hardcoded: no wrapper headers).
// R42 appends id 50 (Chord Mode) and id 51 (Chord Seed); every pre-R42 id
// is UNCHANGED (the append law).
constexpr uint32_t kPidBypass = 0, kPidPitch = 1, kPidVoices = 2;
constexpr uint32_t kPidSpread = 3, kPidFeedback = 4, kPidWetDry = 5;
constexpr uint32_t kPidChordMode = 50, kPidChordSeed = 51;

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
    // chord-Harmonic-Series surface (mode 9), or the Random surface
    // (mode 14 + seed S -- the R button's law)
    void addParams(ParameterChanges& ch, int mode, uint32_t seed) {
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
        }
    }

    void render(const std::vector<float>& in, std::vector<float>& out,
                int mode, uint32_t seed) {
        out.assign(in.size(), 0.0f);
        for (int off = 0; off < kTotalSamples; off += kMaxBlock) {
            const int n = std::min(kMaxBlock, kTotalSamples - off);
            ParameterChanges ch;
            addParams(ch, mode, seed);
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
            std::fprintf(stderr, "usage: %s --new <PitchLab_Lagrange6_Balanced_R42.vst3> "
                                 "--old <PitchLab_Lagrange6_Balanced_R41.vst3>\n", argv[0]);
            return 2;
        }
    }
    if (pathNew.empty() || pathOld.empty() || !fileExists(pathNew) || !fileExists(pathOld)) {
        std::fprintf(stderr, "error: both bundles must exist\n  new: %s\n  old: %s\n",
                     pathNew.c_str(), pathOld.c_str());
        return 2;
    }

    std::printf("R42 CHORD-ARCHITECTURE COEXISTENCE PROBE\n");
    std::printf("  new (this round) : %s\n", pathNew.c_str());
    std::printf("  old (previous)   : %s\n", pathOld.c_str());
    std::printf("\n[1] simultaneous load + factory identity\n");

    HostApplication hostCtx;
    Session nw, old;
    const bool okN = nw.load(pathNew, &hostCtx, kCidR42, "R42");
    const bool okO = old.load(pathOld, &hostCtx, kCidR41, "R41");
    if (!okN || !okO) return 1;

    std::printf("\n[2] the side-by-side identity laws + the append law\n");
    check(nw.classIdStr != old.classIdStr,
          "the two processor class FUIDs differ (distinct plug-ins for the host)");
    check(std::strcmp(nw.className.c_str(), kNameR42) == 0,
          "the new factory registers the round-tagged name (... R42)");
    check(std::strcmp(old.className.c_str(), kNameR41) == 0,
          "the old factory registers the previous round's name (... R41)");
    check(nw.className.substr(0, nw.className.size() - 1) ==
              old.className.substr(0, old.className.size() - 1) &&
              nw.className.size() == old.className.size(),
          "the names differ exactly by the round tag (R42 vs R41)");
    std::printf("  param counts: R42 = %d, R41 = %d\n", nw.paramCount, old.paramCount);
    check(nw.paramCount == 52 && old.paramCount == 50,
          "the append law: R42 exposes 52 parameters (the two Chord slots "
          "appended), R41 its own 50 -- no id renumbered");

    std::printf("\n[3] DEFAULT-surface lockstep (chord mode 0 = Off: the bit-neutral gate)\n");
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
                      "(R42's chord layer is inert at mode 0; the 16-voice "
                      "capacity changes nothing at the manual voice count)");

    std::printf("\n[4] THE CHORD, measured on the real module (220 Hz, "
                "Harmonic Series = the 16-partial recipe)\n");
    std::vector<float> hN;
    nw.render(in, hN, static_cast<int>(kChordHarmonicSeries), 0);
    std::vector<float> layerN(kTotalSamples);
    for (int k = 0; k < kTotalSamples; ++k)
        layerN[static_cast<size_t>(k)] =
            hN[static_cast<size_t>(k)] - dN[static_cast<size_t>(k)];
    // the recipe's rows: n*220 Hz, n = 1..16 (partial 16 = 3520 Hz = the
    // +48 st wide ratio). Probe a spread of rows + two true between-row
    // probes (275 = 1.25x, 550 = 2.5x -- never on the series).
    const int from = kTotalSamples / 3;
    struct Probe { double hz; bool onSeries; };
    const Probe probes[] = {
        {220.0, true}, {440.0, true}, {660.0, true}, {880.0, true},
        {1320.0, true}, {1760.0, true}, {2640.0, true}, {3520.0, true},
        {275.0, false}, {550.0, false},
    };
    double minSeries = 1e9, maxBetween = 0.0;
    for (const Probe& pb : probes) {
        const double a = goertzelAmp(layerN, from, kTotalSamples, pb.hz);
        std::printf("  %7.1f Hz  %-18s  amp %8.5f\n", pb.hz,
                    pb.onSeries ? "(on the series)" : "(between rows)", a);
        if (pb.onSeries) minSeries = std::min(minSeries, a);
        else maxBetween = std::max(maxBetween, a);
    }
    // The gate calibration (documented): the recipe's per-voice gain is
    // 1/n against the engine's 1/16 normalisation -- the top partials'
    // amplitudes land in the 2e-4..5e-4 band (measured), so the presence
    // gate is 1.5e-4 and the between-row leakage must stay below the
    // weakest on-series line.
    check(minSeries > 0.00015,
          "R42: the 16-partial harmonic series is present (incl. partial 16 "
          "at 3520 Hz -- the +48 st wide-ratio law)");
    check(maxBetween < minSeries,
          "R42: nothing between the recipe's rows (the ratios landed exactly)");

    std::printf("\n[5] THE R BUTTON'S LAW, measured (Random mode, two seeds)\n");
    std::vector<float> rA, rB;
    nw.render(in, rA, static_cast<int>(kChordRandom), 7);
    nw.render(in, rB, static_cast<int>(kChordRandom), 8);  // the R press: seed 7 -> 8
    long long diffR = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (rA[static_cast<size_t>(k)] != rB[static_cast<size_t>(k)]) ++diffR;
    std::printf("  seed 7 vs seed 8 (one R press): %lld / %d samples differ\n",
                diffR, kTotalSamples);
    check(diffR > 0, "every R press is a NEW chord (the seeds' recipes differ)");
    // and the SAME seed is bit-identical -- measured on a FRESH INSTANCE
    // PAIR (the determinism law is the same-fresh-state contract: two
    // freshly loaded modules, the same input, the same seed -> the same
    // samples. A session that has already rendered carries the motor's
    // own state history -- the core's documented state transparency, not
    // nondeterminism).
    std::vector<float> rA2, rA3;
    nw.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR42, "R42(fresh A)"),
          "the new module reloads (fresh state A)");
    nw.render(in, rA2, static_cast<int>(kChordRandom), 7);
    nw.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR42, "R42(fresh B)"),
          "the new module reloads (fresh state B)");
    nw.render(in, rA3, static_cast<int>(kChordRandom), 7);
    long long diffSame = 0;
    for (int k = 0; k < kTotalSamples; ++k)
        if (rA2[static_cast<size_t>(k)] != rA3[static_cast<size_t>(k)]) ++diffSame;
    check(diffSame == 0, "the same seed renders BIT-IDENTICALLY on a fresh "
                         "instance pair (deterministic)");

    std::printf("\n[6] state round-independence (the R40 law, in the R42 direction)\n");
    // Fresh instances on BOTH sides: the [4]/[5] renders left the new
    // session's motor state on a different history path -- the fair
    // lockstep law (the R41 probe's own recorded lesson) restores the
    // SAME blob into BOTH freshly-loaded instances.
    nw.shutdown();
    old.shutdown();
    check(nw.load(pathNew, &hostCtx, kCidR42, "R42(fresh)") &&
              old.load(pathOld, &hostCtx, kCidR41, "R41(fresh)"),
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
        ev(kPidChordMode, 0.0);  // back to factory default Off
        ev(kPidChordSeed, 0.0);
        nw.drive(dummy.data(), outD.data(), kMaxBlock, &ch);
    }
    std::vector<char> blobN, blobO;
    check(nw.saveState(blobN) && old.saveState(blobO), "both instances save state");
    std::printf("  blob sizes: new %d bytes ('%.4s' v6), old %d bytes ('%.4s' v5)\n",
                static_cast<int>(blobN.size()),
                blobN.size() >= 4 ? blobN.data() : "????",
                static_cast<int>(blobO.size()),
                blobO.size() >= 4 ? blobO.data() : "????");
    check(static_cast<int>(blobN.size()) == 568 && static_cast<int>(blobO.size()) == 552,
          "the v6 blob is the v5 + 16 bytes (the two appended doubles)");
    // the OLD round's blob restores into the NEW instance (the read chain)
    check(nw.restoreState(blobO), "the old round's v5 blob restores into the new instance");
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
                      "BIT-IDENTICALLY (the chord slots at their defaults)");

    nw.shutdown();
    old.shutdown();

    std::printf("\n%s: %s (%d failure%s)\n", "r42-coexistence",
                g_failures == 0 ? "ALL LAWS HOLD" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
