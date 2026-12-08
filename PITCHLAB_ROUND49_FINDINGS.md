# PITCHLAB ROUND 49 — FINDINGS (the Section-Wandering Stage)

**The round**: the recorded fourth stage of the accepted Chord Architecture
split (R42 static / R43 dynamic / R44 the choir voicing / R48 the morphing
layer), shipped on the user's "R49 mehet" — the recorded decision points
(the section-wandering stage; the morph-presets' deeper exploration).

**The delivery**: PitchLab_R49_SectionWandering_VST3.zip — the Linux bundle
with the 32-program preset pack + the standalone PresetPack + the full
verification logs + the findings + the probe source + the editor screenshot.
Core 16.14.0, plugin 1.12.0, R49 FUIDs, blob v10 (every v1..v9 blob
restores).

---

## Finding 1 — The spatial breath (the design decision)

The wander is a SECOND pure recipe-space transform, applied AFTER the morph
(everything downstream — the R43/R44/R46 composition, the pan push, the
delay push, setVoices — sees one recipe, whatever its origin). Only `pan[]`
and the doublers' `delayMs[]` move: who sings what and how loud is never the
wander's business — the standing picture becomes a living choir without
ever leaving its seats.

The three walk axes, all on the ONE amount, on three INDEPENDENT splitmix64
stream families (never correlating with the R43 pitch drift):

- the SECTION BLOCK WALK (±0.40, one shared LFO per register section,
  periods [25, 44) s) — the section trades its place across the stage as one
  body; the section map is REGISTER-based (the R44 boundaries), evaluated on
  the current — possibly morphed — recipe: family-agnostic by construction;
- the WITHIN-SECTION SHUFFLE (±0.15, per-voice LFOs, [31, 52) s) — the
  slowest axis; a singer settles into the moving section over most of a
  minute;
- the DOUBLER TRAIL WALK (±12 ms, clamped INTO [8, 40] ms, [17, 29) s) —
  the ensemble breath, the fastest axis; never combs into the leader below
  8 ms, never detaches into an echo above 40 (the R44 lateness domain law).
  The LEADERS (delayMs == 0) and the spectral family stay exact in time —
  the R46 micro-detune's own gate carried to the walk.

## Finding 2 — The neutrality + composition laws (the bit-exactness gates)

- wander ≤ 0 (or NaN) → the recipe BIT FOR BIT (zero arithmetic); tSec ≤ 0
  → the recipe BIT FOR BIT (the cycle's home phase — the drift's own gate
  shape; the wander warms up with the clock).
- The edit is LAYER-DEFINING (the cycle restarts home, like the drift — the
  time-dependent layers' law); the block tick's gate now covers the wander
  (the section walks need the per-block re-application).
- **The cross-round morph-at-wander-0 law** (the coexistence probe's crown,
  probe-measured 0/144000 across two different modules): the morph's
  endpoint law SURVIVES the wander layer's insertion — the composition is
  exactly what the R49 law was designed for: the wander is inert at 0,
  bit-for-bit, precisely when the morph needs it to be.

## Finding 3 — The two round-caught regressions (the honest audit)

1. **The R48 preset-pack regression** (caught by R49's decode audit): the
   R48 morph programs (Choir Morph, Spectral Morph) shipped with their morph
   edits SILENTLY DROPPED — `setSurfaceFieldPlain` was never extended for
   ids 63..65 (only the getter was; the decoded shipped blobs carried
   morphMode 0 / morphAmount 0, so "Choir Morph" sounded as plain Maj9). The
   setter now covers every id the getter does (morph AND wander); the R49
   pack's decoded blobs carry the fix (Choir Morph: morph 2 @ 0.5, verified
   by decode).
2. **The R48 coexistence probe's vacuous [6]**: the R48 probe set its
   "active surface" via setParamNormalized — which reaches the CONTAINER but
   never the audio-thread mirror; the saved blob carried the DEFAULT
   surface, and the chain check ran vacuously. The R49 probe drives the
   surface through the HOST QUEUE (the way a host does) and compares the
   RESTORE PATH on both rounds (0/144000) — the honest form of the chain
   law; a naive events-vs-restore comparison carries different block-0
   histories (measured: it diverges at ~178 ms — the session-history
   discipline, recorded for the fourth time).

## Finding 4 — The three wrong-first-gate lessons of the round

1. **The warm-up gate vs. the smoothness gate**: the first walk sample
   (t = 0.25 s) sits at the LFOs' phase-offset positions — the t=0 gate
   returns home, so the FIRST 0.25 s step is the gate's appearance, not the
   walk. The smoothness measurement excludes it (measured: 0.356 gate
   artifact → 0.0185 real slope, against the 0.083/s derived bound).
2. **The mix power rides the clustering** (the R44 cross-term law): the
   equal-power pan law preserves every VOICE's own energy, but when the
   walk re-clusters the stage, voices sharing a side sum more coherently on
   that channel — the whole-mix power moved 1.38x between two walk phases.
   The honest gate is the coherence band [0.45, 2.2], not a naive
   "unchanged energy" claim.
3. **The reference must mirror the change-gated delay push** (the R44
   finding, biting again): the apply-law crown's hand-driven reference must
   skip unchanged delays exactly like the wrapper's cache — a naive full
   push perturbs the parked reads and every sample diverges (measured
   48000/48000 before the fix, 0 after).

## The verification matrix (all local, the CI gates)

core 177/177 Release (38.2 s) AND 177/177 ASan/UBSan (386 s, zero reports)
— 2 new r49 cases; wrapper 36/36 (2 new: the crown apply-law
— the processor's walked application bit-identical to the hand-driven core
over TWO blocks, the home phase then the 1 s walk phase; the inert gates +
the phase-reset law); module 19/19 on the shipped bundle (67 params,
784x776); UI 17/17 under real X11 (the wander_row case; the golden frame
deliberately re-pinned 0x6aafba2d0a27333a); validator 47/47; dual-nulltest
PASS; machine-code ymm=230 vfmadd=11 (IDENTICAL SIMD counts to R47/R48 —
the walk adds zero mandatory AVX2/FMA; size 556880 → 565072); bench 22 rows
(the 12-singer choir+dyn 27.91x realtime; the wander's per-application cost
is one recipe build + 36 scalar doubles — no per-sample work).

The coexistence probe (the REAL R48 + R49 bundles, one process):
**ALL LAWS HOLD** — the append law 66→67, the default lockstep 0/144000,
the walk live + deterministic, the cross-round morph-at-wander-0 law
0/144000, the inert gates, the v9 blob chain 0/144000.

## Compatibility summary

- Default surface BIT-IDENTICAL to R48 (the wander layer touches the engine
  ZERO times at 0 — probe-measured).
- Every automation id unchanged (id 66 APPENDED); every domain unchanged;
  kMaxQueues 68 → 69 (the queue-table law).
- Blob v10 appends one double; v1..v9 blobs restore with the wander slot
  inert (0).
- The 30 existing presets unchanged (the R48 morph programs now carrying
  their intended values — Finding 3); two NEW wander programs (Wandering
  Choir, Processional Morph) — the pack is 32.
- The identity: R49 FUIDs (a full re-mint of the 9-variant matrix), plugin
  1.12.0, core 16.14.0, the editor footer "R49 - FIXED 784x776".
