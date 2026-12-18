// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- VST3 wrapper: the minimal editor (R33)
// ============================================================================
// PROVENANCE: our own design. No code from the original Eventide Octavox
// plug-in; the original binary was never executed. This is the FIRST GUI
// surface of the PitchLab wrapper: a fixed-size, dependency-free minimal
// editor served by IEditController::createView("Editor").
//
// ARCHITECTURE (three layers, strictly separated):
//
//   1. MinimalUiModel  -- PLATFORM-FREE logic: the layout, the cached 38
//      plain parameter values, the cached per-voice telemetry frames, the
//      mouse gesture state machine (press/drag/release/double-click ->
//      beginEdit/setParamNormalized/performEdit/endEdit through the owner
//      EditController's public API) and the full-frame draw of the layout
//      through the software renderer (octavox_ui_renderer.h). Everything
//      in the model is synchronously single-threaded on "the UI thread"
//      (WHICH thread that is differs per platform layer, see 3). The model
//      is directly unit-testable without any window system.
//
//   2. The pixel buffer -- one uint32_t per pixel, 0x00RRGGBB, which is
//      simultaneously the X11 ZPixmap depth-24 LSBFirst layout AND the
//      Win32 top-down 32-bpp BI_RGB DIB layout (see octavox_ui_renderer.h),
//      so both platform layers blit the SAME bytes with no conversion
//      (pinned by the R33 pixel-identity test).
//
//   3. The platform layers -- the only OS-touching code:
//        Linux: an X11 child window created inside the host-provided
//          parent (kPlatformTypeX11EmbedWindowID). The VST 3.6.8+ Linux
//          hosting contract is honoured exactly: the view runs on the
//          HOST's UI thread through the host-provided IRunLoop (queried
//          from the IPlugFrame): IEventHandler pumps the X11 connection
//          file descriptor, ITimerHandler ticks ~30 Hz. NO private
//          thread, NO cross-thread parameter access -- a host that does
//          not provide IRunLoop cannot attach the view (attached returns
//          kResultFalse; every current Linux DAW provides it).
//        Windows: a Win32 child window (kPlatformTypeHWND) created on the
//          attaching thread; WM_TIMER ticks ~30 Hz, WM_PAINT blits the
//          DIB, mouse messages drive the model. All on the host thread.
//        macOS: NOT implemented (no hardware in the project; the report
//          documents this honestly, as with the R32 Windows delivery).
//
// WHY NO VSTGUI: the pinned SDK's vstgui4 submodule is EMPTY in this
// repository and the wrapper build has always compiled with
// SMTG_ENABLE_VSTGUI_SUPPORT=OFF (no gtk/X11 font stack). A minimal editor
// that depends on nothing but Xlib/GDI keeps the module self-contained,
// keeps the wrapper test suites linkable, and -- decisively -- makes every
// rendered frame bit-reproducible for the golden-pixel tests.
//
// PARAMETER MODEL: every one of the 38 host parameters is reachable from
// the editor (see the layout map in the .cpp): 3 sliders + voices stepper
// + 2 toggles in the global panel; per-voice transpose fields, gain bars,
// delay fields and mute buttons in the voice panel; the header bypass LED
// is clickable. Exact value mapping goes through the wrapper's own
// plainFromNormalized/normalizedFromPlain (octavox_params.h) so every UI
// gesture produces values on the SAME quantized grid the host surface
// defines (0.01 st pitch steps etc.). Double-click a CONTINUOUS control
// (slider / value field) = its default; the DISCRETE controls (steppers,
// toggles) step/flip on EVERY click -- a quick same-spot "+" pair is +2,
// never a reset (the R34.1 hotfix).
//
// TELEMETRY: the bottom panel renders the R31 vendor telemetry live:
// per-voice Hz (derived from id 7's cents-from-C4; the -65535 no-pitch
// sentinel renders as "--"), cents, the id-11 confidence bar, the id-8
// glide ratio, and a per-voice activity LED driven by the dirty-bit
// consume -- the same contract the R31 module tests pin.
// ---------------------------------------------------------------------------
#ifndef OCTAVOX_MINIMAL_VIEW_H
#define OCTAVOX_MINIMAL_VIEW_H

#include "octavox_params.h"
#include "octavox_telemetry_interface.h"
#include "octavox_bag_surface.h"   // R56: the bank-bag vendor interface
#include "octavox_bank_bag.h"     // R56: the bag descriptor table
#include "octavox_engine_voice.h"  // R57: the engine-voice vendor interface
#include "octavox_motor_load.h"   // R58: the motor-load vendor interface

#include "octavox/dsp.hpp"
#include "octavox/telemetry.hpp"

#include "octavox_ui_renderer.h"

#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"

#include <cstdint>
#include <vector>

namespace octavox {
namespace vst3wrap {

class MinimalUiModel;

//==========================================================================
// MinimalUiModel -- platform-free editor logic (see the header note).
//==========================================================================
class MinimalUiModel {
public:
    /// `owner` drives the 38-parameter surface (public EditController API:
    /// getParamNormalized / setParamNormalized / beginEdit / performEdit /
    /// endEdit); `telemetry` is the R31 vendor interface (any-thread
    /// snapshot readers); `bag` is the R56 vendor interface (the BANK BAG:
    /// setBagValue/getBagValue -- the per-engine configuration knobs that
    /// are NOT host parameters). All must outlive the model; all are only
    /// ever called from the thread the platform layer runs the model on.
    MinimalUiModel(Steinberg::Vst::EditController* owner,
                   IPitchTelemetry* telemetry, const char* variantLabel,
                   IBagSurface* bag = nullptr,
                   IEngineVoiceControl* evc = nullptr,
                   IMotorLoad* motorLoad = nullptr);

    //--- input (from the platform layer's event source) -------------------
    /// Mouse button 1 pressed at view pixel (x, y). Starts a gesture (and
    /// performs the first value change for absolute controls), or fires a
    /// discrete edit (toggle/stepper -- every click counts; no double-click
    /// reset), or -- on a detected double-click of a CONTINUOUS control --
    /// resets it to its documented default.
    void press(int x, int y);
    /// Mouse moved to (x, y) while a gesture is active.
    void dragTo(int x, int y);
    /// Mouse button 1 released. Ends the active gesture (endEdit).
    void release(int x, int y);

    /// Refresh the cached parameter + telemetry state from the owner.
    /// Returns true when something changed since the previous tick (i.e.
    /// a repaint is needed); the FIRST tick after construction or reset
    /// always returns true.
    bool tick();

    /// Draw the full layout into `r` (any UiRenderer over the same-sized
    /// buffer; deterministic from the cached state).
    void render(ui::UiRenderer& r) const;

    //--- test accessors (in-process harnesses; no platform state) ---------
    double cachedPlain(uint32_t paramId) const {
        return paramId < static_cast<uint32_t>(kNumParams)
                   ? plain_[paramId]
                   : 0.0;
    }
    const VoiceTelemetryFrame& cachedFrame(int voice) const {
        return tel_[voice >= 0 && voice < kMaxVoices ? voice : 0];
    }
    bool voiceDirty(int voice) const {
        return voice >= 0 && voice < kMaxVoices && voiceDirty_[voice];
    }
    bool gestureActive() const { return gesture_.active; }
    uint32_t gestureParam() const { return gesture_.param; }
    /// R45: the live factory-preset index (-1 = "Custom" -- the surface
    /// matches no factory program). Refreshed by tick() (the matcher
    /// compares EVERY parameter against each program's default+edits
    /// surface, so host-side preset loads resolve to the name too).
    /// R56: the matcher compares the BANK BAG too -- a hand tweak on ANY
    /// canonical slot (even one the bank's engine never reads) drops the
    /// strip to "Custom" (the honest matcher law).
    int presetIndex() const { return presetIndex_; }
    /// R57: the ENGINE-VOICE mode state (the switch + the banner): the
    /// flag, the remembered pre-mode WetDry (the OFF macro's restore
    /// value), and the WORLD admission pair (N/16 -- the "no silent
    /// fallback" law's display). Refreshed by tick() when the vendor
    /// interface is present; the OFF default otherwise.
    int evMode_ = 0;
    double evSavedWet_ = 1.0;
    int worldAdmitted_ = -1, worldRequested_ = -1;
    /// R58: the motor-load caches (the load line's data — the admission
    /// pair + the live dry/starve per bank; refreshed by tick()).
    int motorAdmitted_[kBankCount] = {-1, -1, -1, -1};
    int motorRequested_[kBankCount] = {-1, -1, -1, -1};
    double motorDryPct_[kBankCount] = {};
    int motorStarve_[kBankCount] = {};
    /// R57: the cached ENGINE-VOICE state (test access; -1 = the
    /// interface absent -- the OFF default renders).
    int cachedEvMode() const { return evMode_; }
    double cachedEvSavedWet() const { return evSavedWet_; }
    int cachedWorldAdmitted() const { return worldAdmitted_; }
    int cachedWorldRequested() const { return worldRequested_; }
    /// R58: the cached MOTOR-LOAD state (test access; -1 = the interface
    /// absent). The per-bank admission pair + the live dry/starve (the
    /// load line's own data).
    int cachedMotorAdmitted(int b) const { return motorAdmitted_[b]; }
    int cachedMotorRequested(int b) const { return motorRequested_[b]; }
    double cachedMotorDryPct(int b) const { return motorDryPct_[b]; }
    int cachedMotorStarve(int b) const { return motorStarve_[b]; }
    /// R56: the cached bag slot (the model's own mirror of the vendor
    /// surface -- the canonical default when the surface is absent).
    double cachedBag(int bank, int key) const {
        if (bank < 0 || bank >= kBankCount || key < 0 ||
            key >= bag::kSlotCount)
            return 0.0;
        return bag_[bank][key];
    }

    /// The fixed view size (identical on every platform). R35: the height
    /// grew 416 -> 520 for the Low End panel. R42: the height grew
    /// 520 -> 624 for the CHORD panel. R43: the height grew 624 -> 656
    /// for the CHORD panel's second row (the dynamic layer's MOTION /
    /// DRIFT / PAN fields -- the deliberate golden-frame re-pin of R43;
    /// every panel below the CHORD panel shifted down by 32 px).
    /// R45: the height grew 656 -> 688 for the PRESET strip (the user's
    /// "Preset kezelést sehol nem látom" -- factory preset handling
    /// VISIBLE in the editor: prev/next + the live name display; every
    /// panel below the header shifted down by 32 px -- the golden-frame
    /// re-pin of the round).
    /// R47: the height grew 688 -> 712 for the per-voice PAN row in the
    /// voice panel (the user's "Tudnánk pannolást adni minden egyes
    /// hanghoz a UI-on?" -- one L [bar] R position control per voice;
    /// the voice panel grew 116 -> 140 px, every panel below shifted
    /// down by 24 px -- the golden-frame re-pin of the round).
    /// R48: the height grew 712 -> 744 for the CHORD panel's MORPH row
    /// (the morphing layer's three controls: the target mode cycler +
    /// the target seed + the AMOUNT field; the chord panel grew 128 ->
    /// 160 px, every panel below shifted down by 32 px).
    /// R49: the height grew 744 -> 776 for the CHORD panel's WANDER row
    /// (the section-wandering stage's control: the WANDER amount field +
    /// the live walk census; the chord panel grew 160 -> 192 px, every
    /// panel below shifted down by 32 px).
    /// R56: the height grew 776 -> 952 for the BANKS panel (the surface
    /// closure: the four generated bank rows -- the enable toggle, the
    /// engine cycler, the wet MIX bar and the engine's generated bag
    /// fields, one row per bank + the MASTER gate row; the panel
    /// (16,488,752,176) sits between the CHORD panel and the Voice
    /// panel, the voice panel pulled up to 664 (no gap -- the BANKS
    /// panel's own frame abuts it), the telemetry panel shifted to 812,
    /// the footer rule to 932 -- the golden-frame re-pin of the round,
    /// 0x7fe2b11bade0974d).
    static constexpr int kWidth = 784;
    static constexpr int kHeight = 952;

private:
    struct Rect {
        int x, y, w, h;
        bool contains(int px, int py) const {
            return px >= x && px < x + w && py >= y && py < y + h;
        }
    };
    struct Gesture {
        bool active = false;
        bool relative = false;   ///< absolute slider vs relative value drag
        bool bag = false;        ///< R56: a bag-field drag (no host protocol)
        uint32_t param = 0;     ///< the edited parameter id
        double startPlain = 0.0;///< plain value at press (relative drags)
        int startX = 0, startY = 0;
        Rect map = {};          ///< the control's value-mapping rectangle
    };

    /// Interactive control kinds (hit-test result).
    enum class Ctl { Miss, SliderAbs, ValueRel, StepMinus, StepPlus, Toggle,
                     ChordRandom,   ///< R42: the R button (seed step +
                                    ///<  switch-to-Random -- one gesture,
                                    ///<  two parameter edits)
                     PresetPrev,    ///< R45: the PRESET strip's [<] button
                     PresetNext,    ///< R45: the PRESET strip's [>] button
                     BagField,      ///< R56: a BANKS panel bag field (the
                                    ///< encoded slot; Real drags, Choice
                                    ///< cycles -- the bag is NOT a host
                                    ///< parameter: the edit rides the
                                    ///< IBagSurface vendor interface)
                     EngineVoice }; ///< R57: the BANKS title row's
                                    ///< ENGINE-VOICE switch (the mode is
                                    ///< NOT a host parameter: the flag
                                    ///< rides the IEngineVoiceControl
                                    ///< vendor interface + the blob v13
                                    ///< section; the switch performs the
                                    ///< WetDry macro host-legally)

    /// R56: the bag-field hit encoding (the synthetic param id the hit
    /// protocol carries for a bag field: bank 0..3, key 0..9).
    static constexpr uint32_t kBagFieldTag = 0x40000000u;
    static uint32_t bagFieldParam(int bank, int key) {
        return kBagFieldTag | (static_cast<uint32_t>(bank) << 16) |
               static_cast<uint32_t>(key);
    }
    static bool decodeBagField(uint32_t param, int* bankOut, int* keyOut) {
        if ((param & kBagFieldTag) == 0) return false;
        if (bankOut) *bankOut = static_cast<int>((param >> 16) & 0xFFu);
        if (keyOut) *keyOut = static_cast<int>(param & 0xFFFFu);
        return true;
    }

    void beginGestureAt(uint32_t param, bool relative, const Rect& map, int x,
                        int y);
    /// R45: apply factory preset `index` (the whole program: one
    /// host-legal begin/perform/end triplet per parameter it edits).
    /// R56: the program's BAG EDITS apply too -- through the vendor
    /// surface (setBagValue: the same law the pack writer bakes and the
    /// blob carries; the bag is NOT a host parameter -- no host gesture
    /// protocol rides the bag edits, the vendor surface IS the surface).
    void applyFactoryPresetByIndex(int index);
    /// R45: the live surface's factory-preset match (-1 = Custom).
    /// R56: the bag rows ride the comparison (any canonical slot's tweak
    /// drops the strip to Custom -- the honest matcher law).
    int matchFactoryPreset() const;
    /// R56: one bag edit through the vendor surface (the sanitised law;
    /// bumps the bank's config epoch -- the swap machinery delivers it).
    void setBagSlot(int bank, int key, double value);
    void applyPlain(uint32_t param, double plain);  ///< set+perform (quantized)
    void discreteEdit(uint32_t param, double plain);
    Ctl hitTest(int x, int y, uint32_t* paramOut, Rect* mapOut) const;
    /// True when (x,y) is within 4 px of the previous press on the SAME
    /// parameter and that press was within the double-click window.
    bool isDoubleClick(int x, int y, uint32_t param) const;

    Steinberg::Vst::EditController* owner_;  ///< the processor (non-owning)
    IPitchTelemetry* telemetry_;             ///< the processor (non-owning)
    const char* variantLabel_;               ///< build identity line (header)
    IBagSurface* bagSurface_;               ///< R56: the processor (non-owning)
    IEngineVoiceControl* evc_ = nullptr;     ///< R57: the processor (non-owning)
    IMotorLoad* motorLoad_ = nullptr;      ///< R58: the processor (non-owning)

    double plain_[kNumParams] = {};          ///< cached plain values
    VoiceTelemetryFrame tel_[kMaxVoices] = {};///< cached telemetry frames
    bool voiceDirty_[kMaxVoices] = {};       ///< dirty bits from last tick
    /// R56: the cached bag rows (the canonical defaults when the vendor
    /// surface is absent; the model's own mirror for the render + the
    /// matcher).
    double bag_[kBankCount][bag::kSlotCount];
    bool firstTick_ = true;
    Gesture gesture_;
    // double-click bookkeeping (steady_clock; UI thread only)
    int64_t lastClickNs_ = 0;
    int lastClickX_ = 0, lastClickY_ = 0;
    uint32_t lastClickParam_ = 0xFFFFFFFFu;
    // R45: the live factory-preset index (-1 = Custom)
    int presetIndex_ = -1;
};

//==========================================================================
// MinimalView -- the IPlugView the processor hands out (createView).
//==========================================================================
class MinimalView : public Steinberg::FObject,
                    public Steinberg::IPlugView
#if defined(__linux__)
    ,
                    public Steinberg::Linux::IEventHandler,
                    public Steinberg::Linux::ITimerHandler
#endif
{
public:
    MinimalView(Steinberg::Vst::EditController* owner,
                IPitchTelemetry* telemetry);
    ~MinimalView() override;

    //--- from IPlugView ----------------------------------------------------
    Steinberg::tresult PLUGIN_API isPlatformTypeSupported(
        const Steinberg::FIDString platformType) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API attached(
        void* parent, const Steinberg::FIDString platformType) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API removed() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API onWheel(float distance) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API onKeyDown(Steinberg::char16 key,
                                            Steinberg::int16 keyCode,
                                            Steinberg::int16 modifiers) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API onKeyUp(Steinberg::char16 key,
                                          Steinberg::int16 keyCode,
                                          Steinberg::int16 modifiers) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API getSize(
        Steinberg::ViewRect* size) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API onSize(
        Steinberg::ViewRect* newSize) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API onFocus(Steinberg::TBool state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setFrame(
        Steinberg::IPlugFrame* frame) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API canResize() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API checkSizeConstraint(
        Steinberg::ViewRect* rect) SMTG_OVERRIDE;

#if defined(__linux__)
    //--- from Linux::IEventHandler / ITimerHandler (the host run loop) -----
    void PLUGIN_API onFDIsSet(Steinberg::Linux::FileDescriptor fd) SMTG_OVERRIDE;
    void PLUGIN_API onTimer() SMTG_OVERRIDE;
#endif

    //--- in-process test hooks (see octavox_ui_tests.cpp / the screenshot
    //    tool; no effect on the module's host-facing surface) --------------
    /// The buffer the last render produced (kWidth*kHeight, 0x00RRGGBB).
    const uint32_t* testPixels() const { return target_; }
    /// Direct model access for the logic tests.
    MinimalUiModel& testModel() { return model_; }
#if defined(__linux__)
    /// One manual pump+tick+blit cycle (the test harness acts as the host
    /// run loop). Requires an attached view; returns false when detached.
    bool testPumpTick();
#endif

    OBJ_METHODS(MinimalView, Steinberg::FObject)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::IPlugView)
#if defined(__linux__)
        DEF_INTERFACE(Steinberg::Linux::IEventHandler)
        DEF_INTERFACE(Steinberg::Linux::ITimerHandler)
#endif
    END_DEFINE_INTERFACES(Steinberg::FObject)
    REFCOUNT_METHODS(Steinberg::FObject)

private:
    /// model.tick + render into the platform pixel target (+ blit when the
    /// model says the frame changed, or `force`).
    void drawOnce(bool force);

    MinimalUiModel model_;
    std::vector<uint32_t> pixels_;          ///< the render buffer (Linux/tests)
    uint32_t* target_ = nullptr;            ///< pixels_.data() or the Win32 DIB
    Steinberg::IPtr<Steinberg::IPlugFrame> plugFrame_;
    bool attached_ = false;

#if defined(__linux__)
    // --- the X11 layer (all calls on the host UI thread via the run loop) --
    struct X11State {
        void* dpy = nullptr;      ///< Display* (void* keeps headers out of here)
        unsigned long parent = 0; ///< the host's parent window (XID)
        unsigned long child = 0;  ///< our child window
        void* gc = nullptr;       ///< GC
        void* img = nullptr;      ///< XImage wrapping pixels_
        bool dead = false;        ///< DestroyNotify seen (host tore us down)
    };
    X11State x_;
    Steinberg::Linux::IRunLoop* runLoop_ = nullptr;  ///< host-owned, weak
    bool x11Create(unsigned long parentXid);
    void x11PumpEvents();
    void x11Blit();
    void x11Destroy();
#endif

#if defined(_WIN32)
    // --- the Win32 layer (all calls on the attaching thread) ---------------
    struct Win32State {
        void* hwnd = nullptr;     ///< HWND
        void* dib = nullptr;      ///< HBITMAP
        void* dibBits = nullptr;  ///< the DIB's pixel memory (the target)
        unsigned timerId = 0;
        bool clsRegistered = false;
    };
    Win32State w_;
    bool winCreate(void* parentHwnd);
    void winDestroy();
    /// wndProc dispatch (static thunk recovers `this` from GWLP_USERDATA).
    intptr_t winWndProc(unsigned int msg, uintptr_t wParam, intptr_t lParam);
    static intptr_t winThunk(void* hwnd, unsigned int msg, uintptr_t wParam,
                             intptr_t lParam);
#endif
};

}  // namespace vst3wrap
}  // namespace octavox

#endif  // OCTAVOX_MINIMAL_VIEW_H
