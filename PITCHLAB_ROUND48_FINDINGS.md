# PITCHLAB ROUND 48 — FINDINGS (the Morphing Layer)

**The round**: the recorded third stage of the accepted Chord Architecture
split (R42 static / R43 dynamic / R44 the choir voicing — the morphing
layer deferred through R45..R47 by the user's bug reports, now shipped on
the user's "mehet az r48").

**The delivery**: PitchLab_R48_MorphingLayer_VST3.zip — the Linux bundle
with the 30-program preset pack + the standalone PresetPack + the full
verification logs + the findings + the editor screenshot. Core 16.13.0,
plugin 1.11.0, R48 FUIDs, blob v9 (every v1..v8 blob restores).

---

## Finding 1 — The recipe-space morph (the design decision)

The morph interpolates the RECIPE (16 voices × {semi, gain, delayMs, pan} +
windowCenter), not the output audio: two full renders would need 32 voices
against the engine's 16, and the voices' pitch travel IS the musical
gesture (the motor's own 15 ms ratio glide carries it — click-free by
construction, measured: the mid-stream morph step's max sample step is
0.76x the steady-state slope, the ramps absorb it completely).

The count question (the hardest design point): the interior carries the
UNION stage (nActive = max) — A-only voices fade out, B-only voices fade
in, shared voices crossfade; the setVoices transitions ride the engine's
per-sample norm ramp + the per-voice gain ramps.

## Finding 2 — The equal-power law carried to the morph (the R46 doctrine)

The naive linear-gain crossfade dips −3 dB at the knob's middle — the
exact loudness-defect class the user reported at R46. The law uses
wA = √(1−t), wB = √t (wA²+wB² = 1 exactly — the Web Audio equalpower
convention; √ is the ONE IEEE-correctly-rounded function, bit-reproducible
everywhere, the same guarantee the engine's own voiceNorm relies on).

The second-order defect: at the engine's 1/√(nActive) normalisation, an
uncompensated interior drops −10·log₁₀(nA/nMax) dB at the endpoint edge —
−6.02 dB morphing a narrow recipe toward a 16-voice one (measured as the
rejected-law contrast in the r48_morph_law gate). The count compensation
compX = √(nMax/nX) makes the endpoint's per-voice amplitude EXACTLY
survive the count change: g·compX/√nMax = g/√nX.

The honest bound: voices sharing a pitch in both recipes sum coherently at
the middle — up to +3.01 dB for the shared voice (the R44 section-doubling
physics). Probe-measured: the Maj9→Cathedrals mid-morph sits +2.77 dB over
the louder endpoint — inside the coherent bound; the crossfade passes
through it.

## Finding 3 — The endpoint laws (the strongest proofs)

- t ≤ 0 returns A BIT FOR BIT (zero arithmetic — the branch law); t ≥ 1
  returns B BIT FOR BIT; a == b returns A at every t (the identity morph).
- **The cross-round endpoint law** (the coexistence probe's crown): R48 at
  amount 1.0 (mode 4 + target 2) renders BIT-IDENTICALLY to R47 running
  plain mode 2 — across two different modules. A full morph IS the target.
- The morphed application through the REAL processor is bit-identical to
  the hand-driven core (the wrapper crown case, 0/48000) — the morph is a
  pure recipe-space transform BEFORE the unchanged R44+R46 application law.

## Finding 4 — The two wrong-first-gate lessons of the round

1. **The open-ended drag-sensitivity guard**: the per-voice delay branch
   in dragTo matched `(param − 9) % 4 == 0` — and the appended kMorphAmount
   (id 65: 56 % 4 == 0) fell into it, dragging the morph amount at the
   delay's 0.4/px instead of its own 0.006/px. Caught by the morph_row UI
   case; the guard is now bounded to the per-voice block (ids 9..37). The
   lesson: every APPENDED parameter id re-audits every open-ended id test
   in the surface code.
2. **The synthetic contrast**: the −6 dB uncompensated-dip gate first
   targeted the Powerchord Wall recipe — which is a 12-singer choir, not
   4 voices (the dip is only −1.25 dB there). The honest gate needed a
   synthetic 4-voice recipe; the measured −6.0206 dB matches
   10·log₁₀(4/16) exactly.

## Finding 5 — The session-history discipline (the third recording)

The coexistence probe's first version re-rendered on the same sessions —
144000/144000 differing on laws that hold (the motor history differs at
each render's block 0). Every comparison now runs on FRESH sessions (fresh
dlopen + fresh instance + one render). The R43 probe lesson, recorded for
the third time: a session that has already rendered carries its own
history.

## The verification matrix (all local, the CI gates)

core 175/175 Release (38.1 s) AND 175/175 ASan/UBSan (348 s, zero
reports) — 2 new r48 cases; wrapper 34/34 (3 new: the crown
apply-law bit-exact, the inert gates, the endpoint+determinism);
module 19/19 on the shipped bundle (66 params, 784x744); UI 16/16 under
real X11 (the morph_row case; the golden frame deliberately re-pinned
0x6adb86d6524404be after the MORPH row + the R48 header tag); validator
47/47; dual-nulltest PASS; machine-code ymm=230 vfmadd=11 (IDENTICAL SIMD
counts to R47 — the morph adds zero mandatory AVX2/FMA); bench 23 rows
(the 12-singer choir+dyn 27.87x realtime; the morph's per-application cost
is one recipe build + 84 scalar doubles — no per-sample work).

The coexistence probe (the REAL R47 + R48 bundles, one process):
**ALL LAWS HOLD** — 34 checks, 0 failures (the append law 63→66, the
default lockstep 0/144000, the morph live + deterministic, the cross-round
endpoint law 0/144000, the identity morph, both inert gates, the v8 blob
chain 0/144000).

## Compatibility summary

- Default surface BIT-IDENTICAL to R47 (the morph layer touches the engine
  ZERO times at 0/0/0 — probe-measured).
- Every automation id unchanged (the three new ids 63..65 APPENDED);
  every domain unchanged; kMaxQueues 64 → 68 (the queue-table law).
- Blob v9 appends three doubles; v1..v8 blobs restore with the morph slots
  inert (0/0/0).
- The 28 existing presets unchanged; two NEW morph programs (Choir Morph,
  Spectral Morph) — the pack is 30.
- The identity: R48 FUIDs (a full re-mint of the 9-variant matrix),
  plugin 1.11.0, core 16.13.0, the editor footer "R48 - FIXED 784x744".
