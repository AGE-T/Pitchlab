# OCTAVOX / PitchLab — R35 RESEARCH RECORD: The chain-end sub + bass-harmonics stage

**Round:** R35 Part A (research only — implementation awaits the user's
pick, the R34 two-phase pattern). Own design; no new RE claims. The
original binary was never executed, and the referenced products
(Waves-class low-end tools: "LOVEND"/LoVent/LoAir-type subharmonic
generators, R-Bass/MaxxBass-type psychoacoustic bass enhancers) are
proprietary — **their internals are NOT reverse-engineered here.** This
record derives the method space from the publicly documented principles
(the analog octave-divider canon, subharmonic synthesis, Schouten's
missing-fundamental residue pitch, Meir Shashoua's published MaxxBass
principle) and evaluates each against THIS plugin's architecture.

**User mandate:** "A láncba kellene egy sub, és egy bass harmonikusokat
generáló dsp. Erre tudnál keresni megoldást? LOVEND, RBASS vst-k
használnak ilyet, azt hiszem." (The chain needs a sub and a
bass-harmonics-generating DSP; research solutions — the referenced
product class.)

---

## 0. What the referenced product class actually does (public knowledge)

Two distinct capabilities are being asked for, and the two referenced
product families each implement ONE of them:

* **The sub generator** (LoVent/LoAir/Lowender/dbx 120A class): add a
  clean sub-octave layer UNDER the existing bass. The dbx 120A (1980s
  analog) divides the low band by two with flip-flop dividers; the
  modern plugin class tracks the low-end pitch and synthesizes a sine
  one octave down (optionally two), band-limited, gated, and MONO —
  stereo subs waste headroom and vinyl/loudness masters fold them anyway.
* **The bass-harmonics generator** (R-Bass/MaxxBass class): the
  psychoacoustic trick — small speakers cannot reproduce the
  fundamental, but the ear reconstructs the pitch from the harmonic
  pattern (Schouten's missing fundamental / residue pitch). Generate a
  controlled harmonic series (2nd..6th) of the tracked bass note, high
  enough for the speaker to reproduce, and the bass is PERCEIVED at the
  fundamental frequency that is physically absent. R-Bass additionally
  lets the true low band be rolled back (the "small speaker" mode).

**The two are complementary, not alternatives**: the sub adds real
energy below (needs a sub-capable system), the harmonics add perceived
bass above (works on small systems). A complete low-end stage offers
both sections independently.

## 1. Where the stage goes in THIS chain (the architectural facts)

```
host in (L,R)
  -> MultichannelShifter
       per engine (mono AlignedDelayLine x2): ... -> wet/dry mix
  -> [R35 PROPOSED] LOW-END STAGE        <-- generates INTO L/R
  -> [R34] stereo width stage
  -> out (L,R)
```

* Insertion BEFORE the R34 width stage, deliberately: the width stage's
  mid path is EXACT (`L'+R' = k(L+R)`), so a sub injected symmetrically
  into L/R (mono-centered) passes through any width setting with exactly
  the mid treatment — the sub stays centered at w=0 (full mono) and
  w=1 alike. Placing it AFTER would let the width stage's side path
  touch the sub (wrong: subs must be mono).
* **The driver already exists.** The R23 tracker (0.02-cent median
  accuracy on the decimated path, per-voice) publishes f0 + confidence
  at block rate through the R31 telemetry surface (ids 7 and 11, the
  −65535 no-pitch sentinel, the dirty-bit consume). The sub and the
  harmonic bank need EXACTLY this: a cent-accurate f0, a confidence
  gate, and a no-pitch sentinel. Zero new detection cost on the
  golden path.
* Monophonic-bass assumption, stated honestly: the tracker locks the
  dominant periodicity of the channel. On bass-led material that is the
  bass note (what the referenced tools assume too). On full mixes with
  competing low content, a dedicated pre-filter option (band-pass
  20–250 Hz before a second detector instance) improves locking —
  offered as an option (§3 H), not a requirement.

## 2. The engineering questions that separate the options

1. **What to synthesize** — a pure sub sine (LoVent class), a harmonic
   series (R-Bass class), or a shaped waveform (saw/square "AddSub"
   class, vintage octave pedals).
2. **How to lock it to the music** — (a) frequency-divide the signal
   (analog canon: no tracking, but square-wave artifacts and chord
   confusion), (b) track-then-synthesize (needs the tracker; clean),
   (c) phase-locked-loop (needs both; overkill).
3. **How to gate it** — confidence-gated (only generate when the
   tracker is locked), range-gated (only when f0/2 lands in the sub
   range, e.g. ≥ 20 Hz), and level-gated (follow the input's envelope
   so the sub breathes with the performance instead of droning).
4. **Latency truth** — the tracker settles after ~1–2 periods of the
   bass (tens of ms at 40–80 Hz). The sub's ONSET therefore lags the
   dry by that settling time on attacks; a gate + short attack ramp
   (the core's existing slew discipline) makes this musically
   transparent. This must be MEASURED and documented, not hidden.
5. **Phase discipline** — a frequency-locked sine is not phase-locked
   to the input. This is acceptable for the sub: the sub frequency is
   NEW (an octave below the fundamental), so there is nothing in the
   original to beat against — except content already AT the sub
   frequency, which the range gate and the mono mid-path keep
   controlled. The harmonic bank, in contrast, sits AT frequencies
   where the original DOES have energy (the real harmonics) — the
   generated harmonics must ADD constructively, so phase-reset on
   strong onsets (sync to the tracker's re-lock) is included in the
   design; continuous phase-locked synthesis is §3 G (rejected).
6. **Mono discipline** — the sub is mono-centered (§1); the harmonic
   layer inherits the input's stereo position by generating from the
   same per-channel f0 (identical on correlated material) and mixing
   per-channel — simpler: generate the harmonics mono from voice-0 f0
   and center them too (bass harmonics are centered in practically all
   referenced workflows); per-channel generation is a parameter away if
   ever needed.
7. **Bit-neutral default** — the stage ships INERT (both sections off /
   gain 0): the pre-R35 output is bit-identical (the r15acc hash
   unchanged, the 115 pre-R34 core cases unchanged). The same discipline
   as R31's observers and R34's width=1.

## 3. The option space

### Option A — analog-style flip-flop octave divider (the dbx 120A / OC-2 canon)

Halve the low band by toggling a flip-flop on input zero-crossings.
Zero tracking latency, trivially cheap, genuinely vintage sound. BUT:
square-ish output (needs aggressive LP to become sine-ish — and that
LP smears the very onset the divider got right), chord/polyphony
confusion (the divider follows the composite zero-crossings — wrong
sub on intervals), and glitching on noise near the crossing. It is the
correct method for a 1980s rack unit and the wrong method for a plugin
that ALREADY owns a cent-accurate tracker. **Rejected as the primary
law** (kept as the historical reference point; its onset behavior is
the benchmark the chosen option's gate must approach).

### Option B — pitch-tracked sub sine (the LoVent/LoAir plugin class) — CHOSEN for the sub

`sub_phase += π·f0/fs` (half frequency), output `sin(sub_phase)`,
through: confidence gate (id 11, hysteresis), range gate (generate only
when `f0/2 ∈ [20, 60]` Hz — the musical sub band; f0 above ~120 Hz
yields no sub, below 40 Hz yields no sub), level envelope follower on
the stage input's low band (one-pole, the R34 measurement discipline:
feed-forward, no loop), 5–10 ms attack/release slew (click-free, the
core's transition law), hard sinc-free polyBLAMP-free band-limit (a
pure sine needs none — this is the decisive cleanliness argument vs A
and C). Two-octave mode (`÷4`) is a parameter (phase advance `π/2·f0`),
gated harder (only when `f0/4 ≥ 20` Hz — i.e. f0 ≥ 80 Hz... which
contradicts: two octaves down from 80 Hz is 20 Hz; the practical rule:
`f0/4 ∈ [20, 45]` Hz).

* Tracker reuse: engine-0 f0 + confidence from the R31 telemetry
  surface (block rate, dirty-bit) — the stage consumes what the
  telemetry already publishes; zero new analysis on the golden path.
* Sub gain: one host parameter, dB domain; the generated sub is added
  into BOTH channels equally (mono-centered, §1).
* Honesty: the sub's onset lags by the tracker settling (measured and
  documented as a gate; §5).

### Option C — reuse the granular engine as a "-12st voice"

The plugin IS a pitch shifter; a voice transposed −12 semitones is one
parameter away (and exists: "Voice N Transpose"). BUT: the granular
path is a TIME-DOMAIN grain machine — its "sub" is the full input
spectrum shifted down (mud, not a clean sine), with the engine's own
artifacts. The user's ask is a SUB (a synthesized, band-limited layer),
not a shifted copy. The per-voice transpose already covers the musical
use; a distinct sub stage must be CLEAN. **Rejected** (documented as
the architectural reason the feature is not "just another voice").

### Option D — static waveshaping harmonics (saturator class)

Pass the low band through tanh/soft-clip: odd harmonics (3rd, 5th…)
appear, phase-locked to the input FOR FREE (no tracker, no phase
problem). BUT: the harmonic pattern follows the instantaneous waveform
of EVERYTHING in the band — on polyphonic material the intermodulation
products are not harmonics at all (they are dirt); the harmonic recipe
is not controllable (a fixed odd series); and the level-dependent
behavior (more harmonics on louder notes) is the opposite of
psychoacoustic control. The Aural-Exciter vintage canon, honestly
useful as saturation, but it is NOT the R-Bass method the user
referenced. **Rejected as the primary law** (the IMD argument is the
core: `tan(a+b)` contains `a±b` products; only a TRACKED bank can
guarantee harmonic-only output).

### Option E — pitch-tracked harmonic bank (the MaxxBass/R-Bass class) — CHOSEN for the harmonics

Generate `Σ g_n·sin(n·θ)` for n = 2..6, `θ += 2π·f0/fs` — the SAME
phase accumulator family as the sub (one accumulator serves both
sections: the sub reads θ/2, the bank reads n·θ). The missing-
fundamental psychoacoustics need exactly this: a HARMONIC-ONLY series
at the tracked f0, controllable per-harmonic (the 1/n saw-ish default
vs the equal-brightness preset), high-passed above the stage's
crossover (default 100 Hz, second-order — the harmonics live above it
by construction: n ≥ 2 means ≥ 2·f0).

* Phase-reset on tracker re-lock (a strong onset re-seeds θ from the
  input's low-band phase estimate) keeps the generated harmonics
  constructive with the real ones (§2.5).
* The "small speaker" mode (the R-Bass signature): crossfade the TRUE
  low band down as the harmonic layer comes up (a single "Low Duck"
  parameter, 0 = additive-only). Implemented as a complementary
  second-order split at the crossover — NOT a full reconstruction
  filter; the split's phase response is documented and gated (§5).
* The harmonic layer is mono-centered from voice-0 f0 (§2.6).

### Option F — full PLL phase-locked synthesis

A phase-locked loop driving the accumulator (compare generated vs
input phase, servo the accumulator). Exact constructive addition at
all times; the professional-grade answer for the harmonic layer's
phase problem. BUT: the tracker's cent accuracy already gives
frequency lock to 0.02 cents (audibly perfect), the onset-reset (E)
handles the attack case, and a PLL adds a control loop whose settling
behavior would itself need tuning and gates — a whole R&D round for an
inaudible improvement. **Deferred** (the E design leaves the slot: the
accumulator is external to the sine lookup, a PLL could drive it
later).

### Option G — multiband sub + harmonic split (the integration wrapper)

Not a generator but the arrangement: crossover → low band feeds the
envelope/range gates (and the Low Duck), the generated layers sum into
the mix, everything before the R34 width stage. This is the STRUCTURE
the chosen options (B + E) live in; listed to name it and to pin the
crossover order choice (2nd-order, the honest trade: gentler skirts
than 4th-order Linkwitz-Riley, no 360° low-band rotation to document;
the sub is a generated sine, it does not need the split's phase
fidelity at all, and the harmonics are above the crossover anyway —
the split only shapes the DUCK path).

### Option H — dedicated low-band pre-detector (for full-mix material)

An optional second tracker instance fed a 20–250 Hz band-passed copy
(the R23 decimated detector is cheap and the band-pass is one more
biquad of the existing class). Improves locking on dense mixes where
the full-band tracker can be pulled by mid content. **Deferred to
implementation as a switchable mode** — the default reuses engine-0
telemetry (the golden path stays bit-neutral either way: the detector
is observational).

## 4. The proposed stage (the decision record)

**One "Low End" stage at the chain end (before R34's width stage),
two independently-switchable sections, driven by the existing tracker
via the R31 telemetry surface:**

```
LOW-END STAGE
  f0/conf source: engine-0 telemetry (id 7 cents + id 11 confidence,
                  -65535 sentinel; block rate)
  accumulator:     θ += 2π·f0/fs  (feed-forward, deterministic:
                   sin/cos are the only transcendentals; the ACTIVE
                   stage is reproducible like R34's matrix)
  SUB section:     +g_sub·env·gate·sin(θ/2)   [range-gated 20..60 Hz,
                   two-octave mode optional]   into BOTH channels
  HARMONICS sect.: +g_harm·env·gate·Σ_{n=2..6}(g_n·sin(n·θ))
                   [phase-reset on re-lock; crossover 100 Hz 2nd-order
                   for the Low-Duck path only]
  defaults:        both sections OFF (gain 0) = BIT-NEUTRAL
```

**Parameters (the 40th and beyond, appended — pre-R35 ids stable):**
Sub Enable (bool), Sub Level (dB), Sub Octaves (1|2), Sub Range Low/High
(Hz), Harmonics Enable (bool), Harmonics Level (dB), Harmonic Shape
(1/n saw-ish ↔ equal, continuous), Low Duck (0..100%), Crossover (Hz).
State blob v3 → v4 (the new doubles appended; v1–v3 restore
bit-neutral). UI: a third row-C group in the R33 editor (the layout
has room; the golden frame re-pin will be deliberate and documented, as
in R34).

**Why B+E over the field:** the plugin's center of gravity IS the
tracker (R23: 0.02-cent median) — the tracked-synthesis family converts
that asset directly into the referenced product class, with
harmonic-only guarantees the waveshaper cannot give (D), cleanliness
the divider cannot give (A), and mono/width coherence the "just another
voice" shortcut cannot give (C). The sub is a pure sine (no
band-limiting machinery at all); the harmonic bank is the exact
missing-fundamental instrument; both share one accumulator and the
existing telemetry plumbing.

## 5. Verification plan (the claims that must become gates)

1. `r35_default_bitexact` — both sections off: BIT-IDENTICAL to the
   R34 output (the r15acc hash unchanged; the whole pre-R35 matrix
   green).
2. `r35_sub_purity` — sub on, steady 82.4 Hz input: the output's
   below-60 Hz content is a SINGLE line at 41.2 Hz (FFT bin scan,
   no sidebands beyond the tracker's documented jitter).
3. `r35_sub_range_gate` — input f0 sweeping 30..300 Hz: the sub
   generates ONLY where f0/2 ∈ range; no generation on no-pitch
   (sentinel), no generation on unlocked (confidence gate).
4. `r35_sub_envelope_follows` — input level steps: the sub's envelope
   tracks (attack/release within the documented slew bounds; no
   droning after input silence: exact zero after release, the R34
   silence discipline).
5. `r35_harmonics_harmonic_only` — steady 55 Hz: generated content at
   exactly 110/165/220/275/330 Hz (± the tracker's cents), ZERO energy
   at non-integer multiples (the anti-IMD gate — the D-option's
   failure mode pinned as a test).
6. `r35_missing_fundamental` — the psychoacoustic claim's measurable
   proxy: with Low Duck 100%, the fundamental band is absent (FFT) and
   the harmonic series carries the same f0 (a residue-pitch check via
   autocorrelation of the output — the ear's own method, made a test).
7. `r35_onset_latency` — measure the sub's onset lag vs the dry (the
   tracker settling + attack ramp): documented as a number, gated
   against the documented bound.
8. `r35_mono_center` — the sub is bit-identical in L and R (before and
   after any width setting; the R34 mid-path exactness argument made
   empirical).
9. `r35_determinism` — scripted automation (sub/harmonics levels,
   octave switches, duck sweeps), run twice: bit-identical.
10. `r35_rt_allocfree` — setters + process under the allocation
    counter: zero.
11. `r35_bypass_gates` — bypass on: the stage is identity regardless
    of settings (bit-equal to the never-touched path).
12. Wrapper: the new parameter surface, state v4 roundtrip + v3/v2/v1
    back-compat. UI: hit-map, the row-C group, drag protocols, the
    re-pinned golden. Module: a `low_end_module` case on the SHIPPED
    .so (sub purity + mono + bypass through a real parameter queue).
    Validator 47/47 (or its successor count) on the fresh bundle.

## 6. Honest limits (pre-declared)

* The sub is REAL energy below: it consumes headroom exactly like any
  sub (the R34 lesson inverted — energy is ADDED here, deliberately;
  the level parameter is the user's responsibility, no auto-limiter).
* Onset lag on attacks = the tracker settling (measured, gated,
  documented — not hidden).
* Monophonic-bass assumption on the default f0 source; dense mixes
  may need option H (a switch, not a default).
* The psychoacoustic harmonics are a MIX decision: on a system WITH a
  sub, the harmonic layer is optional flavor, not necessity.
* Two-octave sub at very low f0 approaches the inaudible + the
  speaker-destroying; the range gates encode the honest bounds.
* macOS: unchanged. Windows: cross-built, machine-code verified only
  (the standing honesty note).
* The referenced products' exact internals remain their vendors';
  this is a from-first-principles implementation of the published
  methods on our own architecture.

## 7. Status

Part A delivered 2026-11-28; **Part B (the implementation) DELIVERED the
same day** — the user approved the recommendation ("az ajánlottat
választom, mehet az implementáció és a vst build"). The stage ships as
`include/octavox/low_end.hpp` + `src/low_end.cpp` (core 16.5.0), the 10
appended parameters (ids 39..48, state blob v4, the "Low End" unit), the
LOW END editor panel (784x520, the documented re-pin), and the 12-case
`r35_*` core battery implementing this section's verification plan (all
green; see OCTAVOX_R35_SUB_BASS.md for the measured record and the two
implementation truths the gates forced: the phase-exact one-pole duck and
the free-running sub phase through the octave-switch dip).
