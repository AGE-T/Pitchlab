PitchLab (OCTAVOX) -- R40 VERSIONED-NAMES ROUND (core 16.6.0, identity 1.3.0)
=============================================================================

THE USER REQUEST
  "PitchLab_Lagrange6_Balanced.vst3 - szeretném, ha bevezetnénk egy vst
  verziózást a névbe. A probléma az, hogy mindig felül kell írjam a régit
  és a vst sem jelenik meg ugyanazzal a névvel, nem tudom őket
  összehasonlítani."

WHAT WAS WRONG (measured, not guessed -- see OCTAVOX_R40_VERSIONED_NAMES.md)
  The plugin's VST3 identity was round-INDEPENDENT: every delivery shipped
  the same bundle folder name (each new round OVERWROTE the previous
  install), the same factory display name (the host's plug-in list could
  not tell two rounds apart -- renaming the folder by hand changes nothing
  the host shows), and the same processor CLASS FUID -- the value hosts
  actually key a plug-in by. Two builds sharing one class FUID can never
  coexist as two plug-ins: the scan conflict silently resolves to one of
  them. That is why side-by-side comparison was impossible.

THE LAW (the round-tagged identity)
  Every delivery round is now part of the plugin's identity, stamped from
  ONE place (OCTAVOX_BUILD_TAG_STR in vst3/octavox_build_config.h):
    1. display name : "PitchLab Harmonizer Lagrange6 Balanced R40"
    2. bundle name  : PitchLab_Lagrange6_Balanced_R40.vst3  (no round ever
                      overwrites a previous one's folder)
    3. class FUIDs  : MINTED PER ROUND (tools/mint_round_fuids.sh; the
                      deterministic sha256 law of the R21 mint, applied to
                      all nine build variants)
                      processor {2463B082-0D3A-BAAD-5CB5-B374A4A5F9BE}
                      factory   {C4577231-FB3D-EB97-118C-9C5C0563CC7C}
  Compatibility: old builds keep their retired lineage FUIDs and keep
  serving their own sessions; the 'OVR1' v5 state blob is round-INDEPENDENT
  (blobs save/restore across rounds -- proven byte-identical); the DSP core
  (16.6.0), the 50-parameter surface and the state layout are UNCHANGED.

THE PROOF (vst3/octavox_r40_coexistence.cpp -- evidence/r40_coexistence.txt)
  The previous delivery's bundle and this round's bundle loaded
  SIMULTANEOUSLY in one process (two real dlopens -- the exact situation
  in a host with both rounds installed):
    - both factories answer with their OWN class (distinct FUIDs)      ok
    - the names differ exactly by the round tag                        ok
    - identical 50-parameter surface                                   ok
    - lockstep audio, pitch -5 st, 3 s: 144000/144000 samples          ok
      BIT-IDENTICAL (the round changed the identity, not the sound)
    - the state blobs of the two rounds: 'OVR1' v5, 552 bytes          ok
      BYTE-IDENTICAL; the old round's blob restores into the new one   ok

VERIFICATION MATRIX (all green; evidence/)
  core 147/147 Release AND 147/147 ASan/UBSan (every pinned number
  unchanged) · wrapper 23/23 (new identity_round_tag_r40 case) · module
  19/19 on the shipped .so · UI 13/13 under Xvfb (golden frame re-pinned
  0x6ea5817f05d2f2a9 -> 0x9574cf7dcb479c22: the editor header's variant
  label now reads "... Balanced R40") · Steinberg validator 47/47 ·
  Linux machine-code record ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1
  (identical counts to the R35-R38 twins).

HOW TO A/B TWO ROUNDS (the workflow this round was built for)
  1. Extract this zip NEXT TO the previous round's bundle -- nothing is
     overwritten (PitchLab_Lagrange6_Balanced_R40.vst3 beside
     PitchLab_Lagrange6_Balanced.vst3).
  2. Rescan plug-ins in your host: BOTH rounds appear as separate
     plug-ins ("... Balanced" and "... Balanced R40").
  3. Two tracks, identical settings, flip between them. This round's
     audio is bit-identical to R38/R39 by construction -- a difference
     you hear between any two rounds is always a real DSP change, never
     an identity artifact.
  4. Delete old rounds freely: removing a round only removes inserts that
     explicitly reference it (sessions keep working while the round's
     bundle is installed).

HONEST NOTES
  - The Windows PE32+ twin is NOT rebuilt in this environment (no Zig
    toolchain here, same as R38); CI builds and machine-code-verifies it
    on every push (the pitchlab-windows-x64-vst3 artifact).
  - Host duplicate-class behavior varies by vendor; the per-round mints
    make side-by-side coexistence portable everywhere.

CONTENTS
  PitchLab_Lagrange6_Balanced_R40.vst3/   the Linux x64 VST3 bundle
  OCTAVOX_R40_VERSIONED_NAMES.md          the round report
  evidence/                               the full verification logs
    r40_core_suite_release.json / r40_core_suite_asan.json (147/147)
    wrapper_tests.txt (23/23) · module_integration.txt/.json (19/19)
    ui_tests.txt (13/13) · validator.txt (47/47)
    r40_coexistence.txt (the crown proof) · identity_check.txt
    moduleinfo_r40.json · linux_machinecode.txt
    octavox_r40_coexistence.cpp (the probe source)
  r40_editor_default.png / r40_editor_demo.png   the real renderer output
