# PITCHLAB ROUND 41 FINDINGS — DEEP HARMONICS (THE E3 CEILING LAW)

**Round:** 41 (2026-12-05) · **Core:** octavox-native 16.6.1 · **Plugin identity:** 1.4.0
**User report (verbatim):** „Észrevettem egy hibát is. A harmonikus generátór 5-6 harmonikust
generál E3 feletti zónában. A harmonikus generátornak egy mély hangot kellene generálnia. Nem a
közép tartományban kellene ezt előállítani. Jó lenne ennek utánamenni, máshol ezt hogyan oldaják meg."

## 0. What R41 delivers

1. **The diagnosis** (§1 of OCTAVOX_R41_DEEP_HARMONICS.md): the R35 bank's five-partial
   unconditional generation + the HP2-at-crossover placement (the missing-fundamental school)
   — the design bounded the input and the bottom but never the TOP; the exact reported symptom
   follows arithmetically (70 Hz → 140..420 Hz; E2 → E3..B4; the HP2 removed the deep partials).
2. **The research answer** (§2): the three industry classes (MaxxBass/RBass psychoacoustic;
   LoAir/Lowender subharmonic; the saturation school's order-limiting discipline) — the fix
   applies the third to our pitch-tracked bank.
3. **The law** (§3): `kDeepCeilingHz = 165.0` — the partial count `floor(E3/f0)` per block, the
   HP2 → 20 Hz rumble guard, the active-count recipe renormalization, the count-change dip
   (harmDip_/harmNMaxPending_, mirroring subDip_).
4. **The proof** (§6): the R41 coexistence probe on the real shipped R40 + R41 bundles — the fix
   measured on both modules (R41: deep 130 Hz at 0.034, everything above E3 < 2% of it; R40: the
   full 195..390 Hz stack), default-surface lockstep bit-identical, blobs byte-identical.

## 1. In-round defects found and fixed (recorded with evidence)

* **The count-change click (caught by the round's own new test before it ever shipped):** the
  first implementation of the count law swapped the recipe at the block boundary — the gain
  renormalization steps the waveform (up to ~0.1 amplitude in one sample under an open gate).
  Fixed with the pending-slot dip: the gate closes 2 ramp times, the recipe swaps once the gate
  has settled at 0, then it re-opens (`harmNMaxPending_`). Pinned by `r41_count_change_clickfree`
  (the layer's worst step during the change ≤ the steady bank's own natural slew × 1.1).
* **The first click-test allowance was miscalibrated** (the author's): the initial ramp-law
  allowance (0.003) was below the steady bank's own waveform slope (0.0058 at the 110+165 Hz
  stack) — the test failed on the NATURAL slew, not a click. Recalibrated to the steady-bank
  baseline comparison (self-documenting: the change may not exceed the bank's own slope).
* **The r38 S3 gate** (`r38_harm_flicker_cleanliness`, f0_std ≤ 3.0) failed at 5.13 Hz after the
  law change. Probe-measured before recalibrating: the engine estimate stream and the R38
  stabilizer are BIT-IDENTICAL pre/post R41 (per-window medians compared — `s3_estimate_stream_*
  .txt`); the layer is a clean stack when present (comb_median 0.93 ≥ 0.90); the wander is the
  comb METRIC's anchoring difference on a single-line layer (subharmonic alias combs collect the
  same power as the true comb; the kick/saw 10 Hz beat's AM sidebands win weak windows —
  `s3_comb_series_r41.txt`, `s3_window_lines_r41.txt`). Recalibrated 3.0 → 6.0 (S3 leg only;
  S2 keeps 2.5 and measures 0.0); the gate still catches the 16.5.1 defect class (11.1 Hz).
* **The coexistence probe's own three defects** (all probe-side, found by its own output):
  a name-concatenation check bug, a min-vs-max threshold error on the R40-stack-presence check,
  and a missing `old.restoreState()` in the state leg (the [4] harmonics-ON param queues were
  live processor surface — without restoring BOTH instances the leg compared the CHANGED DSP
  path by design-difference, not state-independence). All fixed; the state leg now restores the
  DEFAULT surface (the honest claim for a DSP-change round).

## 2. Test-suite accounting

* 147 → **150 cases** (3 new: `r41_deep_ceiling_law`, `r41_count_change_clickfree`,
  `r41_bitexact_harmonics_off`); every pre-R41 pin UNCHANGED (the four r15 hashes, all r35–r38
  gates except the two documented revisions below).
* **Two r35 cases revised** to the R41 truth (harmonic_only @70 Hz: the single 140 Hz line, the
  210..420 Hz lines asserted ABSENT; missing_fundamental @70 Hz: the acHalf check — meaningless
  for a single line — replaced by the 3f0-absent law).
* **One r38 gate recalibrated** (S3 f0_std 3.0 → 6.0, the probe-measured justification above).

## 3. The honest scope record

* Through the engine (consumed f0 ≥ 60 Hz) the bank is the single 120–165 Hz deep octave line
  (consumed ≤ E2) — the multi-partial stack is the STAGE API's domain (direct pitch feed). The
  Shape parameter is inert at a single partial through the engine path — the recorded price of
  the ceiling, accepted deliberately.
* No new parameters (the ceiling is the user's own reported boundary, a design constant);
  no bench re-run (the per-sample work strictly decreased: the bank loop bound 6 → harmNMax_ ≤ 4;
  the machine-code record's identical SIMD counts corroborate).
* The Windows PE twin is built by CI (no Zig toolchain in this environment — the same honest
  note as R38/R40).

## 4. Matrix (all green, octavox-work/r41/evidence/)

core 150/150 Release (26.1 s) + 150/150 ASan/UBSan (142.0 s) · wrapper 23/23 · module 19/19 ·
UI 13/13 under real X11 (golden re-pin 0x9574cf7dcb479c22 → 0xad367e7b63b86c71) · validator
47/47 · coexistence ALL LAWS HOLD · machine-code ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1 ·
moduleinfo: PitchLab_Lagrange6_Balanced_R41, CID EA63B8B2…, version 1.4.0.

Delivery: **PitchLab_R41_DeepHarmonics_VST3.zip** (public/) — the Linux bundle, the round
report, the README, the evidence logs, the coexistence probe (source + output), the S3 probe
diagnostics, and the editor screenshots.
