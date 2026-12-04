#!/usr/bin/env bash
# ============================================================================
# PITCHLAB R40+: the ROUND-TAGGED FUID mint (deterministic identity law)
# ============================================================================
# Mints the per-round VST3 class identities for ALL NINE build variants of
# the R21 two-axis matrix (interpolation x detector), following the SAME
# deterministic law as the R21 Hybrid mint -- whose namespace was reproduced
# byte-exactly (sha256 prefix bd4a5ddf24b12c39dd2b7f74a7a867cb) before this
# law was written, so the grouping convention is proven, not assumed:
#
#   processor(ROUND, VARIANT) = sha256(
#     "PitchLab round-tagged deterministic FUID mint v1 (2026-12-04) :: "
#     "processor class UID for the PitchLab Harmonizer <VARIANT> variant :: "
#     "<ROUND>")[0..15]
#
#   factory(ROUND, VARIANT) = sha256(
#     "PitchLab round-tagged deterministic FUID mint v1 (2026-12-04) :: "
#     "module factory UID for the PitchLab Harmonizer <VARIANT> variant :: "
#     "<ROUND>")[0..15]
#
# The first 16 bytes map to the four DECLARE_UID words in order (the R21
# grouping: GUID {W1-W2-W3-W4} with W1 = bytes 0..3, W2 = bytes 4..7,
# W3 = bytes 8..11, W4 = bytes 12..15, all big-endian hex).
#
# WHY PER-ROUND IDENTITIES (the R40 delivery law): hosts key a VST3 plugin
# by its processor CLASS FUID, not by its bundle folder or display name.
# Two builds that share a class FUID CANNOT coexist as separate plugins in
# a host's list (one of them loses the scan conflict), so version names
# alone would not let the user A/B two delivery rounds side by side. Every
# delivered round therefore carries its own minted identity -- the state
# blob stays 'OVR1'-family and round-independent (blobs restore across
# rounds; the compile-time selections stay authoritative).
#
# Usage:
#   ./mint_round_fuids.sh R40        # print the full 9-variant matrix
#
# Then paste the printed DECLARE_UID lines into octavox_build_config.h
# (the per-variant blocks) and update the dual-nulltest constants if the
# two Balanced variants changed.
# ============================================================================
set -euo pipefail

ROUND="${1:?usage: mint_round_fuids.sh <ROUND tag, e.g. R40>}"
NS="PitchLab round-tagged deterministic FUID mint v1 (2026-12-04)"

# The nine R21 matrix variants, in octavox_build_config.h block order.
# Format: "<variant display suffix>:<compile-selection>"
VARIANTS=(
    "Lagrange6 Balanced:LAGRANGE6+DECIMATED"
    "Lagrange6 Hybrid:LAGRANGE6+HYBRID"
    "Lagrange6 FullRate:LAGRANGE6+FULLRATE"
    "Lagrange6Q:LAGRANGE6Q+DECIMATED"
    "Lagrange6Q Hybrid:LAGRANGE6Q+HYBRID"
    "Lagrange6Q FullRate:LAGRANGE6Q+FULLRATE"
    "ObsKernel6 Balanced:OBSKERNEL6+DECIMATED"
    "ObsKernel6 Hybrid:OBSKERNEL6+HYBRID"
    "ObsKernel6 FullRate:OBSKERNEL6+FULLRATE"
)

sha16() { printf '%s' "$1" | sha256sum | cut -c1-32; }

# 32 hex chars -> "0xAAAAAAAA, 0xBBBBBBBB, 0xCCCCCCCC, 0xDDDDDDDD"
words() {
    local h
    h="$(printf '%s' "$1" | tr 'a-f' 'A-F')"
    printf '0x%s, 0x%s, 0x%s, 0x%s' \
        "${h:0:8}" "${h:8:8}" "${h:16:8}" "${h:24:8}"
}

# 32 hex chars -> "{aaaaaaaa-bbbb-bbbb-cccc-dddddddddddd}" (GUID string form)
guid() {
    local h
    h="$(printf '%s' "$1" | tr 'A-F' 'a-f')"
    printf '{%s-%s-%s-%s-%s}' \
        "${h:0:8}" "${h:8:4}" "${h:12:4}" "${h:16:4}" "${h:20:12}"
}

echo "# Round-tagged FUID matrix for $ROUND (mint law v1)"
echo "#   NS = \"$NS :: <kind> UID for the PitchLab Harmonizer <VARIANT> variant :: $ROUND\""
echo
for entry in "${VARIANTS[@]}"; do
    variant="${entry%%:*}"
    sel="${entry##*:}"
    ph="$(sha16 "$NS :: processor class UID for the PitchLab Harmonizer $variant variant :: $ROUND")"
    fh="$(sha16 "$NS :: module factory UID for the PitchLab Harmonizer $variant variant :: $ROUND")"
    echo "# ---- $sel (\"PitchLab Harmonizer $variant $ROUND\") ----"
    echo "#   processor $(guid "$ph")"
    echo "DECLARE_UID(OctavoxNativeProcessorUID, $(words "$ph"))"
    echo "#   factory   $(guid "$fh")"
    echo "DECLARE_UID(OctavoxNativeFactoryUID, $(words "$fh"))"
    echo
done
