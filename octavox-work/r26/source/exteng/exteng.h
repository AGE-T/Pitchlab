#pragma once

// ---------------------------------------------------------------------------
// OCTAVOX EXTENG — the collector engine-kit extraction (R52; see
// PITCHLAB_R51_ENGINE_INTEGRATION_FEASIBILITY.md §11.1, the approved plan)
// ============================================================================
// PROVENANCE: the files under exteng/ are VERBATIM MOVES from the PitchLab
// collector line (branch audit-fixes-world-signalsmith-pixel-ui @ 002f8ed1,
// pitch-lab/src/{core,engines}) — byte-identical engine sources except
// engine_registry.cpp, whose single registration point is the exteng subset
// (the divergence is recorded at that point in the file). The `pitchlab`
// namespace is kept verbatim (it does not collide with `octavox`).
// The collector's engine contract (exteng/core/pitch_engine.h) is frozen:
// configure -> prepare -> process/finish, block streaming, zero allocation
// in process(), typed parameter bag, per-input-frame ratio curve.
//
// This umbrella header exposes the ONE registry instance this process uses
// (fill -> seal -> read-only; the collector's own lifecycle law) plus the
// R52 bank-facing surface. Nothing under exteng/ includes octavox headers
// and nothing in octavox includes exteng headers except through this
// umbrella and voice_bank_host.
// ---------------------------------------------------------------------------

#include <memory>

#include "core/engine_registry.h"
#include "core/pitch_engine.h"

namespace octavox {
namespace exteng {

/// The process-wide engine registry: filled once (lazily, main thread),
/// sealed, then read-only for the process lifetime. The registry content is
/// the exteng subset (see exteng/core/engine_registry.cpp).
pitchlab::EngineRegistry& registry();

/// The bank-capable engine ids in REGISTRY ORDER (the stable selector order
/// — appended only, never reordered; the collector's index law). R52:
/// native.vardelay. R53: + pv.classic, pv.phaselocked, varispeed. R54:
/// + native.timepitch (the psync/fd character modes, the streaming pYIN
/// tracker under exteng/analysis/), native.signalsmith (the float class,
/// the tracked base, MIT vendored under exteng/signalsmith-*/). R55:
/// + native.world (the deep bank — the WORLD vocoder, modified-BSD vendored
/// under exteng/world/, the heaviest class under the admission cap).
const char* const* bankEngineIds();
int bankEngineCount();

/// Factory convenience: construct by id (nullptr when unknown).
std::unique_ptr<pitchlab::PitchEngine> makeEngine(const char* engineId);

/// The per-engine geometry inputs for bankLatencyFrames — the wrapper's
/// preset-baked knobs (the R52 surface law: the engine's own knobs are NOT
/// host parameters; the same fields live in bank::BankConfig and the two
/// must stay in sync — voice_bank_host.cpp's prepare passes its BankConfig
/// through here, so the Λ law has ONE definition).
struct BankGeometryIn {
    double crossfadeFrames = 1024.0;  ///< vardelay W (the seam crossfade)
    int fftSize = 2048;               ///< pv N (the FFT size == the seam)
    int hopSize = 512;                ///< pv H (the hop)
    double envelopeSemitones = 48.0;  ///< varispeed envelope cap (the
                                      ///< no-clamp default == the engine's
                                      ///< ±48 st domain)
    int maxBlockFrames = 512;         ///< the caller's block bound — the
                                      ///< R54 EMISSION READ-TAIL term: the
                                      ///  wet-grid chain-Λ gains 2*maxBlock
                                      ///< (the mix reads its block's TAIL
                                      ///< maxBlock-1 beyond the Λ point while
                                      ///< the worker's producing pass for the
                                      ///< SAME block cannot complete before
                                      ///< the mix — the frontier the mix
                                      ///< sees is one pass, one block, behind
                                      ///< — see PITCHLAB_ROUND54_FINDINGS.md
                                      ///< §2; the pv seam band's root cause)
    int timepitchMode = 2;            ///< R54: native.timepitch's mode (the
                                      ///< §6.6 mode-scoped DurationBehaviour:
                                      ///< 0 fixed / 1 adaptive = Preserving
                                      ///< wet-grid; 2 pitch_synced /
                                      ///< 3 pitch_formant = RateFollowing
                                      ///< windowed-splice — the collector's
                                      ///< Task-33 continuation correction;
                                      ///< the descriptor's own field stays
                                      ///< Preserving, the mode is the truth)
    int timepitchWindowFrames = 2048; ///< R54: N — the timepitch window (the
                                      ///< fixed/adaptive wet-grid seam and
                                      ///< the Λ term; the collector default)
    int signalsmithPreset = 0;        ///< R54: 0 = the library's default
                                      ///< (block 0.12 s / interval 0.03 s),
                                      ///< 1 = "cheaper" (0.10 / 0.04, split
                                      ///< computation) — the closed-form
                                      ///< latency bound follows the preset
};

/// The bank-facing latency bound for an engine id at a sample rate — the
/// BankHost's chain-Λ composition (the realtime adapter's law, not the
/// engine's offline declaration; the geometry table mirrors the collector's
/// chainGeometry verbatim — see voice_bank_host.cpp for the full table and
/// PITCHLAB_ROUND53_FINDINGS.md for the recorded decisions). Returns a
/// negative value for an unknown id.
int64_t bankLatencyFrames(const char* engineId, const BankGeometryIn& g,
                          double sampleRate);

}  // namespace exteng
}  // namespace octavox
