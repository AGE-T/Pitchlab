# OCTAVOX / PitchLab — R38 REAL-MATERIAL ROUND: the harmonics mid-range noise + the solo/audition law

**Round:** R38 · **Core:** octavox-native 16.6.0 · **Branch:** r31-telemetry-demo
**User report (verbatim):** „harmonics generátor furcsa középtartományos zajt generál.
Solozni nem tudom a sub és harmonics részt, nem tudom ezeket külön meghallgatni."

---

## 1. THE SYMPTOM, MADE MEASURABLE

The R36 audit (four fixes) was validated on synthetic probes — clean sines, scripted
jitter. The user's report is about REAL material. The R38 instrument
(`cli/r38_flicker_probe.cpp`, shipped as `octavox_r38_probe`) measures the full
path end to end on the REAL engine-detector stream:

* **LEG 1 (capture):** run the actual engine detector (default config: Decimated,
  f0_min 60 Hz, interval 64 samples) on three real-material-class signals and
  record the per-block (estimate, confidence) sequence — exactly the R31 id-7/id-11
  stream the `LowEndStage` consumes.
* **LEG 2 (replay):** feed the recorded sequence + the same signal into the
  stage (harmonics ON, duck 0 → the layer is exactly `out − in`) and measure:
  * `combFraction` — the fraction of the layer's power captured by the best
    5-line harmonic comb (n = 2..6, f0 searched 30–150 Hz, 50 ms windows). A clean
    bank ≈ 0.95+; a flicker smear much less.
  * `combF0Std` — the stddev of the best comb f0 across windows (the layer's
    pitch stability).
* **LEG 3–5:** controlled replicas (an alternating in-range flip, an adversarial
  random flicker with confidence dips) and the AM leakage on a steady tone.

### The captured real-detector behaviour (the root cause)

| signal | estimate p5/p50/p95 | conf ≥ 0.80 | max block-to-block jump |
|---|---|---|---|
| S1: 45 Hz saw (sub-floor) | 60.2 / 60.2 / 149 Hz | 0.2 % | −5182 cents |
| S2: 55 + 82.41 Hz (bass fifth) | 66.3 / 76.2 / 138.8 Hz | 35.3 % | −5146 cents |
| S3: 45 Hz saw + kick + noise | 60.2 / 60.2 / 219.0 Hz | 4.5 % | −5182 cents |

On polyphonic/mixed material the raw CMNDF estimate **flickers between candidates
block-to-block** (a bass fifth makes the detector hover at a 66/76/139 compromise;
the mix flickers over the whole 60–219 Hz range), and the confidence crosses the
0.80 gate constantly (35 % / 4.5 % of blocks above it) — so the layer's 100 ms
hold keeps re-arming through the garbage.

### BEFORE (the shipped 16.5.1 stage) — the symptom reproduced

| probe | layer RMS | combFraction | combF0Std |
|---|---|---|---|
| S2 (bass fifth) | 0.282 | **0.730** | 1.40 Hz |
| S3 (mix) | 0.124 | **0.586** | **11.12 Hz** |
| LEG3 alternating 60/90 flip | 0.279 | 1.055 (a *clean* stack parked at the in-between **75 Hz** — a pitch that was never an estimate) | 0.00 |
| LEG5 adversarial random 66/76/138 | 0.272 | **0.845** | 3.76 Hz |
| LEG4 AM leakage A(f0)/A(2f0), steady 82.41 Hz | | **−40.9 dB** | |

The 16.5.1 consumption law had two failure modes, both audible as the reported
„furcsa középtartományos zaj":

* **F-A (the linear EMA):** the R36 fix-4 one-pole *averaged* the flicker —
  in-between pitches (an alternating 60/90 flip parked the bank at 75 Hz) plus
  FM smear around every line. The S3 layer was only 58.6 % comb-coherent with
  the comb f0 wandering 11 Hz.
* **F-B (the single-sample re-lock snap):** every confidence-dip re-lock (the
  hold expiring) jumped the generator to *whichever candidate happened to be
  current* — with conf crossing 0.80 every few blocks, the pitch jumped 66↔76↔139
  throughout.

---

## 2. THE FIX SET (all in the stage; nothing else touched)

### Fix 6 — THE PITCH STABILIZER (supersedes the R36 fix-4 EMA)

The consumed f0 is no longer an exponential average of the raw estimate. The law
(all block-rate, control path; the per-sample path stays pure arithmetic):

1. **A rolling median ring** (kMedN = 7): every *nonzero* estimate enters —
   through confidence dips too (the stream never stops); a key-band silence
   longer than the env hold empties it (the note ended).
2. **The robust re-lock seed:** a re-lock adopts the ring's MEDIAN, never the
   single fresh estimate. A real note change fills the ring with the new pitch
   during the dip (the r36 snap gate's 82.41 → 98 Hz scenario renders the ring
   all-98s → exact adoption, the pinned law survives); a flicker dip's
   octave-flip minority cannot drag the seed. Even ring counts take the LOWER
   median — never an average (an average across distinct candidates seeds an
   in-between pitch; the probe caught a 74.8 Hz park from a 2-entry 60/90 ring).
3. **Deadband + creep + log slew:** inside the ±20-cent deadband the pitch does
   not slew at all (kills the micro-FM warble) but a 60 cents/s creep converges
   the static error (the probe caught a pre-creep 19.5-cent off-pitch park on a
   steady 82.41 Hz tone — the deadband alone froze it there). Outside the
   deadband a 2500 cents/s LOG-domain slew (cents, never linear Hz).
4. **The target-stability freeze:** a median target that JUMPED > 40 cents since
   the last block freezes the movement for that block — an in-band alternator
   (e.g. a 66/76 flicker that never leaves the same-note band) never moves the
   generator at all; a real glide's target moves smoothly and never triggers.
5. **The beyond-band jump confirm-snap:** a jump beyond the same-note band
   (kOctBandRatio 1.3 — a major third; a fourth or wider is a different NOTE)
   must persist 30 ms (an alternating flip NEVER confirms), then is ADOPTED
   IMMEDIATELY — the phase accumulator is untouched, only its rate steps (no
   glide through pitches that were never estimates).

### Fix 7 — THE LAYER AM SMOOTHER

The generated layers now multiply an ADDITIONAL one-pole-smoothed copy of the
key envelope (kAMSeconds = 15 ms). The raw envelope's 5 ms attack leaves AM
ripple at 2·f0 (the R36 F6 observation); the smoother takes the AM cross-talk
at the missing fundamental from −40.9 dB to **−51.8 dB** (probe; the in-suite
gate measures −54.0 dB). The raw envelope keeps the silence gate and
`envelope()` — the R35 envelope gates are untouched.

### Fix 8 — THE SOLO LAW (the audition feature)

`LowEndParams::soloMode` (0 = off, 1 = solo sub, 2 = solo harmonics,
3 = solo both layers):

* a soloed-out layer's gate targets closed;
* in any solo mode the dry fades with the same 5 ms linear gate-slew law —
  once settled the dry contributes EXACTLY zero (the sample-exact multiply);
* the R37 headroom safety sees the SOLO-EFFECTIVE dry (a soloed render earns
  the full ceiling);
* solo does NOT enable a disabled section (the inert early-return stands);
* default 0 = bit-neutral (the pre-R38 render is unchanged; pinned by the
  whole pre-R38 matrix staying green).

Host surface: **parameter id 49 „Low End Solo"** (0..3, stepCount 3, state blob
v5; v1–v4 blobs stay loadable — the solo defaults to 0). The minimal editor's
Low End panel row D gained the SOLO cycler (OFF/SUB/HARM/BOTH). The web
audition worklet (the 1:1 law mirror) gained the „Rétegek" (layers) mode and
the stabilizált-f0 telemetry.

---

## 3. AFTER (the fixed stage) — same probe, same signals

| probe | BEFORE (16.5.1) | AFTER (16.6.0) |
|---|---|---|
| S2 combFraction | 0.730 | **1.053** |
| S2 combF0Std | 1.40 Hz | **0.28 Hz** |
| S3 combFraction | 0.586 | **0.962** |
| S3 combF0Std | **11.12 Hz** | **1.26 Hz** |
| LEG3 alternating 60/90 | parked at the in-between 75 Hz | **holds 60.0 exactly** (an actual estimate) |
| LEG5 adversarial random flicker | comb 0.845, std 3.76 Hz | **comb 1.040, std 0.32 Hz** |
| LEG4 AM leakage | −40.9 dB | **−51.8 dB** (in-suite: −54.0 dB) |
| LEG4 consumed pitch on a steady 82.41 Hz tone | (the pre-creep law parked 19.5 cents flat) | **82.389 Hz = 0.4 cents** |

The layer is now a clean harmonic stack on every real-material probe — the
mid-range noise is gone, and each generator can be heard alone.

---

## 4. THE GATES (four new cases; suite 143 → 147)

* `r38_pitch_stabilizer` — the alternating in-range flip parks at an ACTUAL
  estimate (never the 75 Hz in-between; worst 0 cents, no wobble); a persistent
  octave move is adopted within 300 ms (measured: exactly 140.0); a steady
  source converges within 2 cents (measured: 82.400); the adversarial
  random-flicker + re-lock stream never PARKS on a stable in-between pitch
  (> 20 stable windows checked, worst 115 cents — the 16.5.1 EMA parks this
  scenario at the uniform average ≈ 93 Hz, 520+ cents from every candidate).
* `r38_harm_flicker_cleanliness` — THE noise gate: the real engine-detector
  stream on S2/S3 replayed through the stage; the layer must be ≥ 0.90
  comb-coherent with the comb f0 stable (measured 1.057/0.962 and
  0.28/1.26 Hz; bounds 0.90 and 2.5/3.0 Hz).
* `r38_layer_am_smooth` — the consumed pitch within 5 cents of the steady tone
  (measured 82.389 = 0.4 cents) and the AM leakage ≤ −45 dB (measured −54.0).
* `r38_solo_laws` — solo HARM/SUB/LAYERS: the dry faded to EXACTLY 0
  (`dryGain() == 0.0`), the soloed layer live, the dry fundamental ≤ −40 dB
  below the layer line; the mid-render switch click-free (the comparative law:
  the switch render's worst step ≤ the no-switch reference + the ramp
  allowance); solo off restores the dry at EXACT unity; deterministic; inert
  with both sections off.

## 5. THE FULL MATRIX (16.6.0)

* Core: **147/147 Release AND 147/147 ASan/UBSan** (every pre-R38 gate
  unchanged — the r15 hashes, all r35/r36/r37 laws).
* Wrapper: **22/22** (param 49 registered, ids 0..49 contiguous, state v5
  round-trip + the v4/v3/v2 back-compat chain).
* Module integration: **19/19**. UI: **13/13** under Xvfb (the golden frame
  re-pinned — the deliberate R38 layout change: the SOLO cycler in row D).
* Validator: **47/47** on the fresh bundle.
* Linux .so record: ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1 (identical
  counts to the R35/R36/R37 twins; size 507632).
* The Windows PE twin could NOT be rebuilt in this environment (the Zig
  toolchain at /home/z/tools/zig is absent; no mingw). The R32+ Windows
  binaries were produced when the toolchain was present. The R38 package
  ships the Linux bundle; the Windows rebuild is deferred until the
  toolchain is available again — documented here honestly.

## 6. DOCUMENTED LIMITS (unchanged, now measurable)

* On sub-floor material (below the 60 Hz detector floor) the harmonics layer
  stays OFF (S1: conf ≥ 0.80 on 0.2 % of blocks — the confidence gate holds).
* On polyphonic bass the detector's compromise pitch (e.g. ~76 Hz for a
  55 + 82.41 fifth) is still what the layer reinforces — the single-f0 design
  limit (R35 research §6) — but it is now a STEADY, clean stack instead of a
  wandering smear.
