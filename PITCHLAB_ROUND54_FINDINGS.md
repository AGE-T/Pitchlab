# PITCHLAB ROUND 54 — THE CHARACTER BANKS + THE EMISSION READ-TAIL LAW (findings + decision record)

**Round:** R54 · **Branch:** `r54-character-banks-wip` (from `r31-telemetry-demo` @ `27952a7f`, the R53 close)
**Scope (the §11 plan, R54 + the R53 close's first investigation item):** the character banks — native.timepitch (the psync/fd modes with the streaming pYIN tracker) + native.signalsmith (the float class + the tracked base) — AND the pv rows' deterministic seam band root-caused and fixed (the EMISSION READ-TAIL law).
**State:** exteng 6 engines · blob v11 unchanged (the selector domain widens 0..5) · plugin 1.15.0 · bundle `PitchLab_Lagrange6_Balanced_R54` · FUIDs re-minted (R54) · core 16.15.0 (no core change).

---

## 0. THE DELIVERED VERDICT (this 2-core sandbox class, 1 pool thread)

| gate (paced, 512-block) | RTF/inst | N=2 dry | N=16 dry | verdict |
|---|---|---|---|---|
| native.vardelay (0) | 0.036 | **0.139%** | 0.048% | **HARD GATE HOLDS** (the R52 transit record, unchanged) |
| native.pv.classic (1) | 0.035 | **0.000%** | 0.076% | **HARD GATE HOLDS** (was 1.948% — the R54 fix) |
| native.pv.phaselocked (2) | 0.011 | **0.000%** | 0.076% | **HARD GATE HOLDS** (was 0.737%) |
| native.varispeed (3) | 0.024 | **0.000%** | 0.000% | **HARD GATE HOLDS** |
| native.timepitch psync (4) | 0.034 | **0.000%** | 0.000% | **HARD GATE HOLDS** (the R54 engine) |
| native.signalsmith (5) | 0.051 | **0.000%** | 0.000% | **HARD GATE HOLDS** (the R54 engine) |

**THE R53 CARDINALITY QUESTION IS CLOSED:** the pv engines' 16-instance per-voice cardinality runs on ONE pool thread inside the 0.5% class gate (0.076% — the load-induced phase slips at 0.54 total RTF) — the R53 ledger's "needs the 4+ pool-thread class" was the read-tail band misread as capacity, not saturation. ALL SIX engines now gate HARD in the CI (the pv rows' R53 measured+recorded status retired).

The suites: octavox_tests 177/177 · wrapper **50**/50 (the R52 four + the R53 five + the R54 five: the timepitch psync wet, the signalsmith wet + the per-build hash pin, the R54 Λ law, the glide crown [both character banks live + a mid-render retarget], the FD-mode identity) · module integration 19/19 · UI 17/17 (the golden re-pinned `0x8df2fa097a6ef246`, identity-only — the R54 tag in the header) · validator 47/47 · ASan/UBSan clean (the CI legs).

## 1. THE VERBATIM MOVES (the manifest, byte-verified by sha256 + git blob hash)

From the collector `audit-fixes-world-signalsmith-pixel-ui` @ `002f8ed1` (`pitch-lab/src/…`), all byte-identical:

| donor | exteng/ | blob |
|---|---|---|
| `src/engines/timepitch_engine.{h,cpp}` | `engines/` | `21210eac` / `6e495330` |
| `src/engines/signalsmith_engine.{h,cpp}` | `engines/` | `66aa9dbe` / `24cc9982` |
| `src/analysis/pitch_tracker.{h,cpp}` | `analysis/` | `17b4c40a` / `645d7318` |
| `src/analysis/pitch_tracker_streaming.{h,cpp}` | `analysis/` | `fea6728e` / `5c7e7800` |
| `src/analysis/pitch_observation_internal.h` | `analysis/` | `c2c6a317` |
| `src/analysis/spectral.{h,cpp}` | `analysis/` | `fcfa8dc9` / `3d313796` |
| `external/signalsmith-stretch/` (the patched 1.4.0 + include + LICENSE + ORIGIN.toml + patches/) | `signalsmith-stretch/` | header `37a916c8` |
| `external/signalsmith-linear/` (0.6.4 verbatim + include + LICENSE + ORIGIN.toml) | `signalsmith-linear/` | — |

The analysis closure is SEVEN files (the streaming pYIN tracker + the STFT helpers — exactly the pYIN dependency the R51 study's R54 row named); their only includes are each other + `core/types.h` (already in exteng). The signalsmith libraries are MIT (both ORIGIN.toml pins carried verbatim — the stretch copy carries the TWO LOCAL PATCHES, issues #31/#32, recorded in its ORIGIN with the issue links and the measured cents-error justification). The ONE edited file (the R52/R53 precedent, the subset law): `exteng/core/engine_registry.cpp` — the two descriptors appended (indices 4, 5; the earlier indices never move). The engines keep their own namespaces (`pitchlab`, `pitchlab::analysis`) — no collision with `octavox`.

## 2. THE EMISSION READ-TAIL LAW (the R53 close's first investigation item — root-caused, measured, fixed)

**THE SYMPTOM (the R53 record):** the pv rows' dry fractions were byte-identical on the 2-core sandbox and the 4-vCPU CI runner (pv.classic 1.9477%, phaselocked 0.737%) — machine-speed-independent, therefore structural, not pool saturation.

**THE INSTRUMENTATION (temporary, removed before delivery):** an env-gated dry-position log + a worker pass log in the kernel, plus a standalone engine-reach probe (kept: `cli/r54_pv_reach_probe.cpp`). The measured facts:
- the dry clustered in EXACTLY 32-frame runs at the LAST 32 frames of every 512-block read window (i ∈ [480, 511]), on ONE voice of the two, plus ~352-frame runs at the job-recycle transits;
- the pv engines' in-situ production reach (consumed − produced) is ~1.8–2.0k frames — the emission-quantised phase set at each job's birth (the engine emits in hop-quantised bursts; the first burst after its internal warm-up is 480 frames per 512 input), NOT the declared offline latencyIn 2560;
- the mix's read window ends maxBlock−1 frames BEYOND the Λ point, while the worker's producing pass for the SAME block completes only AFTER the mix has read (the pass wakes at the dispatch and takes a fraction of the block period; the mix's read loop finishes in microseconds) — the frontier the mix can see is the PREVIOUS pass's, exactly one block, one maxBlock, behind the input frontier.

**THE LAW (the arithmetic):** an emission read at exactly the chain Λ dries `reach + 2·maxBlock − 1 − delaySamples − Λ` frames per block per voice — for pv.classic at voice delay 288: 1952 + 1024 − 1 − 288 − 2656 = **31** — the measured 32-frame band, deterministically, forever (both the production and the read advance at exactly 512/block, so the deficit set at the job's birth NEVER heals). The vardelay never showed it because the CORE's 2304 dominates its report (the compensation band 2304 − 1120 = 1184 ≥ 2·512 ✓); the varispeed's own geometry carries an O-wide envelope slack (9600 ≥ 1024 ✓); the pv family's Λ (2656) was itself the plugin's max — its band was exactly zero.

**THE FIX (in the LAW, not a patch):** `exteng::bankLatencyFrames` — the wet-grid chain-Λ (vardelay, the pv family) gains **`+ 2·maxBlock`** (the read-tail + the pass-visibility terms; `BankGeometryIn.maxBlockFrames` added; the kernel passes its prepare-time maxBlock). The pv family reports 2656 → **3680** @512-block / **10848** @4096-block; the vardelay's report 1120 → 2144 stays under the core's 2304 (no plugin change); the varispeed (the splice class) is unchanged — its own window-wide slack already covers the tail (recorded in the law's composition block).

**THE RESULT:** pv.classic/phaselocked 1.948%/0.737% → **0.000%/0.000%** at the 2-instance gate; the 16-instance rows 0.076% (inside the class gate) — the transit runs healed too (the deeper read covers the birth deficit). The wrapper's latency-law test re-pinned (10848 @ the 4096-declared test setup).

## 3. THE CHARACTER BANKS (the geometry + the two doctrine records)

| engine | mode | geometry | Λ @48k (512-block) | the preset |
|---|---|---|---|---|
| native.timepitch | pitch_synced (2) | **windowed-splice** (the MC90 rate-following production cannot run on the flat grid — the collector's Task-33 correction): windowO = max(0.2 s, 2·trackerWin + 4·pMax) = 9600, 15 ms splices, engineLatIn = 2·pMax + 2K + 128 + trackerLag(3768) + releaseMargin(2944) = 8792 | engineLatIn + ceil(3·windowO) + 96 = **37,688** (785 ms) | mode 2, N=2048, the engine domain cap 4.0 |
| native.timepitch | pitch_formant (3) | the same splice geometry (γ is a synthesis-internal axis, no latency change) | the same | the R56 preset-pack axis (formant_ratio) |
| native.timepitch | fixed/adaptive (0/1) | the wet-grid (seam N; the host-path whole-window bound N + 2K + 256 + the read tail) | 2048 + 32 + 256 + 1024 = 3360 | the R56 preset-pack axis |
| native.signalsmith | — | **time-aligned wet-grid** (the job input extends by the library bound so finish() is never needed); seam = min(bound, wetLen/4) | bound 7208 + 96 + 1024 = **8328** | preset 0 (block 0.12 s / interval 0.03 s), preserve_formants ON |

**THE MODE-SCOPED DURATION LAW:** the timepitch descriptor's own `duration` field stays `Preserving` (the collector's frozen declaration — the §6.6 amendment is mode-scoped and was never silently re-declared); the kernel reads the MODE: fixed/adaptive the wet-grid, psync/fd the windowed-splice (`spliceMode_ = RateFollowing || (timepitch && mode >= 2)`). The declared-block law: the timepitch joins the varispeed's 4096 class (the segment core's compaction churn); the signalsmith keeps the caller's block (the library sub-blocks internally).

**THE FLOAT DOCTRINE IN OPERATION (the R51 gate, answered by construction):** the signalsmith wet is `SeededDeterministic` PER BUILD — same binary + same input + same config = bit-identical (the wrapper's fresh-pair law holds within the build; the offline two-lane determinism is intact) — but the float class is NOT cross-build bit-exact (the library's internal float arithmetic; `-ffp-contract=off` pins our own builds' FMA contraction, the §7.5 law on every exteng TU in BOTH builds). The doctrine record: the wrapper test pins the wet's FNV-1a as a PER-BUILD value (this build: **0x98266475E5646B2C**) — recorded per build, never cross-build bit-compared. The Bungee MPL-2.0 gate stays OPEN and Bungee stays NOT CARRIED (the study's not-carried list; stft remains the MIT twin if the A/B ever needs it).

**THE FD-MODE IDENTITY (the engine's own frozen law, held through the kernel):** `pitch_formant` at formant_ratio 1.0 is BIT-IDENTICAL to `pitch_synced` (the §6.6.1 record "γ = 1 bit-identical to Pitch-Synced") — the wrapper test [R54-5] drives both modes through the kernel and pins the zero diff: the FD axis is a pure extension at γ = 1, the R56 preset pack's foundation.

**THE GLIDE CROWN (cross-backend):** the kGlideMult constant is asserted equal to the core's at compile time (the R52 law); the R54 behavioural crown [R54-4]: BOTH character banks live simultaneously (bank 0 = timepitch, bank 1 = signalsmith) + a mid-render +2 st retarget — the retargeted wet renders, a fresh pair is bit-identical through the glide, the mix gates fold back.

## 4. THE LISTENING GATES (the owner decisions, surfaced on the merged surface)

The R51 study's R54 row named three listening decisions — they are OWNER gates, surfaced now on the merged surface (the plugin's banks let each be A/B'd live against the core):

1. **THE RC2b OCTAVE-NULL DISPOSITION** — the +12 st analytic-cancellation class (the timepitch family's carrier-at-input-pitch sideband character at strong down-shifts; the collector's CP-5 record): the character banks now carry the class natively — the owner listens on the R54 build (bank 4 vs the core at −7/−12 st) and disposes.
2. **THE A/B (the engine character)** — six engines now sing the same surface side by side: the owner's own ears are the admission instrument the static table cannot be (the study's §10 admission policy stays measured-RTF-first; the A/B is the CHARACTER question).
3. **THE GRANULAR DISPOSITION** — granular stays NOT CARRIED (the collector's own A/B leans to removal; the 4.3–13.6 cores ×16 cost) — the R54 findings record it as the standing decision; the owner may reopen it with the R55 deep-bank data.

## 5. THE HONEST LEDGER

- **The pv 16-instance residual (0.076%)** is load-induced phase slip at 0.54 total RTF on ONE pool thread (the emission quantisation's feed-pattern phase under scheduling jitter — NOT the deterministic band; the class gate absorbs it). The ≥ 8 hw-thread classes carry the verbatim 16-instance zero-fallback law (the tool enforces it there).
- **The timepitch psync's Λ is 785 ms** — the character bank's deep-splice price (the tracker warm-up + the envelope lead; the collector's own composition, mirrored). PDC hosts compensate (the align-all report); a tighter preset envelope trades reach for latency (the R56 preset-pack axis).
- **The R54 Λ change moves the pv banks' reported latency** (2656 → 3680 @512 / 10848 @4096) — the plugin's PDC report is DEEPER and CORRECT: the R53 number was 1024 frames too shallow for the read tail (the honesty bug the band exposed). Existing sessions' audio does not change (the default surface is bank-inert; a pv bank's wet aligns at the deeper, correct L).
- **The engine sources remain verbatim** — every R54 law lives in the kernel, the Λ law (exteng.cpp), the wrapper, or the build wiring; the collector's engines were NOT edited (the one registry append excepted, the R52/R53 precedent).
- **The signalsmith wet is float** — cross-build drift is possible and PINNED, not bit-gated (§3's doctrine record). A host comparing two builds' signalsmith banks byte-for-byte may see differences; within one build the determinism is bit-exact (the pinned record).
- **The R53 measured+recorded pv rows are retired** — the R54 CI gates all six engines HARD; the 4-vCPU runner's own numbers land with the delivery CI run (the R53 run's pv numbers were the band, not the machine).

## 6. WHAT IS DELIBERATELY NOT HERE

The deep banks (WORLD — R55, the re-measured deep-L envelope + the admission caps + the starvation telemetry), the surface closure (the generated bank panels in the choir editor, the preset pack with the timepitch fd/fixed axes + the varispeed envelope presets — R56), granular (not carried, §4), bungee (the MPL-2.0 gate open, not carried). The runtime engine-parameter change is LIVE via the swap for the new engines too (the selector 4/5 moves crossfade the same retire/fade/adopt machinery).
