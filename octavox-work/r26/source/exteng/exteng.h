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
/// — appended only, never reordered; the collector's index law). R52: one
/// entry. The bank `engine` parameter's plain value indexes THIS list.
const char* const* bankEngineIds();
int bankEngineCount();

/// Factory convenience: construct by id (nullptr when unknown).
std::unique_ptr<pitchlab::PitchEngine> makeEngine(const char* engineId);

/// The bank-facing latency bound for an engine id at a sample rate — the
/// BankHost's chain-Λ composition (the realtime adapter's law, not the
/// engine's offline declaration; see voice_bank_host.cpp for the geometry
/// table). Returns a negative value for an unknown id.
int64_t bankLatencyFrames(const char* engineId, double crossfadeFrames,
                          double sampleRate);

}  // namespace exteng
}  // namespace octavox
