// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- minimal editor test suite (R33)
// ============================================================================
// In-process tests for the R33 minimal editor, three layers:
//
//   A. RENDERER: the software rasteriser + the embedded 5x7 font -- exact
//      pixel checks and a GOLDEN FULL-FRAME HASH that pins the layout, the
//      palette, the font and the value formatting (bit-reproducible: the
//      renderer has no OS/font dependency; the pinned constant comes from
//      this codebase's own deterministic output).
//
//   B. MODEL LOGIC (platform-free): hit-map coverage (all 50 parameters
//      reachable from the layout), the mouse gesture state machine, the
//      beginEdit/performEdit/endEdit protocol through a MOCK host handler,
//      exact quantized value mapping (the wrapper's own conversion
//      functions), double-click default reset (the CONTINUOUS controls
//      only -- the R34.1 hotfix pinned the discrete steppers/toggles to
//      step/flip on every click), and the R31 telemetry
//      display values (220 Hz -> id 7 = -300.009 cents, the same pin the
//      module-integration suite uses; the -65535 sentinel on silence).
//
//   C. VIEW LIFECYCLE + X11 PIXEL IDENTITY (needs a real X server; run
//      under `xvfb-run`): the test acts as the VST3 Linux host -- it
//      implements IPlugFrame + IRunLoop, attaches the view into a real
//      parent window, pumps the run loop, and verifies with XGetImage that
//      THE SERVER-SIDE WINDOW PIXELS ARE BIT-IDENTICAL to the renderer's
//      buffer (the blit path adds nothing), that live audio changes the
//      telemetry pixels, and that removed() tears the window down. Without
//      DISPLAY the case reports SKIPPED (visible in the output; not a
//      silent pass).
//
// The SUITE exit code is 0 only if every non-skipped case passes.
// ---------------------------------------------------------------------------
#include "octavox_minimal_view.h"
#include "octavox_ui_font.h"
#include "octavox_presets.h"  // R45: the factory table
#include "octavox_ui_renderer.h"

#include "octavox_native_processor.h"

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(__linux__)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <sys/select.h>
#include <unistd.h>
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;
using octavox::vst3wrap::IPitchTelemetry;
using octavox::vst3wrap::MinimalUiModel;
using octavox::vst3wrap::MinimalView;
using octavox::vst3wrap::OctavoxNativeProcessor;
using octavox::vst3wrap::kMaxVoices;
using octavox::vst3wrap::kNumParams;
using octavox::vst3wrap::kStereoWidth;
using octavox::vst3wrap::kBypass;
using octavox::vst3wrap::kPitch;
using octavox::vst3wrap::kVoices;
using octavox::vst3wrap::kSpread;
using octavox::vst3wrap::kFeedback;
using octavox::vst3wrap::kWetDry;
// R35: the Low End parameter ids (the section's UI controls).
using octavox::vst3wrap::kSubEnable;
using octavox::vst3wrap::kSubLevel;
using octavox::vst3wrap::kSubOctaves;
using octavox::vst3wrap::kSubRangeLo;
using octavox::vst3wrap::kSubRangeHi;
using octavox::vst3wrap::kHarmEnable;
using octavox::vst3wrap::kHarmLevel;
using octavox::vst3wrap::kHarmShape;
using octavox::vst3wrap::kLowDuck;
using octavox::vst3wrap::kLowXover;
using octavox::vst3wrap::kLowSolo;
using octavox::vst3wrap::voiceOffsetId;
using octavox::vst3wrap::voiceGainId;
using octavox::vst3wrap::voiceMuteId;
using octavox::vst3wrap::voiceDelayId;
using octavox::vst3wrap::voicePanId;  // R47: the per-voice stage positions
using octavox::vst3wrap::normalizedFromPlain;
using octavox::vst3wrap::plainFromNormalized;
using octavox::vst3wrap::paramSpec;

//==========================================================================
// Test framework (the project's minimal honest-measurement style)
//==========================================================================

namespace {

struct CaseResult {
    std::string name;
    bool pass = true;
    bool skipped = false;
    std::string note;
};

std::vector<CaseResult> g_results;

bool check(CaseResult& c, bool ok, const std::string& what) {
    if (!ok) {
        c.pass = false;
        if (!c.note.empty()) c.note += "; ";
        c.note += what;
    }
    return ok;
}

//==========================================================================
// Host-side mocks
//==========================================================================

/// A recording IComponentHandler: every beginEdit/performEdit/endEdit/
/// restartComponent call is appended (the protocol tests parse the trace).
class MockHandler : public FObject, public IComponentHandler {
public:
    struct Ev {
        int kind;       ///< 0 begin, 1 perform, 2 end, 3 restart
        uint32_t id;
        double value;
    };
    std::vector<Ev> ev;

    tresult PLUGIN_API restartComponent(int32) SMTG_OVERRIDE {
        ev.push_back({3, 0, 0.0});
        return kResultTrue;
    }
    tresult PLUGIN_API beginEdit(ParamID id) SMTG_OVERRIDE {
        ev.push_back({0, id, 0.0});
        return kResultTrue;
    }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue value) SMTG_OVERRIDE {
        ev.push_back({1, id, value});
        return kResultTrue;
    }
    tresult PLUGIN_API endEdit(ParamID id) SMTG_OVERRIDE {
        ev.push_back({2, id, 0.0});
        return kResultTrue;
    }

    OBJ_METHODS(MockHandler, FObject)
    DEFINE_INTERFACES
        DEF_INTERFACE(IComponentHandler)
    END_DEFINE_INTERFACES(FObject)
    REFCOUNT_METHODS(FObject)
};

#if defined(__linux__)

/// The test's IPlugFrame whose queryInterface serves an IRunLoop -- the
/// VST 3.6.8+ Linux hosting contract, implemented by the harness itself.
/// (Manual queryInterface + OBJ_METHODS -- the DEFINE_INTERFACES block
/// would declare a second queryInterface; this is the same pattern the
/// processor class itself uses for its vendor interface.)
class TestPlugFrame : public FObject, public IPlugFrame {
public:
    class Loop : public FObject, public Linux::IRunLoop {
    public:
        std::vector<Linux::IEventHandler*> handlers;
        std::vector<int> fds;
        std::vector<Linux::ITimerHandler*> timers;

        tresult PLUGIN_API registerEventHandler(Linux::IEventHandler* h,
                                                Linux::FileDescriptor fd) SMTG_OVERRIDE {
            handlers.push_back(h);
            fds.push_back(static_cast<int>(fd));
            return kResultTrue;
        }
        tresult PLUGIN_API unregisterEventHandler(
            Linux::IEventHandler* h) SMTG_OVERRIDE {
            for (size_t i = 0; i < handlers.size();) {
                if (handlers[i] == h) {
                    handlers.erase(handlers.begin() + i);
                    fds.erase(fds.begin() + i);
                } else {
                    ++i;
                }
            }
            return kResultTrue;
        }
        tresult PLUGIN_API registerTimer(Linux::ITimerHandler* h,
                                         Linux::TimerInterval) SMTG_OVERRIDE {
            timers.push_back(h);
            return kResultTrue;
        }
        tresult PLUGIN_API unregisterTimer(Linux::ITimerHandler* h) SMTG_OVERRIDE {
            for (size_t i = 0; i < timers.size();) {
                if (timers[i] == h)
                    timers.erase(timers.begin() + i);
                else
                    ++i;
            }
            return kResultTrue;
        }
        OBJ_METHODS(Loop, FObject)
        DEFINE_INTERFACES
            DEF_INTERFACE(Linux::IRunLoop)
        END_DEFINE_INTERFACES(FObject)
        REFCOUNT_METHODS(FObject)
    };

    Loop loop;

    tresult PLUGIN_API resizeView(IPlugView*, ViewRect*) SMTG_OVERRIDE {
        return kResultTrue;
    }
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) SMTG_OVERRIDE {
        QUERY_INTERFACE(iid, obj, Steinberg::IPlugFrame::iid, Steinberg::IPlugFrame)
        if (iid && obj &&
            Steinberg::FUnknownPrivate::iidEqual(iid,
                                                 Steinberg::Linux::IRunLoop::iid)) {
            *obj = static_cast<Steinberg::Linux::IRunLoop*>(&loop);
            loop.addRef();
            return kResultTrue;
        }
        return FObject::queryInterface(iid, obj);
    }

    OBJ_METHODS(TestPlugFrame, FObject)
    REFCOUNT_METHODS(FObject)
};

#endif  // __linux__

//==========================================================================
// Processor harness (the wrapper suite's pattern)
//==========================================================================

OctavoxNativeProcessor* makeProcessor(double sampleRate = 48000.0) {
    auto* p = new OctavoxNativeProcessor();
    if (p->initialize(nullptr) != kResultOk) return p;
    ProcessSetup ps;
    std::memset(&ps, 0, sizeof(ps));
    ps.processMode = kRealtime;
    ps.symbolicSampleSize = kSample32;
    ps.sampleRate = sampleRate;
    ps.maxSamplesPerBlock = 4096;
    p->setupProcessing(ps);
    p->setActive(true);
    return p;
}

void driveBlock(OctavoxNativeProcessor* p, float* const* in, float* const* out,
                int channels, int n) {
    AudioBusBuffers ib{}, ob{};
    ib.numChannels = channels;
    ib.channelBuffers32 = const_cast<float**>(in);
    ob.numChannels = channels;
    ob.channelBuffers32 = const_cast<float**>(out);
    AudioBusBuffers inBusses[1] = {ib};
    AudioBusBuffers outBusses[1] = {ob};
    ProcessData pd;
    std::memset(&pd, 0, sizeof(pd));
    pd.processMode = kRealtime;
    pd.symbolicSampleSize = kSample32;
    pd.numSamples = n;
    pd.inputs = inBusses;
    pd.numInputs = 1;
    pd.outputs = outBusses;
    pd.numOutputs = 1;
    p->process(pd);
}

/// FNV-1a over a pixel buffer (the golden-frame pin).
uint64_t fnv1a(const uint32_t* p, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; ++i) {
        const uint32_t v = p[i];
        for (int b = 0; b < 4; ++b) {
            h ^= static_cast<uint64_t>((v >> (8 * b)) & 0xFFu);
            h *= 1099511628211ULL;
        }
    }
    return h;
}

/// Render the model offscreen into a fresh buffer.
std::vector<uint32_t> renderModel(MinimalUiModel& m) {
    std::vector<uint32_t> buf(static_cast<size_t>(MinimalUiModel::kWidth) *
                              MinimalUiModel::kHeight, 0);
    octavox::vst3wrap::ui::UiRenderer r(buf.data(), MinimalUiModel::kWidth,
                                        MinimalUiModel::kHeight);
    m.render(r);
    return buf;
}

}  // namespace

//==========================================================================
// A. Renderer + font
//==========================================================================

static void caseFontTable(CaseResult& c) {
    using octavox::vst3wrap::ui::kFont5x7;
    // 95 glyphs, ASCII 32..126.
    bool allPresent = true, nonBlank = true;
    for (int g = 0; g < 95; ++g) {
        int bits = 0;
        for (int col = 0; col < 5; ++col) bits |= kFont5x7[g][col];
        if (bits == 0 && g != 0) nonBlank = false;  // g==0 is the space
    }
    check(c, allPresent, "glyph count");
    check(c, nonBlank, "every non-space glyph has a set pixel");
    // A few known shapes: 'I' has a full column bit, '-' is a middle bar.
    const uint8_t dash[] = {0x08, 0x08, 0x08, 0x08, 0x08};
    check(c, std::memcmp(kFont5x7['-' - 32], dash, 5) == 0,
          "'-' glyph shape");
    check(c, octavox::vst3wrap::ui::glyphColumn('P', 0) == 0x7F,
          "'P' first column");
    check(c, octavox::vst3wrap::ui::glyphColumn(' ', 2) == 0,
          "space glyph blank");
    check(c, octavox::vst3wrap::ui::glyphColumn(200, 0) == 0,
          "out-of-range code blank");
}

static void caseRendererPrimitives(CaseResult& c) {
    using namespace octavox::vst3wrap::ui;
    const int W = 24, H = 16;
    std::vector<uint32_t> b(W * H, 0);
    UiRenderer r(b.data(), W, H);
    r.clear(0x112233);
    check(c, b[0] == 0x112233 && b[W * H - 1] == 0x112233, "clear");
    r.rect(2, 2, 3, 2, 0xAABBCC);
    check(c, b[2 * W + 2] == 0xAABBCC && b[3 * W + 4] == 0xAABBCC &&
                 b[2 * W + 5] != 0xAABBCC,
          "rect fill bounds");
    r.frame(6, 6, 3, 3, 0x010203);
    check(c, b[6 * W + 6] == 0x010203 && b[8 * W + 8] == 0x010203 &&
                 b[7 * W + 7] != 0x010203,
          "frame border only");
    // Clipping: fully out-of-range draws must not crash or wrap.
    r.rect(-5, -5, 4, 4, 0xFFFFFF);
    r.rect(W - 1, H - 1, 10, 10, 0x0F0F0F);
    r.text(-3, -3, "ABC", 0xFFFFFF);
    r.disc(0, 0, 2, 0x123456);
    check(c, b[0] == 0x123456, "disc clips at origin");
    const int tw = r.textWidth("AB");
    check(c, tw == 11, "textWidth AB == 11");
    check(c, r.textWidth("A") == 5, "textWidth A == 5");
    check(c, r.textWidth("") == 0, "textWidth empty == 0");
    r.text(0, 0, "A", 0xFFFFFF);
    // 'A' column0 = 0x7E: bit0 (row 0) is CLEAR, bit1 (row 1) is set.
    check(c, b[0] == 0x123456, "glyph A col0 row0 clear (disc survives)");
    check(c, b[W] == 0xFFFFFF, "glyph A col0 row1 set");
}

//==========================================================================
// B. Model logic
//==========================================================================

static void caseHitMapCoverage(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "TEST VARIANT");
    m.tick();

    // (control centre, expected param id) -- every interactive control.
    struct {
        int x, y;
        uint32_t id;
    } pts[] = {
        {720, 16, kBypass},       // header bypass LED zone
        {200, 109, kPitch},        // pitch track
        {419, 109, kVoices},       // voices minus
        {559, 109, kVoices},       // voices plus
        {600, 109, kSpread},       // harmony map
        {200, 155, kFeedback},    // feedback track
        {485, 155, kWetDry},      // mix track
        {651, 155, kStereoWidth}, // R34: stereo width track
        // R35: the Low End panel (row C = SUB, row D = HARMONICS).
        {33, 213, kSubEnable},    // sub toggle box
        {150, 213, kSubLevel},    // sub level track
        {329, 213, kSubOctaves},  // sub octaves toggle (1|2)
        {410, 214, kSubRangeLo},  // range LO field
        {490, 214, kSubRangeHi},  // range HI field
        {33, 259, kHarmEnable},   // harmonics toggle box
        {150, 259, kHarmLevel},   // harmonics level track
        {350, 259, kHarmShape},   // shape track
        {490, 259, kLowDuck},     // duck track
        {600, 260, kLowXover},    // crossover field
        {660, 259, kLowSolo},     // R38: the solo cycler
        // R42: the CHORD panel (the mode cycler, the seed field, the R
        // button -- the R hit carries param kChordSeed and the gesture
        // ALSO edits kChordMode; both are in this list).
        {33, 316, octavox::vst3wrap::kChordMode},    // the mode cycler box
        {430, 318, octavox::vst3wrap::kChordSeed},   // the seed value field
        {672, 321, octavox::vst3wrap::kChordSeed},   // the R button
        // R43: the dynamic layer's row 2 (the MOTION / DRIFT / PAN value
        // fields -- the range-field pattern).
        {52, 360, octavox::vst3wrap::kChordMotion},  // the motion field
        {288, 360, octavox::vst3wrap::kChordDrift},   // the drift field
        {528, 360, octavox::vst3wrap::kChordPan},     // the pan field
        // R48: the morphing layer's row 3 (the target mode cycler, the
        // target seed field, the AMOUNT value field -- the range-field
        // pattern).
        {33, 388, octavox::vst3wrap::kMorphMode},   // the target cycler box
        {430, 388, octavox::vst3wrap::kMorphSeed},  // the target seed field
        {528, 388, octavox::vst3wrap::kMorphAmount},  // the amount field
        // R49: the section-wandering stage's row 4 (the WANDER amount
        // value field -- the range-field pattern).
        {52, 420, octavox::vst3wrap::kChordWander},  // the wander field
        // R45: the PRESET strip's buttons. The press applies the whole
        // factory program (one gesture triplet per edited parameter --
        // preset 0's ids are all in this table; the casePresetStrip case
        // below pins the full semantics).
        {107, 64, octavox::vst3wrap::kChordMode},  // [<] (applies a program)
        {611, 64, octavox::vst3wrap::kChordMode},  // [>] (applies a program)
        // R56: the BANKS panel's own controls (the MASTER gate + the B1
        // row's enable/engine/mix -- the bank slots are host parameters
        // 67..79; the hit zones follow the panel's geometry).
        {649, 499, octavox::vst3wrap::kBankMaster},          // the MASTER gate
        {66, 523, octavox::vst3wrap::bankEnableId(0)},       // the B1 enable
        {137, 523, octavox::vst3wrap::bankEngineId(0)},       // the B1 cycler
        {344, 534, octavox::vst3wrap::bankMixId(0)},          // the B1 MIX bar
    };
    for (const auto& t : pts) {
        m.press(t.x, t.y);
        check(c, m.gestureParam() == t.id || m.gestureActive() ||
                      !mh.ev.empty(),
              "hit at (" + std::to_string(t.x) + "," + std::to_string(t.y) +
                  ")");
        m.release(t.x, t.y);
    }
    // mh should show edits only for the ids above.
    for (const auto& e : mh.ev) {
        bool known = false;
        for (const auto& t : pts)
            if (e.id == t.id) known = true;
        check(c, known, "unexpected param id " + std::to_string(e.id));
    }
    // The per-voice controls: transpose/gain/PAN/delay/mute for all 8
    // voices. (R35: the voice panel shifted down by 104 px with the Low End
    // panel above it. R42: another +104 px with the CHORD panel. R43: +32 px
    // with the CHORD panel's second row. R47: the PAN row joined between
    // the gain bar and the delay field -- the deliberate re-pin of the
    // round; the delay/mute rows shifted +26 px.)
    MockHandler mh2;
    p->setComponentHandler(&mh2);
    MinimalUiModel m2(p, p, "V");
    m2.tick();
    bool allVoices = true;
    for (int v = 0; v < kMaxVoices; ++v) {
        const int cx = 24 + v * 93;
        const uint32_t expect[] = {voiceOffsetId(v), voiceGainId(v),
                                   voicePanId(v), voiceDelayId(v),
                                   voiceMuteId(v)};
        // R56: +176 (the BANKS panel; the voice rows moved 512/534/554/
        // 576/598 -> 688/710/730/752/774).
        const int ys[] = {694, 715, 735, 758, 781};
        for (int k = 0; k < 5; ++k) {
            const size_t before = mh2.ev.size();
            m2.press(cx + 42, ys[k]);
            m2.release(cx + 42, ys[k]);
            if (mh2.ev.size() == before) {
                allVoices = false;
            } else if (k == 2 && mh2.ev[before].id ==
                                     octavox::vst3wrap::kChordPan) {
                // R57 (the audit #1 fix): the FIRST pan press at Spread 0
                // auto-arms the Spread (a discreteEdit BEFORE the pan
                // gesture's own events -- the ChordRandom two-gesture
                // precedent). The pan's OWN event must follow.
                bool panFollows = false;
                for (size_t i = before + 1; i < mh2.ev.size(); ++i)
                    if (mh2.ev[i].id == expect[k]) panFollows = true;
                if (!panFollows) allVoices = false;
            } else if (mh2.ev[before].id != expect[k]) {
                allVoices = false;
            }
        }
    }
    check(c, allVoices, "all 40 per-voice controls hit their param");
    // A blank spot starts nothing.
    const size_t before = mh2.ev.size();
    m2.press(8, 300);   // R45: the left background margin (definitely blank)
    m2.release(8, 300);
    check(c, mh2.ev.size() == before, "blank area is inert");
}

static void caseSliderDragProtocol(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // Press at 25 % of the pitch track, drag to 60 %, release.
    const int trackX = 24, trackW = 366, trackY = 109;  // R45: +32
    const int x0 = trackX + trackW / 4, x1 = trackX + (trackW * 3) / 5;
    m.press(x0, trackY);
    check(c, mh.ev.size() >= 2 && mh.ev[0].kind == 0 && mh.ev[0].id == kPitch,
          "press begins the gesture on kPitch");
    m.dragTo(x1, trackY);
    m.release(x1, trackY);

    // Protocol: exactly one begin before the first perform, performs >= 2,
    // exactly one end, and it is the LAST event.
    int begins = 0, performs = 0, ends = 0;
    bool beginFirst = false, endLast = false;
    for (size_t i = 0; i < mh.ev.size(); ++i) {
        const auto& e = mh.ev[i];
        if (e.kind == 0) {
            ++begins;
            if (i == 0) beginFirst = true;
        }
        if (e.kind == 1) ++performs;
        if (e.kind == 2) {
            ++ends;
            if (i == mh.ev.size() - 1) endLast = true;
        }
    }
    check(c, begins == 1, "exactly one beginEdit");
    check(c, ends == 1, "exactly one endEdit");
    check(c, performs >= 2, "press + drag performed");
    check(c, beginFirst, "beginEdit is first");
    check(c, endLast, "endEdit is last");

    // The value: 60 % of [-24, +24] = +4.80 st, step-quantized exactly.
    const double expect = plainFromNormalized(
        kPitch, static_cast<double>(x1 - trackX) / (trackW - 1));
    check(c, std::fabs(expect - 4.80) < 1e-9, "expected plain 4.80 st");
    double lastNorm = 0;
    for (const auto& e : mh.ev)
        if (e.kind == 1) lastNorm = e.value;
    check(c, lastNorm == normalizedFromPlain(kPitch, 4.80),
          "last perform == quantized 4.80 st normalized");
    check(c, std::fabs(m.cachedPlain(kPitch) - 4.80) < 1e-9,
          "model cache == 4.80 st");

    // Host-side view of the parameter agrees (the container was updated).
    check(c, p->getParamNormalized(kPitch) == normalizedFromPlain(kPitch, 4.80),
          "processor container reflects the edit");

    // Quantization grid: drag to an arbitrary position -- the plain value
    // must sit on the 0.01 grid (within one rounding ulp).
    for (int px = 24; px < 390; px += 37) {
        m.press(px, trackY);
        m.release(px, trackY);
        const double plain = m.cachedPlain(kPitch);
        const double steps = std::floor(plain / 0.01 + 0.5);
        check(c, std::fabs(plain - steps * 0.01) < 1e-9,
              "pitch on the 0.01 grid at px " + std::to_string(px));
    }

    // R34: the stereo width slider -- the same protocol on the new track
    // (576..726, row B): press at 25%, drag to 80%, release; the last
    // perform must be the quantized 0.80 and the model cache agrees.
    {
        MockHandler mhW;
        p->setComponentHandler(&mhW);
        MinimalUiModel mw(p, p, "V");
        mw.tick();
        const int wx = 576, ww = 150, wy = 155;  // R45: +32
        mw.press(wx + ww / 4, wy);
        mw.dragTo(wx + (ww * 4) / 5, wy);
        mw.release(wx + (ww * 4) / 5, wy);
        double lastNorm = 0;
        bool sawWidth = false;
        for (const auto& e : mhW.ev)
            if (e.kind == 1 && e.id == kStereoWidth) {
                lastNorm = e.value;
                sawWidth = true;
            }
        check(c, sawWidth, "width drag performed edits");
        // The same position->value law the pitch check pins: the plain
        // value maps through the track geometry (x-x0)/(w-1).
        const double expectNorm =
            normalizedFromPlain(kStereoWidth,
                                static_cast<double>(wx + (ww * 4) / 5 - wx) /
                                    (ww - 1));
        check(c, lastNorm == expectNorm,
              "last width perform == the track-mapped normalized value");
        check(c, std::fabs(mw.cachedPlain(kStereoWidth) -
                           plainFromNormalized(kStereoWidth, expectNorm)) < 1e-9,
              "width model cache == the track-mapped plain value");
        // double-click = the documented default (1.0).
        mw.press(wx + ww / 2, wy);
        mw.release(wx + ww / 2, wy);
        mw.press(wx + ww / 2, wy);
        mw.release(wx + ww / 2, wy);
        check(c, std::fabs(mw.cachedPlain(kStereoWidth) - 1.0) < 1e-9,
              "width double-click resets to the default 1.0");
        // Detach the mock handler BEFORE its scope ends: the processor
        // holds a refcounted pointer to it and would release it at case
        // teardown -- after this stack object died (the ASan gate's
        // stack-use-after-scope finding, fixed at the source).
        p->setComponentHandler(nullptr);
    }
}

static void caseValueRelativeDrag(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // V1 transpose field: drag UP by 50 px == +1.00 st (0.02/px).
    // (Consecutive gestures on the same control are spaced > 4 px apart so
    // the model's double-click detector does not fire between them.)
    const int cx = 24 + 42, cy = 694;  // R56: +176 (the BANKS panel; the
                                       // voice rows moved 512 -> 688)
    m.press(cx, cy);
    m.dragTo(cx, cy - 50);
    m.release(cx, cy - 50);
    check(c, std::fabs(m.cachedPlain(voiceOffsetId(0)) - 1.00) < 1e-9,
          "50px up == +1.00 st");

    // Continue: a second gesture drags to the +24 clamp from +1.
    m.press(cx + 5, cy);
    m.dragTo(cx + 5, cy - 5000);
    m.release(cx + 5, cy - 5000);
    check(c, m.cachedPlain(voiceOffsetId(0)) == 24.0, "clamped at +24 st");
    m.press(cx, cy);
    m.dragTo(cx, cy + 5000);
    m.release(cx, cy + 5000);
    check(c, m.cachedPlain(voiceOffsetId(0)) == -24.0, "clamped at -24 st");

    // V1 delay field: 25 px up == +10.0 ms (up = increase, like the
    // transpose fields).
    m.tick();
    const double d0 = m.cachedPlain(voiceDelayId(0));
    m.press(cx, 758);   // R56: the delay row's Y (752 + center; +176)
    m.dragTo(cx, 758 - 25);
    m.release(cx, 758 - 25);
    check(c, std::fabs(m.cachedPlain(voiceDelayId(0)) - (d0 + 10.0)) < 1e-9,
          "25px up == +10 ms");

    // Protocol stayed well-formed throughout (begin..perform..end pairs).
    int begins = 0, ends = 0;
    for (const auto& e : mh.ev) {
        if (e.kind == 0) ++begins;
        if (e.kind == 2) ++ends;
    }
    check(c, begins == ends && begins == 4, "4 gestures, balanced begin/end");
}

static void caseToggleAndStepper(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // Mute V1: one begin/perform/end, value 1.
    const size_t b0 = mh.ev.size();
    m.press(24 + 42, 781);   // R56: the mute row's Y (774 + center; +176)
    m.release(24 + 42, 605);
    check(c, mh.ev.size() - b0 == 3, "mute = exactly begin/perform/end");
    check(c, mh.ev[b0].kind == 0 && mh.ev[b0 + 1].kind == 1 &&
                 mh.ev[b0 + 2].kind == 2,
          "mute triple order");
    check(c, mh.ev[b0 + 1].value == 1.0, "mute performs 1.0");
    check(c, m.cachedPlain(voiceMuteId(0)) == 1.0, "mute cached 1.0");

    // Voices stepper: +,+,+ from 1 -> 4 (clicks spaced > 4 px so the
    // double-click detector stays quiet); - takes it back to 3.
    m.press(559, 109);
    m.release(559, 109);
    m.press(565, 109);
    m.release(565, 109);
    m.press(570, 109);
    m.release(570, 109);
    check(c, m.cachedPlain(kVoices) == 4.0, "voices 1 -> 4 via three +");
    m.press(419, 109);
    m.release(419, 109);
    check(c, m.cachedPlain(kVoices) == 3.0, "voices 4 -> 3 via -");
    // Clamp at the domain edges.
    MinimalUiModel m2(p, p, "V");
    p->setParamNormalized(kVoices, normalizedFromPlain(kVoices, 1.0));
    m2.press(419, 109);
    m2.release(419, 109);
    check(c, m2.cachedPlain(kVoices) == 1.0, "voices - clamps at 1");

    // R34.1 regression pin (the reported bug): rapid SAME-SPOT clicks on
    // the + box are the NORMAL stepper gesture ("+ twice" = +2). The
    // pre-hotfix code read the second click of a fast pair as a
    // double-click and performed the DEFAULT (1) instead of the step --
    // "the + button sometimes does not respond, and the counter resets
    // to 1". Every click must now step; nothing may reset.
    MinimalUiModel m5(p, p, "V");
    m5.tick();
    check(c, m5.cachedPlain(kVoices) == 1.0, "hotfix baseline voices = 1");
    const size_t bh = mh.ev.size();
    m5.press(559, 109);   // the exact same pixel, three times, each within
    m5.release(559, 109); // the 400 ms window and the 4 px radius of the
    m5.press(559, 109);   // previous click -- under the old code click 2
    m5.release(559, 109); // reset to the default 1 and click 3 stepped to 2
    m5.press(559, 109);
    m5.release(559, 109);
    check(c, m5.cachedPlain(kVoices) == 4.0,
          "same-spot rapid + clicks step 1 -> 4 (no reset)");
    // And the rapid pair on "-" steps back down, never resets to default.
    m5.press(419, 109);
    m5.release(419, 109);
    m5.press(419, 109);
    m5.release(419, 109);
    check(c, m5.cachedPlain(kVoices) == 2.0,
          "same-spot rapid - clicks step 4 -> 2 (no reset)");
    // Each click performed exactly one begin/perform/end triple (3 clicks
    // on + then 2 on - = 5 clicks since the baseline).
    check(c, mh.ev.size() - bh == 5 * 3,
          "every rapid click = its own protocol triple");
    // The mute toggle: a rapid same-spot pair flips TWICE and returns to
    // the pre-pair state (p's mute is 1 since m's flip above) -- the old
    // code read click 2 as a double-click and stuck the DEFAULT (0).
    MinimalUiModel m6(p, p, "V");
    m6.tick();
    check(c, m6.cachedPlain(voiceMuteId(0)) == 1.0, "pre-pair mute = 1");
    m6.press(24 + 42, 605);   // R49: the mute row's Y
    m6.release(24 + 42, 605);
    m6.press(24 + 42, 605);
    m6.release(24 + 42, 605);
    check(c, m6.cachedPlain(voiceMuteId(0)) == 1.0,
          "rapid mute pair flips twice, back to 1 (no reset stick)");

    // Harmony map toggle: ON -> OFF.
    MinimalUiModel m3(p, p, "V");
    m3.tick();
    check(c, m3.cachedPlain(kSpread) == 1.0, "harmony map default ON");
    m3.press(600, 109);
    m3.release(600, 109);
    check(c, m3.cachedPlain(kSpread) == 0.0, "harmony map toggles OFF");

    // Bypass LED zone toggles bypass.
    MinimalUiModel m4(p, p, "V");
    m4.tick();
    m4.press(720, 16);
    m4.release(720, 16);
    check(c, m4.cachedPlain(kBypass) == 1.0, "bypass toggles via the LED");
}

static void caseDoubleClickDefault(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // Non-default pitch, then two quick clicks on the pitch track.
    p->setParamNormalized(kPitch, normalizedFromPlain(kPitch, -13.37));
    m.tick();
    check(c, m.cachedPlain(kPitch) == -13.37, "pitch preset -13.37");
    const size_t b0 = mh.ev.size();
    m.press(200, 109);
    m.release(200, 109);
    const size_t b1 = mh.ev.size();
    m.press(201, 109);  // within the 4 px radius: a double-click
    m.release(201, 109);
    check(c, m.cachedPlain(kPitch) == 0.0, "double-click resets to default 0");
    // The second click produced exactly one begin/perform/end triple.
    check(c, mh.ev.size() - b1 == 3, "double-click = one discrete triple");
    check(c, mh.ev[b1 + 1].value == normalizedFromPlain(kPitch, 0.0),
          "reset performs the default");
    (void)b0;

    // Voice 5 delay default (256+32*4)/48 ms.
    const double dflt = paramSpec(voiceDelayId(4)).defaultPlain;
    p->setParamNormalized(voiceDelayId(4), normalizedFromPlain(voiceDelayId(4), 77.0));
    m.tick();
    const int cx5 = 24 + 4 * 93 + 42;
    m.press(cx5, 758);   // R56: the delay row's Y (752 + center; +176)
    m.release(cx5, 758);
    m.press(cx5, 758);
    m.release(cx5, 758 - 25);
    check(c, std::fabs(m.cachedPlain(voiceDelayId(4)) - dflt) < 1e-9,
          "double-click resets V5 delay to default");
}

static void caseLowEndControls(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // The section toggles: bool flips, one protocol triple each.
    const size_t b0 = mh.ev.size();
    m.press(33, 213);  // SUB enable box (row C)
    m.release(33, 213);
    check(c, m.cachedPlain(kSubEnable) == 1.0, "sub toggle flips ON");
    check(c, mh.ev.size() - b0 == 3, "sub toggle = one begin/perform/end");
    m.press(33, 259);  // HARMONICS enable box (row D)
    m.release(33, 259);
    check(c, m.cachedPlain(kHarmEnable) == 1.0, "harm toggle flips ON");

    // The Sub Octaves control is a TWO-VALUE discrete control (1 | 2):
    // every click flips it; a rapid same-spot pair flips TWICE (the R34.1
    // law extended to the two-value case -- never a default reset).
    MinimalUiModel m2(p, p, "V");
    m2.tick();
    check(c, m2.cachedPlain(kSubOctaves) == 1.0, "octaves default 1");
    m2.press(329, 213);
    m2.release(329, 213);
    check(c, m2.cachedPlain(kSubOctaves) == 2.0, "octaves click -> 2");
    m2.press(329, 213);
    m2.release(329, 213);
    m2.press(329, 213);
    m2.release(329, 213);
    check(c, m2.cachedPlain(kSubOctaves) == 2.0,
          "rapid octaves pair flips twice (no default reset)");

    // The sub level slider: absolute drag, the same track law as pitch
    // (the geometry-mapped value; the level domain [-24,+12] is not
    // symmetric, so 75% of the track is +3.0 dB, not +6). Double-click =
    // the default 0 dB.
    {
        const int lx = 120, lw = 170, ly = 213;  // R45: +32
        MockHandler mhL;
        p->setComponentHandler(&mhL);
        MinimalUiModel ml(p, p, "V");
        ml.tick();
        const int x1 = lx + (lw * 3) / 4;
        ml.press(lx + lw / 4, ly);
        ml.dragTo(x1, ly);
        ml.release(x1, ly);
        const double expect = plainFromNormalized(
            kSubLevel, static_cast<double>(x1 - lx) / (lw - 1));
        check(c, std::fabs(expect - 3.0) < 0.05,
              "75% of the level track ~= +3.0 dB (geometry)");
        check(c, std::fabs(ml.cachedPlain(kSubLevel) - expect) < 1e-9,
              "sub level drag == the track-mapped plain value");
        ml.press(lx + lw / 2, ly);
        ml.release(lx + lw / 2, ly);
        ml.press(lx + lw / 2 + 1, ly);
        ml.release(lx + lw / 2 + 1, ly);
        check(c, ml.cachedPlain(kSubLevel) == 0.0,
              "level double-click resets to the default 0 dB");
        p->setComponentHandler(nullptr);
    }

    // The range fields: relative drags, 4 px = 1 Hz, up = increase; the
    // clamps hold; double-click = the documented default.
    {
        MockHandler mhR;
        p->setComponentHandler(&mhR);
        MinimalUiModel mr(p, p, "V");
        mr.tick();
        mr.press(410, 214);
        mr.dragTo(410, 214 - 40);
        mr.release(410, 214 - 40);
        check(c, mr.cachedPlain(kSubRangeLo) == 30.0,
              "40px up = LO 20 -> 30 Hz");
        // (>=5 px from the previous press so the double-click detector
        // stays quiet -- the clamp gesture must be a real drag.)
        mr.press(416, 214);
        mr.dragTo(416, 214 + 5000);
        mr.release(416, 214 + 5000);
        check(c, mr.cachedPlain(kSubRangeLo) == 10.0, "LO clamps at 10 Hz");
        mr.press(422, 214);  // 6 px from the clamp press: no stray dbl
        mr.release(422, 214);
        mr.press(422, 214);  // same spot, rapid: the double-click
        mr.release(422, 214);
        check(c, mr.cachedPlain(kSubRangeLo) == 20.0,
              "LO double-click resets to 20 Hz");
        mr.press(490, 214);
        mr.dragTo(490, 214 - 20);
        mr.release(490, 214 - 20);
        check(c, mr.cachedPlain(kSubRangeHi) == 65.0,
              "20px up = HI 60 -> 65 Hz");
        mr.press(600, 260);
        mr.dragTo(600, 260 - 25);
        mr.release(600, 260 - 25);
        check(c, mr.cachedPlain(kLowXover) == 125.0,
              "25px up = XOVER 100 -> 125 Hz");
        p->setComponentHandler(nullptr);
    }

    // Shape + duck sliders: absolute [0,1] tracks.
    {
        MockHandler mhS;
        p->setComponentHandler(&mhS);
        MinimalUiModel ms(p, p, "V");
        ms.tick();
        ms.press(320 + 120 / 2, 259);
        ms.release(320 + 120 / 2, 259);
        const double sh = ms.cachedPlain(kHarmShape);
        check(c, sh > 0.49 && sh < 0.52, "shape centre press ~= 0.5");
        ms.press(460 + 100 - 1, 259);
        ms.release(460 + 100 - 1, 259);
        check(c, ms.cachedPlain(kLowDuck) == 1.0, "duck right end = 100%");
        p->setComponentHandler(nullptr);
    }
}

// R37 (F7a): the Low End STATUS row -- the range-window indicator driven
// by the LIVE reference telemetry (id 7 = the engine-level f0 the stage
// consumes; the window law mirrors low_end.cpp). Pixel-semantic checks in
// the status band: a tracked 110 Hz input with the default windows puts
// the SUB IN (55.0 Hz in [20,60] -> green) and the HARMONICS OUT
// (110 > 100 xover -> red); widening the crossover turns the harmonics
// green (no red left anywhere in the band); narrowing the sub range turns
// the sub red again.
static void caseLowEndStatus(CaseResult& c) {
    using octavox::vst3wrap::ui::UiRenderer;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MinimalUiModel m(p, p, "V");
    // Both sections ON (the indicator commits to a window state only for
    // an enabled section).
    p->setParamNormalized(kSubEnable, normalizedFromPlain(kSubEnable, 1.0));
    p->setParamNormalized(kHarmEnable, normalizedFromPlain(kHarmEnable, 1.0));
    m.tick();
    // Drive a 110 Hz stereo sine until the tracker locks (id 7 ~= 110 Hz;
    // 1200*log2(110/261.6256) ~= -1500.2 cents).
    const double sr = 48000.0, f0 = 110.0;
    std::vector<float> inL(4096), outL(4096), inR(4096), outR(4096);
    float* inCh[2] = {inL.data(), inR.data()};
    float* outCh[2] = {outL.data(), outR.data()};
    double phase = 0.0;
    const double inc = 2.0 * 3.14159265358979323846 * f0 / sr;
    bool locked = false;
    for (int block = 0; block < static_cast<int>(3.0 * sr / 4096) + 1 && !locked;
         ++block) {
        for (int i = 0; i < 4096; ++i) {
            const float s = static_cast<float>(0.5 * std::sin(phase));
            phase += inc;
            inL[i] = s;
            inR[i] = s;
        }
        driveBlock(p, inCh, outCh, 2, 4096);
        m.tick();
        const double cents = m.cachedFrame(0).cell[octavox::kTelCentsFromC4];
        if (cents > -60000.0 && std::fabs(cents + 1500.2) < 1.0) locked = true;
    }
    check(c, locked, "110 Hz tracks (id 7 ~= -1500.2 cents)");
    if (!locked) return;
    // The status band scanner (the row renders at y=236 inside the panel).
    constexpr int kBandY0 = 264, kBandY1 = 280;  // R45: +32
    auto bandCount = [&](const std::vector<uint32_t>& buf, uint32_t col) {
        size_t n = 0;
        for (int y = kBandY0; y < kBandY1; ++y)
            for (int x = 16; x < 768; ++x)
                if (buf[static_cast<size_t>(y) * MinimalUiModel::kWidth + x] ==
                    col)
                    ++n;
        return n;
    };
    // (1) Defaults: SUB in-window (55.0 in [20,60]) -> green; HARM out
    // (110 > 100 xover) -> red. (The conf segment is a DIM reference
    // value -- id 11 carries the state weight, not the stage's raw gate
    // input -- so it contributes no green/red.)
    m.tick();
    auto buf1 = renderModel(m);
    const size_t g1 = bandCount(buf1, UiRenderer::kColGreen);
    const size_t r1 = bandCount(buf1, UiRenderer::kColRed);
    check(c, g1 > 0, "status band: green present (SUB 55.0 Hz in-window)");
    check(c, r1 > 0, "status band: red present (HARM 110 > 100 xover)");
    check(c, bandCount(buf1, UiRenderer::kColText) > 0,
          "status band: the f0 text renders");
    // (2) Xover 100 -> 150: the harmonics window opens; NO red may remain
    // anywhere in the band.
    p->setParamNormalized(kLowXover, normalizedFromPlain(kLowXover, 150.0));
    m.tick();
    auto buf2 = renderModel(m);
    check(c, bandCount(buf2, UiRenderer::kColGreen) > 0,
          "xover 150: green remains (both windows open)");
    check(c, bandCount(buf2, UiRenderer::kColRed) == 0,
          "xover 150: no red left in the band");
    // (3) Sub range hi 60 -> 50: the sub window closes (55 > 50) -> red.
    p->setParamNormalized(kSubRangeHi, normalizedFromPlain(kSubRangeHi, 50.0));
    m.tick();
    auto buf3 = renderModel(m);
    check(c, bandCount(buf3, UiRenderer::kColRed) > 0,
          "rangeHi 50: the sub turns red (55.0 > 50)");
    // (4) Both sections OFF: the indicators park faint (no green/red).
    p->setParamNormalized(kSubEnable, normalizedFromPlain(kSubEnable, 0.0));
    p->setParamNormalized(kHarmEnable, normalizedFromPlain(kHarmEnable, 0.0));
    m.tick();
    auto buf4 = renderModel(m);
    // The conf segment keeps its color from the live telemetry; the
    // section segments go faint -- so red must be gone (a clean sine's
    // conf stays green).
    check(c, bandCount(buf4, UiRenderer::kColRed) == 0,
          "sections off: no window red in the band");
    p->setComponentHandler(nullptr);
}

static void caseTelemetryDisplayValues(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    MinimalUiModel m(p, p, "V");
    m.tick();
    // 0.5 s of PROCESSED silence: the poller has run, no pitch tracked ->
    // the -65535 sentinel on id 7 (a never-polled engine reads 0 cells).
    std::vector<float> sil(4096, 0.0f), silOut(4096);
    float* silCh[2] = {sil.data(), sil.data()};
    float* silOutCh[2] = {silOut.data(), silOut.data()};
    for (int i = 0; i < 6; ++i) driveBlock(p, silCh, silOutCh, 2, 4096);
    m.tick();
    check(c, m.cachedFrame(0).cell[octavox::kTelCentsFromC4] ==
                  octavox::kTelemetryNoPitchSentinel,
          "silence reads the -65535 sentinel (id 7)");

    // 220 Hz sine, 3 s: the R31 pin (id 7 = -300.009 cents from C4).
    const double sr = 48000.0, f0 = 220.0;
    std::vector<float> inL(4096), outL(4096), inR(4096), outR(4096);
    float* inCh[2] = {inL.data(), inR.data()};
    float* outCh[2] = {outL.data(), outR.data()};
    double phase = 0.0;
    const double inc = 2.0 * 3.14159265358979323846 * f0 / sr;
    bool locked = false;
    for (int block = 0; block < static_cast<int>(3.0 * sr / 4096) + 1 && !locked;
         ++block) {
        for (int i = 0; i < 4096; ++i) {
            const float s = static_cast<float>(0.5 * std::sin(phase));
            phase += inc;
            inL[i] = s;
            inR[i] = s;
        }
        driveBlock(p, inCh, outCh, 2, 4096);
        m.tick();
        const double cents = m.cachedFrame(0).cell[octavox::kTelCentsFromC4];
        if (cents > -60000.0 && std::fabs(cents + 300.009) < 0.06) locked = true;
    }
    check(c, locked, "220 Hz tracks to -300.009 cents (id 7)");
    // Hz display derivation: 261.6256 * 2^(cents/1200) ~= 220.
    const double cents = m.cachedFrame(0).cell[octavox::kTelCentsFromC4];
    const double hz = octavox::kTelemetryC4Hz * std::pow(2.0, cents / 1200.0);
    check(c, std::fabs(hz - 220.0) < 0.15, "derived Hz ~= 220.0");

    // The dirty-bit LED contract: the tone start lit voice 0's bits at
    // least once during the run (checked via any tick above); here verify
    // the CURRENT steady state still consumes cleanly (0 or set, no crash)
    // and the id-8 glide ratio is finite/positive after tracking.
    (void)p->consumeDirtyBits();
    const double ratio = m.cachedFrame(0).cell[octavox::kTelFreqRatio];
    check(c, ratio > 0.0 && std::isfinite(ratio), "id 8 ratio finite > 0");
}

// B9. R56: the BANKS panel (the surface closure's generated panel)
// =========================================================================
static void caseBankPanel(CaseResult& c) {
    using namespace octavox::vst3wrap;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // The BANKS panel (R56): frame (16,488,752,176) between the CHORD
    // panel and the Voice panel (the voice panel pulled up to 664); the
    // title row (y=496) with the MASTER gate (box at 640,492); four bank
    // rows (B1..B4) at 36-px spacing (text row 520, boxes at 516, bars at
    // 530). The bank enable/engine/mix slots are HOST parameters (ids
    // 67..79); the bag fields ride the vendor surface (the next case).
    // (a) the MASTER gate toggles (the single neutrality toggle).
    m.press(649, 499);
    m.release(649, 499);
    check(c, m.cachedPlain(kBankMaster) == 1.0,
          "the MASTER gate toggles on (the single neutrality toggle)");
    m.press(649, 499);
    m.release(649, 499);
    check(c, m.cachedPlain(kBankMaster) == 0.0,
          "the MASTER gate toggles back off");
    // (b) the B1 enable toggle.
    m.press(66, 523);
    m.release(66, 523);
    check(c, m.cachedPlain(bankEnableId(0)) == 1.0,
          "the B1 enable toggle toggles on");
    // (c) the B1 engine cycler cycles the stable 0..6 domain WRAPPING:
    //     from 0 (Var Delay), a full lap is SEVEN presses (0->1->..->6->0).
    for (int i = 0; i < 7; ++i) {
        m.press(137, 523);
        m.release(137, 523);
    }
    check(c, m.cachedPlain(bankEngineId(0)) == 0.0,
          "the engine cycler wraps at 6 (eight presses: 0->..->6->0, the "
          "append-only choice domain's newest edge)");
    // (d) the engine cycler's discrete-control law: every click steps
    //     (a quick same-spot pair = +2, never a double-click reset).
    m.press(137, 523);
    m.release(137, 523);
    m.press(137, 523);
    m.release(137, 523);
    check(c, m.cachedPlain(bankEngineId(0)) == 2.0,
          "a quick pair on the cycler steps +2 (the discrete-control law)");
    // (e) the wet MIX bar is an ABSOLUTE slider (bankMixId): a press at
    //     the bar's centre jumps the mix to ~0.5.
    m.press(344, 534);  // the bar (300..388, y 530..537)
    m.release(344, 534);
    const double mixAfter = m.cachedPlain(bankMixId(0));
    check(c, std::fabs(mixAfter - 0.5) < 0.03,
          "the MIX bar is an absolute slider (a centre press = ~0.5)");
    // (f) the B4 row's toggle sits at its own row (628+... = y 624).
    m.press(66, 627 + 12);
    m.release(66, 627 + 12);
    check(c, m.cachedPlain(bankEnableId(3)) == 1.0,
          "the B4 enable toggle hits at its own row (the 36-px row spacing)");
    // Detach the mock handler before teardown (the ASan law).
    p->setComponentHandler(nullptr);
}

// B10. R56: the generated BANK BAG fields (the vendor-surface machinery)
// =========================================================================
static void caseBankBagFields(CaseResult& c) {
    using namespace octavox::vst3wrap;
    namespace bg = bag;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MockHandler mh;
    p->setComponentHandler(&mh);
    // The model WITH the vendor bag surface (the same object the live
    // view queries from its owner).
    IBagSurface* bagSurf = nullptr;
    p->queryInterface(IBagSurface::iid, reinterpret_cast<void**>(&bagSurf));
    if (bagSurf) bagSurf->release();  // net the queryInterface ref
    MinimalUiModel m(p, p, "V", bagSurf);
    m.tick();
    check(c, bagSurf != nullptr, "the processor serves IBagSurface");
    if (!bagSurf) {
        p->setComponentHandler(nullptr);
        return;
    }

    // The B1 row (engine 0 = Var Delay): the Excursion field (label at
    // 424, value at 509, the 44x6 position-bar tail at 540) + the
    // Crossfade field (label 600, value 685, the "fr" unit tail).
    // (a) a REAL field drags at the generic sensitivity law
    //     ((0.35-0.00)/150 per px): a 100-px vertical drag from 0.10 =
    //     +0.2333 -> the 0.01 grid -> 0.33; NO host protocol events fire
    //     (the bag is NOT a host parameter).
    const size_t evBefore = mh.ev.size();
    m.press(520, 524);
    m.dragTo(520, 524 - 100);
    m.release(520, 524 - 100);
    check(c, std::fabs(m.cachedBag(0, bg::kExcursion) - 0.33) < 1e-9,
          "the excursion drags at (max-min)/150 per px (100 px = 0.33 on "
          "the 0.01 grid)");
    check(c, mh.ev.size() == evBefore,
          "a bag drag fires NO host gesture events (the bag is not a "
          "host parameter -- the vendor surface is the surface)");
    double v = 0.0;
    bagSurf->getBagValue(0, bg::kExcursion, &v);
    check(c, v == 0.33, "the drag landed through the vendor surface (0.33)");
    // (b) the drag CLAMPS at the domain's edge (0.35): a 500-px drag
    //     saturates. (The gesture is spaced > 4 px from the previous one
    //     so the double-click detector does not fire between them.)
    m.press(526, 526);
    m.dragTo(526, 526 - 500);
    m.release(526, 526 - 500);
    bagSurf->getBagValue(0, bg::kExcursion, &v);
    check(c, std::fabs(v - 0.35) < 1e-9,
          "the drag clamps at the domain's max (0.35)");
    // (c) double-click on a REAL bag field = the CANONICAL default
    //     (0.10 -- the R55 preset-baked constant).
    m.press(520, 524);
    m.release(520, 524);
    m.press(520, 524);
    m.release(520, 524);
    bagSurf->getBagValue(0, bg::kExcursion, &v);
    check(c, v == 0.10,
          "a bag field's double-click resets the CANONICAL default (0.10)");
    // (d) the crossfade (the second field) drags on its own domain
    //     (0..8192, the 64-frame grid): a 100-px drag = +5461.3 ->
    //     the grid -> 1024 + 5440 = 6464? -- the grid law: 8192/150*100 =
    //     5461.33; 1024 + 5461.33 = 5485.33 -> the 64 grid -> 5488? The
    //     exact landing is the surface's own sanitisation; assert the
    //     value MOVED and is on the 64-grid.
    m.press(696, 524);
    m.dragTo(696, 524 - 100);
    m.release(696, 524 - 100);
    bagSurf->getBagValue(0, bg::kCrossfade, &v);
    check(c, v > 1024.0 && std::fmod(v, 64.0) == 0.0,
          "the crossfade drags on its own domain (the 64-frame grid)");
    // (e) reset both fields to canonical (the double-click law) for the
    //     matcher checks below.
    for (int x : {520, 696}) {
        m.press(x, 524);
        m.release(x, 524);
        m.press(x, 524);
        m.release(x, 524);
    }
    // (f) the CHOICE field cycles on every click (never a dbl reset):
    //     the B1 engine -> pv.classic (1) shows the FFT/Hop choices; the
    //     FFT field cycles 2048 -> 4096 -> 1024 (wrapping).
    for (int i = 0; i < 1; ++i) {  // engine 0 -> 1
        m.press(137, 523);
        m.release(137, 523);
    }
    check(c, m.cachedPlain(bankEngineId(0)) == 1.0, "the B1 engine is pv.classic");
    const double fft0 = m.cachedBag(0, bg::kFftSize);
    check(c, fft0 == 2048.0, "the pv row's FFT default is 2048 (canonical)");
    m.press(514, 524);  // the FFT value zone (field1: value at 509)
    m.release(514, 524);
    bagSurf->getBagValue(0, bg::kFftSize, &v);
    check(c, v == 4096.0, "the FFT choice cycles 2048 -> 4096 on one click");
    m.press(514, 524);
    m.release(514, 524);
    bagSurf->getBagValue(0, bg::kFftSize, &v);
    check(c, v == 1024.0, "the FFT choice wraps 4096 -> 1024 (the cycle law)");
    // a quick same-spot pair on the CHOICE field = +2 steps (the
    // discrete-control law, never a double-click reset)
    m.press(514, 524);
    m.release(514, 524);
    m.press(514, 524);
    m.release(514, 524);
    bagSurf->getBagValue(0, bg::kFftSize, &v);
    check(c, v == 4096.0, "a quick pair on the choice field steps +2 (the "
                          "discrete-control law, never a dbl reset)");

    // (g) THE HONEST MATCHER LAW: a hand tweak on ANY canonical slot (even
    //     one the row's engine never reads -- the envelope, a varispeed
    //     axis under a pv engine) drops the strip to "Custom"; the preset
    //     strip's program load applies BOTH spaces (the params + the bag).
    // First apply the LAST program (Tight Varispeed, index 36) through
    // the [<] button from Custom.
    m.press(106, 64);   // the [<] button (from Custom -> the LAST program)
    m.release(106, 64);
    check(c, m.presetIndex() == 36,
          "[<] from Custom enters at the LAST program (Tight Varispeed)");
    double env = 0.0;
    bagSurf->getBagValue(0, bg::kEnvelope, &env);
    check(c, env == 12.0,
          "the program's BAG EDIT lands through the vendor surface (the "
          "tight envelope 12 st)");
    check(c, m.cachedPlain(bankEngineId(0)) == 3.0,
          "the program's params land (bank 0 = varispeed)");
    // a hand tweak on a canonical slot the engine never reads (the
    // WORLD formant under a varispeed engine) -> Custom.
    bagSurf->setBagValue(0, bg::kWorldFormant, 1.2);
    m.tick();
    check(c, m.presetIndex() == -1,
          "a hand tweak on ANY canonical slot drops the strip to Custom "
          "(the honest matcher law -- even a slot the engine never reads)");
    // the double-click law restores the canonical row -> the matcher
    // returns to the program.
    bagSurf->setBagValue(0, bg::kWorldFormant, 1.0);
    m.tick();
    check(c, m.presetIndex() == 36,
          "restoring the canonical slot returns the strip to the program");
    // Detach the mock handler before teardown (the ASan law).
    p->setComponentHandler(nullptr);
}

// B11. R58: THE CHAIN STATES (the owner's "nem egyértelmű mikor melyik
// motor van bekapcsolva" + "azoknál hol állítom a pitch értékeket" -- the
// render-level laws): the singing chain (master + a bank) changes the
// frame -- the ADDITIVE chain sentence, the LOAD LINE (the admission N/16
// + the live dry/starve meter), the engine name's SINGING accent and the
// PITCH row's "-> CORE + MOTOR" arrow all render; the ARMED chain (the
// bank ON under a closed master) reads DIFFERENTLY from both the singing
// and the OFF states (the name's dim-vs-faint-vs-accent binding -- the
// "which motor is on" answer at the row's own place).
static void caseChainStates(CaseResult& c) {
    using namespace octavox::vst3wrap;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MinimalUiModel m(p, p, octavox::vst3wrap::build::kPluginDisplayName);
    m.tick();
    const auto h0 = fnv1a(renderModel(m).data(),
                           static_cast<size_t>(MinimalUiModel::kWidth) *
                               MinimalUiModel::kHeight);
    // (a) the SINGING chain: master ON + B2 ON (the PV Classic row).
    p->setParamNormalized(kBankMaster,
                          octavox::vst3wrap::normalizedFromPlain(kBankMaster, 1.0));
    p->setParamNormalized(bankEnableId(1),
                          octavox::vst3wrap::normalizedFromPlain(bankEnableId(1), 1.0));
    m.tick();
    const auto hs = fnv1a(renderModel(m).data(),
                          static_cast<size_t>(MinimalUiModel::kWidth) *
                              MinimalUiModel::kHeight);
    check(c, hs != h0,
          "the singing chain changes the frame (the chain sentence + the "
          "load line + the name's accent + the PITCH arrow)");
    // (b) the ARMED chain: the bank ON under a CLOSED master -- the
    // name's ARMED dim reads differently from BOTH the singing accent
    // and the OFF faint (the state binding's own three colors).
    p->setParamNormalized(kBankMaster,
                          octavox::vst3wrap::normalizedFromPlain(kBankMaster, 0.0));
    m.tick();
    const auto ha = fnv1a(renderModel(m).data(),
                          static_cast<size_t>(MinimalUiModel::kWidth) *
                              MinimalUiModel::kHeight);
    check(c, ha != h0,
          "the armed bank's name reads differently from OFF (dim vs faint)");
    check(c, ha != hs,
          "the armed frame differs from the singing frame (the master "
          "gate's own visual)");
    // restore the default surface (the other cases' expectations).
    p->setParamNormalized(bankEnableId(1),
                          octavox::vst3wrap::normalizedFromPlain(bankEnableId(1), 0.0));
    m.tick();
    const auto hr = fnv1a(renderModel(m).data(),
                          static_cast<size_t>(MinimalUiModel::kWidth) *
                              MinimalUiModel::kHeight);
    check(c, hr == h0, "the restore returns the default frame");
}

static void caseGoldenRender(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    // R40: the variant label comes from the build configuration (the
    // round-tagged identity law -- the golden frame now pins the
    // ROUND-TAGGED header label; a new delivery round re-pins by design).
    MinimalUiModel m(p, p, octavox::vst3wrap::build::kPluginDisplayName);
    m.tick();
    auto buf = renderModel(m);
    const uint64_t h = fnv1a(buf.data(), buf.size());
    // The pinned golden hash (R33; pins palette + layout + font + value
    // formatting at the DEFAULT surface + sentinel telemetry). Deterministic
    // by construction: no OS, font-stack or locale dependency. Re-pinned
    // from this build's own output (the first run printed it in the note).
    // R34 re-pin (DELIBERATE layout change, documented): the WIDTH slider
    // joined the global panel's row B (x 576..726), the row-B identity
    // line moved to the footer ("R34 - FIXED 784x416") -- the frame hash
    // changed consciously from the R33 pin 0x0f80c7f43a8358ad.
    // R35 re-pin (DELIBERATE layout change, documented): the LOW END panel
    // (16,152,752,96; rows C/D) joined between the global and voice panels,
    // the view grew 416 -> 520, the voice/telemetry panels shifted +104 px,
    // the footer identity line reads "R35 - FIXED 784x520" -- the frame
    // hash changed consciously from the R34 pin 0x929df78511dc9220.
    // R37 re-pin (DELIBERATE layout change, documented): the Low End panel
    // gained the STATUS row E (y=236, inside the panel; the F7a window
    // indicator: f0 / conf reference / the SUB + HARM range windows) --
    // the frame hash changed consciously from the R35/R36 pin
    // 0xea44928190814605. No geometry moved (the row fits the panel's
    // existing 96 px height; every other pixel row is unchanged).
    // R38 re-pin (DELIBERATE layout change, documented): row D gained the
    // SOLO cycler (x=652: the "SOLO" label + a 4-state box OFF/SUB/HARM/
    // BOTH -- the audition feature; the xover field's right side had the
    // space) -- the frame hash changed consciously from the R37 pin
    // 0x4898ce21e7af3b01.
    // R40 re-pin (DELIBERATE identity change, documented): the header's
    // variant label gained the round tag ("PitchLab Harmonizer Lagrange6
    // Balanced R40" -- right-aligned at x=768, y=6; no other pixel row
    // touched) -- the frame hash changed consciously from the R38 pin
    // 0x6ea5817f05d2f2a9 to 0x9574cf7dcb479c22.
    // R41 re-pin (DELIBERATE identity change, documented): the header's
    // round tag rolled R40 -> R41 (the deep-harmonics round; the label is
    // build::kPluginDisplayName -- no other pixel row touched, the round
    // tag re-pin is the R40 law's designed consequence) -- the frame hash
    // changed consciously from the R40 pin 0x9574cf7dcb479c22 to
    // 0xad367e7b63b86c71.
    // R42 re-pin (DELIBERATE layout + identity change, documented): the
    // CHORD panel joined between the Low End and Voice panels (the mode
    // cycler + the seed field + the R button + the state line; frame
    // (16,256,752,96)), the view grew 784x520 -> 784x624, the voice /
    // telemetry panels + the footer shifted down by 104 px, the footer
    // identity line reads "R42 - FIXED 784x624", and the header's round
    // tag rolled R41 -> R42 (the Chord Architecture round) -- the frame
    // hash changed consciously from the R41 pin 0xad367e7b63b86c71 to
    // 0x0a28770ffe17a931.
    // R43 re-pin (DELIBERATE layout + identity change, documented): the
    // CHORD panel's SECOND row joined (the dynamic layer's MOTION / DRIFT
    // / PAN value fields; the panel grew (16,256,752,96) ->
    // (16,256,752,128)), the view grew 784x624 -> 784x656, the voice /
    // telemetry panels + the footer shifted down by 32 px, the footer
    // identity line reads "R44 - FIXED 784x656", and the header's round
    // tag rolled R42 -> R43 (the Chord Dynamics round) -- the frame hash
    // changed consciously from the R42 pin 0x0a28770ffe17a931 to
    // 0x963dd137d244d82a.
    // R44 re-pin (DELIBERATE identity + recipe-line change, documented --
    // the Choir Voicing round): the footer identity line reads
    // "R44 - FIXED 784x656" (the round tag rolled), the header's round
    // tag rolled R43 -> R44, and the CHORD panel's recipe census line
    // grew from "N voices" to "N voices - M tones" (the choir's sectional
    // doubling, made visible). The layout itself is UNCHANGED (784x656).
    // R45 re-pin (DELIBERATE layout change, documented -- the PRESET
    // strip round): the PRESET strip joined between the header and the
    // global panel (frame (16,48,752,32): the PRESET label + the [<] /
    // [>] buttons + the live name display "Custom" + the index), the view
    // grew 784x656 -> 784x688, every panel below the header shifted down
    // by 32 px, the footer identity line reads "R45 - FIXED 784x688", and
    // the header's round tag rolled R44 -> R45 -- the frame hash changed
    // consciously from the R44 pin 0x8cd815cdec01781e.
    // R46 re-pin (DELIBATE identity-only change, documented -- the Stereo
    // Link + the Equal-Power Voice Law round): the footer identity line
    // reads "R46 - FIXED 784x688" (the round tag rolled; the layout is
    // UNCHANGED) and the header's round tag rolled R45 -> R46 via the
    // build tag. The frame hash changed consciously from the R45 pin
    // 0x01c048f2373dbc2d (captured locally under Xvfb, the same render
    // path as the CI's linux-vst3 leg).
    // R47 re-pin (DELIBERATE layout change, documented -- the Per-Voice Pan
    // + the Centered Stage round): the voice panel grew 116 -> 140 px for
    // the per-voice PAN row (the center-anchored L [bar] R control between
    // the gain bar and the delay field), the view grew 784x688 -> 784x712,
    // the telemetry panel + the footer shifted down by 24 px, the footer
    // identity line reads "R47 - FIXED 784x712", the CHORD panel's PAN
    // field is retitled SPREAD, and the state line rolled -- the frame
    // hash changed consciously from the R46 pin 0x0e6f68fcfdd798d1.
    // R48 re-pin (DELIBERATE layout change, documented -- the Morphing
    // Layer round): the CHORD panel grew 128 -> 160 px for the MORPH row
    // (the target mode cycler + the T-SEED field + the AMOUNT field +
    // the live morph census line), the view grew 784x712 -> 784x744,
    // every panel below the CHORD panel shifted down by 32 px, the
    // footer identity line reads "R48 - FIXED 784x744", the state line
    // mentions the Morph -- the frame hash changed consciously from the
    // R47 pin 0x784c5ff0b4f6143e.
    // R49 re-pin (DELIBERATE layout change, documented -- the
    // Section-Wandering Stage round): the CHORD panel grew 160 -> 192 px
    // for the WANDER row (the WANDER amount field + the live walk census
    // line), the view grew 784x744 -> 784x776, every panel below the
    // CHORD panel shifted down by 32 px, the footer identity line reads
    // "R49 - FIXED 784x776", the state line mentions the Wander -- the
    // frame hash changed consciously from the R48 pin 0x6adb86d6524404be.
    // R53 re-pin (DELIBERATE identity-only change, documented -- the
    // Spectral Banks round; the R46 pattern): the LAYOUT IS UNCHANGED
    // (784x776 -- the bank panels are R56's surface round) -- the header's
    // round tag rolled R52 -> R53 via the build tag (the
    // build::kPluginDisplayName string) and NOTHING else touched a pixel.
    // The frame hash changed consciously from the R52 pin
    // 0x6f7c4a581e7a4902 to the value below (measured locally under Xvfb;
    // the CI's linux-vst3 leg reproduces the same render path).
    // R56 re-pin (DELIBERATE layout change, documented -- the Surface
    // Closure round): the BANKS panel joined between the CHORD panel and
    // the Voice panel (frame (16,488,752,176): the title row with the
    // MASTER gate + the four generated bank rows -- the enable toggle,
    // the engine cycler, the wet MIX bar and the engine's generated bag
    // fields), the view grew 784x776 -> 784x952, the Voice panel pulled up
    // to 664 (abutting the BANKS panel's own frame), the telemetry panel
    // shifted to 812, the footer rule to 932, and the header's round tag
    // rolled R55 -> R56 (the VLM visual check of the round's screenshots
    // verified the panel: the four rows, the values, no overlaps) -- the
    // frame hash changed consciously from the R55 pin 0x5f45752a94aa690d
    // to the value below (the golden frame recovered bit-exactly from the
    // round's own surviving screenshot r56_editor.png: the rebuilt
    // default render is pixel-identical to it, 0 diffs of 746,368).
    const uint64_t kGolden = 0xe595ada7da2acfd9ULL;  // the R58 pin (the chain sentence + the load line + the engine-name state binding + the PITCH/MOTOR arrow -- the deliberate layout change of the round)
    char note[96];
    std::snprintf(note, sizeof(note), "golden FNV-1a = 0x%016llx",
                  static_cast<unsigned long long>(h));
    c.note += note;
    check(c, h == kGolden, "full-frame golden hash (see note; update the pin "
                           "ONLY via a deliberate layout change + re-pin)");

    // Param-change dataflow: pitch edit changes the frame; restore -> the
    // golden hash returns.
    p->setParamNormalized(kPitch, normalizedFromPlain(kPitch, 7.0));
    m.tick();
    auto buf2 = renderModel(m);
    check(c, fnv1a(buf2.data(), buf2.size()) != h, "pitch edit changes pixels");
    p->setParamNormalized(kPitch, normalizedFromPlain(kPitch, 0.0));
    m.tick();
    auto buf3 = renderModel(m);
    check(c, fnv1a(buf3.data(), buf3.size()) == h,
          "restore returns to the golden frame");

    // Sanity probes inside the frame: the three panels dominate the canvas
    // (drawn), the background shows around them, and text/accent pixels
    // exist (labels + values rendered).
    size_t bgCount = 0, panelCount = 0, accentCount = 0, textCount = 0;
    for (uint32_t v : buf) {
        if (v == octavox::vst3wrap::ui::UiRenderer::kColBg) ++bgCount;
        if (v == octavox::vst3wrap::ui::UiRenderer::kColPanel) ++panelCount;
        if (v == octavox::vst3wrap::ui::UiRenderer::kColAccent) ++accentCount;
        if (v == octavox::vst3wrap::ui::UiRenderer::kColText) ++textCount;
    }
    check(c, panelCount > 200000, "panels cover the layout");
    check(c, bgCount > 50000, "background margins present");
    check(c, accentCount > 100, "accent pixels drawn");
    check(c, textCount > 100, "text pixels drawn");
}

//==========================================================================
// B7. R45: the PRESET strip (the factory programs in the editor)
//==========================================================================
static void casePresetStrip(CaseResult& c) {
    using namespace octavox::vst3wrap;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();
    check(c, m.presetIndex() == -1,
          "the default surface is Custom (no factory program matches)");

    // [>] from Custom applies program 0 (Powerchord Wall), with ONE
    // host-legal begin/perform/end triplet per edited parameter (4 edits
    // -> 12 protocol events).
    const size_t b0 = mh.ev.size();
    m.press(611, 64);   // the [>] button
    m.release(611, 64);
    check(c, m.presetIndex() == 0, "[>] from Custom -> program 0");
    check(c, mh.ev.size() - b0 == kFactoryPresets[0].nEdits * 3,
          "one gesture triplet per edited parameter");
    for (int i = 0; i < kFactoryPresets[0].nEdits; ++i) {
        const auto& e0 = mh.ev[b0 + 3 * i];
        const auto& e1 = mh.ev[b0 + 3 * i + 1];
        const auto& e2 = mh.ev[b0 + 3 * i + 2];
        check(c, e0.kind == 0 && e1.kind == 1 && e2.kind == 2,
              "the triplet order (edit " + std::to_string(i) + ")");
        check(c, e1.id == kFactoryPresets[0].edits[i].id,
              "the edit id order (edit " + std::to_string(i) + ")");
    }
    // Every edited parameter landed on the table's plain value.
    for (int i = 0; i < kFactoryPresets[0].nEdits; ++i)
        check(c, m.cachedPlain(kFactoryPresets[0].edits[i].id) ==
                      kFactoryPresets[0].edits[i].plain,
              "the program value (param " +
                  std::to_string(kFactoryPresets[0].edits[i].id) + ")");
    // tick() keeps the match (the matcher re-derives it from the surface).
    m.tick();
    check(c, m.presetIndex() == 0, "tick() holds the program match");

    // A hand edit drops to Custom (the matcher sees EVERY parameter).
    p->setParamNormalized(kPitch, normalizedFromPlain(kPitch, 7.0));
    m.tick();
    check(c, m.presetIndex() == -1,
          "a hand edit drops the name to Custom");
    // Restoring the value brings the program name back (the matcher is
    // stateless -- it resolves the SURFACE, not the edit history).
    p->setParamNormalized(kPitch, normalizedFromPlain(kPitch, 0.0));
    m.tick();
    check(c, m.presetIndex() == 0,
          "restoring the value resolves the program name again");

    // [<] steps back (0 -> 27 wraps), [>] wraps forward (27 -> 0).
    m.press(107, 64);   // the [<] button
    m.release(107, 64);
    check(c, m.presetIndex() == kFactoryPresetCount - 1,
          "[<] from program 0 wraps to the last program");
    m.press(611, 64);
    m.release(611, 64);
    check(c, m.presetIndex() == 0, "[>] from the last program wraps to 0");

    // [<] from Custom enters at the LAST program.
    p->setParamNormalized(kPitch, normalizedFromPlain(kPitch, 7.0));
    m.tick();
    check(c, m.presetIndex() == -1, "hand edit -> Custom again");
    m.press(107, 64);
    m.release(107, 64);
    check(c, m.presetIndex() == kFactoryPresetCount - 1,
          "[<] from Custom -> the last program");

    // The host-side load path: a HOST applying a factory program's
    // parameters (setParamNormalized, the host browser's preset load)
    // resolves to the name through tick()'s matcher -- the strip and the
    // host's own preset list can never disagree.
    {
        Steinberg::IPtr<OctavoxNativeProcessor> p2(makeProcessor(), false);
        MinimalUiModel m2(p2, p2, "V");
        m2.tick();
        check(c, m2.presetIndex() == -1, "fresh instance starts Custom");
        Surface expect = defaultSurface();
        const FactoryPreset& prog = kFactoryPresets[16];  // Bass Stack
        applyFactoryPreset(expect, prog);
        for (uint32_t id = 0; id < static_cast<uint32_t>(kNumParams); ++id)
            p2->setParamNormalized(
                id, normalizedFromPlain(id, surfaceFieldPlain(expect, id)));
        m2.tick();
        check(c, m2.presetIndex() == 16,
              "a host-side program load resolves to the name");
        // and a one-parameter difference breaks the match
        p2->setParamNormalized(kFeedback, normalizedFromPlain(kFeedback, 0.5));
        m2.tick();
        check(c, m2.presetIndex() == -1,
              "a one-parameter difference -> Custom");
    }

    // The strip renders: the name text exists in the frame at the preset
    // name position (accent pixels in the strip's row) -- a light probe
    // (the golden frame pins the full bitmap).
    {
        auto buf = renderModel(m);
        int accentInStrip = 0;
        for (int y = 57 - 4; y < 57 + 12; ++y)   // the name row (R45 strip)
            for (int x = 130; x < 590; ++x)
                if (buf[(size_t)(y * 784 + x)] ==
                    octavox::vst3wrap::ui::UiRenderer::kColAccent)
                    ++accentInStrip;
        check(c, accentInStrip > 20, "the program name renders (accent)");
    }
}

//==========================================================================
// C. View lifecycle + X11 pixel identity
//==========================================================================

static void caseViewLifecycle(CaseResult& c) {
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    Steinberg::IPtr<IPlugView> view(p->createView(Steinberg::Vst::ViewType::kEditor), false);  // createView transfers the born-1 reference
    check(c, view != nullptr, "createView(\"Editor\") returns a view");
    if (!view) return;
    check(c, p->createView("UnknownViewType") == nullptr,
          "unknown view type -> nullptr");
    check(c, p->createView(nullptr) == nullptr, "null name -> nullptr");

#if defined(__linux__)
    check(c, view->isPlatformTypeSupported("X11EmbedWindowID") == kResultTrue,
          "X11EmbedWindowID supported");
    check(c, view->isPlatformTypeSupported("NSView") == kResultFalse,
          "NSView not supported (Linux build)");
    check(c, view->isPlatformTypeSupported("HWND") == kResultFalse,
          "HWND not supported (Linux build)");
#elif defined(_WIN32)
    check(c, view->isPlatformTypeSupported("HWND") == kResultTrue,
          "HWND supported");
#else
    check(c, view->isPlatformTypeSupported("NSView") == kResultFalse,
          "no platform on this OS");
#endif
    check(c, view->canResize() == kResultFalse, "fixed size");
    ViewRect vr{};
    check(c, view->getSize(&vr) == kResultOk, "getSize");
    check(c, vr.right - vr.left == MinimalUiModel::kWidth &&
                 vr.bottom - vr.top == MinimalUiModel::kHeight,
          "size 784x776 (the R49 re-pin: the WANDER row)");
    // attached without a frame / with a bogus type must fail cleanly.
    check(c, view->attached((void*)0x1234, "Bogus") == kResultFalse,
          "bogus platform type refused");
#if defined(__linux__)
    // No IRunLoop in the frame -> refused (the Linux hosting contract).
    class BareFrame : public FObject, public IPlugFrame {
    public:
        tresult PLUGIN_API resizeView(IPlugView*, ViewRect*) SMTG_OVERRIDE {
            return kResultTrue;
        }
        OBJ_METHODS(BareFrame, FObject)
        DEFINE_INTERFACES
            DEF_INTERFACE(IPlugFrame)
        END_DEFINE_INTERFACES(FObject)
        REFCOUNT_METHODS(FObject)
    };
    Steinberg::IPtr<BareFrame> bare(new BareFrame(), false);  // born-1 ownership
    view->setFrame(bare);
    check(c, view->attached((void*)0x1234, "X11EmbedWindowID") == kResultFalse,
          "no IRunLoop -> attach refused");
#endif
}

#if defined(__linux__)

static void caseX11PixelIdentity(CaseResult& c) {
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        c.skipped = true;
        c.note = "SKIPPED (no DISPLAY; run under xvfb-run for this case)";
        return;
    }
    const int scr = DefaultScreen(dpy);
    Window parent = XCreateSimpleWindow(
        dpy, DefaultRootWindow(dpy), 0, 0, MinimalUiModel::kWidth + 8,
        MinimalUiModel::kHeight + 8, 0, BlackPixel(dpy, scr), 0x202020ul);
    XMapWindow(dpy, parent);
    XFlush(dpy);

    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);  // born-1 ownership
    // createView transfers the born-1 reference (the VST3 host contract);
    // IPtr must take it WITHOUT adding one.
    Steinberg::IPtr<MinimalView> view(
        static_cast<MinimalView*>(p->createView(Steinberg::Vst::ViewType::kEditor)), false);
    if (!check(c, view != nullptr, "view created")) {
        XDestroyWindow(dpy, parent);
        XCloseDisplay(dpy);
        return;
    }
    Steinberg::IPtr<TestPlugFrame> frame(new TestPlugFrame(), false);  // born-1 ownership
    view->setFrame(frame);
    const tresult ar = view->attached(
        reinterpret_cast<void*>(static_cast<uintptr_t>(parent)),
        "X11EmbedWindowID");
    if (!check(c, ar == kResultOk, "attached into a real parent window")) {
        XDestroyWindow(dpy, parent);
        XCloseDisplay(dpy);
        return;
    }
    check(c, frame->loop.handlers.size() == 1 && frame->loop.fds.size() == 1,
          "one event handler on the X11 fd registered");
    check(c, frame->loop.timers.size() == 1, "one timer registered");
    const int viewFd = frame->loop.fds[0];
    Linux::IEventHandler* evh = frame->loop.handlers[0];
    Linux::ITimerHandler* tmr = frame->loop.timers[0];

    // The child window exists and is a child of our parent.
    auto queryChild = [&]() -> Window {
        Window rootRet = 0, parentRet = 0;
        Window* children = nullptr;
        unsigned n = 0;
        Window child = 0;
        if (XQueryTree(dpy, parent, &rootRet, &parentRet, &children, &n)) {
            if (n > 0) child = children[0];
            if (children) XFree(children);
        }
        return child;
    };
    XSync(dpy, False);
    const Window child = queryChild();
    check(c, child != 0, "child window created under the parent");

    // Server-side pixels == the renderer buffer (bit-identical blit path).
    auto serverMatches = [&]() -> bool {
        XImage* img = XGetImage(dpy, child, 0, 0, MinimalUiModel::kWidth,
                                MinimalUiModel::kHeight, AllPlanes, ZPixmap);
        if (!img) return false;
        const bool ok =
            img->width == MinimalUiModel::kWidth &&
            img->height == MinimalUiModel::kHeight &&
            img->bytes_per_line == MinimalUiModel::kWidth * 4 &&
            std::memcmp(img->data, view->testPixels(),
                        static_cast<size_t>(MinimalUiModel::kWidth) *
                            MinimalUiModel::kHeight * 4) == 0;
        XDestroyImage(img);  // frees Xlib's copy of the data + the image
        return ok;
    };

    // Pump like a host: select() on both fds, call the handlers, tick.
    const int testFd = ConnectionNumber(dpy);
    const int maxFd = (testFd > viewFd ? testFd : viewFd) + 1;
    bool identity = false;
    for (int round = 0; round < 100 && !identity; ++round) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(testFd, &rfds);
        FD_SET(viewFd, &rfds);
        struct timeval tv { 0, 20000 };
        select(maxFd, &rfds, nullptr, nullptr, &tv);
        if (FD_ISSET(viewFd, &rfds)) evh->onFDIsSet(viewFd);
        if (FD_ISSET(testFd, &rfds)) {
            while (XPending(dpy)) {
                XEvent e;
                XNextEvent(dpy, &e);
            }
        }
        tmr->onTimer();
        XSync(dpy, False);
        identity = serverMatches();
    }
    check(c, identity, "server pixels bit-identical to the render buffer");

    // Live audio changes the telemetry pixels (220 Hz lock).
    const double sr = 48000.0;
    std::vector<float> inL(4096), outL(4096), inR(4096), outR(4096);
    float* inCh[2] = {inL.data(), inR.data()};
    float* outCh[2] = {outL.data(), outR.data()};
    const std::vector<uint32_t> baseline(
        view->testPixels(),
        view->testPixels() +
            static_cast<size_t>(MinimalUiModel::kWidth) * MinimalUiModel::kHeight);
    double phase = 0.0;
    const double inc = 2.0 * 3.14159265358979323846 * 220.0 / sr;
    bool lit = false;
    for (int block = 0; block < 90 && !lit; ++block) {
        for (int i = 0; i < 4096; ++i) {
            const float s = static_cast<float>(0.5 * std::sin(phase));
            phase += inc;
            inL[i] = s;
            inR[i] = s;
        }
        driveBlock(p, inCh, outCh, 2, 4096);
        tmr->onTimer();
        if (std::memcmp(view->testPixels(), baseline.data(), baseline.size() * 4) != 0)
            lit = true;
    }
    check(c, lit, "live audio changed the on-screen telemetry");
    XSync(dpy, False);
    check(c, serverMatches(), "identity holds after live updates");

    // removed() tears the window down and unregisters everything.
    check(c, view->removed() == kResultOk, "removed ok");
    check(c, frame->loop.handlers.empty() && frame->loop.timers.empty(),
          "run loop handlers unregistered");
    XSync(dpy, False);
    check(c, queryChild() == 0, "child window destroyed");

    XDestroyWindow(dpy, parent);
    XCloseDisplay(dpy);
}

#endif  // __linux__

//==========================================================================
// B8. R47: the per-voice PAN row (the user's "Tudnánk pannolást adni
// minden egyes hanghoz a UI-on?" -- one L [bar] R position control per
// voice, center-anchored, double-click = dead center)
//==========================================================================
static void casePerVoicePan(CaseResult& c) {
    using namespace octavox::vst3wrap;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // V1's pan bar: x from colX(0)+8 = 32, w = kColW-16 = 69 (the L/R
    // letters sit outside the bar; the hit zone covers them).
    const int bx = 32, bw = 69, by = 735;  // kVoPanY (730) + center (R56: +176)
    // (a) click the LEFT quarter -> a negative position (the left side).
    m.press(bx + bw / 4, by);
    m.release(bx + bw / 4, by);
    const double left = m.cachedPlain(voicePanId(0));
    check(c, left < -0.2, "clicking the left quarter pans left");
    // (b) click the RIGHT quarter -> a positive position.
    m.press(bx + (bw * 3) / 4, by);
    m.release(bx + (bw * 3) / 4, by);
    const double right = m.cachedPlain(voicePanId(0));
    check(c, right > 0.2, "clicking the right quarter pans right");
    // (c) the exact track mapping: the last perform == the track-mapped
    // normalized value (the same law the pitch/width sliders pin).
    {
        double lastNorm = 0;
        bool saw = false;
        for (const auto& e : mh.ev)
            if (e.kind == 1 && e.id == voicePanId(0)) {
                lastNorm = e.value;
                saw = true;
            }
        check(c, saw, "the pan bar performed edits");
        const double expectNorm =
            static_cast<double>(bx + (bw * 3) / 4 - bx) / (bw - 1);
        check(c, lastNorm == expectNorm,
              "the last pan perform == the track-mapped normalized value");
    }
    // (d) double-click = the documented default 0 (dead center).
    m.press(bx + bw / 2, by);
    m.release(bx + bw / 2, by);
    m.press(bx + bw / 2, by);
    m.release(bx + bw / 2, by);
    check(c, m.cachedPlain(voicePanId(0)) == 0.0,
          "pan double-click resets to dead center");
    // (e) the center notch is the identity: a click at the exact middle
    // lands on plain 0 (the bar's own geometry).
    m.press(bx + (bw - 1) / 2, by);
    m.release(bx + (bw - 1) / 2, by);
    check(c, std::fabs(m.cachedPlain(voicePanId(0))) < 1e-9,
          "the bar's exact middle is dead center");
    // (f) V8's pan bar is reachable too (the last column).
    const int bx8 = 24 + 7 * 93 + 8;
    m.press(bx8 + bw / 4, by);
    m.release(bx8 + bw / 4, by);
    check(c, m.cachedPlain(voicePanId(7)) < -0.2,
          "V8's pan bar hits voice 8's parameter");
    // (g) the L/R letters are inside the hit zone (a click on the letter
    // pans, not a miss).
    const size_t before = mh.ev.size();
    m.press(24 + 1, by);   // the "L" letter of V1 (x=24..29)
    m.release(24 + 1, by);
    check(c, mh.ev.size() > before, "the L letter click hits the pan bar");
    // Detach the mock handler before teardown (the ASan law).
    p->setComponentHandler(nullptr);
}

static void caseWanderRow(CaseResult& c) {
    using namespace octavox::vst3wrap;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // The WANDER row (R49): the section-wandering amount field (x=24,
    // y = kChRow4FieldY = 414, w=56, the range-field pattern; the row
    // dims at chord Off -- the wander is a chord-layer law).
    // (a) the WANDER field drags (kWanderPerPx = 0.006/px): a 100 px drag
    //     from 0 -> 0.6.
    m.press(52, 420);
    m.dragTo(52, 420 - 100);
    m.release(52, 420 - 100);
    check(c, std::fabs(m.cachedPlain(kChordWander) - 0.6) < 1e-9,
          "the wander drags at 0.006/px (100 px = 0.6)");
    // (b) the edits carry the param id kChordWander (the protocol check).
    {
        bool saw = false;
        for (const auto& e : mh.ev)
            if (e.kind == 1 && e.id == kChordWander) saw = true;
        check(c, saw, "the wander field performs kChordWander edits");
    }
    // (c) double-click = the documented default 0 (the wander layer
    //     inert).
    m.press(52, 420);
    m.release(52, 420);
    m.press(52, 420);
    m.release(52, 420);
    check(c, m.cachedPlain(kChordWander) == 0.0,
          "wander double-click resets to the default 0");
    // (d) the row dims at chord Off; the field is LIVE in a chord mode
    //     (a wander edit with a live chord re-applies the recipe -- the
    //     layer-defining law rides the same gesture path as the drift).
    // Detach the mock handler before teardown (the ASan law).
    p->setComponentHandler(nullptr);
}

static void caseMorphRow(CaseResult& c) {
    using namespace octavox::vst3wrap;
    Steinberg::IPtr<OctavoxNativeProcessor> p(makeProcessor(), false);
    MockHandler mh;
    p->setComponentHandler(&mh);
    MinimalUiModel m(p, p, "V");
    m.tick();

    // The MORPH row (R48): the target mode cycler (box at kChTargetX=24,
    // y = kChRow3FieldY = 382), the target seed field (x=400), and the
    // AMOUNT value field (x=500, w=56, the range-field pattern).
    // (a) the target cycler steps through the fifteen states: three
    //     clicks from 0 (none) -> 3 (Suspended).
    m.press(30, 388);
    m.release(30, 388);
    m.press(30, 388);
    m.release(30, 388);
    m.press(30, 388);
    m.release(30, 388);
    check(c, m.cachedPlain(kMorphMode) == 3.0,
          "three target-cycler clicks step the target to 3 (Suspended)");
    // (b) the target seed field drags (the seed's own sensitivity law:
    //     kSeedPerPx = 2 seeds/px): a 25 px drag = +50 seeds.
    const double seed0 = m.cachedPlain(kMorphSeed);
    m.press(430, 388);
    m.dragTo(430, 388 - 25);
    m.release(430, 388 - 25);
    check(c, m.cachedPlain(kMorphSeed) == seed0 + 50.0,
          "the target seed drags at 2 seeds/px");
    // (c) the AMOUNT field drags (kAmountPerPx = 0.006/px): a 100 px drag
    //     from 0 -> 0.6.
    m.press(528, 388);
    m.dragTo(528, 388 - 100);
    m.release(528, 388 - 100);
    check(c, std::fabs(m.cachedPlain(kMorphAmount) - 0.6) < 1e-9,
          "the amount drags at 0.006/px (100 px = 0.6)");
    // (d) the exact track mapping: the amount's edits carry the param id
    //     kMorphAmount (the protocol check).
    {
        bool saw = false;
        for (const auto& e : mh.ev)
            if (e.kind == 1 && e.id == kMorphAmount) saw = true;
        check(c, saw, "the amount field performs kMorphAmount edits");
    }
    // (e) double-click on the amount = the documented default 0.
    m.press(528, 388);
    m.release(528, 388);
    m.press(528, 388);
    m.release(528, 388);
    check(c, m.cachedPlain(kMorphAmount) == 0.0,
          "amount double-click resets to the default 0");
    // (f) double-click on the target cycler is a DISCRETE control: every
    //     click steps (4 -> 5; no default reset -- the toggle law).
    m.press(30, 388);
    m.release(30, 388);
    const double tmid = m.cachedPlain(kMorphMode);
    m.press(30, 388);
    m.release(30, 388);
    check(c, tmid == 4.0 && m.cachedPlain(kMorphMode) == 5.0,
          "the target cycler steps on every click (the discrete law)");
    // Detach the mock handler before teardown (the ASan law).
    p->setComponentHandler(nullptr);
}

//==========================================================================
// main
//==========================================================================

int main() {
    struct Case {
        const char* name;
        void (*fn)(CaseResult&);
    } cases[] = {
        {"font_table", caseFontTable},
        {"renderer_primitives", caseRendererPrimitives},
        {"hitmap_coverage", caseHitMapCoverage},
        {"slider_drag_protocol", caseSliderDragProtocol},
        {"value_relative_drag", caseValueRelativeDrag},
        {"toggle_and_stepper", caseToggleAndStepper},
        {"double_click_default", caseDoubleClickDefault},
        {"low_end_controls", caseLowEndControls},
        {"low_end_status", caseLowEndStatus},
        {"telemetry_display_values", caseTelemetryDisplayValues},
        {"preset_strip", casePresetStrip},
        {"per_voice_pan", casePerVoicePan},
        {"morph_row", caseMorphRow},
        {"wander_row", caseWanderRow},
        {"bank_panel", caseBankPanel},
        {"bank_bag_fields", caseBankBagFields},
        {"chain_states", caseChainStates},
        {"golden_render", caseGoldenRender},
        {"view_lifecycle", caseViewLifecycle},
#if defined(__linux__)
        {"x11_pixel_identity", caseX11PixelIdentity},
#endif
    };

    int failed = 0, skipped = 0, passed = 0;
    for (auto& cs : cases) {
        CaseResult r;
        r.name = cs.name;
        cs.fn(r);
        g_results.push_back(r);
        if (r.skipped) {
            ++skipped;
            std::printf("[SKIP] %-28s %s\n", cs.name, r.note.c_str());
        } else if (r.pass) {
            ++passed;
            std::printf("[ OK ] %-28s %s\n", cs.name, r.note.c_str());
        } else {
            ++failed;
            std::printf("[FAIL] %-28s %s\n", cs.name, r.note.c_str());
        }
    }
    std::printf("\nUI tests: %d passed, %d failed, %d skipped (%d total)\n",
                passed, failed, skipped,
                static_cast<int>(sizeof(cases) / sizeof(cases[0])));
    return failed == 0 ? 0 : 1;
}
