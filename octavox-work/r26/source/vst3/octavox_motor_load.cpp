// ---------------------------------------------------------------------------
// PITCHLAB R58 -- the motor-load vendor interface: the class FUID
// ============================================================================
// The single definition of IMotorLoad::iid, compiled into octavox_core_vst3
// so EVERY consumer (the module, the wrapper tests, the editor's view) links
// the same symbol -- the R31 IPitchTelemetry pattern
// (octavox_telemetry_interface.cpp), the R57 IEngineVoiceControl precedent,
// verbatim. See octavox_motor_load.h for the provenance note.
// ---------------------------------------------------------------------------
#include "octavox_motor_load.h"

namespace octavox {
namespace vst3wrap {

DEF_CLASS_IID (IMotorLoad)

}  // namespace vst3wrap
}  // namespace octavox
