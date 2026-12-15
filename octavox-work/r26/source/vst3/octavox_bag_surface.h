// ---------------------------------------------------------------------------
// PITCHLAB R56 -- the BANK BAG vendor interface (the surface closure)
// ============================================================================
// PROVENANCE: our own design. No code from the original Eventide Octavox
// plug-in; the original binary was never executed.
//
// WHY A VENDOR INTERFACE (the R29 finding's law, the R31 pattern): the
// per-engine configuration knobs are NOT host parameters (the R52 surface
// law: the parameter count stays 80, the R52 iron rule 3 intact) -- they
// surface as the BANK BAG through THIS interface, answered by the
// processor's queryInterface NEXT TO the base chain (exactly the way
// IPitchTelemetry is served), keeping the 80-parameter automation surface
// byte-frozen. The editor's generated BANKS panel drives its edits through
// setBagValue; the preset strip's program load and the matcher read through
// getBagValue; the blob v12 section carries the same values.
//
// SEMANTICS: the bag is the fixed canonical coordinate space
// (octavox_bank_bag.h): 4 banks x 10 slots, canonical-default initialised
// (the R55 preset-baked constants -- the default-neutrality law). A
// setBagValue call sanitises through the descriptor table's value law,
// bumps the bank's CONFIG EPOCH (a bag edit is a config swap at the same
// engine index -- the R53 retire/fade/adopt machinery delivers it), and
// the live L report follows the swap mid-stream when the axis moves the
// latency.
// ---------------------------------------------------------------------------
#ifndef OCTAVOX_BAG_SURFACE_H
#define OCTAVOX_BAG_SURFACE_H

#include "pluginterfaces/base/funknown.h"

namespace octavox {
namespace vst3wrap {

using Steinberg::int32;
using Steinberg::tresult;

/// The R56 bank-bag vendor interface served by the processor
/// (queryInterface). Any thread for the readers (the value caches are
/// seqlock-consistent); writers are MAIN THREAD (the editor's UI thread /
/// the state-restore path -- the same contract the parameter surface's
/// performEdit path has).
class IBagSurface : public Steinberg::FUnknown
{
public:
    /// Write one bag slot of bank `bank` (0..3), key `key` (0..9): the
    /// value is sanitised through the descriptor table's law, the bank's
    /// config epoch bumps (the swap delivery), and the change is carried
    /// by the next getState. Returns kResultFalse for out-of-range
    /// bank/key or a non-finite value.
    virtual tresult PLUGIN_API setBagValue(int32 bank, int32 key,
                                           double value) = 0;

    /// Read one bag slot of bank `bank`, key `key` (the LIVE value; the
    /// canonical default when never edited). Returns kResultFalse for
    /// out-of-range indices.
    virtual tresult PLUGIN_API getBagValue(int32 bank, int32 key,
                                           double* valueOut) = 0;

    /// The bank's CONFIG EPOCH (monotone from 1; bumps on every bag edit
    /// -- the swap detection compares it with the active host's adopted
    /// epoch). Read-only diagnostics for the advanced hosts/tools.
    virtual Steinberg::uint64 PLUGIN_API getBagEpoch(int32 bank) = 0;

    static const Steinberg::FUID iid;
    DECLARE_CLASS_IID (IBagSurface, 0xB56A9C51, 0x4E27B3A8, 0x91D4F0C2, 0x6A8E4B17)
};

}  // namespace vst3wrap
}  // namespace octavox

#endif  // OCTAVOX_BAG_SURFACE_H
