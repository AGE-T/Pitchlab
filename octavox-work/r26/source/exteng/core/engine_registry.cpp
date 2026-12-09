#include "core/engine_registry.h"

#include <stdexcept>
#include <string>

#include "engines/vardelay_engine.h"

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
// content == THIS build's implemented engines. R52 ships native.vardelay
// (the least-dependency seam proof, PITCHLAB_R51 §10 outcome 5); R53+
// appends the spectral engines (pv.classic/phaselocked, varispeed) at this
// point — appended only, the earlier selector indices never move (the
// collector's own law).
// ---------------------------------------------------------------------------

void registerProductionEngines(EngineRegistry& registry) {
  registry.registerEngine(vardelayEngineDescriptor());
  // R53+: pvClassicEngineDescriptor(), pvPhaseLockedEngineDescriptor(),
  //       varispeedEngineDescriptor(), timePitchEngineDescriptor(),
  //       signalsmithEngineDescriptor(), stftEngineDescriptor(),
  //       worldEngineDescriptor() — appended in registry order as each
  //       extraction round lands (the exteng subset law).
}

}  // namespace pitchlab
