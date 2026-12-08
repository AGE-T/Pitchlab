// ---------------------------------------------------------------------------
// PITCHLAB HARMONIZER -- VST3 wrapper: class identity (R16-P4b, R18-WDB,
// R21, R40 round-tagged identities)
// ============================================================================
// PROVENANCE: our own independent harmonizer implementation around the
// octavox native DSP core. NOT a reproduction of the original Eventide
// Octavox plug-in; no target code; the original binary was never executed.
//
// R21 PRODUCT IDENTITY (the P0 rebrand): the user-facing product is
// "PitchLab Harmonizer" with the neutral vendor "PitchLab Project".
// The historical term "Eventide Octavox" is PRESERVED throughout the
// original-target reverse-engineering documentation (docs/, evidence/)
// where it denotes the RESEARCHED BINARY -- it is removed only from
// user-facing generated product strings (bundle names, display names,
// factory metadata, moduleinfo, validation kits, build reports,
// installer/deployment paths). The internal C++ namespace
// (octavox::vst3wrap) and the historical evidence files are deliberately
// NOT renamed (provenance preservation; see PITCHLAB_ROUND21_FINDINGS.md).
//
// R18-WDB + R21 (two-axis variant matrix) + R40 (round-tagged identities):
// every identity in this header is VARIANT-CONDITIONAL and ROUND-CONDITIONAL,
// and comes from the single central build configuration helper
// octavox_build_config.h:
//
//   * OctavoxNativeProcessorUID / OctavoxNativeFactoryUID -- per-variant,
//     per-round FUIDs (minted deterministically for EVERY delivery round
//     per the R40 law -- see the mint record in octavox_build_config.h and
//     tools/mint_round_fuids.sh; the R16-R39 lineage identities are retired
//     with the installed older builds, whose sessions keep loading them).
//     THE SIDE-BY-SIDE LAW: hosts key a plugin by its class FUID, never by
//     its bundle folder or display name -- two rounds coexist as separate
//     plugins ONLY because their class identities differ.
//   * kPluginName -- the per-variant display name carrying the round tag
//     ("PitchLab Harmonizer Lagrange6 Balanced R40" / "... Lagrange6 Hybrid
//     R40" / "... ObsKernel6 Balanced R40"): the interpolation + detector
//     choice AND the delivery round are obvious in any host's plug-in list.
//
// The names of the symbols are UNCHANGED (all consumers -- factory.cpp,
// the wrapper tests, the integration harness -- keep compiling against
// octavox::vst3wrap::OctavoxNativeProcessorUID / kPluginName / ... and
// automatically pick up the variant identity of the configured build).
// ---------------------------------------------------------------------------
#pragma once

#include "octavox_build_config.h"

#include "pluginterfaces/base/funknown.h"

namespace octavox {
namespace vst3wrap {

// Per-variant, per-round FUIDs, declared in octavox_build_config.h (the
// full matrix with compatibility implications is documented there and in
// PITCHLAB_ROUND21_FINDINGS.md "Identity changes"):
//   LAGRANGE6+DECIMATED ("Balanced"): processor {2463B082-0D3A-BAAD-5CB5-B374A4A5F9BE}
//                                    factory   {C4577231-FB3D-EB97-118C-9C5C0563CC7C}
//                                    (R40 round-tagged mint; the R16-R39 lineage
//                                     {6F4E6258-...}/{7C5F93E2-...} RETIRED)
//   LAGRANGE6+HYBRID:    processor {C83AAFE4-B22D-D6F3-A58A-D3A49A28D010}
//                                    factory   {59F06D2C-7865-3E19-1264-5F849B41A73F}
//                                    (R40 round-tagged mint; the R21 mint RETIRED)
//   OBSKERNEL6+DECIMATED ("Balanced"): processor {463DFFF7-1E95-1A24-CB01-0934F8BDB2DD}
//                                    factory   {1FB51E67-F87A-A310-E7FD-813D98AC8694}
//                                    (R40 round-tagged mint; the R18-R39 identity
//                                     {E3E7FA70-...}/{3D4CDBC6-...} RETIRED)
// (DECLARE_UID form: constexpr TUID, usable by the constexpr module factory
// and directly as an FIDString by hosts/tests.)
using build::OctavoxNativeProcessorUID;
using build::OctavoxNativeFactoryUID;

/// Plugin identity strings (factory registration) -- per-variant display
/// name making the interpolation + detector choice obvious. Vendor
/// identity is NEUTRAL and CONSISTENT across all variants; the optional
/// contact fields are deliberately EMPTY (no invented email/URL -- they
/// stay empty unless the user provides real values).
constexpr const char* kPluginName = build::kPluginDisplayName;
constexpr const char* kVendorName = "PitchLab Project";
constexpr const char* kVendorWeb = "";
constexpr const char* kVendorEmail = "";
constexpr const char* kPluginVersion = "1.12.0";  // R49: the Section-Wandering Stage
// + the Centered Stage -- eight per-voice stage-position parameters (ids
// 55..62, default 0 = dead center = bit-neutral; the manual layer's own
// stage, the chord layer's per-slot nudge), the spectral family's
// CENTERED-FAN recipe grid (the fundamental dead center, the partials in
// symmetric pairs -- the measured fix for the fundamental-hard-left lean
// behind the user's "HARMONIC SERIES + PAN 1: the sound comes from the
// left" report), the R43 auto even-slot grid retired from the manual
// layer (a single voice stands DEAD CENTER until placed), and the spread
// control retitled Voice Spread (title-only). The state blob rolls
// v7 -> v8 (the eight appended pan doubles; every older blob restores
// with the pan slots at their bit-neutral defaults). The DSP core bumps
// 16.11.0 -> 16.12.0 (the chord module's spectral stage grid; the pan
// tables and every other law are UNCHANGED).
// State blobs remain compatible across every round ('OVR1' v8 restores
// with the build's compile-time detector/interpolation selections, which
// stay authoritative -- the blob is round-INDEPENDENT).
constexpr const char* kPluginSubcategory = "Fx|Pitch Shift";

}  // namespace vst3wrap
}  // namespace octavox
