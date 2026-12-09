// exteng.cpp — the registry singleton + the R52 bank-facing surface.
// See exteng.h for the provenance record (the verbatim-move law).

#include "exteng.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace octavox {
namespace exteng {

pitchlab::EngineRegistry& registry() {
  // Function-local static: filled on first use (main thread — the BankHost
  // prepare path), sealed immediately. The registry's own law: fill -> seal
  // -> read-only; deliberate NOT static initialisation (the collector's
  // binding rule, kept verbatim).
  static pitchlab::EngineRegistry reg = [] {
    pitchlab::EngineRegistry r;
    pitchlab::registerProductionEngines(r);
    r.seal();
    return r;
  }();
  return reg;
}

const char* const* bankEngineIds() {
  // The bank-capable subset in registry order (appended only — the collector
  // index law). R52: native.vardelay. R53+ appends here as engines land.
  static const char* const kIds[] = {"native.vardelay"};
  return kIds;
}

int bankEngineCount() { return 1; }

std::unique_ptr<pitchlab::PitchEngine> makeEngine(const char* engineId) {
  if (engineId == nullptr) return nullptr;
  const pitchlab::EngineDescriptor* d = registry().findById(engineId);
  if (d == nullptr || d->factory == nullptr) return nullptr;
  return d->factory();
}

int64_t bankLatencyFrames(const char* engineId, double crossfadeFrames,
                          double sampleRate) {
  // The BANK-CHAIN Λ (the realtime host-path bound) — the collector adapter's
  // own composition for native.vardelay (realtime_adapter.cpp chainGeometry):
  //   Λ = W + kKernelMargin + kLatencySafety
  // where W = the engine's crossfade_frames (the fade-before lookahead — the
  // curve-pacing bound, NOT the engine's offline E + k zero-pad declaration).
  // The kernel/latency margins are the collector's frozen constants.
  if (engineId == nullptr || !(sampleRate > 0.0)) return -1;
  const std::string_view id(engineId);
  constexpr int64_t kKernelMargin = 32;
  constexpr int64_t kLatencySafety = 64;
  if (id == "native.vardelay") {
    double w = crossfadeFrames;
    if (!std::isfinite(w) || w < 0.0) w = 2048.0;  // the engine default
    return static_cast<int64_t>(w) + kKernelMargin + kLatencySafety;
  }
  return -1;
}

}  // namespace exteng
}  // namespace octavox
