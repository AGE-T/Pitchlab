# OCTAVOX / PitchLab — R43 CHORD ARCHITECTURE II: the dynamic layer
## The Shepard glide, the seeded drift, the per-voice pan

**Round:** R43 · **Core:** octavox-native 16.8.0 · **Plugin identity:** 1.6.0 · **Branch:** r31-telemetry-demo

**The accepted plan this round serves:** R42 = the static layer (delivered —
16 voices, 13+1 presets, the R button, the 18-program pack); **R43 = the
dynamic layer** (this round); R44 = morphing. The three features are the
plan's own list: the Shepard tone, the chord cloud drift, the per-voice pan.

---

## 1. WHAT THIS ROUND ADDS (the three dynamic laws)

* **THE SHEPARD GLIDE (`Chord Motion`, id 52, [-1,+1], default 0):** every
  recipe voice rides a **4-octave window [0, +48] st** — exactly the R42
  anti-aliasing domain law's own width — with a **tent envelope** (0 at the
  edges, full at the center). The whole lattice glides at
  **rate = 48·m·|m| st/s** (the sign is the direction; |m|=1 crosses the full
  window in 1 s, 0.5 → 12 st/s, 0.25 → 3 st/s). A voice crossing a window
  edge **wraps to the other side at ZERO envelope** — the inaudible Risset
  crossing — so the chord keeps its interval content mod 4 octaves while the
  lattice glides forever. On the octave-spaced recipes (Powerchord Wall,
  Cathedrals' organ ranks) this is the **true Shepard/Risset illusion**; on
  the inharmonic recipes it is the ever-rising cloud. Active only in a chord
  mode; at m = 0 the law is BIT-NEUTRAL (`{semi, 1.0}` exactly).
* **THE SEEDED DRIFT (`Chord Drift`, id 53, [0,1], default 0):** each voice
  wanders up to **±50·drift cents** on its own triangle LFO whose period
  (21..34 s) and phase are **integer splitmix64 draws from the CHORD SEED**
  — the same seed that fixes the recipe fixes its drift (one identity, one
  behavior). At drift = 0 the law is BIT-NEUTRAL (exactly 0.0).
* **THE PER-VOICE PAN (`Chord Pan`, id 54, [0,1], default 0):** the voices
  sit evenly across the stereo field (voice 1 full left, the last voice full
  right; the 16-slot chord grid or the 8-slot manual grid) on the
  **equal-power-×2 law** — `gainL² + gainR² = 2` (a panned voice keeps its
  energy; the center carries UNITY gain, a hard-panned side carries √2 vs 0)
  — carried by TWO PINNED 129-ENTRY TABLES (the cos(π/4∓dev)/cos(π/4) law,
  6-decimal constants). Works in BOTH layers (chord AND manual); mono
  ignores it; at pan = 0 the law is BIT-NEUTRAL (`{1.0, 1.0}` exactly).

All three laws are **pure pinned-constant arithmetic** — no libm
transcendental is consulted at runtime (the cos laws live only in the
tables; the core test re-derives them against libm within 1e-5 and pins the
constants) — so every output is bit-exact reproducible on every IEEE-754
platform: the R42 chord module's determinism doctrine, extended to time.

## 2. THE SURFACE (append-only; ids 0..51 and every domain UNCHANGED)

| id | name | domain | default | meaning |
|---|---|---|---|---|
| 52 | `Chord Motion` | [-1,+1] continuous | 0 | the Shepard glide (sign = direction, m·\|m\| = speed); chord-gated |
| 53 | `Chord Drift` | [0,1] continuous | 0 | the seeded per-voice wander (±50¢ ceiling); chord-gated |
| 54 | `Chord Pan` | [0,1] continuous | 0 | the per-voice equal-power pan spread; BOTH layers; mono-ignored |

* `kNumParams` 52 → 55; the state blob rolls **v6 → v7** (v7 = v6 + 3 plain
  doubles; every v1..v6 blob restores with the dynamic slots at their
  bit-neutral 0/0/0 defaults).
* All three defaults are **0 = the dynamic layer touches the engine ZERO
  times** — the pre-R43 matrices are untouched by construction (gated by the
  wrapper suite on both the default surface AND an active chord with
  explicit zero dynamics: bit-identical to the R42 static path, sample for
  sample).

## 3. THE SCHEDULER (the wrapper's block tick — the phase law)

The wrapper owns the clock: once per `process()` call, AFTER the offset-0
parameter events and BEFORE the audio, the tick applies the block's dynamic
targets (the recipe + the motion window + the drift cents, through the SAME
one-bit-exact ratio path) and advances the phase by the block length. The
targets ride the motor's own infrastructure — **the per-voice geometric
ratio glide (0.9995/sample) and the 15 ms gain ramps make the motion
click-free by construction**; the core's motion case pins the continuity
(the worst local-outlier step ratio measured 1.12 — a click would be 10×+).

* **The phase law:** same (surface, block sequence) → bit-identical audio
  (pinned on the real module: a fresh instance pair renders 0 differing
  samples; different motion values / seeds differ).
* **The restart law:** every layer-defining edit (mode, seed, motion, drift)
  resets the phase to 0 — the cycle restarts at the recipe's home position.
* The pan is NOT scheduled (a static law): it re-pushes the layer's gains at
  every application point through the new per-channel carrier.

## 4. THE CORE (16.7.0 → 16.8.0: one API addition, zero behavior change)

* `MultichannelShifter::setVoiceGainChannel(channel, voice, gain)` — the
  per-channel voice-gain carrier (the engines are independent mono
  AlignedDelayLines: a panned voice carries a different gain in engine 0 (L)
  than in engine 1 (R)). Equal values on every channel reproduce the
  broadcast `setVoiceGain()` EXACTLY; an out-of-range channel is a defensive
  no-op. Nothing in the pre-R43 paths calls it — **all four r15 reference
  hashes and every pre-R43 pin unchanged (163/163 Release AND ASan/UBSan)**.
* The new module `octavox/dynamics.hpp` + `src/dynamics.cpp`: the three pure
  laws (shepardVoice / driftCents / panGains) with their pinned tables.

## 5. THE EDITOR (the CHORD panel's second row)

The CHORD panel grows 96 → 128 px: a second row with the **MOTION / DRIFT /
PAN value fields** (the range-field drag pattern, double-click defaults),
MOTION displayed bipolar (`%+.2f`), the fields accented when live; the state
line teaches the precedence law. The view grows **784×624 → 784×656** (the
voice/telemetry panels + the footer shift +32 px); the footer identity line
reads "R43 - FIXED 784x656". Golden frame re-pinned
`0x0a28770ffe17a931 → 0x963dd137d244d82a` (the pin-lineage law: documented
deliberate layout + identity change).

## 6. THE PRESET PACK (18 → 24 programs)

Six dynamic-layer programs join the factory pack (as .vstpreset files, the
SDK's documented format, our `'OVR1'` v7 blob as both chunks, the R43 class
mint): **Risset Rise** (the octave-spaced wall gliding up — the classic
illusion), **Falling Cathedral**, **Ever-Rising Cloud** (motion + drift
together), **Drifting Cluster**, **Panoramic Wall** (edge-to-edge),
**Shepard Bells** (all three laws at once). All 24 structurally validated
(R43 CID + 3 chunks + twin 592-byte v7 blobs; the Risset Rise preset's
surface decodes to mode 1 / motion 0.35).

## 7. THE FULL MATRIX (all green; `octavox-work/r43/evidence/`)

| leg | result |
|---|---|
| core suite | **163/163 Release** (29.4 s) **AND 163/163 ASan/UBSan** (162.8 s) — the four r15 hashes and every pre-R43 pin UNCHANGED; 7 new r43 gates (the window/envelope/direction laws + 100k-point domain battery; the drift law re-derived by hand + the targeted ±50¢ peak; the pan tables' constant-power/±2e-6-libm/mirror laws; the per-channel carrier's isolation/no-op/broadcast-equivalence; the motion engine glide — the rise measured 4.80 st / 0.40 s = exactly 12 st/s, the local-outlier click gate 1.12; the pan through the real stereo engine — L = ref×√2 to 2.5e-7; the master bit-exact gate: the inert composed path == the R42 law, 0 differing samples) |
| wrapper suite | **30/30** (26 + 4 new: params/blob v7 + the v6 back-compat; the motion apply law through the telemetry — the voice-1 ratio 2.000 → 4.757 = the exact window targets; the inert gates bit-exact on the default AND an active chord; the pan law in stereo — dual-mono at 0, 46952/48000 decorrelated at full spread, mono-ignored; the block-schedule determinism — the same 8-block schedule bit-identical, motion/seed changes differ) |
| module integration (the shipped .so) | **19/19** |
| UI suite (real X11 under Xvfb) | **13/13** — incl. the golden re-pin + the three new fields' hit zones |
| Steinberg validator | **47/47** |
| dual-nulltest (R43 Lagrange6 + ObsKernel6) | **PASS** (3/3, identity checks OK) |
| coexistence probe (R42 vs R43, the REAL bundles) | **ALL LAWS HOLD** — see §8 |
| machine-code record | ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1 — IDENTICAL counts to the R35–R42 twins (size 515856 → 528176: the dynamics module + the panel row) |
| CPU (the bench, 3 new dynamic-tick rows) | mono 16v+dyn 48k **24.38× realtime** (854 ns/frame vs the static row's 835 — **the full motion+drift+pan tick costs 2.3%**); stereo 16v+dyn 12.23×; mono 16v+dyn 96k 12.23× — comfortably real-time |

## 8. THE CROWN PROOF (the coexistence probe, `octavox_r43_coexistence.cpp`)

On the REAL shipped bundles (the delivered R42 zip's module and this
round's), loaded simultaneously:

1. **The append law, visible:** R43 exposes 55 parameters, R42 its own 52 —
   no id renumbered; the FUIDs differ ({204236E4-…} vs {873F1EDC-…}), the
   names differ exactly by the tag.
2. **DEFAULT lockstep BIT-IDENTICAL:** 144000/144000 samples (the 0/0/0
   gates).
3. **The motion, measured on the real module:** mode 9 + id 52 = +0.5 →
   every sample differs from motion 0 (the lattice is live); the same
   schedule on a fresh instance pair → **0 differing** (the block-tick
   determinism law).
4. **The drift, measured:** id 53 = 0.6, seed 7 vs 8 → 144000/144000 differ
   (the wander rides the seed).
5. **The pan, measured in stereo:** pan 0 → bit-exact dual-mono; pan 1 →
   144000/144000 L/R differences with the power law
   **(L²+R²)/(2·ref²) = 1.0079** (the equal-power-×2 law end to end; the
   L/R rms imbalance on the Harmonic Series is the recipe's own 1/n gain
   profile — the loud low partials sit left — NOT a pan defect: the law
   balances power per voice).
6. **State round-independence:** the default blobs 592 vs 568 bytes (the v7
   append); the old round's v6 blob restores into the new instance and
   drives it BIT-IDENTICALLY (0 differing).

## 9. WHAT THIS ROUND DELIBERATELY DID NOT DO (recorded for R44+)

* No morphing: A/B/C recipe matrices, a continuous Morph parameter — R44
  (state v8), the plan's third stage.
* No manual-voice surface extension (host parameters for voices 9..16): the
  recorded decision point — the chord layer already exercises all 16.
* The dynamic layer's phase is live modulation state, not restored musical
  state (like the bypass slew): a restored session restarts the cycle at
  the home position — documented, deterministic.
* The telemetry surface stays 8 frames (the m02 id-space law): the chord
  layer's 16 voices are observed through the first 8.

## 10. FOR THE USER (the practical hearing test)

1. Install `PitchLab_Lagrange6_Balanced_R43.vst3` next to the R42 build —
   both appear in the host („…Balanced R42" / „…Balanced R43"), A/B-able;
   the R42 sessions and presets load into R43 unchanged.
2. Pick a chord (e.g. **Cathedrals**), then drag **MOTION** up: the whole
   organ stack starts gliding — upward at +, downward at −, faster as you
   drag further (the quadratic law). It never arrives anywhere: voices wrap
   around the 4-octave window silently, forever. On **Powerchord Wall**
   (octave-spaced) this is the classic Shepard illusion.
3. Add **DRIFT**: the voices slowly fall out of tune with themselves and
   wander back (periods 21–34 s, seeded — the same seed, the same wander;
   press R for a new cloud).
4. Drag **PAN**: the chord spreads edge-to-edge across the stereo field
   (constant power — no level bumps while panning). It works on the manual
   8-voice layer too, at chord Off.
5. Try the new presets: **Risset Rise**, **Ever-Rising Cloud**,
   **Panoramic Wall**, **Shepard Bells**… All three knobs are host-
   automatable (a motion ramp is a musical gesture).
