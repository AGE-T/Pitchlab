# PITCHLAB R51 — ENGINE INTEGRATION FEASIBILITY STUDY

**The round**: the user's directive — the PitchLab GitHub repo has more branches;
one development line chains multiple pitch-shifting models into one large
"collector" VST; the task is to assess how the models implemented there
(**varispeed, timepitch, signalsmith¹, WORLD, stb.**) could be used inside the
current **16-voice** system, so that the good properties of both plugins end up
in one place. Survey only — **no implementation this round**. A new branch
carries the effort (`r51-engine-integration`, created from the R50 closure
`b1a01ed0` on `r31-telemetry-demo`).

¹ The user's "soundsmith" is **Signalsmith Stretch** (vendored 1.4.0, MIT).

**The sources surveyed**:
- The collector line: branch `audit-fixes-world-signalsmith-pixel-ui`
  @ `002f8ed1` (153 commits) — "Pitch Lab" v0.1: 10 engines behind the frozen
  `PitchEngine` contract, the realtime adapter, the pixel-art editor, the
  harness/analysis stack, six vendored libraries.
- The choir line: `r31-telemetry-demo` @ R49/R50 (`b1a01ed0`) — the
  Lagrange6 Balanced 16-voice choir (core 16.14.0, plugin 1.12.0, blob v10),
  the chord architecture R42..R49, the 177-case core suite.

**The method**: four parallel deep-reads — (A) the engine inventory (every
descriptor, capability, parameter surface, latency law), (B) the realtime
adapter + VST hosting architecture, (C) the choir's per-voice integration
surface, (D) the measured evidence (CPU/latency/quality matrices, the golden
272-record audio-path artifact, the WORLD/signalsmith reports). Everything
below cites measured numbers where they exist and marks gaps as gaps.

---

## 0. The answer in one paragraph

**Feasible — with a section-bank hybrid architecture.** The collector's engine
contract was explicitly built as "independently reusable plain C++" and carries
over; the choir's recipe/application layers (chord, morph, wander, dynamics)
are backend-neutral by construction (they only compose `semi[]`, `gain[]`,
`pan[]`, `delayMs[]` and push them through one bit-exact ratio path). The
measured CPU arithmetic splits the models into three classes: the cheap
engines (pv.classic, pv.phaselocked, vardelay, varispeed, stft) are affordable
**per-voice (×16)**; the medium class (timepitch, bungee, likely signalsmith)
fits **per-section (×3–5)**; the heavy class (WORLD, granular) is
**per-section only with admission control** — WORLD's process-wide pool was
measured to hold at most 3–4 concurrent stereo instances, and 3 section banks
is exactly that envelope. The blockers are measured and mechanical (memory
sizing, latency alignment, a 16-instance measurement gap), not fundamental.
No license blocks the merge (all permissive except Bungee's file-level MPL-2.0,
which needs one recorded decision).

---

## 1. The two lines (and what each side brings to the merge)

### 1.1 The collector line — "Pitch Lab" v0.1

A standalone research+product VST3: **one plugin hosting a registry of 10
pitch-shifting engines**, selectable live (one active at a time), each with a
generated parameter panel in a pixel-art VSTGUI editor, wrapped by a heavily
audited realtime adapter (virtual-job grid, equal-power seams, counted dry
fallback, envelope policy), measured by a harness of cross-engine metrics
(spectral/modulation/temporal/tracker-based) against a frozen corpus, with a
272-record golden audio-path artifact. Development discipline: frozen spec
sections, task-numbered audits, sanitizers (ASan/UBSan/TSan), a
zero-alloc-on-callback gate.

### 1.2 The choir line — the 16-voice Lagrange6 Balanced

A polyphonic pitch-choir: per-voice dual-tap period-aligned delay reads
(Lagrange6, YIN-family decimated detector driving the tap spacing S), the
R42..R49 chord architecture (recipes → morph → wander → dynamics), per-voice
pan/delay/detune, equal-power count compensation, cold-start gating, a
bit-exact determinism doctrine (hash-pinned outputs, block-size invariance,
coexistence probes across shipped bundles), SIMD read kernels, a 32-program
preset pack, and the web delivery surface.

### 1.3 The good-properties inventory (the merge goal)

| From the collector | From the choir |
|---|---|
| 10 shift models incl. spectral (pv, signalsmith, bungee, stft), time-domain (varispeed, vardelay, granular, OLA/WSOLA) and **vocoded/formant-aware** (WORLD, FD-PSOLA, signalsmith formant preservation) | 16-voice polyphony with the full recipe/morph/wander stage machinery |
| The frozen `PitchEngine` contract + registry/descriptor model (param surfaces auto-generated from code) | The bit-exact doctrine + hash-pin/coexistence-probe test method |
| Realtime-adapter hardening: seqlock snapshots, lock-free retire, envelope policy, counted fallback, fault taxonomy | The audited no-alloc/wait-free realtime discipline + telemetry poller |
| The streaming pYIN tracker; the WORLD process-wide bounded worker pool | The R46 detector linkage + per-voice telemetry (wraps/commits/engaged/parked) |
| The harness/metrics stack (cross-engine corpus measurement) | The preset pack + web delivery line |
| The vendoring discipline (ORIGIN.toml, license re-verification) | The append-only parameter/state law (blob v1..v10 chain) |

The overlap that matters most: the choir's own per-voice shifter **is a
TD-PSOLA-class design** (period-synchronized grain wraps, tap spacing locked
to the detected period) — the collector's `native.timepitch` Pitch-Synced /
Pitch+Formant modes are the same family with a pYIN tracker and an added
**formant axis (γ)**. The merge's unique capability: *a choir that sings in
tune but keeps the formants* — per-voice or per-section formant-corrected
voices (FD-PSOLA γ, WORLD formant_ratio, signalsmith preserve_formants with a
tracked base measured at 2.0 dB mean envelope error vs the library's own 9.4).

---

## 2. The engine inventory (what "there" actually is)

Registry order is frozen (indices never move); all engines are 1–2 channel
(mono per voice is the natural fit); all accept a dense per-input-frame ratio
curve; all allocate in `prepare()` only and never in `process()`.

| # | id | family | ratio | control rate | latency @48k | determinism | license |
|---|---|---|---|---|---|---|---|
| 0 | native.varispeed | Kaiser windowed-sinc resampling + AA FIR | 0.0625–16.0 | PerSample | 24–48 fr (0.5–1 ms); envelope-scoped to ~10.8k fr @+12 | Deterministic | own code |
| 1 | native.vardelay | Doppler variable delay + crossfades | 0.5–2.0 | PerSample | 2 144 fr (44.7 ms) @defaults | Deterministic | own code |
| 2 | native.pv.classic | phase vocoder (stretch + resample) | 0.25–4.0 | FixedBlock 512 | 2 656 fr (55.3 ms) | Deterministic | own + pocketfft (BSD-3) |
| 3 | native.pv.phaselocked | PV + L-D'99 identity phase locking | 0.25–4.0 | FixedBlock 512 | 2 656 fr | Deterministic | own + pocketfft (BSD-3) |
| 4 | native.granular | granular OLA + seeded per-grain jitter | 0.125–8.0 | FixedBlock (G/overlap) | 15 638 fr (325.8 ms) @grain 0.1 | SeededDeterministic | own code |
| 5 | native.timepitch | **4 modes**: OLA / WSOLA / TD-PSOLA / FD-PSOLA | 0.25–4.0 | FixedBlock (N/overlap) | Fixed 2 336 fr (48.7 ms); PitchSynced ~8 792 fr (183 ms) | Deterministic | own code |
| 6 | native.world | WORLD vocoder (DIO/Harvest + CheapTrick + D4C + Synthesis) | 0.25–4.0 | FixedBlock 240 (5 ms) | 10 416 fr (217.0 ms) | Deterministic (fixed 4-part analysis) | modified BSD |
| 7 | native.signalsmith | Signalsmith Stretch 1.4.0 (spectral) | 0.125–8.0 | FixedBlock 128 | 7 304 fr (152.2 ms) | SeededDeterministic (**float**) | MIT |
| 8 | native.bungee | Bungee Basic granular PV (A/B candidate) | 0.25–4.0 | FixedBlock 128 | 9 888 fr (206 ms, impulse-measured) | Deterministic (**float**) | **MPL-2.0** + PFFFT |
| 9 | native.stft | stftPitchShift core (A/B candidate) | 0.25–4.0 | FixedBlock 128 | 2 144 fr (44.7 ms) | Deterministic | MIT |

Sample-rate caps: world/bungee/stft stop at 96 kHz; timepitch excludes
176.4 kHz; the rest go to 192 kHz. The choir line validates (0, 10⁶] Hz —
per-bank rate capability must be a recorded gate (see §8).

Per-engine character notes (from the measured matrices): pv.classic smears
transients most (drum sharpness −13.24 dB); phaselocked halves phasiness but
has a measured single-partial level artefact (0.12×–0.81×, engine-inherent);
vardelay is the sharpest time-domain (−10.07 dB, lowest vocal comb 41.0 dB);
WSOLA is the best transient preserver of the time-domain family (−8.84 dB);
WORLD is a source-filter vocoder — monophonic voice-like material only (a
choir voice is exactly that), with a measured ≥7 st pure-tone carrier-trough
limitation; signalsmith's formant preservation with the project's own tracked
base is measured at 2.0 dB mean / 3.66 dB worst envelope error (the library's
own base detection: 9.4 / 22 dB).

**Dependencies to carry when vendoring**: `pocketfft` (pv engines),
`signalsmith-stretch` + `signalsmith-linear` (signalsmith), `world` (WORLD),
`stftpitchshift` (stft), `bungee` + PFFFT + Eigen (bungee); plus the
collector's `src/analysis` streaming pYIN tracker (needed by timepitch's
Pitch-Synced modes and signalsmith's formant base). The engine TUs otherwise
include only core headers — the T-A2 reuse boundary was designed for exactly
this kind of extraction.

---

## 3. The measured evidence (and the ×16 arithmetic)

Current choir cost (R49 bench, Xeon 2 cores, GCC 14.2 Release): **16-voice
stereo @48k = 11.97× realtime ≈ 8.4% of one core**; 12-voice mono choir+dyn
27.91×. The voice loop is ~55% of cycles at 8 voices; the read kernels are
SIMD-accelerated 4.8–6.3×.

Engine cost, measured (RTF = fraction of one core for one engine instance
processing 1× realtime; ×16 = per-voice duty, ×4 ≈ per-section duty for
bass/mid/high+spare banks):

| engine | measured cost | ×16 (per-voice) | ×4 (per-section) | verdict |
|---|---|---|---|---|
| pv.classic | RTF 0.013–0.016 @48k | 0.21–0.26 | 0.05 | per-voice OK |
| pv.phaselocked | RTF 0.012–0.063 | 0.2–0.25 @48k | ~0.05 | per-voice OK |
| vardelay | RTF 0.03 | 0.48 | 0.12 | per-voice OK (half a core) |
| varispeed | no committed RTF (resampler-bound; the shared resampler got a 4.6× hot-path speedup) | likely ≤ vardelay class | — | per-voice OK (measure to confirm) |
| stft | worst callback 0.72 ms / 512-fr block ≈ RTF ~0.07 | ~1.1 | ~0.3 | per-voice marginal; per-section OK |
| bungee | worst callback 0.77 ms ≈ RTF ~0.07 | ~1.1 | ~0.3 | per-voice marginal; per-section OK |
| timepitch Fixed | RTF 0.133–0.182 | 2.1–2.9 | 0.53–0.73 | **per-section only** |
| timepitch PitchSynced/FD | RTF 0.047–0.128 | 0.75–2.0 | 0.19–0.51 | borderline per-voice @48k; per-section OK |
| granular | RTF 0.27–0.85 @48k (0.55–1.89 @96k) | 4.3–13.6 | 1.1–3.4 | heavy; the owner's recorded A/B review already leans to removal |
| world | audio-thread ~0.07 ms worst; analysis on the shared pool — **measured capacity: 3–4 concurrent stereo instances** without fallback (4 DIO / 3 Harvest) | **outside the measured envelope** | **exactly the measured envelope (3 banks)** | **per-section only, with admission control** |
| signalsmith | no committed RTF (gap) | unknown | likely OK | measure first |

**The honest gaps**: no measurement exists of 16 concurrent instances of
anything (largest tested: 3 WORLD instances + a 10-prepared-engines pool
check); no committed per-instance memory numbers for the production engines
(prototype-era figures only); signalsmith/varispeed/vardelay/pv.classic have
no committed 96 kHz RTF; the timepitch-vs-bungee/stft listening A/B and the
RC2b exact-octave disposition are pending owner decisions on the collector
side.

---

## 4. The hosting architecture on the collector side

The `RealtimeAdapter` (3 143 audited lines) bridges the finite-job engine
contract to an unbounded stream: **one engine type active at a time**
(`kEngine`, default vardelay), each chain instantiating **kJobSlots = 3**
staggered engine instances on a virtual-job grid with equal-power seams;
parameter model splits `SharedRealtime` (PITCH/LFO/MIX/LEVEL/BYPASS — never
rebuild) from `EngineConfiguration` (any change = crossfaded chain rebuild);
starved async output is served by a **latency-compensated dry fallback**
(counted, never silence); chain publication is a lock-free pointer swap;
Λ_eff is monotone per activation and host-reported via a 50 ms timer.

**Reusable as-is in a choir host**: the whole engine/registry/contract layer;
`seqlock.h`; the WORLD process-wide pool (designed for "every job of every
chain of every plug-in instance" — a 16-voice host is just more customers of
the same ≤8-thread pool); the parameter/state machinery patterns; the
descriptor-driven UI generation; the build/vendoring system.

**Needs extension for N=16**: the adapter is single-active-chain by design.
16 full adapters would cost 16 prep threads and — the real blocker —
**~15–30 MB per chain** because every lane is sized by a registry-wide
worst-case latency constant (~3.5 s @48k, dominated by granular's 0.5 s grain
+ splice spans) → 240–480 MB total. The fix is mechanical (scope the sizing
per engine family / per voice bank), but it touches the adapter's core
invariants (retention, Λ monotonicity, one-host-latency reporting) — which is
the argument for **not** reusing the full adapter per voice, and instead a
lightweight per-voice/per-bank streaming host (§6).

---

## 5. The choir-side integration surface

Per output sample: input → ring write (with feedback) → the voice loop
(ascending): engagement slew → gain slew → `processVoiceSample` =
`advanceVoice` (glide 0.9995/sample, grain-phase ramp, wrap/commit with
shadow crossfade) + `readVoiceAt` (dual-tap Lagrange6 read at fractional
delay `base + frac·S`, raised-cosine grain crossfade, unity parking) →
accumulator × count-norm → wet/dry/bypass mix with latency-aligned dry tap.
The detector drives **only the tap spacing S** (period alignment), never the
pitch; the pitch is the pure wrapper-composed ratio
`g·2^(semi/12)` — one bit-exact path, applied per block by the recipe/morph/
wander/dynamics tick.

**The seam the architecture already points at**: everything per-voice is
wrapper-driven (`setVoiceRatio/Gain/GainChannel/BaseDelay/Voices`); the R26
batched path routes all ring reads through a function pointer resolved at
`prepare()` — a working precedent of a pluggable sub-backend at the read
level; a voice is logically independent (reads never mutate state; the ring
is immutable within a sample). A mono-input-consuming external engine is
viable as a voice substitute; the couplings to honor are feedback
(`fb_state` taps the pre-mix wet sum), the dry-path alignment
(`latencySamples() = base + grain/2` = 2 304 samples), the cold-start
validity law, and the telemetry observers.

**The laws any new backend must satisfy** (the non-negotiables):
1. **Default bit-neutrality** — at the default surface the output stays
   bit-identical to R49 (external banks get zero voices by default).
2. **Bit-exact at unity** and no bypass region (±1 cent must shift).
3. **Click-free transitions** (voice count, spacing retunes, delay changes,
   cold start) — measured click floor 0.011–0.018.
4. The **wander/morph recipe-space laws** stay wrapper-side (backend-neutral).
5. The **RT contract**: no alloc/lock/exception in `process()`, block-size
   invariance, `reset()` determinism, zero steady-state allocations.
6. **One ratio path + glide semantics**, latency law and dry alignment
   preserved or explicitly re-declared.
7. The **append-only parameter law** for the new surface (id 67+, blob v11+
   with inert defaults; the R47/R48 lesson: every appended id re-audits every
   open-ended id test — the dragTo chain bug class).

---

## 6. The candidate architectures

**(a) Per-voice backend swap inside `AlignedDelayLine`** — replace
`processVoiceSample`'s read path per voice; the current dual-tap path is
backend #1 (default, verbatim). Deepest seam, keeps detector/ring/dry/
feedback/telemetry in one object. But: the per-sample control law (glide,
frac/S wraps, commit shadows, engagement, cold gate) is fused with the read —
an external engine either reimplements it (behaviour drift) or bypasses it
(losing the unity/click laws unless it supplies equivalents); mid-stream
backend swaps are a new transition class. CPU: only the cheap class fits ×16.

**(b) Section banks at the wrapper level** — the recipe assigns voices to
banks; bank 0 = the frozen aligned-delay core (default, all 16 voices), banks
1..K = external engines fed the mono input + per-block
ratio/gain/pan/delay surfaces (exactly what the wrapper already computes),
outputs summed; per-voice gains/pans/delays stay wrapper-side. The core stays
**frozen** → default bit-neutrality is trivial; each bank carries its own
latency contract, aligned to the bank max (the choir's existing per-voice
base-delay and 8–40 ms doubler machinery is the natural alignment vehicle);
CPU fits the measured classes (cheap per-voice, medium/heavy per-section).
Costs: cross-bank time relationships need explicit alignment; feedback
exemptions must be recorded; per-voice telemetry exists only for bank 0; any
non-default assignment is a new output not comparable to the R49 record
(acceptable under the default-zero gate).

**(c) Post-voice character stage** — keep the aligned read as the pitch
source; insert a colouring/resynthesis stage per voice or at chain end (the
R34/R35 precedent). Lowest risk, but **does not satisfy the goal** — it
cannot substitute a different shift mechanism.

**The recommended hybrid (b+)**: design (b) with the external engine wrapped
to expose the same motor API the recipe layers already drive
(`setVoiceRatio/Gain/BaseDelay/Voices` + `latencySamples()`), so R42..R49
drive either backend unchanged. Bank granularity: **cheap engines may run
per-voice (a 16-instance bank); medium/heavy engines run per-section** (3–5
instances, WORLD exactly at its measured 3–4-instance envelope). The
per-bank host is a lightweight streaming wrapper (the collector's
`StreamEngineBase` pattern: fixed-latency, time-aligned, 128-frame control
blocks) — not the full 3-slot virtual-job adapter — with one shared prep
thread and the shared WORLD pool inherited as-is.

**Latency alignment decision point**: with a WORLD bank in the mix the bank
max is 217 ms. Either (i) all voices align to it (honest single plugin
latency, heavy), or (ii) the deep-bank voices are declared a "deep stage"
section with the smear as character (the choir's stage-depth aesthetic —
8–40 ms doublers already blur time), with bank-0 voices latency-compensated
to the host-reported max. This is a musical decision to record before
implementation.

**Determinism doctrine**: two classes must be declared. Bank 0 and the
double-precision engines (varispeed, vardelay, pv.*, timepitch, stft, world)
can join the bit-exact class (per-build hash pins). The float engines
(signalsmith, bungee) are deterministic-per-build but not bit-comparable
across compilers — a recorded second doctrine class ("float, per-build"),
gated by the same default-off law.

---

## 7. The per-model feasibility verdicts

| model | per-voice (×16) | per-section (×3–5) | the verdict |
|---|---|---|---|
| varispeed | YES (cheapest, PerSample control — rides the glide law natively) | trivially | the natural first backend: delay-line-family kin of the current core |
| vardelay | YES (0.48 core; note the 44.7 ms default latency ≈ the choir's own 48 ms — nearly free alignment) | trivially | YES — but its character overlaps the existing dual-tap core |
| pv.classic / pv.phaselocked | YES (0.2–0.25 core) | trivially | YES — the spectral "glass" character the choir lacks |
| stft | marginal (~1.1 core) | YES | per-section first; measure per-voice later |
| bungee | marginal (~1.1 core) | YES | per-section; **MPL-2.0 decision first** (file-level copyleft: vendored files unmodified + license notice is the compliant path; modifications must be published under MPL) |
| timepitch Fixed/Adaptive | NO (2.1–2.9 core) | YES (0.5–0.7) | per-section; carries the pending RC2b octave-null character decision |
| timepitch TD-PSOLA/FD-PSOLA | borderline (0.75–2.0) | YES (0.2–0.5) | **the crown candidate**: the choir's own family + the formant axis (γ) — per-section FD-PSOLA gives formant-corrected sections; pending the collector-side listening lane |
| signalsmith | unknown (measure) | likely YES | the formant-preserving spectral character; tracked base measured excellent; needs an RTF measurement + the float doctrine class |
| WORLD | **NO** (outside the measured pool envelope) | **YES — exactly the measured 3–4 instance envelope** | the vocal-tract model: 3 section banks (bass/mid/high) is the measured-safe configuration; admission control + the 217 ms latency decision |
| granular | NO (4.3–13.6) | marginal (1.1–3.4) | impractical as a bank; the collector's own A/B review leans to removal; keep as a harness reference |

---

## 8. The risks and open questions (the honest ledger)

1. **The 16-instance measurement gap** — no concurrency evidence beyond 3–4
   WORLD instances; the first implementation round must open with a capacity
   probe (N cheap engines × block sizes; 3-bank WORLD on the target cores).
2. **Latency alignment policy** (§6) — a musical decision to record before
   any code: align-all-to-max vs deep-stage character.
3. **Memory** — the full adapter per voice is 240–480 MB (blocked by the
   registry-wide worst-case sizing); the lightweight host avoids it, but its
   own per-bank sizing needs a measured budget (engine-internal state only:
   pv ~0.5–1 MB/instance, WORLD ~4–6 MB, signalsmith/stft a few hundred KB —
   all fine at choir scale).
4. **Sample-rate capability gates** — world/bungee/stft cap at 96 kHz,
   timepitch excludes 176.4 kHz, the choir validates to 1 MHz: per-bank
   `supportedSampleRates` must gate bank availability (deactivate + fall back
   to bank 0, law recorded).
5. **Feedback coupling** — external-bank voices and the core's feedback sum:
   exempt them (recorded) or route bank output into `fb_state` (re-measure
   the doubler/drift laws).
6. **The glide law** — the 0.9995/sample geometric glide is core-side;
   block-rate engines (128–512-frame control) quantize it; PerSample engines
   (varispeed, vardelay) ride it natively. Record the per-bank control-rate
   law (the collector's "processing-time automation" fix — steps landing
   ±5.5 ms instead of 55–67 ms early — must be inherited).
7. **The float doctrine class** (signalsmith, bungee) vs the bit-exact
   doctrine — declare and gate it.
8. **MPL-2.0 (bungee)** — one recorded decision: vendor-unmodified is the
   compliant path for a proprietary bundle; or drop bungee (stft covers the
   same class, MIT).
9. **Pending collector-side owner decisions inherited by the merge**:
   timepitch RC2b exact-octave-null disposition; the granular-removal /
   timepitch-vs-bungee/stft A/B; both are listening-lane decisions that
   should be made once, on the merged surface.
10. **State surface growth** — the append-only law (id 67+, blob v11) plus
    per-bank engine configuration surfaces (the descriptor-generated model is
    the right vehicle — the same (engineId, key) → ParamID binding approach);
    every appended id re-audits the open-ended id tests (the R47/R48 lesson).

---

## 9. The recommended path (phased, decision-gated)

- **Phase 0 (this round)**: the survey; the branch
  `r51-engine-integration` opened from the R50 closure. No code.
- **Phase 1 — the seam + the cheapest proof**: vendor the engine layer
  (core contract + registry + varispeed + vardelay + pocketfft-class deps
  only) under the ORIGIN.toml discipline; build the section-bank host shell
  (b+) with bank 0 = the frozen core and one varispeed bank behind
  default-off; prove default bit-neutrality (the lockstep probes) and the
  apply-law crowns extended to the bank path; the capacity probe (§8.1).
- **Phase 2 — the spectral banks**: pv.classic/phaselocked + stft
  (per-section), the latency-alignment policy implemented as recorded.
- **Phase 3 — the character banks**: timepitch (FD-PSOLA γ axis — the
  formant-corrected sections), signalsmith (float class + tracked base),
  the WORLD 3-bank configuration with admission control; the RC2b/A-B
  listening decisions on the merged surface.
- **Phase 4 — the surface**: the descriptor-generated bank panel in the
  choir's editor (the collector's generated-panel pattern), the state/blob
  extension, the preset-pack additions, the coexistence-probe extension
  (backend-neutrality law), the web delivery.

Each phase is a delivery round on this branch; the plugin delivery line
stays on `r31-telemetry-demo` until the first plugin-code round ships from
here (the workflow's branch trigger rolls then — inside that round's delivery
commit, the R36/R46/R47 BUNDLE lesson).

---

## 10. The decision points for the owner (the recorded asks)

1. The architecture: the **section-bank hybrid (b+)** — confirm or redirect.
2. The latency policy for deep banks (align-all vs deep-stage character).
3. Bungee: vendor-unmodified under MPL-2.0, or drop (stft is the MIT twin).
4. The float doctrine class: accept per-build determinism for
   signalsmith/bungee, or restrict the merge to double-precision engines.
5. Phase ordering (varispeed-first proof, or straight to a spectral bank).

**OUTCOME (recorded at the R51 close — the owner's review of §6–§9):**

- **1 CONFIRMED** — the section-bank hybrid (b+) is the approved direction
  ("Hogyan bontanád és valósítanád meg ezt a mergelést?" → the round
  breakdown below accepted; "egyetértek a javaslatoddal").
- **2 DECIDED, WITH A TWIST** — the owner does not insist on the ~200 ms
  class ("késleltetés futás alatt lehet több is"): latency is released as
  **scheduling headroom**. This flips the policy to **align-all-to-max with
  an ADAPTIVE L** (the deepest *active* bank dictates; shallow configs stay
  shallow — the collector adapter's inherited monotone-Λ + kLatencyChanged
  mechanism), and it unlocks the pool architecture (§11.3): with L in the
  300–500 ms class the bank computation itself moves off the audio thread.
- **NEW, APPROVED** — **parallelization**: the WORLD pool pattern is promoted
  to THE bank kernel (one process-wide bounded worker pool serving every
  bank and instance; the audio thread never waits; the two-lane determinism
  law, §11.4). The CPU-bound "per-voice NO" rows of §7 become
  "per-voice OK-if-pooled" — the binding law becomes total average load ≤
  pool threads, not cores-per-voice.
- **Admission policy DECIDED** — static, measured table first (the R52
  paced capacity matrix as law); dynamic RTF-based capping is a later
  extension if needed.
- **3, 4 remain OPEN** (Bungee MPL-2.0; the float doctrine class) — both
  gate R54, not R52/R53.
- **5 settled by the plan** — the seam round opens with **vardelay** (the
  least-dependency engine) proving the kernel; the varispeed windowed-splice
  geometry lands with the spectral round (R53).

---

## 11. The implementation plan (the approved direction)

### 11.0 The four iron rules (every round of this line is governed by them)

1. **Bank 0 is frozen** — the current aligned-delay core is the default
   bank, all 16 voices; external banks are default-off. At the default
   surface the output is bit-identical to the R49 record (the lockstep law,
   0/144000).
2. **The recipe machinery does not change** — the chord/morph/wander/
   dynamics layers (R42..R49) are backend-neutral by construction; one
   ratio path (`g·2^(semi/12)`); the banks receive exactly the surface the
   core receives today.
3. **One surface expansion, not many small ones** — the full bank parameter
   schema lands in ONE step (blob v11, the append-only law; the R47/R48
   lesson: every appended id re-audits every open-ended id test).
4. **A full delivery per round** — the closed-round discipline (core /
   wrapper / module / UI / validator suites + coexistence probe + zip +
   push), never a half-finished feature branch.

### 11.1 The target architecture

```
Processor (wrapper)
├── Recipe layers (R42..R49) — UNTOUCHED
├── applyChordToEngine — extended:
│     bank 0:  engine_.setVoiceRatio/GainChannel/...      (the frozen core, as today)
│     bank k:  bankHosts_[k].applyVoice(v, VoiceSurface)  (the same motor API)
├── BankHost[k] — new, one per bank:
│     ├── mono input (channel 0 — the R46 detector-link precedent)
│     ├── engine instances (cardinality per §11.2)
│     ├── curve-ring (per-sample ratio — the glide writes here)
│     ├── output compensation band: Λmax − Λbank (skip at zero — a branch, not
│     │   arithmetic: the −0.0 lesson)
│     └── output: per-voice gain/pan pair (the wrapper's panGainsPos) →
│         summed post-core, pre-chain-end
└── Wet = core + banks → low_end → width (the chain stages see all banks)
```

**The motor API** (what the recipe layers already drive, lifted to an
interface):

```cpp
struct VoiceSurface { double ratio; double gainL, gainR;
                      double delaySamples; bool active; };
class IVoiceBank {
  void prepare(double fs, int maxBlock);          // main thread
  void setVoices(int n);
  void applyVoice(int v, const VoiceSurface&);    // block boundary, audio thread (wait-free write)
  void process(const float* in0, float* outL, float* outR, int n);
  int  latencySamples() const;                    // the bank's Λ contract
};
```

**The source layout** (verbatim-move discipline from the collector
`002f8ed1` — byte-identical engine sources, source-attributed; the
`pitchlab` namespace kept, it does not collide with `octavox`):

```
octavox-work/r26/source/
├── exteng/                    # NEW — the collector engine-kit extraction
│   ├── core/                  # pitch_engine.h, engine_registry, types, errors, resampler, rng, curve
│   ├── engines/               # vardelay, varispeed, pv_*, timepitch, world, signalsmith, stft, stream_engine_base
│   ├── analysis/              # pitch_tracker_streaming (pYIN — the psync modes + signalsmith formant base)
│   └── external/              # vendored: pocketfft (BSD-3), world (mod-BSD), signalsmith* (MIT), stftpitchshift (MIT)
├── src/voice_bank_host.{h,cpp}# NEW — the kernel
└── vst3/…                     # extended: bank routing, param schema, blob v11
```

CMake: `octavox_exteng` static lib (PIC); own code `-Werror`, vendored `-w`
(the collector's warning policy carried verbatim); an ORIGIN.toml per
vendored library (the collector's vendoring discipline).

### 11.2 Bank cardinality (the measured policy)

| class (measured RTF) | instantiation | engines |
|---|---|---|
| cheap (≤ ~0.06) | **per voice** (≤16 instances) | pv.classic, pv.phaselocked, vardelay, varispeed |
| medium (~0.07–0.2) | **per section, unison-shared** (instances follow distinct pitches, not voices) | timepitch psync/fd, stft, signalsmith |
| heavy | **per section + admission cap** (3–6, re-measured under the deep L) | WORLD |

The unison-share: sections often sing in unison/octaves — the bank
instantiates after *distinct pitches*; voices over the cap stay on bank 0.
The per-voice "NO" rows of §7 become "OK-if-pooled" under §11.3 — the
binding law is **total average load ≤ pool threads**.

### 11.3 The pool kernel (the approved parallelization)

The WORLD pattern promoted to the general bank kernel — one mechanism
serves every model, WORLD stops being a special case:

```
Audio thread (block boundary):
  ring write (in + feedback) → bank-0 core voices (frozen, inline)
  → job dispatch (atomics only: mark the due work window)
  → mix ready partials in FIXED order (bank index, voice index — the
    summation order is pinned for bit-exactness)
  → not-ready frames: latency-compensated dry at the voice's gain/pan
    position (counted telemetry)
  → low_end → width → out
Worker pool (process-wide, ≤ clamp(cores−2, 1, 8) threads):
  bank × instance × work window → engine process() calls
  (sequential per instance = determinism; completion order is free;
   in-order commit per instance under the commit mutex — the WORLD law)
Main thread: prepare/allocation, engine swap (retire/fade/adopt), L reporting
```

Inherited verbatim from the audited WORLD implementation: never-wait audio
thread (`wake()` = epoch + notify, no lock, no alloc); pool threads live
only while banks are attached (join on last detach, never at DLL unload);
help-while-join fork-join; the fixed 4-part analysis partition stays
WORLD-internal (core-count-independent determinism).

**What a deep L buys** (the scheduling window = L − Λ_bank, @48k):

| declared L | varispeed bank | pv/stft bank | WORLD bank (Λ 217 ms) |
|---|---|---|---|
| 100 ms | ~99 ms | ~45 ms | — (does not fit) |
| 300 ms | ~299 ms | ~245 ms | 83 ms — tight |
| 500 ms | ~499 ms | ~445 ms | 283 ms — ample |

The measured 80 ms headroom held 3 Harvest instances fault-free; headroom
and burst capacity scale roughly linearly → at ~280 ms the 3× envelope
(6–8 instances) is realistic — **to be measured in R52, not assumed**
(the paced capacity matrix). Deep windows also allow **phase-offsetting the
banks' chunk grids** against each other — even pool load, no burst misses
(the measured "40 ms misses" class).

### 11.4 The two-lane determinism law (the one doctrine amendment)

- **Offline lane** (bounce, every test suite, nulltests, the coexistence
  probes): the pool MAY wait → bit-exact holds — the hash pins, the
  lockstep 0/144000, the apply-law crowns all run in this lane (the
  collector's "render determinism as an offline bounce" law).
- **Realtime lane**: never waits → counted dry fallback; the **paced
  zero-fallback gate** (the collector CI law: ≥8 hw threads, wall-clock
  paced drive, 0 fallback frames asserted) is the admission instrument.

Plus the **adaptive L** (§10 outcome): the plugin reports the deepest
*active* bank's Λ (monotone per activation, `kLatencyChanged` on the 50 ms
timer — the collector adapter's proven mechanism). Shallow configs stay
shallow; core voices are latency-compensated to the reported max by a ring
read offset (L − 2304 samples).

### 11.5 The kernel's remaining design decisions (recorded)

- **Geometry table**, two modes: *wet-grid* (long jobs, engine-native
  seams: vardelay, pv, timepitch-Fixed, world, signalsmith, stft) and
  *windowed-splice* (0.2 s windows / 15 ms splices: varispeed,
  timepitch-psync). 2 job slots per bank (the collector's 3 is
  memory-weighted for one voice; the choir's budget prefers 2).
- **Curve-ring from the wrapper's block application** — no BlockAutomation
  (the wrapper IS the automation source, event-segmented blocks); the glide
  writes per-sample into the ring from the SHARED `Config::kGlideMult`
  constant (the core keeps its internal glide — one chord change glides at
  the same rate on core and bank voices; a testable law).
- **One atomic adopt** — the doctrine amendment is minimal: the main thread
  prepares the next job set (allocation never on the audio thread), the
  audio thread adopts at a block boundary with a single
  release/acquire pointer swap; the retiring set is freed by the main
  thread after the telemetry poll. No prep thread (job spans ≥20 s give
  ample headroom); no seqlock (choir parameters already arrive as events).
- **Engine swap = retire/fade/adopt** (the collector's seam law) — no new
  click-class transition.
- **State**: blob v11; the full bank schema in one step — ids 67..~79
  (4 banks × [enable, engine, mix] + master); engine configurations are
  **preset-baked first** (the choir philosophy: "WORLD Mid Bank" as a
  program; ~13 new params, small host surface); the generated
  (engineId, key) → ParamID surface is a later extension if wanted.

### 11.6 The round breakdown (each round a full delivery)

| Round | Content | Proves | Main risk |
|---|---|---|---|
| **R52 — the seam + the pool** | exteng extraction (core + vardelay, no deps) · the kernel WITH the pool + dispatch/mix/fallback + the two-lane law · the FULL param schema in one step (blob v11, FUIDs, 1.13.0, BUNDLE + workflow branch-trigger roll inside the delivery commit) · **the paced capacity matrix** (1/2/4/8/16 instances × block × rate — the admission table as measured law) | default neutrality (lockstep 0/144000), the bank apply-law crown, the RT alloc gate, the zero-fallback gate | the seam's depth — hence the least-dependency engine first |
| **R53 — the spectral banks** | pocketfft vendoring + pv.classic/phaselocked (the spectral "glass") + varispeed with the windowed-splice geometry | the second kernel geometry; live latency compensation (pv 2656 vs core 2304) | pocketfft wiring (single header — small) |
| **R54 — the character banks** | timepitch psync/fd (with pYIN) + signalsmith (float class + tracked base) · the listening gates: RC2b octave-null disposition, the A/B, granular disposition — decided on the merged surface | the glide law cross-backend crown; the float doctrine class in operation (per-build hash pins) | the listening decisions are owner gates |
| **R55 — the deep banks** | WORLD: 3–6 bank config under the re-measured deep-L envelope, admission caps, starvation telemetry | the pooled WORLD config inside the measured envelope | pool saturation on weak machines — admission + telemetry |
| **R56 — the surface closure** | generated bank panels in the choir editor (the collector's descriptor-driven pattern) · the preset pack (curated bank recipes) · the coexistence probe's backend-neutrality law · the web delivery | full-surface coherence; the v10 → v11 blob chain | — |

**Deliberately not carried over**: the full 3143-line adapter (its
registry-wide worst-case lane sizing is the 240–480 MB blocker); the
harness/experiments/results tree (the measurement evidence stays on the
collector branch, cited); the pixel-art editor (only the generated-panel
pattern); granular (4.3–13.6 cores ×16; the collector's own A/B leans to
removal — it stays as a harness reference); bungee until the MPL-2.0
decision (stft is the MIT twin).

### 11.7 The remaining owner gates

1. Bungee: vendor-unmodified under MPL-2.0, or drop (gates R54).
2. The float doctrine class: accept per-build determinism for
   signalsmith/bungee, or restrict to double-precision engines (gates R54).
3. The R52 go (the seam round opens on the owner's word — the round
   discipline of this line).
