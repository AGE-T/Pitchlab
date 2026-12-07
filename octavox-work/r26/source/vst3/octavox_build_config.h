// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER (formerly the "OctavoxRE" wrapper) -- VST3 wrapper
// BUILD CONFIGURATION (R18-WDB, R21 two-axis variant matrix, R40
// round-tagged identities)
// ============================================================================
// PROVENANCE: our own independent harmonizer implementation around the
// octavox native DSP core. NOT a reproduction of the original Eventide
// Octavox plug-in; no target code; the original binary was never executed.
//
// THE CENTRAL VARIANT HELPER (the one place the build's interpolation AND
// detector selections and the per-variant VST3 identities are defined):
//
//   The CMake cache variables
//     OCTAVOX_VST3_INTERPOLATION  (LAGRANGE6 | LAGRANGE6Q | OBSKERNEL6,
//                                  default LAGRANGE6)
//     OCTAVOX_VST3_DETECTOR       (DECIMATED | HYBRID | FULLRATE,
//                                  default DECIMATED)          [R21]
//   are translated by native/vst3/CMakeLists.txt into EXACTLY ONE of
//     OCTAVOX_VST3_INTERP_LAGRANGE6 / _LAGRANGE6Q / _OBSKERNEL6
//   and EXACTLY ONE of
//     OCTAVOX_VST3_DET_DECIMATED / _DET_HYBRID / _DET_FULLRATE
//   compile definitions, visible to every wrapper consumer (the module,
//   the wrapper reference tests, the compiled-module integration tests,
//   and every state restore / initialization path).
//
// Everything variant-dependent is consumed FROM THIS HEADER ONLY:
//   * build::kDefaultInterpolation / kDefaultDetectorMode -- the wrapper's
//     compile-time default interpolation kernel and pitch detector (the
//     GENERIC DSP CORE DEFAULTS in octavox/dsp.hpp are UNCHANGED and stay
//     Interpolation::Lagrange6 / DetectorMode::Decimated -- the core tree
//     is frozen; only the wrapper's configuration layer selects).
//   * build::referenceConfig()     -- the engine configuration the wrapper
//     tests / integration tests use for their hand-driven core references
//     (core defaults + the variant selections; an OBSKERNEL6 module is
//     NEVER compared against a LAGRANGE6 reference, a HYBRID module never
//     against a DECIMATED one).
//   * build::kInterpolationName / kDetectorModeName / kBundleName /
//     kPluginDisplayName -- the obvious-to-the-user identity strings.
//   * the per-variant processor class FUIDs + factory UIDs (see below).
//
// R40 ROUND-TAGGED IDENTITY LAW (the versioned-build round, delivered on
// the user's request: "szeretnem, ha bevezetnenk egy vst verziozast a
// nevbe. A problema az, hogy mindig felul kell irjam a regit es a vst
// sem jelenik meg ugyanazzal a nevvel, nem tudom oket osszehasonlitani"):
// every delivered build carries its DELIVERY ROUND TAG in the
// user-visible names AND in its own freshly minted VST3 class identity,
// so any two delivery rounds install SIDE BY SIDE and A/B compare inside
// a host. The tag alone would NOT be enough: hosts key a VST3 plugin by
// its processor CLASS FUID (never by the bundle folder or the display
// name), and two builds that share a class FUID cannot coexist as
// separate plugins in a host's list (one loses the scan conflict) --
// which is exactly why renaming the old bundle folder never produced a
// second entry. The mint (tools/mint_round_fuids.sh) is deterministic:
// sha256 of a fixed namespace string parameterized by the round tag and
// the variant, first 16 bytes, grouped per the R21 Hybrid mint
// convention (whose namespace was reproduced byte-exactly before this
// law was written). Compatibility record:
//   * the R16-R39 lineage FUIDs are RETIRED with the installed older
//     builds: sessions pinned to them keep loading them (a host stores
//     the FUID it instantiated); deleting an old build removes only the
//     inserts that explicitly reference it -- the documented, intended
//     price of true side-by-side versions,
//   * the state blob is 'OVR1'-family and round-INDEPENDENT: a blob
//     saved by any round restores in any other (the compile-time
//     selections stay authoritative -- the R21 law, unchanged),
//   * the LAGRANGE6Q+DECIMATED auxiliary stops SHARING the Lagrange6
//     Balanced class FUID (a latent coexistence conflict of its own,
//     closed by the same law).
//
// R21 PRODUCT IDENTITY (the P0 rebrand): the user-facing product is
// "PitchLab Harmonizer" with neutral vendor metadata "PitchLab Project"
// (see octavox_ids.h). The three RECOMMENDED user-facing builds are:
//   * Lagrange6  + Decimated = "PitchLab Harmonizer Lagrange6 Balanced"
//   * Lagrange6  + Hybrid    = "PitchLab Harmonizer Lagrange6 Hybrid"
//   * ObsKernel6 + Decimated = "PitchLab Harmonizer ObsKernel6 Balanced"
// FullRate builds remain available for OFFLINE/benchmark comparisons only
// (96.8% of CPU at 96 kHz -- never the recommended real-time mode).
//
// FUID COMPATIBILITY MATRIX (pre-R40 history -- the identities below are
// the RETIRED R21-era record; the active per-round identities are minted
// per the R40 law above. All R21 implications recorded in
// PITCHLAB_ROUND21_FINDINGS.md "Identity changes"):
//   * LAGRANGE6+DECIMATED keeps the R16-R18 lineage identity:
//       processor {6F4E6258-9A31-42E1-8F3C-5A971D2B4E60}
//       factory   {7C5F93E2-4B18-4D7A-9E6C-3A2B8F1D5C44}
//     (a state blob saved by the R16-R20 "OctavoxNative"/"OctavoxRE
//     Lagrange6" module restores into this class -- same class ID,
//     renamed product; sessions referencing it by FUID keep working).
//   * LAGRANGE6Q+DECIMATED keeps the SAME lineage identity (the auxiliary
//     kernel variant of R18-R20 shared it; preserved verbatim).
//   * OBSKERNEL6+DECIMATED keeps its R18-R20 identity:
//       processor {E3E7FA70-6A38-0D35-B05F-64B91F1E2689}
//       factory   {3D4CDBC6-ACAC-BB09-077F-D5B80BD2F550}
//   * LAGRANGE6+HYBRID (the new recommended Hybrid variant) carries
//     freshly minted, deterministically derived UIDs (SHA-256 of a fixed
//     namespace string, first 16 bytes, grouped per the DECLARE_UID
//     convention; derivation recorded in PITCHLAB_ROUND21_FINDINGS.md):
//       processor {BD4A5DDF-24B1-2C39-DD2B-7F74A7A867CB}
//         = sha256("PitchLab R21 deterministic FUID mint v1 (2026-11-02)
//                   :: processor class UID for the PitchLab Harmonizer
//                   Lagrange6 Hybrid variant")[0..15]
//       factory   {5062BAD4-A7A0-F34E-B3A8-1E2EA53A5619}
//         = sha256("... :: module factory UID for the PitchLab Harmonizer
//                   Lagrange6 Hybrid variant")[0..15]
//   * every OTHER (interp x detector) combination (the FullRate benchmark
//     builds, the LAGRANGE6Q auxiliaries, OBSKERNEL6+HYBRID/FullRate)
//     carries its own deterministically minted FUIDs from the same
//     namespace ("... for the PitchLab Harmonizer <Interp> <Detector>
//     variant") -- listed below -- so no two buildable variants ever
//     share a class identity.
//
// The 38-parameter host surface is IDENTICAL in every variant: no host
// parameter is added, removed or renumbered (the interpolation and
// detector choices are COMPILE-TIME properties of the module, never
// host-visible parameters).
// ---------------------------------------------------------------------------
#pragma once

#include "octavox/dsp.hpp"

#include "pluginterfaces/base/funknown.h"

#include <string>

// ---------------------------------------------------------------------------
// THE R40 DELIVERY ROUND TAG (the single versioned-build stamp; the ONE
// place a new delivery round bumps its identity). It is carried in:
//   * the plugin display name  ("... <Variant> <TAG>"  -- the host's
//     plug-in list shows the round, so two installed rounds are told
//     apart at a glance),
//   * the bundle base name     ("PitchLab_<Variant>_<TAG>.vst3" -- no
//     delivery ever overwrites a previous one's folder),
//   * the minted class FUIDs   (the per-round identity that makes the
//     two builds genuinely distinct plugins for the host).
// CMake READS this macro from this header for the bundle directory name
// (the header stays the single identity authority; a mismatch fails the
// module-integration tests, which locate the bundle via this header).
// Bump it EVERY delivery round, together with re-minting the FUID
// matrix below (tools/mint_round_fuids.sh <TAG>).
// ---------------------------------------------------------------------------
#define OCTAVOX_BUILD_TAG_STR "R47"

namespace octavox {
namespace vst3wrap {
namespace build {

//--------------------------------------------------------------------------
// The compile-time interpolation selection (axis 1)
//--------------------------------------------------------------------------

#if defined(OCTAVOX_VST3_INTERP_OBSKERNEL6)
constexpr Interpolation kInterpSel = Interpolation::ObsKernel6;
constexpr const char* kInterpolationName = "ObsKernel6";
#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6Q)
constexpr Interpolation kInterpSel = Interpolation::Lagrange6Q;
constexpr const char* kInterpolationName = "Lagrange6Q";
#else  // default: LAGRANGE6
constexpr Interpolation kInterpSel = Interpolation::Lagrange6;
constexpr const char* kInterpolationName = "Lagrange6";
#endif

//--------------------------------------------------------------------------
// The compile-time detector selection (axis 2, R21)
//--------------------------------------------------------------------------

#if defined(OCTAVOX_VST3_DET_FULLRATE)
constexpr DetectorMode kDetectorSel = DetectorMode::FullRate;
constexpr const char* kDetectorModeName = "FullRate";
#elif defined(OCTAVOX_VST3_DET_HYBRID)
constexpr DetectorMode kDetectorSel = DetectorMode::Hybrid;
constexpr const char* kDetectorModeName = "Hybrid";
#else  // default: DECIMATED
constexpr DetectorMode kDetectorSel = DetectorMode::Decimated;
constexpr const char* kDetectorModeName = "Decimated";
#endif

/// The wrapper's default interpolation for this build.
constexpr Interpolation kDefaultInterpolation = kInterpSel;
/// The wrapper's default pitch detector for this build (R21: selectable;
/// R19/R20 shipped Decimated only; FullRate = offline/benchmark only).
constexpr DetectorMode kDefaultDetectorMode = kDetectorSel;

/// The R42 delivery round tag of THIS build (the versioned-identity law;
/// mirrors OCTAVOX_BUILD_TAG_STR for C++ consumers and the tests).
constexpr const char* kBuildTag = OCTAVOX_BUILD_TAG_STR;

//--------------------------------------------------------------------------
// The per-variant identity (display name, bundle name, FUIDs)
//--------------------------------------------------------------------------

// ---- LAGRANGE6 ----------------------------------------------------------
#if defined(OCTAVOX_VST3_INTERP_LAGRANGE6) && defined(OCTAVOX_VST3_DET_DECIMATED)

/// Plugin display name (the factory-registered class name) -- carries the
/// delivery round tag (R40: two installed rounds are told apart at a glance).
constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6 Balanced " OCTAVOX_BUILD_TAG_STR;
/// VST3 bundle/package base name (PitchLab_<Variant>_<RoundTag>.vst3 -- no
/// delivery round ever overwrites a previous one's folder).
constexpr const char* kBundleName =
    "PitchLab_Lagrange6_Balanced_" OCTAVOX_BUILD_TAG_STR;
/// Processor class FUID (R44 round-tagged mint {204236e4-c3a2-26f6-63ef-
/// 3e1135f521e7}; the R16-R39 lineage identity {6F4E6258-9A31-42E1-8F3C-
/// 5A971D2B4E60} is RETIRED with the installed older builds -- their
/// sessions keep loading them by FUID).
DECLARE_UID(OctavoxNativeProcessorUID, 0x4B076C76, 0x513E7745, 0x1A1B8330, 0x3A89017C)  // R47 mint
/// Module factory UID (R44 round-tagged mint {74321e01-1c8e-c84c-583a-
/// 0333a095b8e1}; the lineage {7C5F93E2-4B18-4D7A-9E6C-3A2B8F1D5C44} retired).
DECLARE_UID(OctavoxNativeFactoryUID, 0xA470EB11, 0x151AC4F7, 0x3A531D9D, 0xB607B54E)  // R47 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6) && defined(OCTAVOX_VST3_DET_HYBRID)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6 Hybrid " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6_Hybrid_" OCTAVOX_BUILD_TAG_STR;
/// Processor class FUID (R44 round-tagged mint; the R21 deterministic mint
/// {BD4A5DDF-24B1-2C39-DD2B-7F74A7A867CB} retired with the older builds).
DECLARE_UID(OctavoxNativeProcessorUID, 0x5D36D3A4, 0x3B1B45C5, 0x9976E8DB, 0x85B86286)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x09487B07, 0x0B62CFAD, 0x368D43D6, 0x09D6080F)  // R47 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6) && defined(OCTAVOX_VST3_DET_FULLRATE)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6 FullRate " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6_FullRate_" OCTAVOX_BUILD_TAG_STR;
/// OFFLINE/BENCHMARK ONLY (96.8% of CPU at 96 kHz) -- not a shipped mode.
DECLARE_UID(OctavoxNativeProcessorUID, 0x900C58E8, 0x30BC5D33, 0xF229D6A2, 0x8085C845)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x11F96DFA, 0x6779B8A3, 0x49327F7B, 0xEA2A1A82)  // R47 mint

// ---- LAGRANGE6Q (auxiliary kernel variant) -------------------------------
#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6Q) && defined(OCTAVOX_VST3_DET_DECIMATED)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6Q " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6Q_" OCTAVOX_BUILD_TAG_STR;
/// Processor class FUID (R44 round-tagged mint -- the auxiliary ALSO stops
/// SHARING the Lagrange6 Balanced class FUID: two build variants with one
/// class identity could never coexist either; the shared R18-R39 lineage
/// {6F4E6258-...} retired with the older builds).
DECLARE_UID(OctavoxNativeProcessorUID, 0x3D905571, 0x73E3A5A3, 0x1D5991D4, 0xADB71490)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x106D20A8, 0xCC033C59, 0xCF17AFFC, 0x218942EB)  // R47 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6Q) && defined(OCTAVOX_VST3_DET_HYBRID)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6Q Hybrid " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6Q_Hybrid_" OCTAVOX_BUILD_TAG_STR;
DECLARE_UID(OctavoxNativeProcessorUID, 0xA22C52B2, 0x709403A7, 0x09381469, 0xB4B6D82B)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x73ECC962, 0x612DD1DD, 0x9F38D774, 0x0E75CD54)  // R47 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6Q) && defined(OCTAVOX_VST3_DET_FULLRATE)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6Q FullRate " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6Q_FullRate_" OCTAVOX_BUILD_TAG_STR;
DECLARE_UID(OctavoxNativeProcessorUID, 0x3E0A3424, 0x16413D05, 0xD13B21D9, 0xAD68C869)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x7CF2F408, 0xB46930A8, 0x26AE3430, 0x657DD25D)  // R47 mint

// ---- OBSKERNEL6 ----------------------------------------------------------
#elif defined(OCTAVOX_VST3_INTERP_OBSKERNEL6) && defined(OCTAVOX_VST3_DET_DECIMATED)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer ObsKernel6 Balanced " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_ObsKernel6_Balanced_" OCTAVOX_BUILD_TAG_STR;
/// Processor class FUID (R44 round-tagged mint; the R18-R39 identity
/// {E3E7FA70-6A38-0D35-B05F-64B91F1E2689} retired with the older builds).
DECLARE_UID(OctavoxNativeProcessorUID, 0x25C0AE90, 0x48B470D4, 0x00B865E9, 0x92C5F3DA)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x822F541D, 0xA075415D, 0x8B811F51, 0x58A0FB58)  // R47 mint

#elif defined(OCTAVOX_VST3_INTERP_OBSKERNEL6) && defined(OCTAVOX_VST3_DET_HYBRID)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer ObsKernel6 Hybrid " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_ObsKernel6_Hybrid_" OCTAVOX_BUILD_TAG_STR;
DECLARE_UID(OctavoxNativeProcessorUID, 0x238469AD, 0x5219B1BD, 0x747F3E6F, 0xA6B73206)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0xD28602D1, 0xF0345A3C, 0x01AB257D, 0xB9DB6C24)  // R47 mint

#elif defined(OCTAVOX_VST3_INTERP_OBSKERNEL6) && defined(OCTAVOX_VST3_DET_FULLRATE)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer ObsKernel6 FullRate " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_ObsKernel6_FullRate_" OCTAVOX_BUILD_TAG_STR;
/// OFFLINE/BENCHMARK ONLY -- not a shipped mode.
DECLARE_UID(OctavoxNativeProcessorUID, 0xACC3B627, 0x01C97A45, 0xBAD48D8F, 0x0445A326)  // R47 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0xA7B91893, 0x2AA8AEB0, 0x6039CE3E, 0x809C6394)  // R47 mint

#else
#error "octavox_build_config.h: no (interpolation x detector) variant selected"
#endif

//--------------------------------------------------------------------------
// The single engine-configuration helper every consumer uses
//--------------------------------------------------------------------------

/// The engine configuration for THIS build variant: the pure core defaults
/// (Config{}) with the wrapper's compile-time interpolation AND detector
/// selections pinned EXPLICITLY (both are compile-time properties of the
/// module, never host-visible parameters). Used by:
///   * the processor constructor / initialization paths,
///   * state restore (the variant selections are authoritative),
///   * the wrapper reference tests' hand-driven core references,
///   * the compiled-module integration tests' core references.
inline Config referenceConfig() {
    Config c{};  // core defaults (16.0.0: decimated detector default)
    c.interpolation = kDefaultInterpolation;
    c.detector_mode = kDefaultDetectorMode;
    return c;
}

/// The .vst3 bundle file name of THIS variant
/// (PitchLab_<Variant>_<RoundTag>.vst3 -- R40: the delivery round is part
/// of the file name, so no round's install ever overwrites another's).
inline std::string bundleFileName() { return std::string(kBundleName) + ".vst3"; }

}  // namespace build
}  // namespace vst3wrap
}  // namespace octavox
