# R56 SOURCE RE-DELIVERY — the re-run's own verification record (2026-12-15)

The implementation rebuilt from the R55 closure (17548d3f) on `r56-surface-closure-wip`,
using the round's surviving record as the specification (the FINDINGS, the delivery zip's
verification outputs, the surviving r56_coexistence.cpp, the r56_editor.png golden frame,
and the 37 .vstpreset blobs decoded as ground truth). This file records THIS re-delivery's
own measured verdict on this 2-core sandbox class.

## The re-run's verdict

| suite | verdict | the re-delivery's own record |
|---|---|---|
| octavox_tests (core) | **177/177** Release | unchanged (no core change) |
| per-engine capacity gates | all 7 HARD | 0.000% class rows (vardelay's 0.139% transit unchanged) |
| wrapper tests | **60/60** | the R56 five all green; the key measurements match the original zip's evidence EXACTLY: `varispeed_L_envelope12_preset = 9696`, `pv_L_before_fft_edit = 10848`, `pv_L_after_fft_edit = 12896`, `pv_bag_swap_pair_diffs = 0`, `pv_bag_swap_preedit_diffs = 0`, `fresh_blob_version = 12`, `v11_restore_all_default_bag = 1`, `bank_recipes_in_pack = 5`, `backend_neutral_mix0_diffs_engine_{0..6} = 0` |
| module integration | **19/19** | the view size re-pinned 784x952 |
| UI tests | **18 passed + 1 skipped** (no DISPLAY) / **19/19 under Xvfb** | `golden FNV-1a = 0x7fe2b11bade0974d` — the round's pin, EXACT |
| SDK validator | **47/47** | |
| dual nulltest | **PASS** | the R56 FUID pair: Lagrange6 {EB753197-...} vs ObsKernel6 {E39884A9-...}, both v1.17.0, 80 params, latency 2304 |
| R56 coexistence probe | **ALL LAWS HOLD** (0 failures) | incl. [6] THE BACKEND-NEUTRALITY LAW: every engine choice at mix 0 → 0/144000 vs the R49 module, engine by engine |
| preset pack | **37/37** | **byte-identical to the delivered original** (the World Bank Harvest file compared bit-for-bit: params, bag rows, XML, file bytes ALL identical) |
| golden frame | **pixel-identical** | the rebuilt default render vs `r56_editor.png`: **0 diffs of 746,368 pixels** |
| machine code | 230 ymm / 11 vfmadd / 13 cpuid | the original zip's record EXACT (230/11/13) |

## The honest deviations from the original zip's record

- `world_harvest_vs_dio_diffs`: this re-run measured **56,160** (the original recorded 203,664)
  — the F0 axis is LIVE in both; the original test's stimulus/geometry differed (this
  rebuild uses the probe's noisy stimulus; pure tones track identically under both
  estimators). The formant axis reproduced EXACTLY: 203,664.
- `pv_bag_swap_postedit_diffs`: this re-run measured **22,943** (the original recorded
  14,334) — the post-edit wet is live in both; the exact diff count depends on the
  reference-drive geometry chosen for the comparison.
- The module `.so` sha256 differs from the original zip's module (a different build
  environment; the machine-code structural gates match exactly).

## The recovery's own forensic notes

- The BANKS panel layout was recovered PIXEL-BY-PIXEL from `r56_editor.png` (the surviving
  deterministic renderer output): the panel (16,488,752,176), the four 36-px rows, the
  field geometry [label][value at +85][tail at +116], the 44x6 position-bar tail law, the
  subtitle text, and the excursion domain 0.00..0.35 s (the default 0.10 = exactly 2/7 of
  the bar's inner width = the golden frame's 12-px fill).
- The five recipes' param surfaces + bag edits were decoded from the delivered
  .vstpreset blobs and re-verified byte-identical on regeneration.
- The FUID matrix re-minted deterministically (mint_round_fuids.sh R56) reproduces the
  probe's and the nulltest's recorded identities EXACTLY.
