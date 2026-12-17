// ---------------------------------------------------------------------------
// PITCHLAB R57 -- the ENGINE-VOICE vendor interface (the mode switch)
// ============================================================================
// PROVENANCE: our own design. No code from the original Eventide Octavox
// plug-in; the original binary was never executed.
//
// WHY A VENDOR INTERFACE (the R29 finding's law, the R31/R56 pattern): the
// ENGINE-VOICE mode flag is NOT a host parameter (the R52 surface law: the
// parameter count stays 80, the iron rule 3 intact) -- the mode surfaces
// through THIS interface, answered by the processor's queryInterface NEXT
// TO the base chain (exactly the way IPitchTelemetry and IBagSurface are
// served), keeping the 80-parameter automation surface byte-frozen. The
// editor's BANKS-panel switch drives the mode through setMode; the mode
// flag persists in the blob v13 section (the bag's own precedent).
//
// SEMANTICS: ENGINE-VOICE ON = the pitch-model banks are THE voice motor:
// the editor's switch performs the macro (WetDry -> 0 -- the core's wet
// mutes; the R19-e read suppression makes the core CPU-quiet; the DRY
// keeps running bit-exact) while the enabled banks' wet (the per-voice
// ratio/gain/PAN/delay surface, the emission's equal-power pan law) IS
// the wet. Pulling the WetDry knob back up re-blends the core voices --
// the additive character survives as the blend, not as a bypass of the
// engines. The flag itself carries NO audio path: the macro is ordinary
// parameter edits; the mode-ON render is bit-identical to the same bank
// surface with WetDry=0 set by hand (the coherence law, pinned by the
// wrapper suite).
//
// The WORLD admission getter serves the R57 "no silent fallback" law: the
// banner must be able to say "WORLD · N/16 -- the machine's measured
// ceiling" instead of letting voices over the admission cap disappear
// unannounced.
// ---------------------------------------------------------------------------
#ifndef OCTAVOX_ENGINE_VOICE_H
#define OCTAVOX_ENGINE_VOICE_H

#include "pluginterfaces/base/funknown.h"

namespace octavox {
namespace vst3wrap {

using Steinberg::int32;
using Steinberg::tresult;

/// The R57 engine-voice vendor interface served by the processor
/// (queryInterface). setMode is MAIN THREAD (the editor's UI thread /
/// the state-restore path -- the same writer contract the bag has); the
/// getters are any thread (plain atomics/locks -- seqlock not needed for
/// a single boolean and its saved-wet companion).
class IEngineVoiceControl : public Steinberg::FUnknown
{
public:
    /// Set the ENGINE-VOICE mode flag. MAIN THREAD. `on` != 0 turns the
    /// mode ON: the processor remembers the CURRENT WetDry as the
    /// restore value (engineVoiceSavedWet -- bookkeeping only; the
    /// parameter macro itself is performed by the editor through the
    /// normal host-legal gesture path, BEFORE this call, so the surface
    /// still carries the pre-mode value at the moment setMode reads it).
    /// Turning OFF keeps the remembered value (the next OFF macro
    /// restores it). Returns kResultFalse for a non-finite/invalid
    /// argument state (never in practice -- defensive).
    virtual tresult PLUGIN_API setMode(int32 on) = 0;

    /// Read the mode flag and the remembered pre-mode WetDry. Any thread.
    /// Returns kResultFalse on null outs (defensive).
    virtual tresult PLUGIN_API getMode(int32* onOut,
                                       double* savedWetOut) = 0;

    /// The R57 WORLD ADMISSION read (the "no silent fallback" law):
    /// `admittedOut` = the instance count the ACTIVE WORLD bank actually
    /// admitted on THIS machine (the calibrated cap; == the requested 16
    /// when the machine measured enough headroom); `requestedOut` = the
    /// requested voice count. A non-WORLD or inactive bank reports
    /// admitted == requested == the instance count (no capping). Any
    /// thread (the bank host's own state read under its lock).
    virtual tresult PLUGIN_API getWorldAdmission(int32* admittedOut,
                                                 int32* requestedOut) = 0;

    static const Steinberg::FUID iid;
    DECLARE_CLASS_IID (IEngineVoiceControl, 0xE57C0D3A, 0x2F49B5E1,
                       0x8AA36F07, 0x5D2C9E64)
};

}  // namespace vst3wrap
}  // namespace octavox

#endif  // OCTAVOX_ENGINE_VOICE_H
