#include "core/engine_registry.h"

#include <stdexcept>
#include <string>

#include "engines/pv_classic_engine.h"
#include "engines/pv_phaselocked_engine.h"
#include "engines/signalsmith_engine.h"
#include "engines/timepitch_engine.h"
#include "engines/varispeed_engine.h"
#include "engines/vardelay_engine.h"
#include "engines/world_engine.h"

namespace pitchlab {

void EngineRegistry::registerEngine(EngineDescriptor descriptor) {
  if (sealed_) {
    throw std::logic_error("engine registry is sealed; cannot register '" +
                           std::string(descriptor.info.id ? descriptor.info.id : "<null>") + "'");
  }
  if (descriptor.info.id == nullptr || descriptor.info.id[0] == '\0') {
    throw std::logic_error("engine id must not be empty");
  }
  if (descriptor.factory == nullptr) {
    // §4.2.1 item 5: registry content == implemented engines; an entry is
    // constructible by definition (the anti-fake-engine rule).
    throw std::logic_error("engine descriptor '" + std::string(descriptor.info.id) +
                           "' has no factory (an unconstructible engine must not be registered)");
  }
  if (findById(descriptor.info.id) != nullptr) {
    throw std::logic_error("duplicate engine id '" + std::string(descriptor.info.id) + "'");
  }
  engines_.push_back(std::move(descriptor));
}

void EngineRegistry::seal() { sealed_ = true; }

const EngineDescriptor* EngineRegistry::findById(std::string_view id) const {
  for (const EngineDescriptor& d : engines_) {
    if (id == d.info.id) return &d;
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// THE EXTENG REGISTRATION POINT (R52 divergence from the collector
// 002f8ed1, recorded — the one deliberate edit of the verbatim move).
//
// The collector's engine_registry.cpp registers all TEN production engines
// at this single point (its architecture §D.6 law: registry content ==
// implemented engines). The choir's exteng extraction carries only the
// engines moved so far, and the SAME law binds HERE: this build's registry
// content == THIS build's implemented engines. R52 shipped native.vardelay
// (the least-dependency seam proof, PITCHLAB_R51 §10 outcome 5); R53 appends
// the spectral banks — pv.classic, pv.phaselocked (pocketfft under
// exteng/pocketfft/, BSD-3-Clause, the ORIGIN.toml pin) and varispeed (the
// windowed-splice geometry) — appended only, the earlier selector indices
// never move (the collector's own law). R54+ appends the character/deep
// engines at this point.
// ---------------------------------------------------------------------------

void registerProductionEngines(EngineRegistry& registry) {
  registry.registerEngine(vardelayEngineDescriptor());       // R52 (index 0)
  registry.registerEngine(pvClassicEngineDescriptor());      // R53 (index 1)
  registry.registerEngine(pvPhaseLockedEngineDescriptor());  // R53 (index 2)
  registry.registerEngine(varispeedEngineDescriptor());      // R53 (index 3)
  // R54: the character banks — the unified time-pitch engine (the psync/fd
  // modes with the streaming pYIN tracker, analysis/ moved alongside) and
  // the Signalsmith Stretch integration (MIT, vendored under
  // exteng/signalsmith-{stretch,linear}/, the float class). Both appended
  // in the collector's registry order (timepitch idx 5, signalsmith idx 7
  // there); the earlier selector indices never move (the append-only law).
  registry.registerEngine(timePitchEngineDescriptor());      // R54 (index 4)
  registry.registerEngine(signalsmithEngineDescriptor());    // R54 (index 5)
  // R55: the deep bank — the WORLD vocoder (the source-filter character
  // engine: Harvest/DIO F0 + CheapTrick envelope + D4C aperiodicity +
  // synthesis, the heaviest class; the vendored WORLD v1.0.1 under
  // exteng/world/, modified-BSD, the ORIGIN.toml pin). Appended in the
  // collector's registry order (world idx 6 there); the earlier selector
  // indices never move (the append-only law).
  registry.registerEngine(worldEngineDescriptor());          // R55 (index 6)
}

}  // namespace pitchlab
