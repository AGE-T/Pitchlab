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
  // index law). R52: native.vardelay. R53: the spectral banks (pv.classic,
  // pv.phaselocked — pocketfft under exteng/pocketfft/ — and varispeed, the
  // windowed-splice geometry).
  static const char* const kIds[] = {"native.vardelay", "native.pv.classic",
                                     "native.pv.phaselocked", "native.varispeed"};
  return kIds;
}

int bankEngineCount() { return 4; }

std::unique_ptr<pitchlab::PitchEngine> makeEngine(const char* engineId) {
  if (engineId == nullptr) return nullptr;
  const pitchlab::EngineDescriptor* d = registry().findById(engineId);
  if (d == nullptr || d->factory == nullptr) return nullptr;
  return d->factory();
}

int64_t bankLatencyFrames(const char* engineId, const BankGeometryIn& g,
                          double sampleRate) {
  // The BANK-CHAIN Λ (the realtime host-path bound) — the collector adapter's
  // chainGeometry law (realtime_adapter.cpp), mirrored verbatim per engine:
  //   vardelay   Λ = W + kKernelMargin + kLatencySafety
  //               (W = the engine's crossfade_frames — the fade-before
  //               lookahead, NOT the engine's offline E + k declaration)
  //   pv.*       Λ = N + H + kKernelMargin + kLatencySafety
  //               (N = fft_size == the seam, H = the hop)
  //   varispeed  Λ = ceil((envMax − 1) · windowO) + kKernelMargin + kLatencySafety
  //               (windowed-splice; windowO = max(64, 0.2 s · fs), envMax =
  //               min(2^(envelopeSemitones/12), the engine's 16.0 domain) —
  //               the R53 envelope-scoping decision: the ±48 st default is
  //               the engine's own domain (the no-clamp law); a tighter
  //               preset-baked envelope trades the ±reach for latency —
  //               see PITCHLAB_ROUND53_FINDINGS.md §the varispeed envelope)
  // The kernel/latency margins are the collector's frozen constants.
  if (engineId == nullptr || !(sampleRate > 0.0)) return -1;
  const std::string_view id(engineId);
  constexpr int64_t kKernelMargin = 32;
  constexpr int64_t kLatencySafety = 64;
  constexpr double kVarispeedWindowSeconds = 0.2;
  constexpr double kVarispeedEngineMaxRatio = 16.0;
  if (id == "native.vardelay") {
    double w = g.crossfadeFrames;
    if (!std::isfinite(w) || w < 0.0) w = 2048.0;  // the engine default
    return static_cast<int64_t>(w) + kKernelMargin + kLatencySafety;
  }
  if (id == "native.pv.classic" || id == "native.pv.phaselocked") {
    const int64_t n = g.fftSize > 0 ? g.fftSize : 2048;
    const int64_t h = g.hopSize > 0 ? g.hopSize : 512;
    return n + h + kKernelMargin + kLatencySafety;
  }
  if (id == "native.varispeed") {
    double st = g.envelopeSemitones;
    if (!std::isfinite(st) || st <= 0.0) st = 48.0;
    const double envMax =
        std::min(std::exp2(st / 12.0), kVarispeedEngineMaxRatio);
    const int64_t windowO = std::max<int64_t>(
        64, std::llround(kVarispeedWindowSeconds * sampleRate));
    return static_cast<int64_t>(
               std::ceil((envMax - 1.0) * static_cast<double>(windowO))) +
           kKernelMargin + kLatencySafety;
  }
  return -1;
}

}  // namespace exteng
}  // namespace octavox
