// ---------------------------------------------------------------------------
// PITCHLAB R58 -- THE MOTOR LOAD vendor interface (the stutter made visible)
// ============================================================================
// PROVENANCE: our own design. No code from the original Eventide Octavox
// plug-in; the original binary was never executed.
//
// WHY A VENDOR INTERFACE (the R29/R31/R56/R57 pattern, the fourth of the
// line): the load governance is NOT a host parameter (the R52 surface law:
// the count stays 80, the iron rule 3 intact) — the admission caps and the
// bank telemetry surface through THIS interface, answered by the processor's
// queryInterface NEXT TO the base chain (IPitchTelemetry, IBagSurface,
// IEngineVoiceControl), keeping the 80-parameter automation surface
// byte-frozen.
//
// WHAT IT SERVES (the owner's stutter report's own answer): the R58 general
// admission law caps every engine's bank instance count at THIS machine's
// measured capacity (the R57 WORLD law generalised — see voice_bank_host.h)
// and the kernel's starvation telemetry already counts the dry fallback.
// THE LOAD LINE reads THIS interface: the banner's N/16 (the capped engines,
// "no silent fallback") and the LIVE dry/starve split (the audible stutter
// as a visible number — the owner's "akadozik a hang" becomes a meter).
// ---------------------------------------------------------------------------
#ifndef OCTAVOX_MOTOR_LOAD_H
#define OCTAVOX_MOTOR_LOAD_H

#include "pluginterfaces/base/funknown.h"

namespace octavox {
namespace vst3wrap {

using Steinberg::int32;
using Steinberg::tresult;

/// The R58 motor-load vendor interface served by the processor
/// (queryInterface). Every getter is ANY THREAD (the processor caches the
/// polled state in atomics — the 50 ms duty's own law; the reads are
/// plain loads).
class IMotorLoad : public Steinberg::FUnknown
{
public:
    /// The bank's ADMISSION pair (the general admission law's display):
    /// `admittedOut` = the ACTIVE host's admitted instance count (the
    /// kernel's prepare clamp result; 0 when no active host), requested =
    /// the wrapper's constant ask (the voice capacity, 16). The pair is
    /// the banner's N/16 — the "no silent fallback" law's visible trade
    /// (a voice over the cap stays on the frozen core's bank 0; in
    /// ENGINE-VOICE mode the muted core makes it inaudible — the N/16
    /// says exactly that).
    virtual tresult PLUGIN_API getBankAdmission(int32 bank,
                                                 int32* admittedOut,
                                                 int32* requestedOut) = 0;

    /// The bank's LIVE MOTOR LOAD (the stutter made visible): the dry
    /// percent over the served voice-frames of the LAST poll window (the
    /// 50 ms duty's delta — the realtime lane's dry-fallback fraction;
    /// the audible stutter's own meter) + the R55 starvation events of
    /// the window (steady-state dry runs past the warm horizon). 0/0 when
    /// the bank serves clean — the healthy state's own number.
    virtual tresult PLUGIN_API getMotorLoad(int32 bank,
                                            double* dryPercentOut,
                                            int32* starveEventsOut) = 0;

    static const Steinberg::FUID iid;
    DECLARE_CLASS_IID (IMotorLoad, 0x4D4F544F, 0x4C4F4144,
                       0x52353821, 0x9A3C7E11)
};

}  // namespace vst3wrap
}  // namespace octavox

#endif  // OCTAVOX_MOTOR_LOAD_H
