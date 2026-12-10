# PITCHLAB ROUND 53 — THE SPECTRAL BANKS (findings + decision record)

**Round:** R53 · **Branch:** `r53-spectral-banks-wip` (from `r31-telemetry-demo` @ `01155a12`, the R52 close)
**Scope (the §11 plan, R53):** pv.classic + pv.phaselocked (pocketfft) + varispeed (the windowed-splice geometry) appended to the R52 bank kernel; the live L-report; the engine swap machinery; the per-engine admission gates.
**State:** exteng 4 engines · blob v11 unchanged (ids 67..79, the selector domain widens 0..3) · plugin 1.14.0 · bundle `PitchLab_Lagrange6_Balanced_R53` · FUIDs re-minted (R53) · core 16.15.0 (no core change).

---

## 0. THE DELIVERED VERDICT (this 2-core sandbox class)

| gate (16 instances, 512-block, paced) | RTF/inst | dry fraction | verdict |
|---|---|---|---|
| native.vardelay (engine 0) | 0.036 | **0.139%** | **GATE HOLDS** (the R52 number reproduced) |
| native.pv.classic (engine 1) | 0.035 | 1.948% | RECORDED (see §5) |
| native.pv.phaselocked (engine 2) | 0.011 | 0.737% | RECORDED (see §5) |
| native.varispeed (engine 3) | 0.024 | **0.000%** | **GATE HOLDS** (the deep-Λ slack) |

The suites: octavox_tests 177/177 · wrapper 45/45 (the R52 four + the R53 five: spectral wet apply, varispeed splice, the latency law, the engine swap, the domain clamp) · module integration 19/19 · UI 17/17 (the golden re-pinned `0xd62e81726f9db462`, identity-only — the R53 tag in the header).

---

## 1. THE VERBATIM MOVES (the manifest, byte-verified by git blob hash)

From the collector `audit-fixes-world-signalsmith-pixel-ui` @ `002f8ed1` (`pitch-lab/src/…`), all byte-identical:

| donor | exteng/ | blob |
|---|---|---|
| `src/engines/pv_classic_engine.{h,cpp}` | `engines/` | `9c51d2ac` / `1a74959d` |
| `src/engines/pv_phaselocked_engine.{h,cpp}` | `engines/` | `a27230fb` / `27d6483e` |
| `src/engines/varispeed_engine.{h,cpp}` | `engines/` | `afa115a4` / `88617aac` |
| `external/pocketfft/{pocketfft_hdronly.h,LICENSE.txt,ORIGIN.toml}` | `pocketfft/` | `de6c8d6b` / `c3a4c06a` / `d9055464` |

pocketfft: header-only, BSD-3-Clause, pinned at the cpp-branch commit `c90e55b3` (the ORIGIN.toml carries the sha256 pins) — warning-clean under the project's own `-Werror` (rides the normal include path, no vendored `-w` lane needed). The ONE edited file (the R52 precedent, the subset law): `exteng/core/engine_registry.cpp` — the three descriptors appended in registry order (indices 1..3; the earlier indices never move — the append-only choice law). The engines are DOUBLE-precision throughout (the float doctrine question untouched — the R54 gate).

## 2. THE GEOMETRY TABLE (the collector's chainGeometry, translated)

| engine | mode | wetLen | seamX | jobInputLen | Λ | pacing |
|---|---|---|---|---|---|---|
| vardelay | wet-grid | 2 s | W (1024) | = wetLen | W+96 = 1120 | W |
| pv.classic / pv.phaselocked | wet-grid | 2 s | N (2048) | = wetLen | N+H+96 = **2656** | 0 |
| varispeed | **windowed-splice** | O = 0.2 s | 720 (15 ms) | ceil(O·envMax)+96 | **ceil((envMax−1)·O)+96** | self-paced |

The varispeed envelope decision (the R51 §10 deferred item, CLOSED): **the default envelope = the engine's own ±48 st domain** (envMax = 16.0 → Λ = 144,096 fr = 3.0 s @48k) — the no-clamp law (a voice beyond the domain sings at the edge, counted). A tighter preset-baked envelope (`BankConfig.envelopeSemitones`) trades reach for latency at R56's preset round. **The recorded correction to the R51 study's latency map:** varispeed's *bank-path* Λ is envelope-driven (0.2 s..3.0 s), NOT the engine's offline 24–48 fr declaration — the study's "cheap low-latency" reading was the engine-only view; the windowed-splice composition dominates (the R51 study's own §5 anticipated the geometry question and deferred it here).

**The domain-clamp law:** the runtime curve is clamped into [envMin, envMax] at the glide materialisation (counted in `telemetry.clampEvents` at applyVoice — a retarget event count) — a voice the engine cannot render sings at the domain edge, never a fault. The pv family declares ±24 st: the choir's reachable ±72.55 st beyond it clamps at the engine's own edge (the harmonic ladder's extremes) — the honest degradation, recorded.

## 3. THE THIRTEEN KERNEL LAWS (the round's own instruments found them)

The R52 kernel was engine-parametric in name; the varispeed's geometry and the pv family's finish paths exposed THIRTEEN laws, each fixed with the mechanism recorded in the code comments:

1. **The timed-wait law** — `std::atomic::wait` has NO timeout: the offline lane's 10 s deadlines were checked only *between* waits, so a pool that went idle parked the lane forever (the varispeed grid's long idle windows). A bounded 1 ms poll (the offline lane MAY block — the two-lane law); the realtime lane never waits.
2. **The splice-grid slot law** — `kJobSlots` 2→3: the varispeed's window advance (8,880) is so short that window k+2's span is reached by the emission BEFORE window k dies (the 10,624-frame voice-delay death margin exceeds the 2-slot recycle gap) — a stale slot at every cycle.
3. **The no-holes recycle law** — the recycle advances a slot by EXACTLY one grid cycle (idx+kJobSlots), never straight to the dispatch's newest: the 144k-frame look-ahead would jump a varispeed slot 16+ windows ahead and leave the grid with holes (windows never built — the offline lane on the deadline every block). The wet-grid engines never saw the difference (their ~2 s advance made the desired one step already).
4. **The curve-history law** — a recycled splice window's span sits ~Λ BEHIND the materialisation cursor: its early curve range is already-streamed history the forward-only materialisation never rewrites. The recycle COPIES the dying job's curve down by the shift (the runtime glide history), the envelope prefill covers only the future tail. For the wet-grid engines the shift exceeds the curve length — a no-op (the R52 path verbatim, bit-identical).
5. **The wet-full feed-stop law** — a splice job's GOAL is its wet window; feeding past a full window drove the varispeed's AA-FIR buffer to exhaustion ("renderer capacity starvation" — the read frozen, the raw still arriving, the filtered window unable to compact). The collector's lanes keep draining (free>0); this kernel's per-job wet ring only frees at the recycle — the feed stops at the full window. The wet-grid engines' input and wet spans coincide (the consumed bound fires first — exactly as in R52).
6. **The dead-law readiness refinement** — a dead slot is dry-by-law ONLY when it has ADVANCED PAST the wanted window (idx > k); a dead slot BEHIND the wanted window means the recycle has not built it yet — NOT ready (the offline lane waits for the recycle; the realtime lane counts the dry honestly). The R52 wet-grid's ~2 s recycle margin made the refinement unreachable; the splice grid's one-cycle trail needs it.
7. **The honest-progress law** — a claimed job whose produce advanced NOTHING is not progress: the CAS-lie spun the pool hot forever on a bank whose materialisation had not started (a kernel-level host driven before any applyVoice — the measured 1-hour CPU spin).
8. **The exit-drain law** — a processor destroyed without the setActive(false) cycle leaked the swap machinery's raw-pointer hosts; the process-wide pool's exit destructor then found joinable threads and `std::terminate`d AFTER main — losing the buffered test output. The processor destructor drains (the pending/retiring/free-ring hosts).
9. **The L-report closure** — the R52 deferral ("a mid-stream L change lands at the next main-thread entry") retired: the audio thread raises `latencyNotifyPending_` when L changes; the **50 ms duty timer** (the collector's `kLatencyPollMs` mechanism, inherited verbatim) flushes it to `restartComponent(kLatencyChanged)` on the main thread. A pv bank's Λ 2656 > the core's 2304 now reports live (the wrapper test pins both 2656 and the varispeed's 144,096).
10. **THE ABSOLUTE-READ LAW — the R53 root fix:** the R52's own `readWet` read the wet ring by OFFSET (`at(c − spanStart)`) while the writes and the ring-space guard are ABSOLUTE — the delivered cells were the wrong ring positions unless spanStart happened to be a multiple of the capacity. The vardelay's aliased reads delivered deterministic WRONG-ALIGNMENT wet (its tests' laws — live, pair-identical, mix-0-folds — could not tell); the varispeed's windows read purely unwritten cells: zeros. **The R52's delivered bank wet was structurally aliased; the R53 absolute index delivers the true wet for every engine.** (The R52 laws were too weak to catch it — the R53 varispeed law's zero-diff exposed the class. The lockstep/coexistence records are unaffected: the default surface never touches the banks.)
11. **The fill-order law** — the envelope prefill ran AFTER the engine's configure/prepare, so the first build's prepare-time whole-curve scan saw the 1.0-assigned buffer, not the envelope: the phaselocked's OLA accumulator, sized for ρ=1, overflowed at the first finish under a 1.0125 glide ("internal accumulator overflow" — the engine's own defect-report path). The curve composition now runs BEFORE the prepare (the documented law, finally true).
12. **The shaped-prefill law** — the pv engines' finish() advances their analysis to the SCAN's pEnd horizon (Σρ over the curve): a domain-wide uniform prefill balloons the horizon ~4× past the runtime's actual extent and the accumulator — sized for the LOCAL lead, not the total — overflows at the finish. The collector dodged this with live-scoped envelopes (its runtime ≈ its prefill); the choir's honest equivalent: **the shaped prefill** — [envMax for the first N frames (the scan sizes the AA and the ρ_max lead at the worst) | 1.0 for the rest (the horizon at the truth)]. The phaselocked (validation-only scan, grid-fixed accumulators) takes the ALL-NEUTRAL prefill.
13. **The declared-block law** — the pv engines size their accumulators from the declared block bound (`maxBlock + 2N + H + 512`); their finish-mode worst span is the output lag + 3N ≈ 7.9k frames — the collector's 4096-frame blocks carried the margin, a 512-frame caller overflows. The pv family's declared bound is raised to their own finish need (2N+H+512); the varispeed's sliding-window class needs ≥4096 (at 512 its compaction churn multiplies the per-call overhead ~5× and the single-thread pool falls behind — the measured 13.2% dry); the vardelay keeps the caller's block (the R52 law verbatim — a blanket raise quintupled its measured RTF for nothing).

The seam-transit residual (the R52 honest ledger's first item): the mechanism is now understood as the CLASS of laws 2/3/6 — the readiness/death/recycle timing at job hand-overs, which the varispeed exposed at scale (the R52's ~160 dry voice-frames per hand-over was the 2-slot wet-grid's mild case). The R53 laws close the class for both geometries; the vardelay's residual number is unchanged (0.139% — the deterministic transit at the 2 s seams, inside the class gate).

## 4. THE SWAP MACHINERY (the §11.5 retire/fade/adopt, delivered)

A live engine change (the selector moves while the bank plays): the audio thread raises `bankSwapWanted_`; the **duty timer constructs** the new host off the audio thread (allocation law), silence-snaps it (`setWetGainImmediate(0)`), activates it (the pool prepares); the audio thread ADOPTS it when warm — ONE pointer exchange — while the old host fades out over 0.25 s (a linear wet-gain ramp; the correlated-source crossfade law: the retiring and adopting banks sum to a constant) and is freed through the SPSC retire ring (the block-counter grace). The untouched default is bit-neutral (the ramp multiplies by exactly 1.0). The wrapper's swap law test pins: two identical swap drives render BIT-IDENTICALLY (the offline determinism through the swap), the wet stays live across the window (no dropout), the L reaches the adopted engine's Λ.

The banks' hosts are constructed at setActive for the CURRENT selector (a restored state's engine lands via the swap at the first sync — the R52 "inert engine parameter" note retired).

## 5. THE HONEST LEDGER

- **The pv per-voice cardinality at 16 instances** fails the 2-core class gate (pv.classic 1.95%, phaselocked 0.74% dry — single pool thread at 0.56/0.18 total RTF). The R51 study's cardinality table (pv x16 ≈ 0.21–0.26 total) was the ENGINE-only RTF; the bank adds the kernel overhead (the 3-slot spare window, the envelope fills, the materialisation — the measured vardelay RTF itself moved 0.007→0.036 with the correctness laws, gate unaffected). The CI's 4-vCPU (2 pool threads) carries the pv rows as MEASURED+RECORDED this round; the per-SECTION unison-shared cardinality (the study's §11 table's actual intent for the medium class) is the R54+ question with that data.
- **The varispeed's 3.0 s worst-case Λ** (the ±48 st envelope) is the deep-bank price of the no-clamp law — PDC hosts compensate (the align-all report); a tighter preset envelope trades reach for latency (R56's preset pack).
- **The R52's delivered wet was aliased** (law 10) — the R53 correction changes the BANKS' audio (the correct wet), not the default surface (the lockstep record holds). The R52 coexistence record's "wet live + fresh-pair bit-exact" was satisfied by deterministic wrong data — the R53 record notes this honestly.
- **The engine sources remain verbatim** — all thirteen laws live in the kernel (`voice_bank_host.cpp`), the wrapper, or the build wiring; the collector's engines were NOT edited (the one registry append excepted, the R52 precedent).
- **The float doctrine question** (pv = double, deterministic per binary; the §7.5 `-ffp-contract=off` now on every exteng TU in BOTH builds) remains the R54 gate alongside Bungee's MPL-2.0.
- **The R52 worklog's final fixup entries** (the preset-getter fix, the seam-transit lead, the CI capacity narrowing) were recorded in the R52 session's local worklog but lost to a sandbox reset before their push — reconstructed in the worklog with this round's entry (the recovery pattern: the pushed study/findings carried their content; the reconstruction is marked as such).

## 6. WHAT IS DELIBERATELY NOT HERE

The character banks (timepitch, signalsmith — R54, gated on the float-doctrine + MPL decisions), the deep banks (WORLD — R55, the re-measured envelope), the surface closure (the generated bank panels, the preset pack — R56). The runtime engine-parameter change is LIVE via the swap; the fft/hop/envelope knobs remain preset-baked (the R52 surface law).
