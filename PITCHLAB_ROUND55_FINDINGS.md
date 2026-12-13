# PITCHLAB ROUND 55 — THE DEEP BANKS (findings + decision record)

**Round:** R55 · **Branch:** `r55-deep-banks-wip` (from `r31-telemetry-demo` @ `0a1cf3e6`, the R54 closure)
**Scope (the §11 plan, R55 row):** the deep banks — native.world under the re-measured deep-L envelope, the §11.2 heavy-class admission caps, the starvation telemetry.
**State:** exteng 7 engines · blob v11 unchanged (the selector domain widens 0..6) · plugin 1.16.0 · bundle `PitchLab_Lagrange6_Balanced_R55` · FUIDs re-minted (R55) · core 16.15.0 (no core change).

---

## 0. THE DELIVERED VERDICT (this 2-core sandbox class, 1 pool thread)

| gate (paced, 512-block, 48k, a QUIET machine) | RTF/inst | dry | starve (events/frames) | verdict |
|---|---|---|---|---|
| native.world DIO, N=1 (the class cap) | 0.416–0.439 | **0.000%** | **0 / 0** | **HARD GATE HOLDS** |
| native.world DIO, N=2 REAL instances (the CI's gate cardinality — the tool's --gate-hard instrument bypasses the clamp; 0.84 load on this 1-thread class, 0.42 on the CI's 2) | 0.421–0.429 | **0.000%** | **0 / 0** | **HARD GATE HOLDS** (the first, CPU-contended probe measured 0.78% — the contention itself, the quiet-machine lesson recorded in §5) |
| native.world DIO @96k, N=1 | 0.871 | 13.3% | 7 / 38,400 | RECORDED: the 96k rate doubles the RTF — beyond the 1-thread class's envelope at ANY cardinality (the rate-scoped row, §5) |

**THE CLASS-GRADED ADMISSION CAP (the §11.2 law, re-measured):** the WORLD bank's
instance count is `worldInstanceCap() = clamp(floor(poolThreads × 5 / 3), 1, 6)` —
the measured 1-instance RTF 0.416 (DIO, mono, this class) with a 1.44× safety
factor (the seam transits + the in-flight chunk depth + the shared-class noise):

| pool threads (hw cores) | the WORLD cap | the load at cap |
|---|---|---|
| 1 (2–3 cores — this sandbox) | **1** | 0.42 |
| 2 (4–5 cores — the CI runner) | **3** | 1.25 |
| 3 | 5 | 2.1 |
| 4+ (8+ cores) | **6** (the §11.2 ceiling) | 2.5 |

The kernel CLAMPS at prepare (a voice over the cap stays on bank 0 — the frozen
core's path, never a fault); the wrapper bakes the same number (ONE definition,
in the kernel header); the capacity tool gates under the same law. The
16-instance verbatim §11.4 law is EXEMPT for the heavy class — the cap IS the
admission (the tool records the exemption).

The suites: octavox_tests 177/177 · wrapper **55**/55 (the R55 five: the WORLD
wet law [live 203,664-frame diffs; a fresh pair BIT-IDENTICAL — the engine's
declared Deterministic class, the double-precision WORLD analysis with the
FIXED 4-part frame partition, core-count-independent; the mix-0 fold-back],
the deep-L law [the live report 18,608 = worldLatencyFrames 10,320 + margins
96 + the R54 read-tail 2×4096; ≈0.39 s @48k — the align-all law compensates
the core's voices to the deepest active bank], the admission cap law [16
requested → the class cap; the vardelay's 16 untouched], the starvation
telemetry law [the admitted offline drive: 0 events / 0 frames; the realtime
sprint: counted — the instrument works], the supported-rate law [44100/48000/
88200/96000 arm; 32000/22050 leave the bank INERT — the clean rejection]) —
**all 55 re-verified under the 2-thread pool** (OCTAVOX_TEST_POOL_THREADS, the
R54 splice-saga lesson institutionalised as a test hook) · module 19/19 ·
UI 17/17 (the golden re-pinned `0x5f45752a94aa690d`, identity-only — the R55
tag in the header) · validator 47/47 · dual nulltest PASS (the R55 mints) ·
the R55 coexistence probe (R49 vs R55 real bundles): **ALL LAWS HOLD (38
checks)** — the side-by-side load, the append law 67→80, the default lockstep
**0/144000**, the bank wet live+deterministic, both gates, the v10 blob chain,
and **[4d] THE WORLD BANK**: the selector-6 surface live (108,048-frame diffs),
a fresh pair bit-identical, the mix-0 fold-back — the deep bank sings beside
the frozen core on the real shipped module.

## 1. THE VERBATIM MOVES (the manifest, byte-verified by git blob hash)

From the collector `audit-fixes-world-signalsmith-pixel-ui` @ `002f8ed1`
(`pitch-lab/…`), all byte-identical (29 files):

| donor | exteng/ |
|---|---|
| `src/engines/world_engine.{h,cpp}` | `engines/` |
| `external/world/` (the vendored WORLD v1.0.1: 11 lib sources + 13 headers + LICENSE + ORIGIN.toml + README; modified-BSD, the tag-pinned commit d625e760, no patches) | `world/` |

The ONE edited file (the R52/R53/R54 precedent, the subset law):
`exteng/core/engine_registry.cpp` — the descriptor appended (index 6). The
build wiring mirrors the collector's own `pitchlab_world` target verbatim: a
separate `octavox_world` static library (the vendored `-w` lane,
`-ffp-contract=off`), PIC for the shared module. The engine keeps its own
namespace (`pitchlab`) and its OWN process-wide WorldPool — the internal chunk
pool (clamp(hw−2,1,8) threads, fork-join with helping, the fixed 4-part
CheapTrick/D4C frame partition for core-count-independent determinism) — the
verbatim behaviour; the kernel's BankPool drives the JOB grid on top (§2).

## 2. THE EMISSION PUMP (the round's own saga — three stacked defects, all root-caused with instruments, all closed in the kernel; the engines stay verbatim)

**THE SYMPTOM:** the first WORLD drive never warmed — the offline mix waited
10 s per position, the workers idled, nothing starved, nothing failed.

**THE CHAIN (measured, each link closed with a probe — `cli/r55_world_probe.cpp`
+ `cli/r55_raw_world_probe.cpp`, kept as the round's evidence tools):**

1. **THE ASYNC PRODUCTION GAP.** The WORLD engine's chunks complete on its own
   internal pool AFTER the feed call returns; the engine's realtime-lane
   process()/finish() never wait (the pool law — the collector's fast machines
   closed the lag inside the feed window, so its adapter never needed more).
   The kernel's mix, however, reads wet that only a LATER process() call can
   pull. **THE FIX — THE EMISSION PUMP:** after the feed loop, zero-input
   process() calls whose emit() pulls whatever the engine's workers committed;
   the OFFLINE lane retries with a bounded 1 ms sleep (the two-lane determinism
   law — the bounce gets every wet frame, bit-exact), the REALTIME lane pulls
   once and returns (never waits; the emission's own L-slack covers the
   in-flight depth).
2. **THE PRODUCIBLE-BOUND DEADLOCK.** The pump's first bound (wet <
   consumed − **the chain Λ**) refused to pull frames the engine could already
   produce: the chain Λ carries the read-tail margins (the R54 +2·maxBlock
   law), so the emission froze ~1,120 frames short while the offline
   pre-probe held the input frontier — a deadlock of the mix against its own
   production. **THE FIX — THE ENGINE-LEAD LAW:** the bound is the ENGINE's
   own declared `latency().inputLatencyFrames` (read fresh at every build;
   the WORLD's 10,320, the pv family's OLA lag, the vardelay's E+k — every
   engine's own emission law), never the chain Λ, never zero (zero made the
   pump spin its whole 10 s budget on every pv claim — the measured
   wrapper-suite stall, caught before delivery).
3. **THE FROZEN-FRONTIER WAIT.** The offline lane's waits (the allReady
   pre-probe + the per-position retry) slept WITHOUT waking the pool: with
   the feed thread inside the wait, the input frontier was frozen and the
   pump's claims (the new pendingPump arm in the worker loop: a job whose wet
   trails its producible frontier is pending even when no new input arrived)
   never ran. **THE FIX:** both wait loops wake the pool before each 1 ms
   sleep — the audio-thread-safe epoch wake, the same call the dispatch makes
   every block.

**THE DESTRUCTION RACE (caught by the probe's exit, root-caused via the core
dump + a locally-fetched gdb):** at bank teardown the ~Instance's array-order
member destruction interleaved the engines' quiesces with the curves' frees —
an in-flight chunk (legitimately entered, its engine's quiesce correctly
waiting) read its own job's LIVE curve buffer on a page the allocator had
already returned (the earlier slot's teardown churn). **THE FIX — THE
DESTRUCTION DRAIN LAW:** `~Instance()` resets EVERY engine first (each
quiesce drains its own pool's in-flight chunks), THEN the members free — the
teardown is quiescent by construction. Six consecutive clean probe runs; the
full suites green after.

## 3. THE DEEP BANK'S GEOMETRY (the collector's chainGeometry branch, mirrored)

WET-GRID, duration-preserving, TIME-ALIGNED — the job's INPUT span extends
beyond the wet window by the engine's declared L (`jobInputLen = wetLen +
worldLatencyFrames`), so every wet frame a job owes is producible from
process() with REAL input — finish() is never needed (the pump + the consumed
bound order it; the finish stays the last resort). The seam is the engine's
ANALYSIS CHUNK (worldChunkFrames: 0.08 s; the engine joins its own chunks
with 10 ms raised-cosine crossfades inside the wet span). The prefill is the
uniform-max class (the collector's prefillCurve: world scans r_max). The
engine's f0_method preset axis: DIO (the bank preset — fast) / Harvest (the
R56 preset-pack's accurate axis through the same BankConfig field); the Λ is
the SAME for both (both headroom constants are 80 ms — the collector's own
measured law). formant_ratio 1.0 (the pure pitch axis — the FD warp is the
R56 material, the timepitch FD law's sibling); f0_floor/f0_ceil at the
engine's validated defaults (71/800 Hz).

**THE DEEP-L REPORT:** the plugin's PDC report at a WORLD bank:
10,320 + 96 + 2·maxBlock — 18,608 @4096-block ≈ 0.39 s @48k (the wrapper
test pins the live report; the align-all law compensates the core's voices
to the deepest active bank; the 50 ms kLatencyChanged duty carries the
report — the R53 closure's mechanism, inherited).

**THE SUPPORTED-RATE LAW:** the engine's declared set is EXACTLY
44100/48000/88200/96000 — the kernel's prepare rejects any other rate
CLEANLY (the bank stays inert; the wrapper treats an unprepared bank as the
dry/core path; an engine-side ConfigError would arrive per-JOB, far too
late). The wrapper test pins all four arms + two rejections.

## 4. THE STARVATION TELEMETRY (the §11 risk's instrument)

`BankTelemetry` gains two counters, counted in the mix (the audio thread, per
voice-frame): **`jobsLate`** — the steady-state dry EVENTS (a maximal
consecutive dry run served PAST the warm horizon — one event per job
hand-over or production gap that reached the mix; the warm-up band's dry
frames are the LAW, never events) and **`starvedVoiceFrames`** — the frames
behind them (the severity). 0/0 in every admitted configuration (the gate's
own row); the realtime sprint counts them (the wrapper test's instrument
proof: 1 event / 122,528 frames on an unpaced outrun). The capacity tool
carries both as matrix columns and gate records — the admission table's own
instrument, separating saturation from the warm-up law and the transit
residual.

## 5. THE HONEST LEDGER

- **The 96k row is beyond the 1-thread class**: the WORLD RTF doubles at
  96k (0.87) — even one instance saturates there. The class-graded cap is
  rate-blind (a static table row per POOL CLASS, the R51 policy); the 96k
  envelope needs the 2+ pool-thread classes. Recorded, not hidden.
- **The first N=2 gate reading (0.78% dry) was CPU contention** — the probe
  ran while the wrapper suite saturated the box; the clean re-run measures
  0.000% at the REAL N=2 (the tool's --gate-hard instrument now bypasses the
  §11.2 clamp — the operator's cardinality is the instrument's question; the
  matrix and the plain gate drive the delivered class-capped config). The
  full paced matrix (45 cells) was re-run clean for the record
  (`evidence_r55_world_matrix.json` — on this 1-thread class every N≥2 row
  measures the capped 1-instance config, the kernel's own law); the
  contended first run's lesson is kept here: the admission instrument must
  run on a quiet machine.
- **The unison-share (§11.2's "instances follow distinct pitches") is NOT
  carried**: the R53/R54 rounds established per-voice instantiation with the
  pool for every moved engine; the R55 cap delivers §11.2's "voices over the
  cap stay on bank 0". The distinct-pitch mapping (sections sharing
  instances) is a possible later refinement — the caps make it unnecessary
  for correctness. Recorded as a deliberate deferral.
- **The WORLD bank is MONO-per-instance** (the choir's law: the bank feeds
  channel 0, the R46 detector-link precedent); the engine's own stereo dual-
  mono analysis is not exercised by the bank (the engine's capability,
  unchanged).
- **The engine sources remain verbatim** — every R55 law lives in the kernel
  (the pump, the engine-lead, the drain, the caps, the counters), the
  wrapper, or the build wiring; the collector's engines were NOT edited (the
  one registry append excepted, the R52/R53/R54 precedent).
- **The WRAP_DEBUG stderr leftover (R53-era, an fprintf on the audio path
  every 64 blocks) is REMOVED** — caught in this round's audit of the
  delivery line; no test read it (grep WDBG over the tree).
- **The R53/R54 coexistence probes pinned their rounds' FUIDs** — the R55
  probe (`octavox-work/r55/probe/r55_coexistence.cpp`, committed) carries the
  R55 mints + the WORLD selector-6 section; the dual nulltest's FUID pair is
  re-minted with the round (its own recorded law).

## 6. WHAT IS DELIBERATELY NOT HERE

The surface closure (the generated bank panels in the choir editor, the
preset pack with the WORLD Harvest axis + the formant warp + the timepitch
fd/fixed axes + the varispeed envelope presets — R56, the plan's final round),
the coexistence probe's backend-neutrality law (R56), granular (not carried,
the R54 standing decision), bungee (the MPL-2.0 gate open, not carried). The
engine swap machinery covers the selector 6 (the same retire/fade/adopt path
— the R53 law, unchanged).

## 7. THE FIXUP SAGA (the first push's own CI gate — bank_glide_crown_both_banks, 35,751; closed the same round)

**THE SYMPTOM:** the delivery CI (48971089304, the Linux bundle job, 2 pool
threads on the loaded 4-vCPU runner) failed ONE wrapper case —
`bank_glide_crown_both_banks`, `both_banks_fresh_pair_diffs = 35,751` (must
be 0) — while every other fresh-pair law passed (the single-bank
timepitch/signalsmith/world determinisms all 0). The Windows leg skipped on
the dependency. Local (quiet box): 55/55 including under the 2-thread pool —
the R54 splice-saga signature: a loaded-2-thread race the quiet box cannot
show.

**THE REPRODUCTION:** CPU hogs + `OCTAVOX_TEST_POOL_THREADS=2` + the
bank-isolated glide crown → the divergence at ~1/15 runs locally, one run at
EXACTLY the CI's 35,751; bank 0 alone (timepitch psync, the retargeted
surface) reproduces it — bank 1 (signalsmith) is clean. THE INSTRUMENTATION
(temporary, removed): render markers, per-block stream positions, per-claim
(consumed/wet) logs, per-job curve+wet FNV hashes at build and completion,
the failure-site reason prints, and the exception's own message.

**THE ROOT CAUSE (one defect, four stages):** the R54 history-ring snapshot
bounds its copy by the INPUT FRONTIER — but the frontier publishes at step 1
(the input append) while the glide materialisation (the ring append + the
live curves' copies) publishes at step 2. A worker's recycle-buildJob that
reads the frontier inside the inter-step window snapshots ring positions
[materialised, frontier) whose cells are NOT YET WRITTEN — the ring's
zero-initialised cells. The curve carries ZEROS; the engine's configure-time
whole-curve scan (its own §4.4.1 law, verbatim) rejects them ("curve ratio
at frame N is non-finite or non-positive" — the captured CONFIG ERROR);
buildJob's catch sets failedFlag_ — the WHOLE BANK retires mid-render (no
recycles, no production; the mix serves dry-only, fast — no offline waits).
One render of the fresh pair dies ~1/3 in; the sibling (different worker
timing) produces the full wet — every completed job's wet hash
bit-identical between the renders; the ONLY divergence is the dead bank's
dry region (35-43k frames, run-varying). The R54-era window is
microsecond-wide — its CI never hit it; R55's wait-loop WAKE-THE-POOL (every
1 ms during the offline waits) + the async-production pendingPump arm raised
the worker-claim frequency into the window (the R54 lesson's own echo: the
loaded 2-thread class exposes what the quiet box cannot).

**THE FIX (the kernel; the engines stay verbatim): THE MATERIALISED-BOUND
LAW — one line:** the snapshot's stream bound is `in.materialisedPub`
(release-stored AFTER the ring append AND the live curves' copies — the
acquire gives the happens-before: every ring cell at or below it is TRUE),
NOT `inFrontier_`. The bound trails the frontier at most one block (the
materialisation runs every block): the envelope prefill covers that tail,
the LIVE materialisation fills it in — the "every frame the engine ever
reads is the TRUE value" law now holds at the build moment too.

**THE VERIFICATION:** glide crown under load × 30 (the reproduction
condition): 0 divergences (pre-fix ~1/15); + 40 further loaded runs: 0; the
full wrapper suite 55/55 at pool=2 quiet, pool=2 loaded, pool=4; core
177/177 Release. The fixup’s own CI re-run (49104665932): the Linux bundle
job (the glide-crown failure’s job) GREEN, the Linux core GREEN — and the
Windows leg, SKIPPED in the failing run, ran for the first time and exposed
a SECOND, masked R55 delivery bug (below) — fixed in the same round; the
second re-run is the round’s green end-to-end.

**THE MASKED WINDOWS BUG (the second fixup item):** the R55 coexistence
probe’s CMake target carried the LINUX hosting module
(module_linux.cpp) UNCONDITIONALLY in its base source list — the Zig
cross-build (WIN32) died at its <dlfcn.h> include (dlfcn is POSIX-only).
The R52 pattern (the per-platform target_sources block: win32/mac/linux)
was mirrored for the r55 target. The leg had never run in the first push’s
CI (the glide-crown failure skipped it) — the fixup’s re-run surfaced it.

**THE LEDGER (honest):** a kernel-level pair probe with a simplified surface
protocol showed an ADDITIONAL fixed-position 360-frame bimodal divergence
(pre- and post-fix, kernel level only, NOT at the wrapper level — 70/70
loaded wrapper runs clean) — recorded as an open kernel-level observation
(the psync feed's frontier-timed split determinism under synthetic
protocol load), NOT reproduced by the wrapper's own protocol; not a
delivery blocker; the R56 surface round's instrument list carries it.
