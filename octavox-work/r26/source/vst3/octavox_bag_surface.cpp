// ---------------------------------------------------------------------------
// PITCHLAB R56 -- the bank-bag vendor interface: the class FUID
// ============================================================================
// The single definition of IBagSurface::iid, compiled into
// octavox_core_vst3 so EVERY consumer (the module, the wrapper tests, the
// editor's view) links the same symbol -- the R31 IPitchTelemetry pattern
// (octavox_telemetry_interface.cpp), verbatim. See octavox_bag_surface.h
// for the provenance note.
// ---------------------------------------------------------------------------
#include "octavox_bag_surface.h"

namespace octavox {
namespace vst3wrap {

DEF_CLASS_IID (IBagSurface)

}  // namespace vst3wrap
}  // namespace octavox
