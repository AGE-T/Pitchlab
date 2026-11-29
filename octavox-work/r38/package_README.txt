PitchLab (OCTAVOX) -- R38 REAL-MATERIAL ROUND (core 16.6.0)
=============================================================

THE USER REPORT
  "harmonics generátor furcsa középtartományos zajt generál. Solozni nem
  tudom a sub és harmonics részt, nem tudom ezeket külön meghallgatni."

WHAT WAS WRONG (measured, not guessed -- see OCTAVOX_R38_REAL_MATERIAL.md)
  On real (polyphonic/mixed) material the raw CMNDF pitch estimate flickers
  between candidates block-to-block (a 55+82.41 Hz bass fifth: p5/p50/p95 =
  66/76/139 Hz; a mix: 60..219 Hz) with the confidence crossing the 0.80
  gate constantly. The 16.5.1 consumption law turned this into the reported
  "strange mid-range noise" two ways: the linear EMA averaged the flicker
  into in-between pitches + FM smear (the layer was only 58.6-73.0 %
  harmonic-comb coherent, the comb f0 wandering up to 11.1 Hz), and every
  confidence-dip re-lock snapped the generator to whichever candidate
  happened to be current.

THE FIX (all in the LowEndStage; the full matrix stays green)
  1. THE PITCH STABILIZER: a rolling median ring (7) over the raw estimates
     + the robust median re-lock seed + a 20-cent deadband with a 60 cents/s
     creep + a 2500 cents/s LOG-domain slew + a target-stability freeze +
     a beyond-band jump confirm-then-snap. A flickering stream can never
     drag the generator to in-between pitches.
  2. THE LAYER AM SMOOTHER: the generated layers ride a 15 ms one-pole copy
     of the key envelope (the AM cross-talk at the missing fundamental:
     -40.9 dB -> -51.8 dB).
  3. THE SOLO LAW (the audition feature): Low End Solo 0=off / 1=sub /
     2=harmonics / 3=both layers -- the dry fades to EXACTLY zero with the
     5 ms gate-slew law; a soloed-out layer's gate closes. Host parameter
     id 49, state blob v5 (v1-v4 sessions stay loadable). The editor's Low
     End panel gained the SOLO cycler; the web audition gained the
     "Rétegek" mode + the stabilizált-f0 telemetry.

MEASURED AFTER (same probe, same signals -- evidence/r38_probe_*.txt)
  S2 (bass fifth): comb 0.730 -> 1.053, comb f0 std 1.40 -> 0.28 Hz
  S3 (mix):        comb 0.586 -> 0.962, comb f0 std 11.12 -> 1.26 Hz
  alternating 60/90 flip: parked at the in-between 75 Hz -> holds 60.0 exactly
  AM leakage:      -40.9 dB -> -51.8 dB
  steady-tone pitch error: (19.5-cent park) -> 0.4 cents

VERIFICATION (evidence/)
  core suite:        147/147 Release AND 147/147 ASan/UBSan
                     (r38_core_suite_release.json / _asan.json)
  wrapper tests:     22/22  (param 49, ids 0..49, state v5 + v4/v3/v2 chain)
  module integration:19/19
  UI tests:          13/13 under Xvfb (the golden frame re-pinned: the
                     deliberate SOLO-cycler layout change)
  VST3 validator:    47/47 on the fresh bundle
  machine code:      linux_machinecode.txt (ymm=230 vfmadd=11 cpuid=13
                     xgetbv=1 X11=1 -- identical counts to the R35-R37
                     twins)

CONTENTS
  PitchLab_Lagrange6_Balanced.vst3/   the Linux x86_64 VST3 bundle (16.6.0)
  OCTAVOX_R38_REAL_MATERIAL.md        the round report (the decision record)
  evidence/                           the verification logs + probe outputs
  r38_editor_default.png              the editor, default surface (SOLO row)
  r38_editor_demo.png                 the editor, the demo preset

HONEST NOTES
  * The Windows PE twin could NOT be rebuilt in this environment (the Zig
    toolchain is absent). The R38 package ships the Linux bundle; the
    Windows rebuild is deferred until the toolchain returns.
  * On polyphonic bass the detector's compromise pitch is still what the
    layer reinforces (the single-f0 design limit, R35 research section 6)
    -- but it is now a STEADY clean stack instead of a wandering smear.
