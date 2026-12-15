// ---------------------------------------------------------------------------
// PITCHLAB R56 -- THE BANK BAG descriptor table (the surface closure)
// ============================================================================
// PROVENANCE: our own design. No code from the original Eventide Octavox
// plug-in; the original binary was never executed.
//
// THE LAW (the round's core): the per-engine configuration knobs are NOT
// host parameters (the R52 surface law: ids 67..79 landed in ONE step and
// only the ENGINE-CHOICE domain ever appends). R56 surfaces them as the
// BANK BAG: a fixed canonical coordinate space -- 10 slots (BagKey), one
// value array per bank, carried by the blob v12 section (4 banks x 10
// doubles appended; every v1..v11 blob restores with the canonical
// defaults), edited through the IBagSurface vendor interface (the R29
// IPitchTelemetry pattern) and driven by the editor's generated panels.
//
// THE CANONICAL DEFAULTS ARE EXACTLY THE R55 PRESET-BAKED CONSTANTS (the
// default-neutrality law: the default bag reproduces the R55 configuration
// bit-exactly at every engine choice -- the R56 bankConfigFor materialises
// the SAME BankConfig the R55 table baked, bag or no bag).
//
// THE DESCRIPTOR TABLE IS THE WRAPPER-SIDE SINGLE SOURCE: the per-engine
// field lists (domains, quantisation grids, choices, display names), the
// value laws (clamp/quantise/cycle), the hop constraint (clamp DOWN into
// H <= N/2), and the per-engine short display names. Every consumer is
// GENERATED from the table -- the editor's panel rows, the preset pack's
// recipes, the blob sanitiser, the BankConfig materialisation. NO
// component holds engine-parameter membership knowledge (the collector's
// descriptor-driven pattern, delivered).
// ---------------------------------------------------------------------------
#ifndef OCTAVOX_BANK_BAG_H
#define OCTAVOX_BANK_BAG_H

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace octavox {
namespace vst3wrap {
namespace bag {

//--------------------------------------------------------------------------
// The canonical slot space (10 slots; the fixed coordinate space).
//--------------------------------------------------------------------------
enum BagKey : int {
    kExcursion = 0,        ///< vardelay E (s) -- the Doppler excursion
    kCrossfade = 1,        ///< vardelay W (frames) -- the seam crossfade
    kFftSize = 2,          ///< pv N -- the FFT size == the seam
    kHop = 3,              ///< pv H -- the hop (H <= N/2 clamped down)
    kEnvelope = 4,         ///< varispeed envelope cap (+-st)
    kTimepitchMode = 5,    ///< native.timepitch mode (fixed/adaptive/psync/fd)
    kTimepitchWindow = 6,  ///< native.timepitch N (frames)
    kSignalsmithPreset = 7, ///< native.signalsmith preset (default/cheaper)
    kWorldF0 = 8,         ///< native.world F0 method (DIO/Harvest)
    kWorldFormant = 9,     ///< native.world formant ratio
    kSlotCount = 10
};

/// The canonical defaults = the R55 preset-baked constants VERBATIM
/// (bankConfigFor's table, the R53/R54/R55 laws): the default bag
/// reproduces the R55 configuration bit-exactly (the default-neutrality
/// law; pinned on both sides of the version line by the blob chain test).
constexpr double kCanonicalDefaults[kSlotCount] = {
    0.10,    // excursionSeconds
    1024.0,  // crossfadeFrames
    2048.0,  // fftSize
    512.0,   // hopSize
    48.0,    // envelopeSemitones (the +-48 st engine domain)
    2.0,     // timepitchMode = pitch_synced (the R54 bank preset)
    2048.0,  // timepitchWindowFrames (the collector default)
    0.0,     // signalsmithPreset (default)
    0.0,     // worldF0Method = DIO (the R55 bank preset)
    1.0      // worldFormant (the pure pitch axis)
};

// THE PANEL-TAIL LAW (the generated field rendering, recovered from the
// R56 golden frame `r56_editor.png` -- the round's own deterministic
// renderer output): every field renders [label][value][tail] with the
// label at L, the value text at L+85 and the TAIL slot at L+116 -- the
// tail carries the field's UNIT when the descriptor declares one (the
// crossfade's "fr"), otherwise a Real field renders a 44x6 POSITION BAR
// at the tail slot (the excursion: the default 0.10 on the 0.00..0.35 s
// domain sits at exactly 2/7 of the bar's 42-px inner width -- the golden
// frame's 12-px fill). The excursion's descriptor therefore carries NO
// unit -- the tail-bar law -- and the domain 0.00..0.35 s is the
// golden-frame-recovered product domain (the ledger's tested 0.10 -> 0.30
// edit sits inside it; the ENGINE still guards its own 0.05..2.0 s
// declared domain at prepare).

//--------------------------------------------------------------------------
// The value laws (one per slot; the table's own).
//--------------------------------------------------------------------------

/// The field kind of a bag slot.
enum class FieldKind { Real, Choice };

/// A Real slot's domain + quantisation grid + display format.
struct RealDomain {
    double minV;
    double maxV;
    double quant;        ///< the quantisation grid step (<= 0: continuous)
    const char* fmt;     ///< the panel display format (printf, double arg)
    const char* unit;    ///< the panel display unit suffix ("" allowed)
};

/// A Choice slot's value list (raw plain values, ascending; the display
/// names parallel the values). The bag stores the RAW VALUE (a Choice
/// slot's plain value IS the raw value; the mode-like slots store the
/// engine's own numeric value).
struct ChoiceDomain {
    const double* values;      ///< the raw values (or nullptr: 0..n-1)
    const char* const* names;  ///< the value display names
    int count;
};

/// One bag slot's full descriptor (the value laws + the display identity).
struct SlotDesc {
    int key;
    FieldKind kind;
    const char* label;    ///< the canonical field label (the panel row)
    RealDomain real;      ///< valid when kind == Real
    ChoiceDomain choice; ///< valid when kind == Choice
};

//--------------------------------------------------------------------------
// The per-slot tables (the engine-validated grids; the engines' own
// declared domains mirrored -- see exteng/engines/*_engine.cpp).
//--------------------------------------------------------------------------

// -- the pv pair (the FFT/hop choices; the engines' own domain) ----------
constexpr double kFftValues[] = {1024.0, 2048.0, 4096.0};
constexpr const char* kFftNames[] = {"1024", "2048", "4096"};
constexpr double kHopValues[] = {128.0, 256.0, 512.0, 1024.0};
constexpr const char* kHopNames[] = {"128", "256", "512", "1024"};

// -- the varispeed envelope (the R53 scoping grid; the ±48 st no-clamp
// default, the tighter presets trade reach for Λ) --------------------------
constexpr double kEnvelopeValues[] = {12.0, 24.0, 36.0, 48.0};
constexpr const char* kEnvelopeNames[] = {"12", "24", "36", "48"};

// -- timepitch (the R54 axis; the mode's own numeric domain 0..3) --------
constexpr const char* kTpModeNames[] = {"FIX", "ADAPT", "PSYNC", "FD"};
constexpr double kTpWindowValues[] = {1024.0, 2048.0, 4096.0};
constexpr const char* kTpWindowNames[] = {"1024", "2048", "4096"};

// -- signalsmith (the latency-bound preset axis) ---------------------------
constexpr double kSsPresetValues[] = {0.0, 1.0};
constexpr const char* kSsPresetNames[] = {"DEFAULT", "CHEAPER"};

// -- world (the accurate F0 axis + the formant warp) -----------------------
constexpr double kWorldF0Values[] = {0.0, 1.0};
constexpr const char* kWorldF0Names[] = {"DIO", "HARVEST"};

/// The full slot table (indexed by BagKey; the single source).
inline constexpr SlotDesc kSlotTable[kSlotCount] = {
    // excursion: Real 0.00..0.35 s, the 0.01 grid (the generic drag law
    // (max-min)/150 per px ~= 0.0023 s/px); display "%.2f" (the
    // tail-bar law: NO unit -- the 44x6 position bar renders at the
    // field's tail slot; the default 0.10 = 2/7 of the bar = the golden
    // frame's 12-px fill, the domain recovered from the golden frame)
    {kExcursion, FieldKind::Real, "Excursion",
     {0.00, 0.35, 0.01, "%.2f", ""}, {}},
    // crossfade: Real 0..8192 frames, the 64-frame grid; display "%d fr"
    {kCrossfade, FieldKind::Real, "Crossfade",
     {0.0, 8192.0, 64.0, "%.0f", "fr"}, {}},
    // FFT size: Choice {1024, 2048, 4096} (the pv engines' own domain)
    {kFftSize, FieldKind::Choice, "FFT",
     {}, {kFftValues, kFftNames, 3}},
    // hop: Choice {128, 256, 512, 1024} (the pv engines' own domain; the
    // H <= N/2 clamp rides the materialisation)
    {kHop, FieldKind::Choice, "Hop",
     {}, {kHopValues, kHopNames, 4}},
    // envelope: Choice {12, 24, 36, 48} st (the R53 scoping grid)
    {kEnvelope, FieldKind::Choice, "Env",
     {}, {kEnvelopeValues, kEnvelopeNames, 4}},
    // timepitch mode: Choice (fixed/adaptive/psync/fd -- the R54 axis;
    // raw values 0..3, the engine's own numeric mode domain)
    {kTimepitchMode, FieldKind::Choice, "Mode",
     {}, {nullptr, kTpModeNames, 4}},
    // timepitch window: Choice (the collector's OLA grid)
    {kTimepitchWindow, FieldKind::Choice, "Window",
     {}, {kTpWindowValues, kTpWindowNames, 3}},
    // signalsmith preset: Choice (default/cheaper -- the latency bound)
    {kSignalsmithPreset, FieldKind::Choice, "Preset",
     {}, {kSsPresetValues, kSsPresetNames, 2}},
    // world F0: Choice (DIO/Harvest -- the accurate axis)
    {kWorldF0, FieldKind::Choice, "F0",
     {}, {kWorldF0Values, kWorldF0Names, 2}},
    // world formant: Real 0.50..2.00, the 0.01 grid; display "%.2f x"
    {kWorldFormant, FieldKind::Real, "Formant",
     {0.50, 2.00, 0.01, "%.2f", "x"}, {}},
};

//--------------------------------------------------------------------------
// The value laws (clamp / quantise / cycle) -- every consumer's ONE law.
//--------------------------------------------------------------------------

/// Sanitise one slot value into its domain (the blob sanitiser, the
/// setBagValue law, the state restore): Real -> clamp + grid-quantise;
/// Choice -> the nearest valid raw value (ties down). Non-finite -> the
/// canonical default.
inline double sanitizeSlot(int key, double v) {
    if (key < 0 || key >= kSlotCount) return 0.0;
    const SlotDesc& d = kSlotTable[key];
    if (!std::isfinite(v)) return kCanonicalDefaults[key];
    if (d.kind == FieldKind::Real) {
        if (v < d.real.minV) v = d.real.minV;
        if (v > d.real.maxV) v = d.real.maxV;
        if (d.real.quant > 0.0) {
            const double steps = std::floor((v - d.real.minV) / d.real.quant + 0.5);
            v = d.real.minV + steps * d.real.quant;
        }
        return v;
    }
    // Choice: nearest raw value (ties resolve DOWN to the first). A null
    // value list is the 0..n-1 index domain (the mode-like slots).
    double best = d.choice.values != nullptr ? d.choice.values[0] : 0.0;
    double bestDist = std::fabs(v - best);
    for (int i = 1; i < d.choice.count; ++i) {
        const double cand = d.choice.values != nullptr ? d.choice.values[i]
                                                       : static_cast<double>(i);
        const double dist = std::fabs(v - cand);
        if (dist < bestDist) {
            best = cand;
            bestDist = dist;
        }
    }
    return best;
}

/// The CHOICE CYCLE law (the panel's discrete-control law -- every click
/// one step, wrapping; NEVER a double-click reset): from raw value v to
/// the next (dir +1/-1) choice.
inline double cycleSlot(int key, double v, int dir) {
    if (key < 0 || key >= kSlotCount) return 0.0;
    const SlotDesc& d = kSlotTable[key];
    if (d.kind != FieldKind::Choice) return sanitizeSlot(key, v);
    int idx = 0;
    for (int i = 0; i < d.choice.count; ++i) {
        const double cand = d.choice.values != nullptr ? d.choice.values[i]
                                                       : static_cast<double>(i);
        if (v == cand) {
            idx = i;
            break;
        }
    }
    idx += dir;
    if (idx < 0) idx += d.choice.count;
    if (idx >= d.choice.count) idx -= d.choice.count;
    return d.choice.values != nullptr ? d.choice.values[idx]
                                     : static_cast<double>(idx);
}

/// The display string of one slot value (the panel's value text).
inline void formatSlot(char* out, size_t cap, int key, double v) {
    if (cap == 0) return;
    if (key < 0 || key >= kSlotCount) {
        out[0] = 0;
        return;
    }
    const SlotDesc& d = kSlotTable[key];
    if (d.kind == FieldKind::Real) {
        std::snprintf(out, cap, d.real.fmt, v);
    } else {
        int idx = 0;
        for (int i = 0; i < d.choice.count; ++i) {
            const double cand = d.choice.values != nullptr ? d.choice.values[i]
                                                           : static_cast<double>(i);
            if (v == cand) {
                idx = i;
                break;
            }
        }
        std::snprintf(out, cap, "%s", d.choice.names[idx]);
    }
}

/// The unit suffix of a slot ("" for choices; the panel renders it after
/// the value text).
inline const char* slotUnit(int key) {
    if (key < 0 || key >= kSlotCount) return "";
    return kSlotTable[key].kind == FieldKind::Real ? kSlotTable[key].real.unit
                                                   : "";
}

/// The normalised position of a Real slot value on its domain (the
/// panel-tail position bar's fill law; 0 for Choice slots).
inline double slotNorm(int key, double v) {
    if (key < 0 || key >= kSlotCount) return 0.0;
    const SlotDesc& d = kSlotTable[key];
    if (d.kind != FieldKind::Real) return 0.0;
    if (!(d.real.maxV > d.real.minV)) return 0.0;
    if (!std::isfinite(v)) return 0.0;
    if (v <= d.real.minV) return 0.0;
    if (v >= d.real.maxV) return 1.0;
    return (v - d.real.minV) / (d.real.maxV - d.real.minV);
}

//--------------------------------------------------------------------------
// The per-engine field lists (the membership table: which slots a bank
// row's selected engine SHOWS; the collector's index law -- the engine
// list is exteng::bankEngineIds(), the stable 0..6 order).
//--------------------------------------------------------------------------

constexpr int kEngineVardelay = 0;
constexpr int kEnginePvClassic = 1;
constexpr int kEnginePvPhaselocked = 2;
constexpr int kEngineVarispeed = 3;
constexpr int kEngineTimepitch = 4;
constexpr int kEngineSignalsmith = 5;
constexpr int kEngineWorld = 6;
constexpr int kEngineCount = 7;

/// The per-engine short display names (the panel's engine cycler text;
/// the R56 golden frame's own cycler label for engine 0 is "Var Delay"
/// -- with the space -- the frame's ground truth).
constexpr const char* kEngineShortNames[kEngineCount] = {
    "Var Delay", "PV Classic", "PV PhsLk", "Varispeed", "TimePitch",
    "SigSmith", "WORLD"};

/// The per-engine field lists (the slots the engine reads, in table order).
constexpr int kFieldsVardelay[] = {kExcursion, kCrossfade};
constexpr int kFieldsPv[] = {kFftSize, kHop};
constexpr int kFieldsVarispeed[] = {kEnvelope};
constexpr int kFieldsTimepitch[] = {kTimepitchMode, kTimepitchWindow};
constexpr int kFieldsSignalsmith[] = {kSignalsmithPreset};
constexpr int kFieldsWorld[] = {kWorldF0, kWorldFormant};

/// The field list of engine index `engineIdx` (nullptr + 0 when unknown).
inline const int* engineFields(int engineIdx, int* nOut) {
    if (nOut) *nOut = 0;
    switch (engineIdx) {
        case kEngineVardelay:
            if (nOut) *nOut = 2;
            return kFieldsVardelay;
        case kEnginePvClassic:
        case kEnginePvPhaselocked:
            if (nOut) *nOut = 2;
            return kFieldsPv;
        case kEngineVarispeed:
            if (nOut) *nOut = 1;
            return kFieldsVarispeed;
        case kEngineTimepitch:
            if (nOut) *nOut = 2;
            return kFieldsTimepitch;
        case kEngineSignalsmith:
            if (nOut) *nOut = 1;
            return kFieldsSignalsmith;
        case kEngineWorld:
            if (nOut) *nOut = 2;
            return kFieldsWorld;
        default:
            return nullptr;
    }
}

//--------------------------------------------------------------------------
// The BankConfig materialisation (the bag -> the kernel's BankConfig
/// mirror fields; the hop constraint -- clamp DOWN into H <= N/2 -- rides
/// HERE, the registry's constrainKey pattern, product-side).
//--------------------------------------------------------------------------

/// Materialise the 10 mirror fields (BagKey order) from a bag row for the
/// given engine. `out[k]` receives the sanitised/materalised value the
/// kernel's BankConfig field for that key would carry (the caller maps
/// the doubles onto bank::BankConfig's named fields).
inline void materialiseConfig(int engineIdx, const double bagRow[kSlotCount],
                              double out[kSlotCount]) {
    for (int k = 0; k < kSlotCount; ++k) out[k] = bagRow[k];
    if (engineIdx == kEnginePvClassic || engineIdx == kEnginePvPhaselocked) {
        const double n = out[kFftSize];
        if (out[kHop] > n / 2.0) out[kHop] = n / 2.0;
    }
}

}  // namespace bag
}  // namespace vst3wrap
}  // namespace octavox

#endif  // OCTAVOX_BANK_BAG_H
