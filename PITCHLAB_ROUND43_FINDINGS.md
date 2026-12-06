# PITCHLAB / OCTAVOX — ROUND 43 RESEARCH & DESIGN PROTOCOL
## The Chord Architecture, Part II: the dynamic layer — the Shepard glide, the seeded per-voice drift, the per-voice pan

**Branch:** r31-telemetry-demo · **Predecessor:** R42 (CHORD ARCHITECTURE I, core 16.7.0, identity 1.5.0)

**The accepted plan this round serves:** R42 = the static layer (delivered: 16 voices,
13+1 presets, the R button, the 18-program pack); **R43 = the dynamic layer** (this
round — the plan's own feature list: „Dinamikus: Shepard-tone (gain-ramp infra),
Chord Cloud Drift, per-voice pan"); R44 = morphing (A/B/C matrices, continuous Morph).

---

## 0. WHAT R42 ALREADY SETTLED (the constraints we inherit)

* The engine runs 16 voices; the chord layer OWNS the voice bank in a chord mode
  (ratios, gains, count, delays) through the direct motor API; the manual surface
  mirrors and returns at mode Off.
* `setVoiceRatio` accepts ANY positive ratio — the ±24 st bound is the manual
  surface's, never the engine's. The recipes ride `globalRatio · 2^(semi/12)` —
  ONE bit-exact ratio path through the whole plugin.
* The chord module's determinism doctrine: same (mode, seed) → bitwise-identical
  recipe; integer-only decisions (splitmix64); the only non-integer values are
  pinned constants.
* The R42 closure recorded the split explicitly: „No dynamic layer: Shepard-tone
  gain automation, chord drift, per-voice pan — R43 (the gain-ramp infrastructure
  the recipes warm is exactly the path they will ride)."

## 1. THE MEASURED STARTING POINT (what the code already allows)

* **The motor's ramps ARE the dynamic layer's carrier.** The per-voice geometric
  ratio glide (`v.ratio = v.ratio_t + (v.ratio − v.ratio_t)·0.9995` per sample,
  dsp.cpp:1142) and the 15 ms per-voice gain ramps re-target on EVERY call — the
  R42 switch law already proved retargeting click-free (the r42_chord_switch_
  clickfree gate: the switch window's worst step ≤ the steady slew × 1.2).
  Nothing new needed in the engine for motion/drift: the wrapper re-applies the
  moving targets at block boundaries and the motor smooths them.
* **Per-voice pan is the one thing the engine could NOT do.** The channels are
  independent mono `AlignedDelayLine`s inside `MultichannelShifter`; the broadcast
  `setVoiceGain` cannot differ per side. R43 adds exactly ONE core API:
  `setVoiceGainChannel(channel, voice, gain)` — a per-engine delegation, zero
  behavior change (nothing pre-R43 calls it; equal values reproduce the broadcast
  bit-exactly — gated).
* **The R42 anti-aliasing domain law fixes the Shepard window's width**: the random
  recipe's integer grid is [0, +47 st] precisely because the 1200 Hz input ceiling
  × 2^(48/12) = 19.2 kHz stays under Nyquist at every supported rate — the SAME
  arithmetic makes the 4-octave window [0, +48) the honest motion domain.

## 2. THE THREE LAWS (design record)

### 2.1 The Shepard glide (`Chord Motion`, id 52, [-1,+1], default 0)

* x = recipeSemi + 48·m·|m|·t ; w = x − 48·floor(x/48) ∈ [0, 48) — the floor keeps
  w in range in BOTH directions (a descending voice wraps at the bottom exactly as
  an ascending one wraps at the top).
* The envelope is the TENT e(w) = 1 − |w − 24|/24 (0 at both edges, full at the
  center) — the classic raised-cosine substitute as PURE arithmetic (the corners
  are inaudible at the glide rates this law serves; no libm call anywhere).
* **The wrap is inaudible by construction**: a voice crosses the edge at e = 0
  (the core case pins both sides of a wrap below 1e-4 envelope).
* The speed law is QUADRATIC with the sign preserved: rate = 48·m·|m| (a plain m²
  would lose the direction — caught by the first test run; the pinned point checks:
  m=1 crosses the full window in 1 s, m=0.5 → 12 st/s, m=0.25 → 3 st/s).
* t = 0 with motion ≠ 0 is the cycle's HOME position (w = mod48(semi), env =
  tent(w)) — a voice whose recipe semitone sits at a window edge legitimately
  starts faded. Only motion == 0 is the bit-neutral gate (identity, no arithmetic).

### 2.2 The seeded drift (`Chord Drift`, id 53, [0,1], default 0)

* Per-voice triangle LFO: tri = 1 − |1 − 2·frac(t/period + off)| ∈ [0,1]; cents =
  50·drift·(2·tri − 1) — the exact ±50¢ ceiling (the targeted probe reaches
  49.99999; random 100k-point sampling stays inside).
* period = 21 + 13·q seconds, q ∈ [0,1) — the "cloud breathing" register (slow
  enough to never sound like vibrato, fast enough to hear within a bar).
* The periods and offsets are integer splitmix64 draws from a per-(seed, voice)
  stream with a fixed salt INDEPENDENT of the recipe stream (no correlation with
  the recipe decisions); the core test re-derives the whole law by hand and pins
  it bitwise. **One identity, one behavior**: the R button's seed change re-rolls
  the recipe AND its drift.

### 2.3 The per-voice pan (`Chord Pan`, id 54, [0,1], default 0)

* The position grid: a_v = (2v − (n−1))/(n−1) — the numerator is an EXACT INTEGER
  divided once, so the field mirrors BITWISE (v ↔ n−1−v; the first draft's
  `2v/(n−1) − 1` broke the mirror by 1 ulp — caught by the test).
* The law: nearGain(dev) = cos(π/4 − dev·π/4)/cos(π/4), farGain = cos(π/4 + dev·π/4)/cos(π/4)
  on TWO PINNED 129-entry tables (6-decimal constants, linear interpolation ≤ 7e-6
  error; re-derived against libm within 1e-5 — the constants ARE the law).
* **Unity-anchored center**: at pan = 0 every voice carries {1.0, 1.0} EXACTLY
  (bit-neutral); gainL² + gainR² = 2 everywhere (constant power ×2: a panned
  voice keeps its energy; a hard-panned side carries √2 vs 0 — the +3 dB that
  pays for the silenced side).
* Voice-layer law (BOTH the 16-slot chord grid and the 8-slot manual grid); mono
  ignores it (one channel = no field).

## 3. THE SCHEDULER (the wrapper's phase law)

* Once per `process()`, AFTER the offset-0 events and BEFORE the audio: apply the
  composed targets (semiEff = shepard.semi + drift/100; gainEff = recipe.gain ×
  shepard.env) and advance the phase by the block length. The first design placed
  the tick BEFORE the events — the apply-law test caught it (the first block never
  advanced the phase; the measured rise was 3 st instead of 15) and the fix is the
  documented law: the layer-defining edits land first, the tick re-applies at the
  (reset) home phase and starts the clock.
* Every layer-defining edit (mode/seed/motion/drift) resets the phase to 0 — the
  cycle restarts at home (deterministic, predictable).
* The composed inert path is the R42 law BIT FOR BIT (the core master gate: the
  values are plain copies, the audio 0 differing samples).
* The phase is live modulation state (like the bypass slew), not restored musical
  state — a restored session restarts at home. Documented in the round doc §9.

## 4. THE GATES (what the tests actually pin)

* Core 163/163 Release AND ASan/UBSan (7 new r43 cases; the four r15 hashes and
  every pre-R43 pin unchanged). Notable measured values: the motion rise 4.80 st /
  0.40 s = exactly 12 st/s; the local-outlier click gate 1.12 (the first gate
  design — a global steady-slew bound — was WRONG for a continuous gliss: the
  natural slew legitimately swings ~2× over the cycle as the envelope
  concentrates the energy near the window center; the honest click law is LOCAL);
  the drift peak 49.99999¢ (targeted), the diversity 1024/1024 distinct; the pan
  constant-power deviation 2e-5; the engine-level pan L = ref×√2 to 2.5e-7.
* Wrapper 30/30 (4 new: the v7 blob + v6 back-compat; the apply law through the
  telemetry — voice 1's ratio 2.000 → 4.757, the exact window targets; the inert
  gates bit-exact on the default AND an active chord; the pan in stereo; the
  block-schedule determinism).
* ASan caught one real bug in the new test code itself (an out-of-bounds read in
  the outlier scan) — fixed before anything shipped.
* Module 19/19, UI 13/13 (golden re-pin 0x963dd137d244d82a), validator 47/47,
  dual-nulltest PASS, coexistence R42-vs-R43 ALL LAWS HOLD (the pan power law
  measured end-to-end: (L²+R²)/(2·ref²) = 1.0079; the L/R rms imbalance on the
  Harmonic Series is the recipe's own 1/n profile — the first probe draft wrongly
  gated on rms balance; the honest law is power preservation).
* CPU: the full dynamic tick (motion + drift + pan re-pushed every 128-sample
  block) costs 2.3% — mono 16v+dyn 24.38× realtime at 48 kHz.

## 5. THE DELIVERY

* Surface ids 52/53/54 (append-only; every pre-R43 id and domain unchanged);
  blob v6 → v7 (592 bytes default; every v1..v6 blob restores at 0/0/0).
* Core 16.7.0 → 16.8.0; identity 1.5.0 → 1.6.0; R43 FUIDs minted
  (processor {204236E4-C3A2-26F6-63EF-3E11-35F521E7}); preset pack 18 → 24
  (Risset Rise, Falling Cathedral, Ever-Rising Cloud, Drifting Cluster,
  Panoramic Wall, Shepard Bells); the editor's CHORD panel second row
  (784×624 → 784×656).
* Delivery: `PitchLab_R43_ChordDynamics_VST3.zip` (Linux bundle + the 24-preset
  pack + the report + the probe source + the logs + the screenshots).

## 6. WHAT R44 INHERITS (the recorded next stage)

* Morphing: A/B/C recipe matrices in a v8 blob + a continuous Morph parameter —
  the plan's third stage. The dynamics module's pure-function shape
  (parameters + time → targets) is exactly the surface a morph interpolates.
* The manual-voice surface extension (ids for voices 9..16) stays the recorded
  decision point; the per-voice pan now demonstrates the per-channel carrier the
  extension would ride.
* 16 individual pan parameters (hand-voiced placement) remain an R44+ option —
  the single Pan parameter carries the law, the grid is the placeholder.
