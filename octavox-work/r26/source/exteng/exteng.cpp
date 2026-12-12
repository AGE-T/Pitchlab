// exteng.cpp — the registry singleton + the R52 bank-facing surface.
// See exteng.h for the provenance record (the verbatim-move law).

#include "exteng.h"

#include <algorithm>
#include <cmath>
#include <mutex>

// R54: the character-bank composition helpers — the streaming tracker's
// lag/release constants (the psync splice Λ) and the Signalsmith latency
// bound (the time-aligned wet-grid extension + Λ).
#include "analysis/pitch_tracker_streaming.h"
#include "analysis/spectral.h"
#include "engines/signalsmith_engine.h"
// R55: the deep-bank composition helper — the WORLD engine's declared
// latency (the chunk/crossfade/context/headroom composition).
#include "engines/world_engine.h"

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
  // windowed-splice geometry). R54: the character banks — native.timepitch
  // (the psync/fd modes with the streaming pYIN tracker, exteng/analysis/)
  // and native.signalsmith (the float class + the tracked base, MIT vendored
  // under exteng/signalsmith-{stretch,linear}/).
  static const char* const kIds[] = {"native.vardelay", "native.pv.classic",
                                     "native.pv.phaselocked", "native.varispeed",
                                     "native.timepitch", "native.signalsmith",
                                     "native.world"};
  return kIds;
}

int bankEngineCount() { return 7; }

std::unique_ptr<pitchlab::PitchEngine> makeEngine(const char* engineId) {
  if (engineId == nullptr) return nullptr;
  const pitchlab::EngineDescriptor* d = registry().findById(engineId);
  if (d == nullptr || d->factory == nullptr) return nullptr;
  return d->factory();
}

int64_t bankLatencyFrames(const char* engineId, const BankGeometryIn& g,
                          double sampleRate) {
  // The BANK-CHAIN Λ (the realtime host-path bound) — the collector adapter's
  // chainGeometry law (realtime_adapter.cpp), mirrored per engine PLUS the
  // R54 EMISSION READ-TAIL term (the pv seam band's root cause, measured and
  // fixed this round — see PITCHLAB_ROUND54_FINDINGS.md §2):
  //   vardelay   Λ = W + kKernelMargin + kLatencySafety + 2·maxBlock
  //               (W = the engine's crossfade_frames — the fade-before
  //               lookahead, NOT the engine's offline E + k declaration)
  //   pv.*       Λ = N + H + kKernelMargin + kLatencySafety + 2·maxBlock
  //               (N = fft_size == the seam, H = the hop)
  //   varispeed  Λ = ceil((envMax − 1) · windowO) + kKernelMargin + kLatencySafety
  //               (windowed-splice; windowO = max(64, 0.2 s · fs), envMax =
  //               min(2^(envelopeSemitones/12), the engine's 16.0 domain) —
  //               the R53 envelope-scoping decision: the ±48 st default is
  //               the engine's own domain (the no-clamp law); a tighter
  //               preset-baked envelope trades the ±reach for latency —
  //               see PITCHLAB_ROUND53_FINDINGS.md §the varispeed envelope)
  //
  // THE R54 TERM (the wet-grid engines only — vardelay and the pv family;
  // the varispeed's own geometry already carries an O-wide slack ≥ the
  // term): the mix reads its block's TAIL (maxBlock − 1 frames beyond the
  // Λ point) while the worker's producing pass for the SAME block
  // completes only AFTER the mix has read (the pass wakes at the dispatch
  // and takes a fraction of the block period; the mix's read loop finishes
  // in microseconds) — the frontier the mix can see is the PREVIOUS pass's,
  // one full block behind the input frontier. An emission read at exactly
  // the chain Λ therefore trails the producible frontier by
  // 2·maxBlock − 1 − delaySamples frames; when the engine's in-situ
  // production reach (~1.9k for the pv family, quantised by the hop) makes
  // that number positive, a DETERMINISTIC dry band (measured: 31-32
  // voice-frames per block per voice — byte-identical on the 2-core
  // sandbox and the 4-vCPU CI runner, machine-speed-independent) opens on
  // every block. The term +2·maxBlock restores the margin; the vardelay
  // was never hit because the CORE's 2304 dominates its report (the
  // compensation band 2304 − 1120 = 1184 ≥ 2·512) — the pv family's Λ
  // (2656) was itself the plugin's max, so its band was exactly zero.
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
    const int64_t tail = 2 * (g.maxBlockFrames > 0 ? g.maxBlockFrames : 512);
    return static_cast<int64_t>(w) + kKernelMargin + kLatencySafety + tail;
  }
  if (id == "native.pv.classic" || id == "native.pv.phaselocked") {
    const int64_t n = g.fftSize > 0 ? g.fftSize : 2048;
    const int64_t h = g.hopSize > 0 ? g.hopSize : 512;
    const int64_t tail = 2 * (g.maxBlockFrames > 0 ? g.maxBlockFrames : 512);
    return n + h + kKernelMargin + kLatencySafety + tail;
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
  if (id == "native.timepitch") {
    // R54: the MODE-SCOPED composition (the collector's chainGeometry, the
    // Task-33 continuation correction, mirrored verbatim):
    //   fixed/adaptive (mode < 2): the WET-GRID whole-window bound
    //     Λ = N + 2K + 256 + 2*maxBlock  (the host-path correction: the
    //     engine's own offline N/2 + Hs + 2K + 64 is the zero-pad schedule,
    //     NOT the realtime production delay — the owner's Fixed-crackle
    //     root-cause; K = 16 the §7 Standard half-width) + the R54
    //     read-tail term.
    //   pitch_synced/pitch_formant (mode >= 2): the WINDOWED-SPLICE
    //   adaptation (the flat grid cannot serve the rate-following MC90
    //     production — the recorded §3 verdict):
    //     engineLatIn = 2*pMax + 2K + 128 + trackerLag + trackerRelease
    //     windowO    = max(0.2 s, 2*trackerWin + 4*pMax) * fs
    //     Λ = engineLatIn + ceil((envMax - 1)*windowO) + margins
    //     (envelope-scoped: envMax = min(2^(st/12), the engine's 4.0
    //     domain) — the varispeed law, the engine-domain cap).
    //   The splice class carries its own window-wide slack (>= the read
    //   tail) — NO extra term (the varispeed precedent).
    const int mode = (g.timepitchMode >= 0 && g.timepitchMode <= 3)
                         ? g.timepitchMode
                         : 2;
    if (mode >= 2) {
      constexpr int kResamplerK = 16;  // §7 Standard half-width (frozen)
      const double pMax = std::floor(sampleRate / 50.0);
      const int64_t engineLatIn =
          static_cast<int64_t>(2.0 * pMax) + 2 * kResamplerK + 128 +
          pitchlab::analysis::trackerLagFrames(sampleRate, pMax, 4) +
          pitchlab::analysis::trackerReleaseMargin(sampleRate, pMax);
      const int64_t trackerWin =
          pitchlab::analysis::analysisStftFrames(sampleRate);
      const int64_t windowO =
          std::max<int64_t>(
              std::llround(kVarispeedWindowSeconds * sampleRate),
              2 * trackerWin + 4 * static_cast<int64_t>(pMax));
      double st = g.envelopeSemitones;
      if (!std::isfinite(st) || st <= 0.0) st = 48.0;
      const double envMax = std::min(std::exp2(st / 12.0), 4.0);
      return engineLatIn +
             static_cast<int64_t>(
                 std::ceil((envMax - 1.0) * static_cast<double>(windowO))) +
             kKernelMargin + kLatencySafety;
    }
    const int64_t n = std::min<int64_t>(std::max<int64_t>(
                          g.timepitchWindowFrames > 0
                              ? g.timepitchWindowFrames
                              : 2048,
                          64),
                          16384);
    constexpr int kResamplerK = 16;
    const int64_t tail = 2 * (g.maxBlockFrames > 0 ? g.maxBlockFrames : 512);
    return n + 2 * kResamplerK + 256 + tail;
  }
  if (id == "native.signalsmith") {
    // R54: the TIME-ALIGNED wet-grid (the collector's world/signalsmith
    // pattern: the job input extends by the library's own latency so
    // finish() is never needed) + the read-tail term.
    //   Λ = signalsmithLatencyBoundFrames(fs, preset) + margins + 2*maxBlock
    // (the bound is the preset's closed-form upper bound — block 0.12 s +
    // interval 0.03 s + 8 at "default"; the float class's determinism is
    // per-build pinned, NOT cross-build bit-exact — the doctrine record).
    const int preset = g.signalsmithPreset == 1 ? 1 : 0;
    const int64_t tail = 2 * (g.maxBlockFrames > 0 ? g.maxBlockFrames : 512);
    return pitchlab::signalsmithLatencyBoundFrames(sampleRate, preset) +
           kKernelMargin + kLatencySafety + tail;
  }
  if (id == "native.world") {
    // R55: the DEEP BANK — the collector's chainGeometry world/signalsmith
    // branch mirrored (worldLatencyFrames = the engine's own declared L:
    // the 80 ms analysis chunk + the 10 ms crossfade + the 45 ms context
    // + the 80 ms worker headroom ≈ 0.215 s @48k; the DIO and Harvest
    // methods share the SAME L — both headroom constants are 80 ms, the
    // collector's own measured decision) PLUS the R54 emission read-tail
    // term (the wet-grid law: the mix reads its block's tail beyond the Λ
    // point while the worker's pass completes only after the mix — every
    // wet-grid engine carries it; see PITCHLAB_ROUND54_FINDINGS.md §2).
    //   Λ = worldLatencyFrames(fs) + kKernelMargin + kLatencySafety + 2*maxBlock
    // The engine's declared L already carries its own production headroom
    // (the 80 ms term), so the in-situ reach deficit is negative at the Λ
    // point — the tail term keeps the pass-visibility margin honest.
    const int64_t tail = 2 * (g.maxBlockFrames > 0 ? g.maxBlockFrames : 512);
    return pitchlab::worldLatencyFrames(sampleRate, false) +
           kKernelMargin + kLatencySafety + tail;
  }
  return -1;
}

}  // namespace exteng
}  // namespace octavox
