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
#define OCTAVOX_BUILD_TAG_STR "R52"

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
DECLARE_UID(OctavoxNativeProcessorUID, 0x97905EF3, 0xD2A61A41, 0x4F6CCC9D, 0x39BA6054)  // R52 mint
/// Module factory UID (R44 round-tagged mint {74321e01-1c8e-c84c-583a-
/// 0333a095b8e1}; the lineage {7C5F93E2-4B18-4D7A-9E6C-3A2B8F1D5C44} retired).
DECLARE_UID(OctavoxNativeFactoryUID, 0xD8430E98, 0xA5CAD13E, 0x5E5AE63A, 0xA6B35D81)  // R52 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6) && defined(OCTAVOX_VST3_DET_HYBRID)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6 Hybrid " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6_Hybrid_" OCTAVOX_BUILD_TAG_STR;
/// Processor class FUID (R44 round-tagged mint; the R21 deterministic mint
/// {BD4A5DDF-24B1-2C39-DD2B-7F74A7A867CB} retired with the older builds).
DECLARE_UID(OctavoxNativeProcessorUID, 0xF32A3ECE, 0x672BA3FE, 0x4765F9CE, 0x7C49A80C)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x1BCF0EDE, 0xCB793D2E, 0xBE3BFF28, 0x4CD136BC)  // R52 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6) && defined(OCTAVOX_VST3_DET_FULLRATE)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6 FullRate " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6_FullRate_" OCTAVOX_BUILD_TAG_STR;
/// OFFLINE/BENCHMARK ONLY (96.8% of CPU at 96 kHz) -- not a shipped mode.
DECLARE_UID(OctavoxNativeProcessorUID, 0x62A972C1, 0x93BDFCE0, 0x117BF7B8, 0xA0C913FF)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0xA1D3F7A7, 0x3D23427D, 0x2DCD23CF, 0x45336266)  // R52 mint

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
DECLARE_UID(OctavoxNativeProcessorUID, 0x728BC595, 0xC006A32B, 0xB1D5741B, 0x117515E6)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x661A3F26, 0x61BACD42, 0x2A3704A5, 0x076779C8)  // R52 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6Q) && defined(OCTAVOX_VST3_DET_HYBRID)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6Q Hybrid " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6Q_Hybrid_" OCTAVOX_BUILD_TAG_STR;
DECLARE_UID(OctavoxNativeProcessorUID, 0x6401DE4C, 0x13070B31, 0xB72BB728, 0x639C783F)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x5D763DA3, 0x407DE9F7, 0xA9620B6A, 0x751F180C)  // R52 mint

#elif defined(OCTAVOX_VST3_INTERP_LAGRANGE6Q) && defined(OCTAVOX_VST3_DET_FULLRATE)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer Lagrange6Q FullRate " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_Lagrange6Q_FullRate_" OCTAVOX_BUILD_TAG_STR;
DECLARE_UID(OctavoxNativeProcessorUID, 0x40E9D35B, 0xD2D4B222, 0x71945251, 0x85F2E9FC)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x4A1DF3C8, 0xBEEA2AC2, 0x3C219FC3, 0x1F3B94D8)  // R52 mint

// ---- OBSKERNEL6 ----------------------------------------------------------
#elif defined(OCTAVOX_VST3_INTERP_OBSKERNEL6) && defined(OCTAVOX_VST3_DET_DECIMATED)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer ObsKernel6 Balanced " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_ObsKernel6_Balanced_" OCTAVOX_BUILD_TAG_STR;
/// Processor class FUID (R44 round-tagged mint; the R18-R39 identity
/// {E3E7FA70-6A38-0D35-B05F-64B91F1E2689} retired with the older builds).
DECLARE_UID(OctavoxNativeProcessorUID, 0x780B5B5F, 0xFA5E6603, 0x2A72D35E, 0x5F3333BA)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0xA098CF8B, 0xB8B3E0C9, 0xA5651AA0, 0xD504E67A)  // R52 mint

#elif defined(OCTAVOX_VST3_INTERP_OBSKERNEL6) && defined(OCTAVOX_VST3_DET_HYBRID)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer ObsKernel6 Hybrid " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_ObsKernel6_Hybrid_" OCTAVOX_BUILD_TAG_STR;
DECLARE_UID(OctavoxNativeProcessorUID, 0x370A5062, 0xBD1632C7, 0x587962E1, 0x2BF92D99)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0xF8D2E89C, 0xE447E135, 0xA8F4AAFD, 0x540A1833)  // R52 mint

#elif defined(OCTAVOX_VST3_INTERP_OBSKERNEL6) && defined(OCTAVOX_VST3_DET_FULLRATE)

constexpr const char* kPluginDisplayName =
    "PitchLab Harmonizer ObsKernel6 FullRate " OCTAVOX_BUILD_TAG_STR;
constexpr const char* kBundleName =
    "PitchLab_ObsKernel6_FullRate_" OCTAVOX_BUILD_TAG_STR;
/// OFFLINE/BENCHMARK ONLY -- not a shipped mode.
DECLARE_UID(OctavoxNativeProcessorUID, 0x5B6F1BC2, 0x5149D59A, 0x20832BF5, 0x020E9C23)  // R52 mint
DECLARE_UID(OctavoxNativeFactoryUID, 0x0B55077D, 0xF61155BB, 0xB4EA4F75, 0xB7AFC5C4)  // R52 mint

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
