// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- VST3 wrapper: the minimal editor implementation (R33)
// ============================================================================
// See octavox_minimal_view.h for the architecture note (model / pixels /
// platform layers). This TU compiles per platform:
//   Linux  : the X11 layer + the IRunLoop wiring (executed + tested here)
//   Windows: the Win32 layer (cross-compiled, machine-code verified only --
//            same status class as the R32 delivery)
//   other  : isPlatformTypeSupported/attached answer kResultFalse for every
//            type (a view that can never attach; documented, e.g. macOS).
//
// ASCII-ONLY STRINGS: the embedded 5x7 font covers ASCII 32..126; every
// drawn string is plain ASCII (also keeps snprintf formatting in the C
// locale deterministic for the golden-pixel tests).
// ---------------------------------------------------------------------------
#include "octavox_minimal_view.h"

#include "octavox_build_config.h"

#include "octavox/chord.hpp"  // R42: chordModeName + the recipe (the panel's state line)
#include "octavox_presets.h"  // R45: the factory table (the PRESET strip)

#include "base/source/fobject.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

#if defined(__linux__)
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#endif

#if defined(_WIN32)
#include <windows.h>
#include <windowsx.h>
#endif

namespace octavox {
namespace vst3wrap {

using Steinberg::int32;
using Steinberg::tresult;
using Steinberg::uint32;
using Steinberg::TBool;
using namespace Steinberg::Vst;
using ui::UiRenderer;

//==========================================================================
// MinimalUiModel -- layout constants (pixels; see the header note)
//==========================================================================

namespace {

// Header: wordmark + subtitle left; variant + bypass LED right; rule at 40.
constexpr int kHdrRuleY = 40;
constexpr int kByTextRight = 768, kByTextY = 21;
constexpr int kByLedX = 718, kByLedY = 24, kByLedR = 4;
constexpr int kVarTextY = 6;
// PRESET strip (R45): frame(16,48,752,32) -- the user's "Preset kezelést
// sehol nem látom": factory preset handling VISIBLE in the editor. The
// [<] / [>] buttons step the 28-program table (octavox_presets.h -- the
// same rows the shipped .vstpreset pack carries); the name display shows
// the LIVE match ("Custom" when the surface equals no factory program).
// Every panel below the header shifted down by 32 px (the golden-frame
// re-pin of the round).
constexpr int kPstStripY = 48, kPstStripH = 32;
constexpr int kPstLabelY = 57;                    // "PRESET" label
constexpr int kPstBtnY = 53, kPstBtnW = 22, kPstBtnH = 22;
constexpr int kPstPrevX = 96, kPstNextX = 600;    // the < > buttons
constexpr int kPstNameX = 130, kPstNameY = 57;    // the live name text
constexpr int kPstIdxX = 652, kPstIdxY = 57;      // "12/28" index
// Global panel: frame(16,80,752,96); two control rows. R45: +32 px.
constexpr int kPanelAX = 16, kPanelAY = 80, kPanelAW = 752, kPanelAH = 96;
constexpr int kSliderX = 24, kSliderW = 366;        // pitch + feedback tracks
constexpr int kRowALabelY = 88, kRowATrackY = 104;   // pitch row
constexpr int kRowBLabelY = 134, kRowBTrackY = 150;  // feedback row
constexpr int kMixX = 410, kMixW = 150;             // mix track (row B)
constexpr int kWidthX = 576, kWidthW = 150;         // R34: stereo width (row B)
constexpr int kVoMinusX = 410, kVoPlusX = 550;      // voices stepper boxes
constexpr int kVoBoxY = 102, kVoBoxW = 18, kVoBoxH = 14;
constexpr int kHmX = 576;                           // harmony-map toggle box
constexpr int kSliderH = 10;
// Low End panel (R35): frame(16,184,752,96); two control rows -- C: the
// SUB section, D: the HARMONICS section. R45: +32 px.
constexpr int kLePanelY = 184, kLePanelH = 96;
constexpr int kLeRowCLabelY = 192, kLeRowCTrackY = 208, kLeRowCBoxY = 206;
constexpr int kLeRowDLabelY = 238, kLeRowDTrackY = 254, kLeRowDBoxY = 252;
constexpr int kLeTglX = 24;                          // section enable boxes
constexpr int kLeLvlX = 120, kLeLvlW = 170;          // level tracks
constexpr int kLeOctX = 320;                         // sub octaves (1|2)
constexpr int kLeLoX = 400, kLeHiX = 470;            // range value fields
constexpr int kLeShapeX = 320, kLeShapeW = 120;      // harmonic recipe
constexpr int kLeDuckX = 460, kLeDuckW = 100;        // low duck
constexpr int kLeXoverX = 580;                       // crossover field
constexpr int kLeSoloX = 652;                        // R38: solo cycler
constexpr int kLeFieldW = 44, kLeFieldH = 13;        // value-field geometry
// Voice panel: frame(16,664,752,140) -- R43: shifted down by 32 px for
// the CHORD panel's second row; R45: +32 px more for the PRESET strip;
// R47: the panel grew 116 -> 140 px for the per-voice PAN row (the
// center-anchored L [bar] R position control -- the user's "Tudnánk
// pannolást adni minden egyes hanghoz a UI-on?"; the delay/mute rows
// shifted down by 24/26 px, every panel below by 24 px);
// R49: +32 px for the CHORD panel's WANDER row (every panel below
// shifts 32 px, as at R48).
// R56: +176 px for the BANKS panel (the surface closure) -- the panel
// sits at 664 DIRECTLY BELOW the BANKS panel's own bottom border (663;
// the deliberate no-gap abutment of the round's layout, recovered from
// the golden frame).
constexpr int kVoicePanelY = 664, kVoicePanelH = 140;
constexpr int kColW = 85, kColGap = 8, kColX0 = 24;
constexpr int kVoHdrY = 670;
constexpr int kVoOffY = 688;   // transpose value field (h 13)
constexpr int kVoGainY = 710;  // gain bar (h 10)
constexpr int kVoPanY = 730;   // R47: the per-voice pan bar (h 10)
constexpr int kVoDelayY = 752; // delay value field (h 13)
constexpr int kVoMuteY = 774; // mute button (h 14)
constexpr int kVoMuteW = 29;
// Telemetry panel: frame(16,812,752,112) -- R43: +32 px; R45: +32 px more;
// R47: +24 px for the voice panel's PAN row; R48: +32 px for the CHORD
// panel's MORPH row; R49: +32 px for the CHORD panel's WANDER row;
// R56: +176 px for the BANKS panel.
constexpr int kTelPanelY = 812, kTelPanelH = 112;
constexpr int kTelTitleY = 818, kTelRuleY = 832;
constexpr int kTelHzY = 842, kTelCentsY = 858, kTelConfY = 874,
              kTelRatioY = 888;
// Footer: rule at 932 + one faint line (R43: +32 px; R45: +32 px more;
// R47: +24 px; R48: +32 px; R49: +32 px for the CHORD panel's WANDER
// row; R56: +176 px for the BANKS panel). The identity line keeps the
// R49-era string verbatim (the lineage's own recorded leftover -- the
// R56 golden frame's ground truth: "R49 - FIXED 784x776").
constexpr int kFtrRuleY = 932, kFtrTextY = 938;

// BANKS panel (R56 -- THE SURFACE CLOSURE): frame(16,488,752,176) -- sits
// between the CHORD panel and the Voice panel (the voice panel pulled up
// to 664, abutting the BANKS panel's own bottom border: the round's
// deliberate no-gap layout, recovered from the golden frame). The title
// row: the panel title + the subtitle + the MASTER gate (the single
// neutrality toggle). Four bank rows (B1..B4) at 36-px spacing, each: the
// enable toggle, the engine cycler (the registry's stable 0..6 domain,
// wrapping), the wet MIX bar, and the GENERATED bag fields of the row's
// selected engine -- the rows iterate the engine's field table (the
// collector's descriptor-driven pattern): a Choice field cycles on every
// click, a Real field drags at the generic sensitivity law
// ((max-min)/150 per px), the double-click resets to the canonical
// default. The geometry is the golden frame's own (r56_editor.png):
// [B#][toggle][cycler][MIX label+value+bar][field1][field2] with the
// field = [label][value at +85][tail at +116 -- the unit when declared,
// else a Real field's 44x6 position bar].
constexpr int kBkPanelY = 488, kBkPanelH = 176;
constexpr int kBkTitleY = 496;                     // the title row's text y
constexpr int kBkSubX = 80;                        // the subtitle's x
constexpr int kBkMasterLblX = 576;                 // "MASTER" label
constexpr int kBkMasterBoxX = 640, kBkMasterBoxY = 492;  // the gate box
// R57: the ENGINE-VOICE switch rides the SAME title row, left of MASTER
// (the label + the box + the ON/OFF word -- the MASTER gate's own
// pattern). The mode is NOT a host parameter: the press routes through
// the IEngineVoiceControl vendor interface (the flag) + one host-legal
// WetDry gesture (the macro).
constexpr int kEvLblX = 440;                     // "MOTOR" label
constexpr int kEvBoxX = 504, kEvBoxY = 492;      // the switch box
constexpr int kBkRow0Y = 520, kBkRowDy = 36;       // the row text baseline
constexpr int kBkLoadY = 650;                      // R58: the load line (the
                                                   // panel's bottom -- the
                                                   // admission + the live
                                                   // dry/starve meter)
constexpr int kBkBoxDy = 4;                        // boxes at rowY-4
constexpr int kBkBarDy = 10;                       // bars at rowY+10
constexpr int kBkEnTglX = 56;                      // the enable toggle box
constexpr int kBkEngX = 128;                        // the engine cycler box
constexpr int kBkEngNameX = 154;                   // the cycler's name text
constexpr int kBkMixLblX = 260;                    // "MIX" label
constexpr int kBkMixBarX = 300, kBkMixBarW = 88, kBkMixBarH = 8;  // the wet bar
constexpr int kBkFieldX0 = 424, kBkFieldDx = 176; // the field columns
constexpr int kBkValDx = 85;                       // the value at label+85
constexpr int kBkTailDx = 116;                     // the tail at label+116
constexpr int kBkTailW = 44, kBkTailH = 6;         // the position-bar tail

// CHORD panel (R42, the Chord Architecture I + R43, II the dynamic
// layer + R48, III the morphing layer + R49, IV the section-wandering
// stage): frame(16,288,752,192) -- sits between the Low End panel and
// the Voice panel (the chord layer is the VOICE layer's macro --
// visually above the per-voice columns). Row 1: the mode cycler (box +
// the mode name) left, the seed value field middle, the R button right.
// Row 2 (R43): the MOTION / DRIFT / SPREAD value fields (the dynamic
// layer's three controls). Row 3 (R48): the MORPH row -- the target
// mode cycler (box + name), the target seed field, and the AMOUNT value
// field (the recipe morph's controls; the live chord is the A side, the
// target the B side, the amount walks between them). Row 4 (R49): the
// WANDER row -- the section-wandering amount field + the live walk
// census (the law's ceilings at the current knob). R45: +32 px for the
// PRESET strip; R48: the panel grew 128 -> 160 px for the MORPH row;
// R49: 160 -> 192 px for the WANDER row (every panel below shifts
// 32 px).
constexpr int kChPanelY = 288, kChPanelH = 192;
constexpr int kChRowLabelY = 296, kChRowBoxY = 310, kChRowFieldY = 312;
constexpr int kChModeX = 24;                       // the cycler box
constexpr int kChModeNameX = 50;                    // the mode name text
constexpr int kChSeedX = 400, kChSeedW = 60;        // the seed value field
constexpr int kChRndX = 640, kChRndW = 64, kChRndH = 22;  // the R button
// R43 row 2: the dynamic layer's value fields.
constexpr int kChRow2LabelY = 340, kChRow2FieldY = 354;
constexpr int kChMotionX = 24, kChDriftX = 260, kChPanX = 500;
constexpr int kChDynFieldW = 56;                    // the value-field width
// R48 row 3: the morphing layer's controls (the target cycler mirrors
// row 1's mode cycler; the target seed mirrors the seed field; the
// AMOUNT value field is the range-field pattern).
constexpr int kChRow3LabelY = 368, kChRow3FieldY = 382;
constexpr int kChTargetX = 24;                      // the target cycler box
constexpr int kChTargetNameX = 50;                  // the target name text
constexpr int kChTargetSeedX = 400;                 // the target seed field
constexpr int kChAmountX = 500;                     // the amount field
// R49 row 4: the section-wandering stage's controls (the WANDER amount
// field + the live walk census; the range-field pattern).
constexpr int kChRow4LabelY = 400, kChRow4FieldY = 414;
constexpr int kChWanderX = 24;                      // the wander field
constexpr int kChStateY = 288 + 174;                // the state line
// The seed drag sensitivity: 2 seeds per pixel (a full 0..4095 sweep in
// ~40 px of vertical drag -- the range-field convention).
constexpr double kSeedPerPx = 2.0;
// R43 drag sensitivities: full sweeps in ~125-170 px of vertical drag.
constexpr double kMotionPerPx = 0.016;  // +-1 in ~125 px
constexpr double kDriftPerPx = 0.006;   // 0..1 in ~167 px
constexpr double kPanPerPx = 0.006;     // 0..1 in ~167 px
constexpr double kAmountPerPx = 0.006;  // R48: the morph amount (0..1 in
                                        // ~167 px, the drift/pan class)
constexpr double kWanderPerPx = 0.006;  // R49: the wander amount (0..1 in
                                        // ~167 px, the drift/pan class)

// Drag sensitivities (relative value fields).
constexpr double kOffsetStPerPx = 0.02;  // 50 px = 1 semitone
constexpr double kDelayMsPerPx = 0.4;    // 25 px = 10 ms
constexpr double kRangeHzPerPx = 0.25;   // 4 px = 1 Hz (R35 sub range)
constexpr double kXoverHzPerPx = 1.0;    // 5 px = 5 Hz (R35 crossover)

constexpr double kDoubleClickMs = 400;
constexpr double kDoubleClickRadius = 4;

/// A local rect shorthand (mirrors the model's private Rect; member code
/// uses the nested type, file-local helpers use this one).
struct R {
    int x, y, w, h;
};

inline bool contains(const R& r, int px, int py) {
    return px >= r.x && px < r.x + r.w && py >= r.y && py < r.y + r.h;
}

inline int colX(int v) { return kColX0 + v * (kColW + kColGap); }

/// One horizontal slider: groove, quantized fill, optional bipolar notch.
void drawSlider(UiRenderer& r, const R& t, double norm, bool notch,
                bool dimmed) {
    const uint32_t groove = dimmed ? UiRenderer::kColBg : UiRenderer::kColTrack;
    const uint32_t fill =
        dimmed ? UiRenderer::kColFaint : UiRenderer::kColAccentDim;
    r.rect(t.x, t.y, t.w, t.h, groove);
    r.frame(t.x, t.y, t.w, t.h, UiRenderer::kColLine);
    if (norm > 0.0) {
        int fw = static_cast<int>(norm * (t.w - 2) + 0.5);
        if (fw < 0) fw = 0;
        if (fw > t.w - 2) fw = t.w - 2;
        if (fw > 0) r.rect(t.x + 1, t.y + 1, fw, t.h - 2, fill);
    }
    if (notch) r.vline(t.x + t.w / 2, t.y + 1, t.h - 2, UiRenderer::kColFaint);
}

/// The confidence micro-bar (telemetry panel; the id-11 analogue).
void drawBar(UiRenderer& r, const R& t, double frac, bool dimmed) {
    const uint32_t fill =
        dimmed ? UiRenderer::kColFaint : UiRenderer::kColGreen;
    r.rect(t.x, t.y, t.w, t.h, UiRenderer::kColTrack);
    r.frame(t.x, t.y, t.w, t.h, UiRenderer::kColLine);
    if (frac > 0.0) {
        int fw = static_cast<int>(frac * (t.w - 2) + 0.5);
        if (fw < 0) fw = 0;
        if (fw > t.w - 2) fw = t.w - 2;
        if (fw > 0) r.rect(t.x + 1, t.y + 1, fw, t.h - 2, fill);
    }
}

/// R47: the per-voice PAN bar -- a CENTER-ANCHORED slider. The fill grows
/// from the CENTER notch toward the thumb position (norm 0.5 = plain 0 =
/// dead center: nothing but the notch; norm < 0.5 fills LEFT of the
/// notch = the left side of the stage; norm > 0.5 fills RIGHT). The L/R
/// letters flanking the bar are drawn by the caller (the column render).
void drawPanBar(UiRenderer& r, const R& t, double norm, bool dimmed) {
    const uint32_t groove = dimmed ? UiRenderer::kColBg : UiRenderer::kColTrack;
    const uint32_t fill =
        dimmed ? UiRenderer::kColFaint : UiRenderer::kColAccentDim;
    r.rect(t.x, t.y, t.w, t.h, groove);
    r.frame(t.x, t.y, t.w, t.h, UiRenderer::kColLine);
    const int mid = t.x + t.w / 2;
    int w = static_cast<int>(std::fabs(norm - 0.5) * 2.0 * (t.w - 2) + 0.5);
    if (w > t.w / 2 - 1) w = t.w / 2 - 1;
    if (w > 0)
        r.rect((norm < 0.5) ? (mid - w) : mid, t.y + 1, w, t.h - 2, fill);
    r.vline(mid, t.y + 1, t.h - 2, UiRenderer::kColFaint);  // dead center
}

}  // namespace

MinimalUiModel::MinimalUiModel(EditController* owner, IPitchTelemetry* telemetry,
                               const char* variantLabel, IBagSurface* bag,
                               IEngineVoiceControl* evc,
                               IMotorLoad* motorLoad)
    : owner_(owner), telemetry_(telemetry), variantLabel_(variantLabel),
      bagSurface_(bag), evc_(evc), motorLoad_(motorLoad) {
    std::memset(plain_, 0, sizeof(plain_));
    std::memset(&tel_, 0, sizeof(tel_));
    std::memset(voiceDirty_, 0, sizeof(voiceDirty_));
    // R56: the bag cache initialises at the CANONICAL defaults (the R55
    // preset-baked constants -- the default-neutrality law; the vendor
    // surface refreshes it at the first tick when present).
    for (int b = 0; b < kBankCount; ++b)
        for (int k = 0; k < bag::kSlotCount; ++k)
            bag_[b][k] = bag::kCanonicalDefaults[k];
}

//--------------------------------------------------------------------------
// Hit testing: the interactive layout, checked in visual priority order.
// Each entry returns the control KIND, the parameter id and the control's
// VALUE-MAPPING rectangle (the on-screen element; drags map through it).
//--------------------------------------------------------------------------

MinimalUiModel::Ctl MinimalUiModel::hitTest(int x, int y, uint32_t* paramOut,
                                            Rect* mapOut) const {
    const auto set = [&](Ctl c, uint32_t p, const R& r) {
        if (paramOut) *paramOut = p;
        if (mapOut) *mapOut = Rect{r.x, r.y, r.w, r.h};
        return c;
    };

    // Header: the bypass LED + label (generous zone).
    if (contains(R{636, 4, 132, 32}, x, y))
        return set(Ctl::Toggle, kBypass, R{kByLedX - 6, kByLedY - 6, 24, 24});

    // R45: the PRESET strip's [<] / [>] buttons (generous zones around
    // the 22x22 boxes; the name display itself is not interactive).
    if (contains(R{kPstPrevX - 4, kPstBtnY - 4, kPstBtnW + 8, kPstBtnH + 8},
                 x, y))
        return set(Ctl::PresetPrev, 0xFFFFFFFFu,
                   R{kPstPrevX, kPstBtnY, kPstBtnW, kPstBtnH});
    if (contains(R{kPstNextX - 4, kPstBtnY - 4, kPstBtnW + 8, kPstBtnH + 8},
                 x, y))
        return set(Ctl::PresetNext, 0xFFFFFFFFu,
                   R{kPstNextX, kPstBtnY, kPstBtnW, kPstBtnH});

    // Global panel, row A.
    if (contains(R{kSliderX - 4, kRowATrackY - 4, kSliderW + 8, kSliderH + 8},
                 x, y))
        return set(Ctl::SliderAbs, kPitch,
                   R{kSliderX, kRowATrackY, kSliderW, kSliderH});
    if (contains(R{kVoMinusX - 4, kVoBoxY - 4, kVoBoxW + 8, kVoBoxH + 8}, x, y))
        return set(Ctl::StepMinus, kVoices,
                   R{kVoMinusX, kVoBoxY, kVoBoxW, kVoBoxH});
    if (contains(R{kVoPlusX - 4, kVoBoxY - 4, kVoBoxW + 8, kVoBoxH + 8}, x, y))
        return set(Ctl::StepPlus, kVoices,
                   R{kVoPlusX, kVoBoxY, kVoBoxW, kVoBoxH});
    if (contains(R{kHmX - 4, kVoBoxY - 6, 190, kVoBoxH + 12}, x, y))
        return set(Ctl::Toggle, kSpread, R{kHmX, kVoBoxY, kVoBoxW, kVoBoxH});

    // Global panel, row B.
    if (contains(R{kSliderX - 4, kRowBTrackY - 4, kSliderW + 8, kSliderH + 8},
                 x, y))
        return set(Ctl::SliderAbs, kFeedback,
                   R{kSliderX, kRowBTrackY, kSliderW, kSliderH});
    if (contains(R{kMixX - 4, kRowBTrackY - 4, kMixW + 8, kSliderH + 8}, x, y))
        return set(Ctl::SliderAbs, kWetDry, R{kMixX, kRowBTrackY, kMixW, kSliderH});
    if (contains(R{kWidthX - 4, kRowBTrackY - 4, kWidthW + 8, kSliderH + 8}, x, y))
        return set(Ctl::SliderAbs, kStereoWidth,
                   R{kWidthX, kRowBTrackY, kWidthW, kSliderH});

    // Low End panel, row C (R35: the SUB section). The enable-toggle hit
    // zones are NARROWER than the harmony map's generous 190 px (box +
    // ON/OFF text only): the level track starts at x=120, inside the map-
    // style zone -- the two must not overlap.
    if (contains(R{kLeTglX - 4, kLeRowCBoxY - 6, 56, kVoBoxH + 12}, x, y))
        return set(Ctl::Toggle, kSubEnable,
                   R{kLeTglX, kLeRowCBoxY, kVoBoxW, kVoBoxH});
    if (contains(R{kLeLvlX - 4, kLeRowCTrackY - 4, kLeLvlW + 8, kSliderH + 8},
                 x, y))
        return set(Ctl::SliderAbs, kSubLevel,
                   R{kLeLvlX, kLeRowCTrackY, kLeLvlW, kSliderH});
    if (contains(R{kLeOctX - 4, kLeRowCBoxY - 6, 60, kVoBoxH + 12}, x, y))
        return set(Ctl::Toggle, kSubOctaves,
                   R{kLeOctX, kLeRowCBoxY, kVoBoxW, kVoBoxH});
    if (contains(R{kLeLoX - 4, kLeRowCTrackY - 4, kLeFieldW + 8, 21}, x, y))
        return set(Ctl::ValueRel, kSubRangeLo,
                   R{kLeLoX, kLeRowCTrackY, kLeFieldW, kLeFieldH});
    if (contains(R{kLeHiX - 4, kLeRowCTrackY - 4, kLeFieldW + 8, 21}, x, y))
        return set(Ctl::ValueRel, kSubRangeHi,
                   R{kLeHiX, kLeRowCTrackY, kLeFieldW, kLeFieldH});

    // Low End panel, row D (R35: the HARMONICS section).
    if (contains(R{kLeTglX - 4, kLeRowDBoxY - 6, 56, kVoBoxH + 12}, x, y))
        return set(Ctl::Toggle, kHarmEnable,
                   R{kLeTglX, kLeRowDBoxY, kVoBoxW, kVoBoxH});
    if (contains(R{kLeLvlX - 4, kLeRowDTrackY - 4, kLeLvlW + 8, kSliderH + 8},
                 x, y))
        return set(Ctl::SliderAbs, kHarmLevel,
                   R{kLeLvlX, kLeRowDTrackY, kLeLvlW, kSliderH});
    if (contains(R{kLeShapeX - 4, kLeRowDTrackY - 4, kLeShapeW + 8,
                  kSliderH + 8},
                 x, y))
        return set(Ctl::SliderAbs, kHarmShape,
                   R{kLeShapeX, kLeRowDTrackY, kLeShapeW, kSliderH});
    if (contains(R{kLeDuckX - 4, kLeRowDTrackY - 4, kLeDuckW + 8, kSliderH + 8},
                 x, y))
        return set(Ctl::SliderAbs, kLowDuck,
                   R{kLeDuckX, kLeRowDTrackY, kLeDuckW, kSliderH});
    if (contains(R{kLeXoverX - 4, kLeRowDTrackY - 4, kLeFieldW + 8, 21}, x, y))
        return set(Ctl::ValueRel, kLowXover,
                   R{kLeXoverX, kLeRowDTrackY, kLeFieldW, kLeFieldH});
    // R38: the solo cycler (OFF -> SUB -> HARM -> BOTH -> OFF). A wider
    // hit zone than the box alone (box + the state text).
    if (contains(R{kLeSoloX - 4, kLeRowDBoxY - 6, 100, kVoBoxH + 12}, x, y))
        return set(Ctl::Toggle, kLowSolo,
                   R{kLeSoloX, kLeRowDBoxY, kVoBoxW, kVoBoxH});

    // CHORD panel (R42): the mode cycler (box + name), the seed value
    // field, and the R button (the randomiser -- one gesture, two edits).
    if (contains(R{kChModeX - 4, kChRowBoxY - 6, 380, kVoBoxH + 12}, x, y))
        return set(Ctl::Toggle, kChordMode,
                   R{kChModeX, kChRowBoxY, kVoBoxW, kVoBoxH});
    if (contains(R{kChSeedX - 4, kChRowFieldY - 4, kChSeedW + 8, 21}, x, y))
        return set(Ctl::ValueRel, kChordSeed,
                   R{kChSeedX, kChRowFieldY, kChSeedW, kLeFieldH});
    if (contains(R{kChRndX - 6, kChRowBoxY - 8, kChRndW + 12, kChRndH + 16},
                 x, y))
        return set(Ctl::ChordRandom, kChordSeed,
                   R{kChRndX, kChRowBoxY, kChRndW, kChRndH});
    // R43 row 2: the dynamic layer's three value fields (the MOTION /
    // DRIFT / PAN range-field pattern).
    if (contains(R{kChMotionX - 4, kChRow2FieldY - 4, kChDynFieldW + 8, 21},
                 x, y))
        return set(Ctl::ValueRel, kChordMotion,
                   R{kChMotionX, kChRow2FieldY, kChDynFieldW, kLeFieldH});
    if (contains(R{kChDriftX - 4, kChRow2FieldY - 4, kChDynFieldW + 8, 21},
                 x, y))
        return set(Ctl::ValueRel, kChordDrift,
                   R{kChDriftX, kChRow2FieldY, kChDynFieldW, kLeFieldH});
    if (contains(R{kChPanX - 4, kChRow2FieldY - 4, kChDynFieldW + 8, 21},
                 x, y))
        return set(Ctl::ValueRel, kChordPan,
                   R{kChPanX, kChRow2FieldY, kChDynFieldW, kLeFieldH});
    // R48 row 3: the morphing layer's controls -- the target mode cycler
    // (the row-1 cycler pattern: box + name zone), the target seed field,
    // and the AMOUNT value field (the range-field pattern).
    if (contains(R{kChTargetX - 4, kChRow3FieldY - 6, 380, kVoBoxH + 12},
                 x, y))
        return set(Ctl::Toggle, kMorphMode,
                   R{kChTargetX, kChRow3FieldY, kVoBoxW, kVoBoxH});
    if (contains(R{kChTargetSeedX - 4, kChRow3FieldY - 4, kChSeedW + 8, 21},
                 x, y))
        return set(Ctl::ValueRel, kMorphSeed,
                   R{kChTargetSeedX, kChRow3FieldY, kChSeedW, kLeFieldH});
    if (contains(R{kChAmountX - 4, kChRow3FieldY - 4, kChDynFieldW + 8, 21},
                 x, y))
        return set(Ctl::ValueRel, kMorphAmount,
                   R{kChAmountX, kChRow3FieldY, kChDynFieldW, kLeFieldH});
    // R49 row 4: the section-wandering amount field (the range-field
    // pattern).
    if (contains(R{kChWanderX - 4, kChRow4FieldY - 4, kChDynFieldW + 8, 21},
                 x, y))
        return set(Ctl::ValueRel, kChordWander,
                   R{kChWanderX, kChRow4FieldY, kChDynFieldW, kLeFieldH});

    // BANKS panel (R56): the MASTER gate, then the four rows. The bank
    // enable/engine/mix slots are HOST parameters (ids 67..79 -- the R52
    // schema); the bag fields ride the vendor surface (the encoded
    // kBagFieldTag id; Real drags, Choice cycles).
    // R57: the ENGINE-VOICE switch first (the title row's own hit class
    // -- the MASTER gate's pattern, one row to the left).
    if (contains(R{kEvLblX - 4, kEvBoxY - 6,
                   kEvBoxX + kVoBoxW + 56 - (kEvLblX - 4), kVoBoxH + 12},
                 x, y))
        return set(Ctl::EngineVoice, 0u,
                   R{kEvBoxX, kEvBoxY, kVoBoxW, kVoBoxH});
    if (contains(R{kBkMasterLblX - 4, kBkMasterBoxY - 6, kBkMasterBoxX +
                          kVoBoxW + 8 - (kBkMasterLblX - 4), kVoBoxH + 12},
                 x, y))
        return set(Ctl::Toggle, kBankMaster,
                   R{kBkMasterBoxX, kBkMasterBoxY, kVoBoxW, kVoBoxH});
    for (int b = 0; b < kBankCount; ++b) {
        const int rowY = kBkRow0Y + b * kBkRowDy;
        const int boxY = rowY - kBkBoxDy;
        if (contains(R{kBkEnTglX - 4, boxY - 6, 56, kVoBoxH + 12}, x, y))
            return set(Ctl::Toggle, bankEnableId(b),
                       R{kBkEnTglX, boxY, kVoBoxW, kVoBoxH});
        if (contains(R{kBkEngX - 4, boxY - 6, 84, kVoBoxH + 12}, x, y))
            return set(Ctl::Toggle, bankEngineId(b),
                       R{kBkEngX, boxY, kVoBoxW, kVoBoxH});
        if (contains(R{kBkMixBarX - 4, rowY + kBkBarDy - 4, kBkMixBarW + 8,
                      kBkMixBarH + 8},
                     x, y))
            return set(Ctl::SliderAbs, bankMixId(b),
                       R{kBkMixBarX, rowY + kBkBarDy, kBkMixBarW, kBkMixBarH});
        // the generated bag fields of the row's selected engine: the
        // value + tail zone (the drag/cycle surface -- the bag is NOT a
        // host parameter)
        const int engIdx = static_cast<int>(plain_[bankEngineId(b)] + 0.5);
        int nFields = 0;
        const int* fields = bag::engineFields(engIdx, &nFields);
        for (int i = 0; i < nFields && i < 2; ++i) {
            const int key = fields[i];
            const int L = kBkFieldX0 + i * kBkFieldDx;
            if (contains(R{L + kBkValDx - 4, rowY - 4,
                          (kBkTailDx - kBkValDx) + kBkTailW + 8, 21},
                         x, y))
                return set(Ctl::BagField, bagFieldParam(b, key),
                           R{L + kBkValDx, rowY,
                             (kBkTailDx - kBkValDx) + kBkTailW, 13});
        }
    }

    // Voice columns (translucent order: any column hit wins).
    for (int v = 0; v < kMaxVoices; ++v) {
        const int c = colX(v);
        if (contains(R{c + 4, kVoGainY - 6, kColW - 8, kSliderH + 12}, x, y))
            return set(Ctl::SliderAbs, voiceGainId(v),
                       R{c + 8, kVoGainY, kColW - 16, kSliderH});
        // R47: the per-voice pan bar (the same absolute-slider pattern as
        // the gain bar; a wider hit zone that covers the L/R letters).
        if (contains(R{c - 2, kVoPanY - 6, kColW + 4, kSliderH + 12}, x, y))
            return set(Ctl::SliderAbs, voicePanId(v),
                       R{c + 8, kVoPanY, kColW - 16, kSliderH});
        if (contains(R{c - 2, kVoOffY - 4, kColW + 4, 21}, x, y))
            return set(Ctl::ValueRel, voiceOffsetId(v),
                       R{c, kVoOffY, kColW, 13});
        if (contains(R{c - 2, kVoDelayY - 4, kColW + 4, 21}, x, y))
            return set(Ctl::ValueRel, voiceDelayId(v),
                       R{c, kVoDelayY, kColW, 13});
        if (contains(R{c + (kColW - kVoMuteW) / 2 - 4, kVoMuteY - 4,
                      kVoMuteW + 8, kVoBoxH + 8},
                     x, y))
            return set(Ctl::Toggle, voiceMuteId(v),
                       R{c + (kColW - kVoMuteW) / 2, kVoMuteY, kVoMuteW,
                         kVoBoxH});
    }
    return Ctl::Miss;
}

//--------------------------------------------------------------------------
// Edits
//--------------------------------------------------------------------------

void MinimalUiModel::applyPlain(uint32_t param, double plain) {
    // The exact quantized round-trip of the host surface (octavox_params):
    // normalizedFromPlain clamps + step-quantizes, so every UI gesture
    // lands on the same grid the host/automation defines.
    const double norm = normalizedFromPlain(param, plain);
    owner_->setParamNormalized(param, norm);
    owner_->performEdit(param, norm);
    plain_[param] = plainFromNormalized(param, norm);
}

void MinimalUiModel::discreteEdit(uint32_t param, double plain) {
    owner_->beginEdit(param);
    applyPlain(param, plain);
    owner_->endEdit(param);
}

void MinimalUiModel::applyFactoryPresetByIndex(int index) {
    // R45: apply the whole factory program through the SAME host-legal
    // gesture path every other UI edit uses (one begin/perform/end
    // triplet per parameter, in table order -- the mode lands first, the
    // voicing values on top; the processor's own handlers do the
    // layering). The values ride the exact quantized grid (applyPlain).
    // R56: the program's BAG EDITS apply too -- through the vendor
    // surface (setBagSlot), over the CANONICAL defaults first (the
    // pack's law on both spaces: an unlisted bag slot keeps its
    // canonical default -- a program switch from a bag-edited session
    // restores the canonical row exactly).
    if (index < 0 || index >= kFactoryPresetCount) return;
    const FactoryPreset& p = kFactoryPresets[index];
    for (int i = 0; i < p.nEdits; ++i)
        discreteEdit(p.edits[i].id, p.edits[i].plain);
    if (bagSurface_) {
        for (int b = 0; b < kBankCount; ++b)
            for (int k = 0; k < bag::kSlotCount; ++k)
                setBagSlot(b, k, bag::kCanonicalDefaults[k]);
        for (int i = 0; i < p.nBagEdits; ++i)
            setBagSlot(p.bagEdits[i].bank, p.bagEdits[i].key,
                       p.bagEdits[i].value);
    }
    presetIndex_ = index;  // the immediate display (tick() re-verifies)
}

void MinimalUiModel::setBagSlot(int bank, int key, double value) {
    // R56: one bag edit through the vendor surface. The surface owns the
    // law (sanitise through the descriptor table + the epoch bump -- the
    // swap machinery delivers the config change); the cache mirrors the
    // surface's own read-back (the render + the matcher see the live row).
    if (!bagSurface_) return;
    if (bank < 0 || bank >= kBankCount) return;
    if (key < 0 || key >= bag::kSlotCount) return;
    bagSurface_->setBagValue(bank, key, value);
    double v = 0.0;
    if (bagSurface_->getBagValue(bank, key, &v) == Steinberg::kResultOk)
        bag_[bank][key] = v;
}

int MinimalUiModel::matchFactoryPreset() const {
    // R45: the live surface's factory match. A program matches when EVERY
    // parameter equals the program's surface (defaults + its edits) -- a
    // hand tweak on any control drops to "Custom" immediately. Exact
    // double comparison is the law here: both sides live on the same
    // quantized param grid (plainFromNormalized at every entry point).
    // R56: the BAG rows ride the comparison too -- a hand tweak on ANY
    // canonical slot (even one the bank's engine never reads) drops the
    // strip to "Custom" (the honest matcher law: the bag is part of the
    // program's identity).
    Surface expected = defaultSurface();
    double expBag[kBankCount][bag::kSlotCount];
    for (int p = 0; p < kFactoryPresetCount; ++p) {
        applyFactoryPresetFull(expected, expBag, kFactoryPresets[p]);
        bool match = true;
        for (uint32_t id = 0; id < static_cast<uint32_t>(kNumParams); ++id) {
            if (plain_[id] != surfaceFieldPlain(expected, id)) {
                match = false;
                break;
            }
        }
        if (match)
            for (int b = 0; b < kBankCount && match; ++b)
                for (int k = 0; k < bag::kSlotCount; ++k)
                    if (bag_[b][k] != expBag[b][k]) {
                        match = false;
                        break;
                    }
        if (match) return p;
    }
    return -1;
}

void MinimalUiModel::beginGestureAt(uint32_t param, bool relative,
                                    const Rect& map, int x, int y) {
    gesture_.active = true;
    gesture_.relative = relative;
    gesture_.param = param;
    gesture_.startPlain = plain_[param];
    gesture_.startX = x;
    gesture_.startY = y;
    gesture_.map = map;
    owner_->beginEdit(param);
}

bool MinimalUiModel::isDoubleClick(int x, int y, uint32_t param) const {
    if (lastClickParam_ != param) return false;
    if (std::abs(x - lastClickX_) > kDoubleClickRadius ||
        std::abs(y - lastClickY_) > kDoubleClickRadius)
        return false;
    if (lastClickNs_ == 0) return false;
    const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now().time_since_epoch())
                            .count();
    return (now - lastClickNs_) < kDoubleClickMs * 1000000ll;
}

void MinimalUiModel::press(int x, int y) {
    uint32_t param = 0;
    Rect map{};
    const Ctl c = hitTest(x, y, &param, &map);
    if (c == Ctl::Miss) return;

    // Double-click = the documented default, for the CONTINUOUS controls
    // ONLY (the absolute sliders and the relative value fields -- the idiom
    // belongs to dragged values). The steppers and toggles are DISCRETE
    // controls: every click is a deliberate step or flip, and a quick
    // same-spot pair is the NORMAL gesture ("+ twice" = +2). The former
    // blanket reset read the second click of a fast "+" pair as a
    // double-click on the same 18x14 box and performed defaultPlain
    // (= 1) instead of the step -- the reported voices bug ("the + button
    // sometimes does not respond, and sometimes the counter resets to 1").
    // R56: a bag field's double-click law follows its kind -- a REAL bag
    // field is a continuous control (the dbl resets the CANONICAL
    // default); a CHOICE bag field is discrete (never a dbl reset --
    // every click cycles, the discrete-control law).
    bool bagRealField = false;
    if (c == Ctl::BagField) {
        int bb = 0, kk = 0;
        decodeBagField(param, &bb, &kk);
        bagRealField =
            kk >= 0 && kk < bag::kSlotCount &&
            bag::kSlotTable[kk].kind == bag::FieldKind::Real;
    }
    const bool dbl = (c == Ctl::SliderAbs || c == Ctl::ValueRel ||
                      bagRealField) &&
                     isDoubleClick(x, y, param);
    // Record this click for the next double-click check (after the test).
    lastClickNs_ = std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                       .count();
    lastClickX_ = x;
    lastClickY_ = y;
    lastClickParam_ = param;

    // Double-click on a CONTINUOUS control = its documented default (a
    // REAL bag field's default is the CANONICAL default -- the R55
    // preset-baked constant).
    if (dbl) {
        if (c == Ctl::BagField) {
            int bb = 0, kk = 0;
            decodeBagField(param, &bb, &kk);
            setBagSlot(bb, kk, bag::kCanonicalDefaults[kk]);
        } else {
            discreteEdit(param, paramSpec(param).defaultPlain);
        }
        return;
    }

    switch (c) {
        case Ctl::SliderAbs: {
            // R57 (THE PAN AUDIT'S DEFECT #1 FIX -- the dead-knob
            // affordance): the per-voice PAN bars are BIT-DEAD at
            // Spread 0 (the effective deviation is |pan| x Spread; the
            // whole pan layer is gated by panActive()) -- the user's
            // "a pannolás nekem úgy tűnik nem működik" report's most
            // likely class. The FIRST touch of a PAN knob now auto-arms
            // the Spread (0.25 -- a quarter stage) through its own
            // host-legal gesture BEFORE the pan drag starts: the knob
            // moves and the voice audibly pans from that first drag on.
            // The law itself is UNTOUCHED (Spread 0 still collapses
            // every placed voice to center -- the pinned wrapper test;
            // the dimming below is the honest visual). The ChordRandom
            // two-gesture precedent, verbatim.
            if (param >= static_cast<uint32_t>(ParamId::kVoicePanBase) &&
                param < static_cast<uint32_t>(ParamId::kVoicePanBase) +
                            kMaxVoices &&
                plain_[kChordPan] <= 0.0) {
                discreteEdit(kChordPan, 0.25);
            }
            beginGestureAt(param, false, map, x, y);
            // Immediate jump to the clicked position (the common slider
            // behaviour; also guarantees >= 1 performEdit per gesture).
            const double norm =
                static_cast<double>(x - map.x) / static_cast<double>(map.w - 1);
            applyPlain(param, plainFromNormalized(param, norm));
            break;
        }
        case Ctl::ValueRel: {
            beginGestureAt(param, true, map, x, y);
            // Protocol-uniform initial perform (the value itself unchanged).
            applyPlain(param, plain_[param]);
            break;
        }
        case Ctl::Toggle:
            // The bool toggles flip 0/1; the R35 Sub Octaves control is a
            // TWO-VALUE discrete control (1 | 2) -- every click flips it;
            // the R38 Low End Solo cycles its four states; the R42 Chord
            // Mode cycles its fifteen states (Off -> 13 presets -> Random
            // -> Off).
            // R56: the bank ENGINE cycler rides the registry's stable 0..6
            // domain, WRAPPING (the append-only choice law's newest edge:
            // 6 -> 0 -> 1...).
            if (param == kSubOctaves)
                discreteEdit(param, plain_[param] >= 1.5 ? 1.0 : 2.0);
            else if (param == kLowSolo)
                discreteEdit(param, plain_[param] >= 2.5
                                       ? 0.0
                                       : plain_[param] + 1.0);
            else if (param == kChordMode)
                discreteEdit(param, plain_[param] >= 13.5
                                       ? 0.0
                                       : plain_[param] + 1.0);
            else if (param == kMorphMode)  // R48: the target cycler
                discreteEdit(param, plain_[param] >= 13.5
                                       ? 0.0
                                       : plain_[param] + 1.0);
            else if (param >= kBankEnableBase &&
                     param <= kBankMixBase + 3u * (kBankCount - 1) &&
                     (param - kBankEnableBase) % 3u == 1u)
                // R56: the bank engine cycler (ids 69/72/75/78) -- wraps
                // FROM the domain's newest edge (6 = WORLD -> 0; the plain
                // comparison rides the half-step so exactly-6 wraps and
                // 5 steps to 6 -- the append-only choice law's own edge).
                discreteEdit(param, plain_[param] >= 5.5
                                       ? 0.0
                                       : plain_[param] + 1.0);
            else
                discreteEdit(param, plain_[param] > 0.5 ? 0.0 : 1.0);
            break;
        case Ctl::ChordRandom:
            // R42: the R button -- EVERY press is a new random chord. The
            // gesture edits TWO parameters in the host-legal way (each
            // with its own begin/perform/end triplet): first the seed
            // steps (+1, wrapping at 4096), then the mode switches to
            // Random (a no-op edit if it already is -- the host sees an
            // idempotent performEdit). Deterministic, automatable,
            // undoable: the exact requested behaviour.
            {
                const double newSeed =
                    (plain_[kChordSeed] >= 4094.5) ? 0.0 : plain_[kChordSeed] + 1.0;
                discreteEdit(kChordSeed, newSeed);
                discreteEdit(kChordMode, 14.0);
            }
            break;
        case Ctl::EngineVoice: {
            // R57: the ENGINE-VOICE switch (the owner's "egy egyértelmű
            // kapcsoló"). The ORDER is the vendor contract's own:
            // setMode FIRST (the processor remembers the CURRENT WetDry
            // as the OFF macro's restore value -- the surface still
            // carries the pre-mode value at this moment), THEN the
            // parameter macro through the host-legal gesture path
            // (ON: WetDry -> 0 -- the core's wet mutes, the R19-e read
            // suppression makes it CPU-quiet, the DRY runs bit-exact;
            // the enabled banks' wet IS the wet. OFF: restore the
            // remembered value). Pulling the WetDry knob back up
            // re-blends the core voices -- the additive character
            // survives as the blend. The ChordRandom two-gesture
            // precedent (one triplet per parameter).
            if (evc_ != nullptr) {
                const int32 on = (evMode_ != 0) ? 0 : 1;
                evc_->setMode(on);
                discreteEdit(kWetDry, on != 0 ? 0.0 : evSavedWet_);
            }
            break;
        }
        case Ctl::BagField: {
            // R56: a bag field press. A CHOICE field cycles on EVERY click
            // (the discrete-control law -- never a double-click reset); a
            // REAL field starts a relative drag gesture -- NO host gesture
            // protocol rides it (the bag is NOT a host parameter: the
            // IBagSurface vendor interface is the surface; the edit lands
            // through setBagValue directly, sanitised by the surface's own
            // law).
            int bb = 0, kk = 0;
            decodeBagField(param, &bb, &kk);
            if (kk < 0 || kk >= bag::kSlotCount) break;
            if (bag::kSlotTable[kk].kind == bag::FieldKind::Choice) {
                setBagSlot(bb, kk, bag::cycleSlot(kk, bag_[bb][kk], +1));
            } else {
                gesture_.active = true;
                gesture_.relative = true;
                gesture_.bag = true;
                gesture_.param = param;
                gesture_.startPlain = bag_[bb][kk];
                gesture_.startX = x;
                gesture_.startY = y;
                gesture_.map = map;
            }
            break;
        }
        case Ctl::PresetPrev:
        case Ctl::PresetNext: {
            // R45: the PRESET strip. [>] from Custom enters at program 0;
            // [<] from Custom enters at the LAST program; both wrap. The
            // application is the whole program (one host-legal gesture
            // triplet per edited parameter -- see
            // applyFactoryPresetByIndex).
            const int dir = (c == Ctl::PresetNext) ? 1 : -1;
            int idx = presetIndex_;
            if (idx < 0) idx = (dir > 0) ? 0 : kFactoryPresetCount - 1;
            else {
                idx += dir;
                if (idx < 0) idx = kFactoryPresetCount - 1;
                if (idx >= kFactoryPresetCount) idx = 0;
            }
            applyFactoryPresetByIndex(idx);
            break;
        }
        case Ctl::StepMinus:
            discreteEdit(param, plain_[param] - 1.0);
            break;
        case Ctl::StepPlus:
            discreteEdit(param, plain_[param] + 1.0);
            break;
        default:
            break;
    }
}

void MinimalUiModel::dragTo(int x, int y) {
    if (!gesture_.active) return;
    // R56: a bag-field drag -- the generic sensitivity law
    // ((max-min)/150 per px, vertical, the Real fields' own law), the
    // value sanitised by the vendor surface's own descriptor law.
    if (gesture_.bag) {
        int bb = 0, kk = 0;
        if (!decodeBagField(gesture_.param, &bb, &kk) ||
            kk < 0 || kk >= bag::kSlotCount)
            return;
        const bag::SlotDesc& d = bag::kSlotTable[kk];
        if (d.kind != bag::FieldKind::Real) return;
        const double sens = (d.real.maxV - d.real.minV) / 150.0;
        const double plain =
            gesture_.startPlain + static_cast<double>(gesture_.startY - y) * sens;
        setBagSlot(bb, kk, plain);
        return;
    }
    if (gesture_.relative) {
        double sens = kOffsetStPerPx;
        // R48: the delay branch is now BOUNDED to the per-voice block
        // (ids 9..37) -- the open-ended (param - 9) % 4 == 0 test caught
        // the appended kMorphAmount (id 65: 56 % 4 == 0) and dragged it
        // at the delay's 0.4/px instead of the amount's 0.006/px (the
        // morph_row UI case caught it).
        if (gesture_.param >= kVoiceDelayBase &&
            gesture_.param <= voiceDelayId(kMaxVoices - 1) &&
            ((gesture_.param - kVoiceDelayBase) % 4 == 0))
            sens = kDelayMsPerPx;
        else if (gesture_.param == kSubRangeLo || gesture_.param == kSubRangeHi)
            sens = kRangeHzPerPx;  // R35: the sub range fields (1 Hz steps)
        else if (gesture_.param == kLowXover)
            sens = kXoverHzPerPx;  // R35: the crossover field (5 Hz steps)
        else if (gesture_.param == kChordSeed)
            sens = kSeedPerPx;     // R42: the seed field (2 seeds per px)
        else if (gesture_.param == kChordMotion)
            sens = kMotionPerPx;   // R43: the motion field (+-1 in ~125 px)
        else if (gesture_.param == kChordDrift)
            sens = kDriftPerPx;    // R43: the drift field
        else if (gesture_.param == kChordPan)
            sens = kPanPerPx;      // R43: the pan field
        else if (gesture_.param == kMorphSeed)
            sens = kSeedPerPx;     // R48: the target seed field
        else if (gesture_.param == kMorphAmount)
            sens = kAmountPerPx;   // R48: the morph amount field
        else if (gesture_.param == kChordWander)
            sens = kWanderPerPx;   // R49: the wander amount field
        const double plain =
            gesture_.startPlain + static_cast<double>(gesture_.startY - y) * sens;
        applyPlain(gesture_.param, plain);
    } else {
        const Rect& m = gesture_.map;
        const double norm =
            static_cast<double>(x - m.x) / static_cast<double>(m.w - 1);
        applyPlain(gesture_.param, plainFromNormalized(gesture_.param, norm));
    }
}

void MinimalUiModel::release(int /*x*/, int /*y*/) {
    if (!gesture_.active) return;
    // R56: a bag gesture has NO host endEdit (the bag is not a host
    // parameter -- the vendor surface IS the surface; no host gesture
    // protocol ever opened).
    if (!gesture_.bag) owner_->endEdit(gesture_.param);
    gesture_.active = false;
}

//--------------------------------------------------------------------------
// State refresh + draw
//--------------------------------------------------------------------------

bool MinimalUiModel::tick() {
    bool changed = firstTick_;
    for (uint32_t id = 0; id < static_cast<uint32_t>(kNumParams); ++id) {
        const double p = plainFromNormalized(id, owner_->getParamNormalized(id));
        if (p != plain_[id]) {
            plain_[id] = p;
            changed = true;
        }
    }
    // R57: the ENGINE-VOICE mode refresh (the vendor interface's live
    // state -- the switch + the banner + the WORLD admission display).
    // The atomics are cheap; the tick reads them every refresh (the same
    // class as the bag rows below).
    if (evc_) {
        int32 on = 0;
        double sw = 1.0;
        if (evc_->getMode(&on, &sw) == Steinberg::kResultOk) {
            if (evMode_ != (on != 0 ? 1 : 0) || evSavedWet_ != sw) {
                evMode_ = (on != 0 ? 1 : 0);
                evSavedWet_ = sw;
                changed = true;
            }
        }
        int32 admitted = -1, requested = -1;
        if (evc_->getWorldAdmission(&admitted, &requested) ==
                Steinberg::kResultOk &&
            (worldAdmitted_ != admitted || worldRequested_ != requested)) {
            worldAdmitted_ = admitted;
            worldRequested_ = requested;
            changed = true;
        }
    }
    // R58: the MOTOR-LOAD refresh (the general admission law's display +
    // the live dry/starve meter -- the load line's own data; the
    // stutter made visible as a number). The atomics are cheap; the tick
    // reads them every refresh (the telemetry rows' own class).
    if (motorLoad_) {
        for (int b = 0; b < kBankCount; ++b) {
            int32 admitted = 0, requested = 0;
            if (motorLoad_->getBankAdmission(b, &admitted, &requested) ==
                Steinberg::kResultOk) {
                if (motorAdmitted_[b] != admitted ||
                    motorRequested_[b] != requested) {
                    motorAdmitted_[b] = admitted;
                    motorRequested_[b] = requested;
                    changed = true;
                }
            }
            double dry = 0.0;
            int32 starve = 0;
            if (motorLoad_->getMotorLoad(b, &dry, &starve) ==
                Steinberg::kResultOk) {
                if (motorDryPct_[b] != dry || motorStarve_[b] != starve) {
                    motorDryPct_[b] = dry;
                    motorStarve_[b] = starve;
                    changed = true;
                }
            }
        }
    }
    // R56: the bag cache refresh (the vendor surface's live rows -- the
    // state restore / a host-external bag edit / the preset strip's own
    // edits all land here; the render + the matcher see the live bag).
    if (bagSurface_) {
        for (int b = 0; b < kBankCount; ++b) {
            for (int k = 0; k < bag::kSlotCount; ++k) {
                double v = 0.0;
                if (bagSurface_->getBagValue(b, k, &v) == Steinberg::kResultOk &&
                    v != bag_[b][k]) {
                    bag_[b][k] = v;
                    changed = true;
                }
            }
        }
    }
    // R45: the live factory-preset match (the PRESET strip's name). The
    // matcher sees HOST-side changes too (an external preset load via the
    // host's browser resolves to the name); a hand edit drops to Custom.
    {
        const int pi = matchFactoryPreset();
        if (pi != presetIndex_) {
            presetIndex_ = pi;
            changed = true;
        }
    }
    if (telemetry_) {
        const uint64_t dirty = telemetry_->consumeDirtyBits();
        if (dirty != 0) changed = true;
        for (int v = 0; v < kMaxVoices; ++v) {
            VoiceTelemetryFrame f{};
            if (telemetry_->getVoiceFrame(v, f.cell) == Steinberg::kResultOk)
                tel_[v] = f;
            voiceDirty_[v] = ((dirty >> (v * 8)) & 0xFFu) != 0;
        }
    }
    firstTick_ = false;
    return changed;
}

void MinimalUiModel::render(UiRenderer& r) const {
    using C = UiRenderer;
    r.clear(C::kColBg);

    // ---- header ----------------------------------------------------------
    r.text(16, 9, "PITCHLAB", C::kColText, 2);
    r.text(122, 16, "HARMONIZER", C::kColDim);
    if (variantLabel_ && *variantLabel_)
        r.textRight(kByTextRight, kVarTextY, variantLabel_, C::kColDim);
    const bool bypass = plain_[kBypass] > 0.5;
    r.disc(kByLedX, kByLedY, kByLedR, bypass ? C::kColRed : C::kColGreen);
    r.textRight(kByTextRight, kByTextY, "BYPASS", bypass ? C::kColRed : C::kColDim);
    r.hline(16, kHdrRuleY, 752, C::kColLine);

    // ---- preset strip (R45) -----------------------------------------------
    // The user's "Preset kezelést sehol nem látom" answered IN the editor:
    // [<] PRESET NAME [>] -- the 28 factory programs (the same table the
    // shipped .vstpreset pack carries), the live name ("Custom" when the
    // surface matches no program), and the program index.
    r.rect(16, kPstStripY, 752, kPstStripH, C::kColPanel);
    r.frame(16, kPstStripY, 752, kPstStripH, C::kColLine);
    r.text(24, kPstLabelY, "PRESET", C::kColDim);
    {
        // the [<] button: a 22x22 box with a left chevron
        r.rect(kPstPrevX, kPstBtnY, kPstBtnW, kPstBtnH, C::kColPanelHi);
        r.frame(kPstPrevX, kPstBtnY, kPstBtnW, kPstBtnH, C::kColLine);
        r.text(kPstPrevX + 7, kPstBtnY + 6, "<", C::kColText, 1);
        // the [>] button: the right chevron
        r.rect(kPstNextX, kPstBtnY, kPstBtnW, kPstBtnH, C::kColPanelHi);
        r.frame(kPstNextX, kPstBtnY, kPstBtnW, kPstBtnH, C::kColLine);
        r.text(kPstNextX + 6, kPstBtnY + 6, ">", C::kColText, 1);
        // the live name (accent when a factory program is active, dim
        // "Custom" otherwise) + the index
        if (presetIndex_ >= 0) {
            r.text(kPstNameX, kPstNameY, kFactoryPresets[presetIndex_].name,
                   C::kColAccent);
            char idx[24];
            std::snprintf(idx, sizeof(idx), "%d/%d", presetIndex_ + 1,
                          kFactoryPresetCount);
            r.text(kPstIdxX, kPstIdxY, idx, C::kColDim);
        } else {
            r.text(kPstNameX, kPstNameY, "Custom", C::kColDim);
            r.text(kPstIdxX, kPstIdxY, "--", C::kColFaint);
        }
    }

    // ---- global panel ----------------------------------------------------
    r.rect(kPanelAX, kPanelAY, kPanelAW, kPanelAH, C::kColPanel);
    r.frame(kPanelAX, kPanelAY, kPanelAW, kPanelAH, C::kColLine);

    char buf[48];
    // Pitch (row A).
    r.text(kSliderX, kRowALabelY, "PITCH", C::kColDim);
    // R58: THE PITCH'S DESTINATION (the owner's "azoknál hol állítom a
    // pitch értékeket" — answered at the knob's own row): while any
    // motor SINGS, the arrow states WHERE this pitch acts — "-> MOTOR"
    // in the ENGINE-VOICE mode (the motors sing the voices; the core's
    // wet is muted), "-> CORE + MOTOR" in the additive chain (the core
    // and the enabled engines both carry it). The default (no motor
    // singing) draws nothing — the core alone is the obvious case.
    {
        const bool master = plain_[kBankMaster] > 0.5;
        bool anySinging = false;
        for (int b = 0; b < kBankCount && !anySinging; ++b)
            anySinging = master && plain_[bankEnableId(b)] > 0.5;
        if (anySinging)
            r.text(58, kRowALabelY, evMode_ != 0 ? "-> MOTOR" : "-> CORE + MOTOR",
                   C::kColAccent);
    }
    std::snprintf(buf, sizeof(buf), "%+.2f st", plain_[kPitch]);
    r.textRight(kSliderX + kSliderW, kRowALabelY, buf, C::kColAccent);
    drawSlider(r, R{kSliderX, kRowATrackY, kSliderW, kSliderH},
               normalizedFromPlain(kPitch, plain_[kPitch]), true, false);
    // Voices stepper (row A).
    r.text(kVoMinusX + kVoBoxW + 8, kRowALabelY, "VOICES", C::kColDim);
    r.frame(kVoMinusX, kVoBoxY, kVoBoxW, kVoBoxH, C::kColLine);
    r.textCenter(kVoMinusX + kVoBoxW / 2, kVoBoxY + 4, "-", C::kColDim);
    r.frame(kVoPlusX, kVoBoxY, kVoBoxW, kVoBoxH, C::kColLine);
    r.textCenter(kVoPlusX + kVoBoxW / 2, kVoBoxY + 4, "+", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%d",
                  static_cast<int>(plain_[kVoices] + 0.5));
    r.textCenter((kVoMinusX + kVoBoxW + kVoPlusX) / 2, kVoBoxY + 4, buf,
                 C::kColAccent);
    // Harmony map toggle (row A).
    r.text(kHmX, kRowALabelY, "HARMONY MAP", C::kColDim);
    const bool harm = plain_[kSpread] > 0.5;
    r.rect(kHmX, kVoBoxY, kVoBoxW, kVoBoxH, harm ? C::kColAccentDim : C::kColPanelHi);
    r.frame(kHmX, kVoBoxY, kVoBoxW, kVoBoxH, C::kColLine);
    r.text(kHmX + kVoBoxW + 8, kVoBoxY + 4, harm ? "ON" : "OFF",
           harm ? C::kColAccent : C::kColDim);
    // Feedback (row B).
    r.text(kSliderX, kRowBLabelY, "FEEDBACK", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%.2f", plain_[kFeedback]);
    r.textRight(kSliderX + kSliderW, kRowBLabelY, buf, C::kColAccent);
    drawSlider(r, R{kSliderX, kRowBTrackY, kSliderW, kSliderH},
               normalizedFromPlain(kFeedback, plain_[kFeedback]), false, false);
    // Mix (row B).
    r.text(kMixX, kRowBLabelY, "MIX", C::kColDim);
    // R58: THE MIX'S MOTOR MARK (the R57 macro's own explanation — the
    // owner's screenshot shows MIX 0.00 with no hint WHY): in the
    // ENGINE-VOICE mode the switch's macro set the core's wet to 0 (the
    // engines ARE the wet); the "(MOTOR)" mark at the value states the
    // cause in place. Pulling the knob up re-blends the core (the
    // additive character's survival -- the R57 law).
    if (evMode_ != 0) r.text(kMixX + 32, kRowBLabelY, "(MOTOR)", C::kColFaint);
    std::snprintf(buf, sizeof(buf), "%.2f", plain_[kWetDry]);
    r.textRight(kMixX + kMixW, kRowBLabelY, buf, C::kColAccent);
    drawSlider(r, R{kMixX, kRowBTrackY, kMixW, kSliderH},
               normalizedFromPlain(kWetDry, plain_[kWetDry]), false, false);
    // Stereo width (row B, right; R34).
    r.text(kWidthX, kRowBLabelY, "WIDTH", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%d%%",
                  static_cast<int>(plain_[kStereoWidth] * 100.0 + 0.5));
    r.textRight(kWidthX + kWidthW, kRowBLabelY, buf, C::kColAccent);
    drawSlider(r, R{kWidthX, kRowBTrackY, kWidthW, kSliderH},
               normalizedFromPlain(kStereoWidth, plain_[kStereoWidth]), false,
               false);

    // ---- low end panel (R35: the sub + bass-harmonics section) -----------
    r.rect(16, kLePanelY, 752, kLePanelH, C::kColPanel);
    r.frame(16, kLePanelY, 752, kLePanelH, C::kColLine);
    r.textRight(760, kLeRowCLabelY, "LOW END", C::kColText);
    // Row C: the SUB section.
    const bool subOn = plain_[kSubEnable] > 0.5;
    r.text(kLeTglX, kLeRowCLabelY, "SUB", C::kColDim);
    r.rect(kLeTglX, kLeRowCBoxY, kVoBoxW, kVoBoxH,
           subOn ? C::kColAccentDim : C::kColPanelHi);
    r.frame(kLeTglX, kLeRowCBoxY, kVoBoxW, kVoBoxH, C::kColLine);
    r.text(kLeTglX + kVoBoxW + 8, kLeRowCBoxY + 4, subOn ? "ON" : "OFF",
           subOn ? C::kColAccent : C::kColDim);
    r.text(kLeLvlX, kLeRowCLabelY, "LEVEL", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%+.1fdB", plain_[kSubLevel]);
    r.textRight(kLeLvlX + kLeLvlW, kLeRowCLabelY, buf, C::kColAccent);
    drawSlider(r, R{kLeLvlX, kLeRowCTrackY, kLeLvlW, kSliderH},
               normalizedFromPlain(kSubLevel, plain_[kSubLevel]), false, !subOn);
    r.text(kLeOctX, kLeRowCLabelY, "OCTAVES", C::kColDim);
    const bool oct2 = plain_[kSubOctaves] >= 1.5;
    r.rect(kLeOctX, kLeRowCBoxY, kVoBoxW, kVoBoxH,
           oct2 ? C::kColAccentDim : C::kColPanelHi);
    r.frame(kLeOctX, kLeRowCBoxY, kVoBoxW, kVoBoxH, C::kColLine);
    r.text(kLeOctX + kVoBoxW + 8, kLeRowCBoxY + 4, oct2 ? "2" : "1",
           oct2 ? C::kColAccent : C::kColDim);
    r.text(kLeLoX, kLeRowCLabelY, "RANGE", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%d",
                  static_cast<int>(plain_[kSubRangeLo] + 0.5));
    r.textCenter(kLeLoX + kLeFieldW / 2, kLeRowCTrackY + 3, buf,
                 subOn ? C::kColText : C::kColFaint);
    r.text(kLeLoX + kLeFieldW + 3, kLeRowCTrackY + 3, "-", C::kColFaint);
    std::snprintf(buf, sizeof(buf), "%d",
                  static_cast<int>(plain_[kSubRangeHi] + 0.5));
    r.textCenter(kLeHiX + kLeFieldW / 2, kLeRowCTrackY + 3, buf,
                 subOn ? C::kColText : C::kColFaint);
    r.text(kLeHiX + kLeFieldW + 6, kLeRowCTrackY + 3, "Hz", C::kColFaint);
    // Row D: the HARMONICS section.
    const bool harmOn = plain_[kHarmEnable] > 0.5;
    r.text(kLeTglX, kLeRowDLabelY, "HARMONICS", C::kColDim);
    r.rect(kLeTglX, kLeRowDBoxY, kVoBoxW, kVoBoxH,
           harmOn ? C::kColAccentDim : C::kColPanelHi);
    r.frame(kLeTglX, kLeRowDBoxY, kVoBoxW, kVoBoxH, C::kColLine);
    r.text(kLeTglX + kVoBoxW + 8, kLeRowDBoxY + 4, harmOn ? "ON" : "OFF",
           harmOn ? C::kColAccent : C::kColDim);
    r.text(kLeLvlX, kLeRowDLabelY, "LEVEL", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%+.1fdB", plain_[kHarmLevel]);
    r.textRight(kLeLvlX + kLeLvlW, kLeRowDLabelY, buf, C::kColAccent);
    drawSlider(r, R{kLeLvlX, kLeRowDTrackY, kLeLvlW, kSliderH},
               normalizedFromPlain(kHarmLevel, plain_[kHarmLevel]), false,
               !harmOn);
    r.text(kLeShapeX, kLeRowDLabelY, "SHAPE", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%d%%",
                  static_cast<int>(plain_[kHarmShape] * 100.0 + 0.5));
    r.textRight(kLeShapeX + kLeShapeW, kLeRowDLabelY, buf, C::kColAccent);
    drawSlider(r, R{kLeShapeX, kLeRowDTrackY, kLeShapeW, kSliderH},
               normalizedFromPlain(kHarmShape, plain_[kHarmShape]), false,
               !harmOn);
    r.text(kLeDuckX, kLeRowDLabelY, "LOW DUCK", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%d%%",
                  static_cast<int>(plain_[kLowDuck] * 100.0 + 0.5));
    r.textRight(kLeDuckX + kLeDuckW, kLeRowDLabelY, buf, C::kColAccent);
    drawSlider(r, R{kLeDuckX, kLeRowDTrackY, kLeDuckW, kSliderH},
               normalizedFromPlain(kLowDuck, plain_[kLowDuck]), false, !harmOn);
    r.text(kLeXoverX, kLeRowDLabelY, "XOVER", C::kColDim);
    std::snprintf(buf, sizeof(buf), "%d",
                  static_cast<int>(plain_[kLowXover] + 0.5));
    r.textCenter(kLeXoverX + kLeFieldW / 2, kLeRowDTrackY + 3, buf,
                 harmOn ? C::kColText : C::kColFaint);
    r.text(kLeXoverX + kLeFieldW + 6, kLeRowDTrackY + 3, "Hz", C::kColFaint);
    // R38: the solo cycler (OFF -> SUB -> HARM -> BOTH). Highlighted when
    // active; the box mirrors the octaves toggle's geometry.
    r.text(kLeSoloX, kLeRowDLabelY, "SOLO", C::kColDim);
    {
        const int solo = static_cast<int>(plain_[kLowSolo] + 0.5) & 3;
        static const char* kSoloNames[4] = {"OFF", "SUB", "HARM", "BOTH"};
        r.rect(kLeSoloX, kLeRowDBoxY, kVoBoxW, kVoBoxH,
               solo > 0 ? C::kColAccentDim : C::kColPanelHi);
        r.frame(kLeSoloX, kLeRowDBoxY, kVoBoxW, kVoBoxH, C::kColLine);
        r.text(kLeSoloX + kVoBoxW + 6, kLeRowDBoxY + 4, kSoloNames[solo],
               solo > 0 ? C::kColAccent : C::kColDim);
    }
    // Row E (R37, the audit's F7a): the STATUS row -- the range-window
    // indicator, computed view-side from the reference voice's live
    // telemetry (id 7 carries the SAME engine-level f0 the stage consumes
    // via the id-7 law; id 11 is the confidence analogue of the telemetry
    // panel's bar) and the panel's own parameters. It mirrors the stage's
    // RANGE gates exactly (low_end.cpp: subF = f0/2^oct in [lo,hi]; harm:
    // f0 <= xover) so the user can SEE why a section generates or not --
    // "the user cannot see that from the plugin" made visible. It does
    // NOT mirror the stage's internal gate slewing / envelope state (the
    // indicator is the window law; those need the section ON and audio
    // flowing). Fixed x-advances keep the layout deterministic.
    {
        constexpr int kLeStatusY = 268;  // R45: +32 px (the PRESET strip)
        int x = kLeTglX;
        r.text(x, kLeStatusY, "STATUS", C::kColFaint);
        x += r.textWidth("STATUS") + 10;
        const double cents = tel_[0].cell[kTelCentsFromC4];
        const bool hasF0 = cents > -60000.0;  // not the -65535 sentinel
        const double f0Hz =
            hasF0 ? 261.6255653006 * std::pow(2.0, cents / 1200.0) : 0.0;
        if (hasF0) {
            std::snprintf(buf, sizeof(buf), "f0 %.1f Hz", f0Hz);
            r.text(x, kLeStatusY, buf, C::kColText);
        } else {
            r.text(x, kLeStatusY, "f0 --", C::kColFaint);
        }
        x += r.textWidth("f0 0000.0 Hz") + 12;
        // The confidence REFERENCE value: id 11 = periodicity x state
        // weight (the telemetry panel's bar). The stage's actual gate
        // input is the RAW periodicity (1 - cmndf_min) -- NOT in the
        // frozen id space -- so this segment deliberately carries NO
        // green/red semantics (id 11 < 0.80 does NOT imply the stage's
        // gate closed; the weight is 0.5 while merely locking).
        std::snprintf(buf, sizeof(buf), "conf %.2f",
                      tel_[0].cell[kTelConfidence]);
        r.text(x, kLeStatusY, buf, C::kColDim);
        x += r.textWidth("conf 0.00") + 12;
        // The SUB window: subF = f0 / 2^octaves must sit in [lo, hi].
        if (subOn && hasF0) {
            const int div = (plain_[kSubOctaves] >= 1.5) ? 4 : 2;
            const double subF = f0Hz / div;
            const double lo = plain_[kSubRangeLo], hi = plain_[kSubRangeHi];
            if (subF >= lo && subF <= hi) {
                std::snprintf(buf, sizeof(buf), "SUB %.1f Hz", subF);
                r.text(x, kLeStatusY, buf, C::kColGreen);
            } else {
                std::snprintf(buf, sizeof(buf), "SUB off (%.1f %s %.0f)",
                              subF, subF < lo ? "<" : ">",
                              subF < lo ? lo : hi);
                r.text(x, kLeStatusY, buf, C::kColRed);
            }
        } else {
            r.text(x, kLeStatusY, subOn ? "SUB --" : "SUB off", C::kColFaint);
        }
        x += r.textWidth("SUB off (00.0 < 000)") + 12;
        // The HARM window: f0 must sit at or below the crossover.
        if (harmOn && hasF0) {
            const double xo = plain_[kLowXover];
            if (f0Hz <= xo) {
                r.text(x, kLeStatusY, "HARM on", C::kColGreen);
            } else {
                std::snprintf(buf, sizeof(buf), "HARM off (%.1f > %.0f)",
                              f0Hz, xo);
                r.text(x, kLeStatusY, buf, C::kColRed);
            }
        } else {
            r.text(x, kLeStatusY, harmOn ? "HARM --" : "HARM off",
                   C::kColFaint);
        }
    }

    // ---- chord panel (R42: the Chord Architecture I) ---------------------
    r.rect(16, kChPanelY, 752, kChPanelH, C::kColPanel);
    r.frame(16, kChPanelY, 752, kChPanelH, C::kColLine);
    r.textRight(760, kChRowLabelY, "CHORD", C::kColText);
    {
        const int mode = static_cast<int>(plain_[kChordMode] + 0.5);
        const bool chordOn = mode > 0;
        const bool isRandom = mode >= 14;
        // The mode cycler (box + the mode name -- the solo-cycler pattern).
        r.text(kChModeX, kChRowLabelY, "MODE", C::kColDim);
        r.rect(kChModeX, kChRowBoxY, kVoBoxW, kVoBoxH,
               chordOn ? C::kColAccentDim : C::kColPanelHi);
        r.frame(kChModeX, kChRowBoxY, kVoBoxW, kVoBoxH, C::kColLine);
        r.text(kChModeNameX, kChRowBoxY + 4, chord::chordModeName(mode),
               chordOn ? C::kColAccent : C::kColDim);
        // The recipe's singer/tone census (R44: the choir layout -- "12
        // voices - 7 tones" teaches the sectional doubling; the recipe is
        // deterministic and pure; the render may consult the module
        // directly).
        if (chordOn) {
            const chord::ChordRecipe rec = chord::chordRecipe(
                mode, static_cast<uint32_t>(plain_[kChordSeed] + 0.5) %
                          chord::kSeedRange);
            std::snprintf(buf, sizeof(buf), "%d voices - %d tones",
                          rec.nActive, chord::recipeToneCount(rec));
            r.text(kChModeNameX + 200, kChRowBoxY + 4, buf, C::kColText);
        }
        // The seed value field (the range-field pattern; dimmed unless in
        // Random mode -- the seed is inert in the fixed presets).
        r.text(kChSeedX, kChRowLabelY, "SEED", C::kColDim);
        r.frame(kChSeedX, kChRowFieldY, kChSeedW, kLeFieldH, C::kColLine);
        std::snprintf(buf, sizeof(buf), "%04d",
                      static_cast<int>(plain_[kChordSeed] + 0.5));
        r.textCenter(kChSeedX + kChSeedW / 2, kChRowFieldY + 3, buf,
                     isRandom ? C::kColAccent : C::kColDim);
        // The R button (highlighted in Random mode).
        r.text(kChRndX, kChRowLabelY, "RANDOM", C::kColDim);
        r.rect(kChRndX, kChRowBoxY, kChRndW, kChRndH,
               isRandom ? C::kColAccentDim : C::kColPanelHi);
        r.frame(kChRndX, kChRowBoxY, kChRndW, kChRndH, C::kColLine);
        r.textCenter(kChRndX + kChRndW / 2, kChRowBoxY + 7, "R",
                     C::kColAccent);
        // R43 row 2: the dynamic layer's three value fields. MOTION /
        // DRIFT are chord-gated (dimmed at mode Off -- they are inert
        // there); PAN is a voice-layer law (always live).
        const bool dynLive = chordOn;
        r.text(kChMotionX, kChRow2LabelY, "MOTION", C::kColDim);
        r.frame(kChMotionX, kChRow2FieldY, kChDynFieldW, kLeFieldH,
               C::kColLine);
        std::snprintf(buf, sizeof(buf), "%+.2f", plain_[kChordMotion]);
        r.textCenter(kChMotionX + kChDynFieldW / 2, kChRow2FieldY + 3, buf,
                     (dynLive && plain_[kChordMotion] != 0.0) ? C::kColAccent
                                                             : C::kColDim);
        r.text(kChDriftX, kChRow2LabelY, "DRIFT", C::kColDim);
        r.frame(kChDriftX, kChRow2FieldY, kChDynFieldW, kLeFieldH,
               C::kColLine);
        std::snprintf(buf, sizeof(buf), "%.2f", plain_[kChordDrift]);
        r.textCenter(kChDriftX + kChDynFieldW / 2, kChRow2FieldY + 3, buf,
                     (dynLive && plain_[kChordDrift] > 0.0) ? C::kColAccent
                                                          : C::kColDim);
        r.text(kChPanX, kChRow2LabelY, "SPREAD", C::kColDim);
        r.frame(kChPanX, kChRow2FieldY, kChDynFieldW, kLeFieldH, C::kColLine);
        std::snprintf(buf, sizeof(buf), "%.2f", plain_[kChordPan]);
        r.textCenter(kChPanX + kChDynFieldW / 2, kChRow2FieldY + 3, buf,
                     plain_[kChordPan] > 0.0 ? C::kColAccent : C::kColDim);
        // R48 row 3: the MORPH row. The live chord is the A side; the
        // TARGET is the B side; the AMOUNT walks the whole stage picture
        // between them (every voice glides to its seat, the lateness and
        // stage positions travel, the gains crossfade at equal power).
        // The row dims at chord Off (the morph is a chord-layer law); the
        // target seed dims unless the target is Random (the seed's own
        // law); the AMOUNT highlights when live (> 0 with a target).
        {
            const int tmode = static_cast<int>(plain_[kMorphMode] + 0.5);
            const bool targetOn = tmode > 0;
            const bool morphLive = chordOn && targetOn &&
                                   plain_[kMorphAmount] > 0.0;
            const uint32_t rowDim = chordOn ? C::kColDim : C::kColFaint;
            r.text(kChTargetX, kChRow3LabelY, "MORPH", rowDim);
            r.rect(kChTargetX, kChRow3FieldY, kVoBoxW, kVoBoxH,
                   targetOn ? C::kColAccentDim : C::kColPanelHi);
            r.frame(kChTargetX, kChRow3FieldY, kVoBoxW, kVoBoxH,
                    C::kColLine);
            r.text(kChTargetNameX, kChRow3FieldY + 4,
                   targetOn ? chord::chordModeName(tmode) : "none",
                   morphLive ? C::kColAccent
                             : (targetOn && chordOn ? C::kColDim
                                                    : C::kColFaint));
            // the target seed field (dimmed unless the target is Random)
            r.text(kChTargetSeedX, kChRow3LabelY, "T-SEED", rowDim);
            r.frame(kChTargetSeedX, kChRow3FieldY, kChSeedW, kLeFieldH,
                    C::kColLine);
            std::snprintf(buf, sizeof(buf), "%04d",
                          static_cast<int>(plain_[kMorphSeed] + 0.5));
            r.textCenter(kChTargetSeedX + kChSeedW / 2, kChRow3FieldY + 3,
                         buf, (morphLive && tmode >= 14) ? C::kColAccent
                                                         : rowDim);
            // the AMOUNT field (the knob itself)
            r.text(kChAmountX, kChRow3LabelY, "AMOUNT", rowDim);
            r.frame(kChAmountX, kChRow3FieldY, kChDynFieldW, kLeFieldH,
                    C::kColLine);
            std::snprintf(buf, sizeof(buf), "%.2f", plain_[kMorphAmount]);
            r.textCenter(kChAmountX + kChDynFieldW / 2, kChRow3FieldY + 3,
                         buf, morphLive ? C::kColAccent : rowDim);
            // the live morph census: the morphed recipe's own voice/tone
            // count (the union stage -- the honest "who is singing now")
            if (morphLive) {
                const chord::ChordRecipe ra = chord::chordRecipe(
                    mode,
                    static_cast<uint32_t>(plain_[kChordSeed] + 0.5) %
                        chord::kSeedRange);
                const chord::ChordRecipe rb = chord::chordRecipe(
                    tmode,
                    static_cast<uint32_t>(plain_[kMorphSeed] + 0.5) %
                        chord::kSeedRange);
                const chord::ChordRecipe rm = chord::morphRecipe(
                    ra, rb, plain_[kMorphAmount]);
                std::snprintf(buf, sizeof(buf), "-> %d voices - %d tones",
                              rm.nActive, chord::recipeToneCount(rm));
                r.text(kChAmountX + kChDynFieldW + 16, kChRow3FieldY + 3,
                       buf, C::kColText);
            }
        }
        // R49 row 4: the WANDER row -- the section-wandering stage, the
        // choir's spatial breath (the recorded fourth stage of the Chord
        // Architecture). The row dims at chord Off (the wander is a
        // chord-layer law); the AMOUNT highlights when live (> 0). The
        // census shows the LAW'S CEILINGS at the current knob (the walk
        // itself is time-dependent -- the audio thread's clock owns it;
        // the UI states what the knob currently does, the honest
        // time-independent surface).
        {
            const bool wanderLive =
                chordOn && plain_[kChordWander] > 0.0;
            const uint32_t rowDim = chordOn ? C::kColDim : C::kColFaint;
            r.text(kChWanderX, kChRow4LabelY, "WANDER", rowDim);
            r.frame(kChWanderX, kChRow4FieldY, kChDynFieldW, kLeFieldH,
                    C::kColLine);
            std::snprintf(buf, sizeof(buf), "%.2f", plain_[kChordWander]);
            r.textCenter(kChWanderX + kChDynFieldW / 2, kChRow4FieldY + 3,
                         buf, wanderLive ? C::kColAccent : rowDim);
            if (wanderLive) {
                // the live walk census: the law's ceilings at the current
                // amount (a seat travels +-0.55, a doubler's trail +-12 ms,
                // both clamped -- never past a hard side, never out of the
                // section band)
                std::snprintf(buf, sizeof(buf),
                              "-> the sections walk +-%.2f · the trails +-%.1f ms",
                              0.55 * plain_[kChordWander],
                              12.0 * plain_[kChordWander]);
                r.text(kChWanderX + kChDynFieldW + 16, kChRow4FieldY + 3,
                       buf, C::kColText);
            }
        }
        // The state line: the precedence law, made visible. R47:
        // the PAN field is retitled SPREAD (it is the stage WIDTH scaler,
        // not a left/right balance) and the per-voice Pan row in the
        // voice panel places each voice (manual: its own position;
        // chord: an offset on the recipe slot). R49: the wander joins
        // the state line (the stage breathes).
        r.text(kChModeX, kChStateY,
               chordOn
                   ? "chord owns the voice layer -- Pitch transposes; "
                     "Motion/Drift ride the recipe, Spread opens the "
                     "stage, Morph walks it toward the target, Wander "
                     "breathes it, the Pan knobs nudge voices V1-V8"
                   : "OFF -- manual voices govern (Transpose, Gain, Pan, "
                     "Mute, Delay, Map); Spread scales the Pan knobs' "
                     "stage",
               C::kColFaint);
    }

    // ---- banks panel (R56: the surface closure) ---------------------------
    // The four generated bank rows: the enable toggle, the engine cycler,
    // the wet MIX bar and the GENERATED bag fields of the row's selected
    // engine (the collector's descriptor-driven pattern: the rows iterate
    // the engine's field table -- one code path for every engine, the
    // geometry generated from the table). The MASTER gate (the single
    // neutrality toggle) rides the title row.
    r.rect(16, kBkPanelY, 752, kBkPanelH, C::kColPanel);
    r.frame(16, kBkPanelY, 752, kBkPanelH, C::kColLine);
    r.text(24, kBkTitleY, "BANKS", C::kColText);
    // R58: THE CHAIN SENTENCE (the owner's "nem egyértelmű mikor melyik
    // motor van bekapcsolva" -- one line at the panel's own title that
    // states WHAT SINGS and WHERE THE PITCH IS SET):
    //   * ENGINE-VOICE ON: the motors sing the voices -- and the PITCH
    //     PANEL is their pitch (the owner's "hol állítom a pitch
    //     értékeket" answered in place; the coherence law's own words:
    //     the same PITCH slider + the same per-voice TRANSPOSE fields
    //     drive the motors).
    //   * additive (MASTER ON, MOTOR OFF): the core sings + the enabled
    //     engines' wet layers ride on top.
    //   * the default (MASTER OFF): the R56 subtitle (the banks are the
    //     inert slots).
    // The admission caps (N/16) moved to the LOAD LINE below (R58's own
    // display -- every capped engine, not just WORLD).
    {
        const bool master = plain_[kBankMaster] > 0.5;
        char engines[80];
        std::size_t en = 0;
        int nSinging = 0;
        for (int b = 0; b < kBankCount; ++b) {
            const int idx = static_cast<int>(plain_[bankEngineId(b)] + 0.5);
            const bool on = master && plain_[bankEnableId(b)] > 0.5 &&
                            idx >= 0 && idx < bag::kEngineCount;
            if (!on) continue;
            ++nSinging;
            const char* nm = bag::kEngineShortNames[idx];
            if (en > 0 && en + 2 < sizeof(engines)) {
                engines[en++] = ' '; engines[en++] = '+'; engines[en] = 0;
            }
            while (*nm && en + 1 < sizeof(engines)) engines[en++] = *nm++;
            engines[en] = 0;
        }
        if (evMode_ != 0) {
            char banner[96];
            if (nSinging > 0)
                std::snprintf(banner, sizeof(banner),
                              "ENGINE-VOICE - %s - the PITCH panel is the motors' pitch",
                              engines);
            else
                std::snprintf(banner, sizeof(banner),
                              "ENGINE-VOICE - (no bank enabled)");
            r.text(kBkSubX, kBkTitleY, banner, C::kColAccent);
        } else if (master && nSinging > 0) {
            char banner[96];
            std::snprintf(banner, sizeof(banner),
                          "ADDITIVE - the core + %s wet layers", engines);
            r.text(kBkSubX, kBkTitleY, banner, C::kColAccent);
        } else if (master) {
            r.text(kBkSubX, kBkTitleY,
                   "ADDITIVE - the banks are armed, none enabled", C::kColDim);
        } else {
            r.text(kBkSubX, kBkTitleY,
                   "the external engine slots -- the frozen core sings on bank "
                   "0's fallback",
                   C::kColFaint);
        }
    }
    // R57: the ENGINE-VOICE switch (the label + the box + the ON/OFF
    // word -- the MASTER gate's own pattern, one row to the left).
    r.text(kEvLblX, kBkTitleY, "MOTOR", C::kColDim);
    {
        const bool on = evMode_ != 0;
        r.rect(kEvBoxX, kEvBoxY, kVoBoxW, kVoBoxH,
               on ? C::kColAccentDim : C::kColPanelHi);
        r.frame(kEvBoxX, kEvBoxY, kVoBoxW, kVoBoxH, C::kColLine);
        r.text(kEvBoxX + kVoBoxW + 8, kEvBoxY + 4,
               on ? "ON" : "OFF", on ? C::kColAccent : C::kColDim);
    }
    r.text(kBkMasterLblX, kBkTitleY, "MASTER", C::kColDim);
    {
        const bool master = plain_[kBankMaster] > 0.5;
        r.rect(kBkMasterBoxX, kBkMasterBoxY, kVoBoxW, kVoBoxH,
               master ? C::kColAccentDim : C::kColPanelHi);
        r.frame(kBkMasterBoxX, kBkMasterBoxY, kVoBoxW, kVoBoxH, C::kColLine);
        r.text(kBkMasterBoxX + kVoBoxW + 8, kBkMasterBoxY + 4,
               master ? "ON" : "OFF", master ? C::kColAccent : C::kColDim);
    }
    for (int b = 0; b < kBankCount; ++b) {
        const int rowY = kBkRow0Y + b * kBkRowDy;
        const int boxY = rowY - kBkBoxDy;
        // the row label
        std::snprintf(buf, sizeof(buf), "B%d", b + 1);
        r.text(24, rowY, buf, C::kColDim);
        // the enable toggle (the host parameter id 68/71/74/77)
        const bool on = plain_[bankEnableId(b)] > 0.5;
        r.rect(kBkEnTglX, boxY, kVoBoxW, kVoBoxH,
               on ? C::kColAccentDim : C::kColPanelHi);
        r.frame(kBkEnTglX, boxY, kVoBoxW, kVoBoxH, C::kColLine);
        r.text(kBkEnTglX + kVoBoxW + 8, boxY + 4, on ? "ON" : "OFF",
               on ? C::kColAccent : C::kColDim);
        // the engine cycler (the registry's stable 0..6 domain)
        int engIdx = static_cast<int>(plain_[bankEngineId(b)] + 0.5);
        if (engIdx < 0) engIdx = 0;
        if (engIdx >= bag::kEngineCount) engIdx = bag::kEngineCount - 1;
        r.rect(kBkEngX, boxY, kVoBoxW, kVoBoxH,
               on ? C::kColAccentDim : C::kColPanelHi);
        r.frame(kBkEngX, boxY, kVoBoxW, kVoBoxH, C::kColLine);
        // R58: THE NAME'S STATE BINDING (the owner's "nem egyértelmű
        // mikor melyik motor van bekapcsolva"): the engine's NAME reads
        // as the motor's own state — ACCENT while SINGING (the bank ON
        // under the MASTER gate: the voice is audible in the chain),
        // DIM while ARMED (the bank ON but the master gate closed — the
        // settings stand, nothing sounds yet), faint while OFF.
        {
            const bool master = plain_[kBankMaster] > 0.5;
            const bool singing = master && on;
            r.text(kBkEngNameX, boxY + 4, bag::kEngineShortNames[engIdx],
                   singing ? C::kColAccent : (on ? C::kColDim : C::kColFaint));
        }
        // the wet MIX bar (the host parameter id 70/73/76/79) + the value
        r.text(kBkMixLblX, rowY, "MIX", C::kColDim);
        std::snprintf(buf, sizeof(buf), "%.2f", plain_[bankMixId(b)]);
        r.textRight(kBkMixBarX + kBkMixBarW, rowY, buf, C::kColAccent);
        drawSlider(r, R{kBkMixBarX, rowY + kBkBarDy, kBkMixBarW, kBkMixBarH},
                   normalizedFromPlain(bankMixId(b), plain_[bankMixId(b)]),
                   false, !on);
        // the GENERATED bag fields of the row's selected engine
        int nFields = 0;
        const int* fields = bag::engineFields(engIdx, &nFields);
        for (int i = 0; i < nFields && i < 2; ++i) {
            const int key = fields[i];
            const bag::SlotDesc& d = bag::kSlotTable[key];
            const int L = kBkFieldX0 + i * kBkFieldDx;
            const double v = bag_[b][key];
            r.text(L, rowY, d.label, C::kColDim);
            char val[24];
            bag::formatSlot(val, sizeof(val), key, v);
            r.text(L + kBkValDx, rowY, val, C::kColAccent);
            // the TAIL slot: the field's unit when declared, else a Real
            // field's 44x6 position bar (the golden frame's own law)
            const char* unit = bag::slotUnit(key);
            if (unit != nullptr && unit[0] != 0) {
                r.text(L + kBkTailDx, rowY, unit, C::kColFaint);
            } else if (d.kind == bag::FieldKind::Real) {
                drawSlider(r, R{L + kBkTailDx, rowY + kBkBarDy, kBkTailW,
                                kBkTailH},
                           bag::slotNorm(key, v), false, !on);
            }
        }
    }

    // R58: THE LOAD LINE (the panel's bottom row — the stutter made
    // VISIBLE): the per-bank admission (the general admission law's
    // N/16 — "no silent fallback") + the LIVE dry-fallback percent and
    // the starvation events of the last poll window (the audible
    // stutter's own meter; 0.00% / 0 is the healthy state's number).
    // The line renders ONLY when a bank is singing (master ON + a bank
    // ON); the default surface stays clean.
    {
        const bool master = plain_[kBankMaster] > 0.5;
        bool anySinging = false;
        for (int b = 0; b < kBankCount && !anySinging; ++b)
            anySinging = master && plain_[bankEnableId(b)] > 0.5;
        if (anySinging) {
            char line[96];
            std::size_t ln = 0;
            for (int b = 0; b < kBankCount; ++b) {
                if (!(master && plain_[bankEnableId(b)] > 0.5)) continue;
                const int idx = static_cast<int>(plain_[bankEngineId(b)] + 0.5);
                if (idx < 0 || idx >= bag::kEngineCount) continue;
                const int admitted = motorAdmitted_[b] > 0 ? motorAdmitted_[b] : 16;
                const int requested = motorRequested_[b] > 0 ? motorRequested_[b] : 16;
                int w = std::snprintf(line + ln, sizeof(line) - ln,
                                      "%s%s %d/%d d%.2f%% s%d",
                                      ln > 0 ? " | " : "",
                                      bag::kEngineShortNames[idx], admitted,
                                      requested, motorDryPct_[b],
                                      motorStarve_[b]);
                if (w < 0) break;
                ln += static_cast<std::size_t>(w);
                if (ln + 8 >= sizeof(line)) break;
            }
            r.text(24, kBkLoadY, "LOAD", C::kColDim);
            r.text(58, kBkLoadY, line, C::kColText);
        }
    }

    // ---- voice panel -----------------------------------------------------
    r.rect(16, kVoicePanelY, 752, kVoicePanelH, C::kColPanel);
    r.frame(16, kVoicePanelY, 752, kVoicePanelH, C::kColLine);
    const int voices = static_cast<int>(plain_[kVoices] + 0.5);
    for (int v = 0; v < kMaxVoices; ++v) {
        const int c = colX(v);
        const bool active = v < voices;
        const uint32_t vText = active ? C::kColText : C::kColFaint;
        const uint32_t vDim = active ? C::kColDim : C::kColFaint;
        std::snprintf(buf, sizeof(buf), "V%d", v + 1);
        r.textCenter(c + kColW / 2, kVoHdrY, buf,
                     active ? C::kColAccent : C::kColFaint);
        r.hline(c, kVoHdrY + 12, kColW, C::kColLine);
        // Transpose field.
        std::snprintf(buf, sizeof(buf), "%+.2f", plain_[voiceOffsetId(v)]);
        r.textCenter(c + kColW / 2, kVoOffY + 3, buf, vText);
        // Gain bar (unity notch in the middle).
        drawSlider(r, R{c + 8, kVoGainY, kColW - 16, kSliderH},
                   normalizedFromPlain(voiceGainId(v), plain_[voiceGainId(v)]),
                   true, !active);
        // R47: the PAN bar (center-anchored; the L/R letters flank it).
        // Double-click = the default 0 = dead center (the SliderAbs law).
        // R57 (the audit #1 visual): the bar + the letters dim while the
        // layer is BIT-DEAD (Spread 0 -- the effective deviation law; the
        // auto-arm on the knob's first touch turns it back on). The bar
        // draws its POSITION verbatim; only the affordance dims.
        const bool panDead = plain_[kChordPan] <= 0.0;
        drawPanBar(r, R{c + 8, kVoPanY, kColW - 16, kSliderH},
                   normalizedFromPlain(voicePanId(v), plain_[voicePanId(v)]),
                   !active || panDead);
        r.text(c, kVoPanY + 2, "L", panDead ? C::kColFaint : vDim);
        r.text(c + kColW - 5, kVoPanY + 2, "R", panDead ? C::kColFaint : vDim);
        // Delay field.
        std::snprintf(buf, sizeof(buf), "%.1fms", plain_[voiceDelayId(v)]);
        r.textCenter(c + kColW / 2, kVoDelayY + 3, buf, vDim);
        // Mute button.
        const bool muted = plain_[voiceMuteId(v)] > 0.5;
        const int mx = c + (kColW - kVoMuteW) / 2;
        if (muted) {
            r.rect(mx, kVoMuteY, kVoMuteW, kVoBoxH, C::kColRed);
            r.textCenter(c + kColW / 2, kVoMuteY + 4, "M", C::kColText);
        } else {
            r.frame(mx, kVoMuteY, kVoMuteW, kVoBoxH, C::kColLine);
            r.textCenter(c + kColW / 2, kVoMuteY + 4, "M", vDim);
        }
    }

    // ---- telemetry panel (the R31 vendor surface, live) ------------------
    r.rect(16, kTelPanelY, 752, kTelPanelH, C::kColPanel);
    r.frame(16, kTelPanelY, 752, kTelPanelH, C::kColLine);
    r.text(24, kTelTitleY, "PITCH TELEMETRY", C::kColText);
    r.text(24 + 15 * 6 + 6, kTelTitleY,
           "- IPitchTelemetry (vendor) - m02 ids 7-13", C::kColDim);
    r.hline(24, kTelRuleY, 736, C::kColLine);
    for (int v = 0; v < kMaxVoices; ++v) {
        const int c = colX(v);
        const bool active = v < voices;
        const double cents = tel_[v].cell[kTelCentsFromC4];
        const double ratio = tel_[v].cell[kTelFreqRatio];
        // "No data" covers BOTH the live-voice no-pitch case (id 7 carries
        // the -65535 sentinel) and the zeroed cells of parked voices / a
        // never-polled engine (all cells 0 -- a tracking voice always has
        // a strictly positive id-8 glide ratio).
        const bool hasPitch = cents > -60000.0 && ratio > 0.0;
        // Activity LED (per-voice dirty-bit consume).
        r.disc(c + 8, kTelHzY + 3, 3,
               (voiceDirty_[v] && active)
                   ? C::kColGreen
                   : (active ? C::kColFaint : C::kColTrack));
        // Hz (derived from id 7's cents-from-C4; the m02 mapping).
        if (hasPitch) {
            const double hz =
                kTelemetryC4Hz * std::pow(2.0, cents / 1200.0);
            std::snprintf(buf, sizeof(buf), "%.1f", hz);
            r.text(c + 18, kTelHzY, buf, active ? C::kColText : C::kColFaint);
            const int wHz = r.textWidth(buf);
            r.text(c + 18 + wHz + 3, kTelHzY, "Hz", C::kColFaint);
        } else {
            r.text(c + 18, kTelHzY, "--", C::kColFaint);
        }
        // Cents (id 7 raw).
        if (hasPitch) {
            std::snprintf(buf, sizeof(buf), "%+.1fc", cents);
            r.text(c + 8, kTelCentsY, buf, active ? C::kColAccent : C::kColFaint);
        } else {
            r.text(c + 8, kTelCentsY, "----", C::kColFaint);
        }
        // Confidence micro-bar (id 11, the labelled PitchLab analogue).
        double conf = tel_[v].cell[kTelConfidence];
        if (!(conf >= 0.0)) conf = 0.0;
        if (conf > 1.0) conf = 1.0;
        drawBar(r, R{c + 8, kTelConfY, kColW - 16, 6}, conf, !active);
        // Glide ratio (id 8; the per-voice shift ratio).
        if (hasPitch) {
            std::snprintf(buf, sizeof(buf), "x%.4f", ratio);
            r.text(c + 8, kTelRatioY, buf, active ? C::kColDim : C::kColFaint);
        } else {
            r.text(c + 8, kTelRatioY, "-----", C::kColFaint);
        }
    }

    // ---- footer ----------------------------------------------------------
    r.hline(16, kFtrRuleY, 752, C::kColLine);
    r.text(16, kFtrTextY, "PITCHLAB MINIMAL EDITOR", C::kColFaint);
    r.textRight(kByTextRight, kFtrTextY, "R49 - FIXED 784x776", C::kColFaint);
}

//==========================================================================
// MinimalView -- construction
//==========================================================================

namespace {
/// R56: the processor's own IBagSurface (the vendor interface -- the same
/// object as the owner, answered through queryInterface). NON-OWNING:
/// queryInterface addRef'd, release() nets it out immediately -- the
/// processor outlives the view it created (the exact owner/telemetry
/// contract createView itself uses: `new MinimalView(this, this)`).
IBagSurface* queryBagSurface(Steinberg::Vst::EditController* owner) {
    IBagSurface* bag = nullptr;
    if (owner != nullptr) {
        owner->queryInterface(IBagSurface::iid, reinterpret_cast<void**>(&bag));
        if (bag != nullptr) bag->release();  // net the queryInterface ref
    }
    return bag;
}

/// R57: the processor's own IEngineVoiceControl (the same non-owning
/// queryInterface net-out pattern as the bag above -- the processor
/// outlives the view it created).
IEngineVoiceControl* queryEngineVoice(Steinberg::Vst::EditController* owner) {
    IEngineVoiceControl* evc = nullptr;
    if (owner != nullptr) {
        owner->queryInterface(IEngineVoiceControl::iid,
                              reinterpret_cast<void**>(&evc));
        if (evc != nullptr) evc->release();  // net the queryInterface ref
    }
    return evc;
}

/// R58: the processor's own IMotorLoad (the same non-owning
/// queryInterface net-out pattern -- the processor outlives the view).
IMotorLoad* queryMotorLoad(Steinberg::Vst::EditController* owner) {
    IMotorLoad* ml = nullptr;
    if (owner != nullptr) {
        owner->queryInterface(IMotorLoad::iid, reinterpret_cast<void**>(&ml));
        if (ml != nullptr) ml->release();  // net the queryInterface ref
    }
    return ml;
}
}  // namespace

MinimalView::MinimalView(EditController* owner, IPitchTelemetry* telemetry)
    : model_(owner, telemetry, build::kPluginDisplayName,
             queryBagSurface(owner), queryEngineVoice(owner),
             queryMotorLoad(owner)) {
    pixels_.assign(static_cast<size_t>(MinimalUiModel::kWidth) *
                       MinimalUiModel::kHeight,
                   0x0017191Du);
    target_ = pixels_.data();
}

MinimalView::~MinimalView() {
    // Defensive: a host that forgot removed() must not leave OS resources
    // behind (the VST3 lifecycle requires removed() before release()).
    if (attached_) removed();
}

//--------------------------------------------------------------------------
// IPlugView
//--------------------------------------------------------------------------

tresult PLUGIN_API MinimalView::isPlatformTypeSupported(const Steinberg::FIDString platformType) {
    if (!platformType) return Steinberg::kResultFalse;
#if defined(__linux__)
    if (std::strcmp(platformType, Steinberg::kPlatformTypeX11EmbedWindowID) == 0)
        return Steinberg::kResultTrue;
#elif defined(_WIN32)
    if (std::strcmp(platformType, Steinberg::kPlatformTypeHWND) == 0)
        return Steinberg::kResultTrue;
#endif
    return Steinberg::kResultFalse;
}

tresult PLUGIN_API MinimalView::getSize(Steinberg::ViewRect* size) {
    if (!size) return Steinberg::kResultFalse;
    size->left = 0;
    size->top = 0;
    size->right = MinimalUiModel::kWidth;
    size->bottom = MinimalUiModel::kHeight;
    return Steinberg::kResultOk;
}

tresult PLUGIN_API MinimalView::onSize(Steinberg::ViewRect* newSize) {
    // Fixed-size view: acknowledge, keep the documented size (canResize is
    // kResultFalse; compliant hosts never resize).
    (void)newSize;
    return attached_ ? Steinberg::kResultTrue : Steinberg::kResultFalse;
}

tresult PLUGIN_API MinimalView::canResize() { return Steinberg::kResultFalse; }

tresult PLUGIN_API MinimalView::checkSizeConstraint(Steinberg::ViewRect* rect) {
    if (!rect) return Steinberg::kResultFalse;
    rect->right = rect->left + MinimalUiModel::kWidth;
    rect->bottom = rect->top + MinimalUiModel::kHeight;
    return Steinberg::kResultTrue;
}

tresult PLUGIN_API MinimalView::onWheel(float) { return Steinberg::kResultFalse; }
tresult PLUGIN_API MinimalView::onKeyDown(Steinberg::char16, Steinberg::int16,
                                          Steinberg::int16) {
    return Steinberg::kResultFalse;
}
tresult PLUGIN_API MinimalView::onKeyUp(Steinberg::char16, Steinberg::int16,
                                        Steinberg::int16) {
    return Steinberg::kResultFalse;
}
tresult PLUGIN_API MinimalView::onFocus(TBool) { return Steinberg::kResultFalse; }

tresult PLUGIN_API MinimalView::setFrame(Steinberg::IPlugFrame* frame) {
    plugFrame_ = frame;
    return Steinberg::kResultOk;
}

void MinimalView::drawOnce(bool force) {
    const bool changed = model_.tick();
    if (!(changed || force)) return;
    UiRenderer r(target_, MinimalUiModel::kWidth, MinimalUiModel::kHeight);
    model_.render(r);
#if defined(__linux__)
    if (attached_) x11Blit();
#elif defined(_WIN32)
    if (attached_ && w_.hwnd) InvalidateRect((HWND)w_.hwnd, nullptr, FALSE);
#endif
}

#if defined(__linux__)

//==========================================================================
// The X11 layer (all calls on the host UI thread via IRunLoop callbacks)
//==========================================================================

namespace {
/// Permissive X11 error handler while our window exists: a host tearing the
/// parent down between our operations can produce async BadWindow errors;
/// a GUI plugin must not kill the host process over them (the same policy
/// every X11 GUI toolkit installs).
int x11PermissiveErrorHandler(Display*, XErrorEvent*) { return 0; }
}  // namespace

bool MinimalView::x11Create(unsigned long parentXid) {
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) return false;
    XSetErrorHandler(&x11PermissiveErrorHandler);
    x_.dpy = dpy;
    x_.parent = parentXid;
    const int screen = DefaultScreen(dpy);
    const unsigned long bg =
        0x0017191Dul & static_cast<unsigned long>(AllPlanes);
    x_.child = XCreateSimpleWindow(dpy, parentXid, 0, 0,
                                   MinimalUiModel::kWidth,
                                   MinimalUiModel::kHeight, 0,
                                   BlackPixel(dpy, screen), bg);
    if (!x_.child) {
        XCloseDisplay(dpy);
        x_.dpy = nullptr;
        return false;
    }
    XSelectInput(dpy, x_.child,
                 ExposureMask | StructureNotifyMask | ButtonPressMask |
                     ButtonReleaseMask | ButtonMotionMask);
    x_.gc = XCreateGC(dpy, x_.child, 0, nullptr);
    Visual* vis = DefaultVisual(dpy, screen);
    const int depth = DefaultDepth(dpy, screen);
    x_.img = XCreateImage(dpy, vis, depth, ZPixmap, 0,
                          reinterpret_cast<char*>(pixels_.data()),
                          MinimalUiModel::kWidth, MinimalUiModel::kHeight, 32,
                          MinimalUiModel::kWidth * 4);
    if (!x_.img) {
        XFreeGC(dpy, (GC)x_.gc);
        XDestroyWindow(dpy, x_.child);
        XCloseDisplay(dpy);
        std::memset(&x_, 0, sizeof(x_));
        return false;
    }
    XMapWindow(dpy, x_.child);
    return true;
}

void MinimalView::x11PumpEvents() {
    Display* dpy = static_cast<Display*>(x_.dpy);
    if (!dpy || x_.dead) return;
    while (XPending(dpy) > 0) {
        XEvent ev;
        XNextEvent(dpy, &ev);
        if (ev.type == Expose && ev.xexpose.window == x_.child &&
            ev.xexpose.count == 0) {
            x11Blit();
        } else if (ev.type == ButtonPress && ev.xbutton.button == Button1) {
            // Grab so the drag keeps delivering motion even outside the
            // child window; confine to the child.
            XGrabPointer(dpy, x_.child, False,
                         ButtonMotionMask | ButtonReleaseMask, GrabModeAsync,
                         GrabModeAsync, x_.child, None, CurrentTime);
            model_.press(ev.xbutton.x, ev.xbutton.y);
        } else if (ev.type == MotionNotify) {
            model_.dragTo(ev.xmotion.x, ev.xmotion.y);
        } else if (ev.type == ButtonRelease && ev.xbutton.button == Button1) {
            XUngrabPointer(dpy, CurrentTime);
            model_.release(ev.xbutton.x, ev.xbutton.y);
        } else if (ev.type == DestroyNotify &&
                   ev.xdestroywindow.window == x_.child) {
            x_.dead = true;  // the host tore the parent down; removed() next
            return;
        }
    }
}

void MinimalView::x11Blit() {
    Display* dpy = static_cast<Display*>(x_.dpy);
    if (!dpy || x_.dead || !x_.child || !x_.img) return;
    XPutImage(dpy, x_.child, static_cast<GC>(x_.gc),
              static_cast<XImage*>(x_.img), 0, 0, 0, 0, MinimalUiModel::kWidth,
              MinimalUiModel::kHeight);
    XFlush(dpy);
}

void MinimalView::x11Destroy() {
    Display* dpy = static_cast<Display*>(x_.dpy);
    if (!dpy) return;
    if (x_.img) {
        // XDestroyImage frees ->data unconditionally; null it so it never
        // frees our std::vector buffer.
        static_cast<XImage*>(x_.img)->data = nullptr;
        XDestroyImage(static_cast<XImage*>(x_.img));
        x_.img = nullptr;
    }
    if (x_.gc) {
        XFreeGC(dpy, static_cast<GC>(x_.gc));
        x_.gc = nullptr;
    }
    if (x_.child && !x_.dead) XDestroyWindow(dpy, x_.child);
    XCloseDisplay(dpy);
    std::memset(&x_, 0, sizeof(x_));
}

tresult PLUGIN_API MinimalView::attached(void* parent,
                                         const Steinberg::FIDString platformType) {
    if (!parent || !platformType) return Steinberg::kResultFalse;
    if (std::strcmp(platformType, Steinberg::kPlatformTypeX11EmbedWindowID) != 0)
        return Steinberg::kResultFalse;
    if (attached_) return Steinberg::kResultFalse;
    if (!plugFrame_) return Steinberg::kResultFalse;

    // The VST 3.6.8+ Linux hosting contract: the host provides IRunLoop
    // through the plug frame; the view runs on the host's thread via
    // IEventHandler (the X11 connection fd) + ITimerHandler (~30 Hz).
    runLoop_ = nullptr;
    if (plugFrame_->queryInterface(Steinberg::Linux::IRunLoop::iid,
                                   (void**)&runLoop_) != Steinberg::kResultOk ||
        !runLoop_)
        return Steinberg::kResultFalse;

    const unsigned long parentXid =
        static_cast<unsigned long>(reinterpret_cast<uintptr_t>(parent));
    if (!x11Create(parentXid)) {
        runLoop_ = nullptr;
        return Steinberg::kResultFalse;
    }
    if (runLoop_->registerEventHandler(
            this, ConnectionNumber(static_cast<Display*>(x_.dpy))) !=
        Steinberg::kResultOk) {
        x11Destroy();
        runLoop_ = nullptr;
        return Steinberg::kResultFalse;
    }
    if (runLoop_->registerTimer(this, 33) != Steinberg::kResultOk) {
        runLoop_->unregisterEventHandler(this);
        x11Destroy();
        runLoop_ = nullptr;
        return Steinberg::kResultFalse;
    }
    attached_ = true;
    drawOnce(true);  // the first frame is up before the first timer tick
    return Steinberg::kResultOk;
}

tresult PLUGIN_API MinimalView::removed() {
    if (runLoop_) {
        runLoop_->unregisterEventHandler(this);
        runLoop_->unregisterTimer(this);
        runLoop_ = nullptr;
    }
    x11Destroy();
    attached_ = false;
    return Steinberg::kResultOk;
}

void PLUGIN_API MinimalView::onFDIsSet(Steinberg::Linux::FileDescriptor) {
    x11PumpEvents();
}

void PLUGIN_API MinimalView::onTimer() {
    if (!attached_) return;
    drawOnce(false);
}

bool MinimalView::testPumpTick() {
    if (!attached_) return false;
    x11PumpEvents();
    drawOnce(true);
    return true;
}

#endif  // __linux__

#if defined(_WIN32)

//==========================================================================
// The Win32 layer (all calls on the attaching thread; WM_TIMER ~30 Hz)
//==========================================================================

static const wchar_t* kWinClassName = L"PitchLabMinimalView";

bool MinimalView::winCreate(void* parentHwnd) {
    const HINSTANCE hinst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = reinterpret_cast<WNDPROC>(&MinimalView::winThunk);
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kWinClassName;
    RegisterClassExW(&wc);  // "class exists" on a second view is fine
    w_.clsRegistered = true;

    w_.hwnd = CreateWindowExW(0, kWinClassName, L"PitchLab",
                              WS_CHILD | WS_VISIBLE, 0, 0,
                              MinimalUiModel::kWidth, MinimalUiModel::kHeight,
                              static_cast<HWND>(parentHwnd), nullptr, hinst,
                              this);
    if (!w_.hwnd) return false;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = MinimalUiModel::kWidth;
    bmi.bmiHeader.biHeight = -MinimalUiModel::kHeight;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    bmi.bmiHeader.biSizeImage =
        MinimalUiModel::kWidth * MinimalUiModel::kHeight * 4;
    HDC dc = GetDC(static_cast<HWND>(w_.hwnd));
    void* bits = nullptr;
    w_.dib = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(static_cast<HWND>(w_.hwnd), dc);
    if (!w_.dib || !bits) {
        DestroyWindow(static_cast<HWND>(w_.hwnd));
        w_.hwnd = nullptr;
        return false;
    }
    w_.dibBits = bits;
    target_ = static_cast<uint32_t*>(bits);
    for (size_t i = 0;
         i < static_cast<size_t>(MinimalUiModel::kWidth) * MinimalUiModel::kHeight;
         ++i)
        target_[i] = 0x0017191Du;
    w_.timerId = SetTimer(static_cast<HWND>(w_.hwnd), 1, 33, nullptr);
    return w_.timerId != 0;
}

void MinimalView::winDestroy() {
    if (w_.hwnd) {
        if (w_.timerId) KillTimer(static_cast<HWND>(w_.hwnd), w_.timerId);
        DestroyWindow(static_cast<HWND>(w_.hwnd));
    }
    if (w_.dib) DeleteObject(static_cast<HGDIOBJ>(w_.dib));
    std::memset(&w_, 0, sizeof(w_));
    target_ = pixels_.data();
}

intptr_t MinimalView::winThunk(void* hwnd, unsigned int msg, uintptr_t wParam,
                               intptr_t lParam) {
    const HWND h = static_cast<HWND>(hwnd);
    if (msg == WM_CREATE) {
        const auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(h, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return 0;
    }
    auto* self = reinterpret_cast<MinimalView*>(
        GetWindowLongPtrW(h, GWLP_USERDATA));
    if (self) return self->winWndProc(msg, wParam, lParam);
    return DefWindowProcW(h, msg, static_cast<WPARAM>(wParam),
                          static_cast<LPARAM>(lParam));
}

intptr_t MinimalView::winWndProc(unsigned int msg, uintptr_t wParam,
                                 intptr_t lParam) {
    const HWND h = static_cast<HWND>(w_.hwnd);
    switch (msg) {
        case WM_TIMER:
            drawOnce(false);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            const HDC hdc = BeginPaint(h, &ps);
            if (hdc && w_.dibBits) {
                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = MinimalUiModel::kWidth;
                bmi.bmiHeader.biHeight = -MinimalUiModel::kHeight;
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;
                SetDIBitsToDevice(hdc, 0, 0, MinimalUiModel::kWidth,
                                  MinimalUiModel::kHeight, 0, 0, 0,
                                  MinimalUiModel::kHeight, w_.dibBits, &bmi,
                                  DIB_RGB_COLORS);
            }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;  // we paint everything; no clear flicker
        case WM_LBUTTONDOWN:
            SetCapture(h);
            model_.press(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_MOUSEMOVE:
            if (wParam & MK_LBUTTON)
                model_.dragTo(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_LBUTTONUP:
            ReleaseCapture();
            model_.release(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        default:
            break;
    }
    return DefWindowProcW(h, msg, static_cast<WPARAM>(wParam),
                          static_cast<LPARAM>(lParam));
}

tresult PLUGIN_API MinimalView::attached(void* parent,
                                         const Steinberg::FIDString platformType) {
    if (!parent || !platformType) return Steinberg::kResultFalse;
    if (std::strcmp(platformType, Steinberg::kPlatformTypeHWND) != 0)
        return Steinberg::kResultFalse;
    if (attached_) return Steinberg::kResultFalse;
    if (!winCreate(parent)) return Steinberg::kResultFalse;
    attached_ = true;
    drawOnce(true);
    return Steinberg::kResultOk;
}

tresult PLUGIN_API MinimalView::removed() {
    winDestroy();
    attached_ = false;
    return Steinberg::kResultOk;
}

#endif  // _WIN32

#if !defined(__linux__) && !defined(_WIN32)

// No platform layer on this OS (documented; e.g. macOS): the view exists
// (createView serves it) but can never attach.
tresult PLUGIN_API MinimalView::attached(void*, const Steinberg::FIDString) {
    return Steinberg::kResultFalse;
}
tresult PLUGIN_API MinimalView::removed() {
    attached_ = false;
    return Steinberg::kResultOk;
}

#endif

}  // namespace vst3wrap
}  // namespace octavox
