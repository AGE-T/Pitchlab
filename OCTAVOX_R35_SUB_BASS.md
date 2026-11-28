# OCTAVOX / PitchLab — R35 DELIVERY: The Low End stage (sub + bass harmonics)

**Round:** R35 Part B (the implementation of the approved recommendation:
Option B, the pitch-tracked sub sine + Option E, the pitch-tracked
harmonic bank, in the Option-G arrangement — see
OCTAVOX_R35_SUB_BASS_RESEARCH.md for the option analysis and the decision
record). Own design; no new RE claims; no code from any referenced
product.

**User mandate:** "A láncba kellene egy sub, és egy bass harmonikusokat
generáló dsp." (LOVEND/R-BASS product class) — research delivered as
Part A; "az ajánlottat választom, mehet az implementáció és a vst build"
approved the implementation.

---

## 1. What shipped

### The core stage (16.5.0)

* **`include/octavox/low_end.hpp` + `src/low_end.cpp`** — `LowEndStage`,
  the chain-end stage running BEFORE the R34 width stage
  (engines → wet/dry → LOW END → width → out; the generated layers are
  mono-centered and ride the width stage's exact mid path).
* **The SUB section (Option B):** a pitch-tracked sub-octave sine,
  `phi += 2*pi*(f0/2^octaves)/fs`, riding the key-band envelope
  (LP2 at the crossover, attack 5 ms / release 100 ms one-pole), gated by
  the confidence gate (periodicity >= 0.80, 100 ms hold — the R23 laws)
  and the range gate (the generated sub frequency in [RangeLo, RangeHi],
  default 20..60 Hz). An octave switch closes the gate for ~10 ms (a
  level dip; the phase accumulator keeps running — see §3).
* **The HARMONICS section (Option E):** the missing-fundamental bank,
  `theta += 2*pi*f0/fs`, `sum_{n=2..6} g_n*sin(n*theta)` with
  `g_n = lerp(1/n, 1, shape)` RMS-normalised, high-passed above the
  crossover (2nd-order Butterworth). The range gate: only the
  below-crossover note drives the bank (the R-Bass-class band-edge
  semantics). A Goertzel phase re-seed on gate (re)open keeps the
  generated harmonics constructive with the real ones at onsets.
* **The LOW DUCK (the R-Bass "small speaker" signature):** a
  PHASE-EXACT complementary one-pole pair per channel (12 dB/oct):
  `out = (1-dg)*y + dg*HP1(y)` applied twice — the sample-exact identity
  `LP1 + HP1 == x` makes the dip phase-perfect (see §3 for why the naive
  2nd-order subtraction fails). Rides the harmonics gate; computed on the
  pre-addition signal.
* **The f0/conf source:** read once per block at the BLOCK START from the
  reference engine's R31-observer quantities — exactly the telemetry's
  id-7 law (the validated tracked value when the engine's tracking gate is
  on and locked, else the raw detector estimate) and the id-11 ingredient
  (the periodicity score). Zero new analysis on the golden path.
* **BIT-NEUTRAL DEFAULT:** both sections off, duck 0 — `process()` is a
  byte-exact no-op. The whole pre-R35 matrix (the four r15 reference
  hashes included) stays green.

### The wrapper surface

* **49 parameters** (ids 0..48; every pre-R35 id unchanged): the 10
  appended Low End parameters — Sub Enable / Sub Level (dB, 0.5 st) /
  Sub Octaves (1|2) / Sub Range Low / Sub Range High (Hz, 1 st) /
  Harmonics Enable / Harmonics Level / Harmonic Shape / Low Duck /
  Low Crossover (Hz, 5 st) — in a new "Low End" unit.
* **State blob v4** (544 bytes): the 10 doubles appended; v3/v2/v1 blobs
  remain readable and restore the Low End at the bit-neutral defaults
  (gated by the new `state_v4_backcompat` case: v4 roundtrip + the
  hand-crafted v3 and v2 blobs).
* **The editor:** the LOW END panel (rows C/D) between the global and
  voice panels; the view grew 784x416 → **784x520** (the documented R35
  re-pin; the golden frame hash re-pinned to 0xea44928190814605). Every
  control reachable: the two toggles, two level sliders, the octaves
  toggle (a TWO-VALUE discrete control — every click flips 1|2, never a
  default reset, the R34.1 law), the range/crossover value fields
  (relative drags, 1 Hz / 5 Hz steps), the shape and duck sliders.

## 2. Verification (all green; logs in octavox-work/r35/evidence/)

| suite | count | notes |
|---|---|---|
| core (Release) | **138/138** | the 126 pre-R35 cases unchanged + the 12 new `r35_*` gates |
| core (ASan/UBSan/LSan) | **138/138** | zero reports |
| wrapper (Release + ASan) | **22/22** | incl. the 49-param surface, v4/v3/v2 back-compat |
| UI (Release + ASan) | **12/12** | incl. the new `low_end_controls` case (all 10 controls) |
| module integration (Release + ASan/LSan) | **19/19** | incl. the new `low_end_module` case |
| validator (Linux bundle) | **47/47** | Steinberg VST3 validator |
| Windows cross-build | machine-code record | ymm=275 vfmadd=26 cpuid=3 xgetbv=1 — IDENTICAL to R32-W/R33-W/R34-W; zero X11 refs; the same 12 system-DLL imports; moduleinfo byte-identical to the fresh Linux twin |

### The measured R35 gates (the research record's §5 plan)

| gate | measured |
|---|---|
| r35_default_bitexact | differing_samples = **0** (mid-stream churn with enables off included) |
| r35_sub_purity | the sub layer is a single line at f0/2 — **25.6x** dominance over every competing probe |
| r35_sub_range_gate | generates at 65/82/110 Hz, silent at 130/250 Hz and on silence — 0 wrong rows |
| r35_sub_envelope_follows | loud 0.3784 vs quiet 0.0378 (10:1 as driven); settled within bounds after the up/down steps; **exact passthrough after input silence** (0 diffs) |
| r35_harmonics_harmonic_only | the 1/n series at 2f..6f (0.261/0.191/0.146/0.117/0.097); non-harmonic residue **95x down** (the anti-IMD gate) |
| r35_missing_fundamental | duck 100%: the fundamental at **32%** of the default while the output stays periodic at f0 (autocorr 0.9999) — the residue-pitch proxy |
| r35_onset_latency | **62.5 ms** after the program onset (within the documented 250 ms bound) |
| r35_mono_center | dual-mono preserved bitwise at width=1 AND width=0 (0 non-mono) |
| r35_determinism | scripted automation (levels/octave/duck/xover/width sweeps), two runs: **bit-identical** |
| r35_rt_allocfree | **0** allocations through churned process() + setters |
| r35_bypass_gates | bypass + hot settings == bypass-only, bitwise |
| r35_octave_switch_clickfree | max step in the switch window 0.00711 vs steady 0.00711 — **no spike** |

## 3. The two implementation truths the gates forced

1. **The duck must be phase-exact.** The first implementation subtracted
   a 2nd-order Butterworth LP (`out = x - d*LP2(x)`) — the classic
   complementary-dip intuition. The missing-fundamental gate caught it:
   the fundamental was NOT ducked (0.7% reduction). Reason: an LP2
   rotates the band ~64 degrees at 0.7*fc, so `x - LP2(x)` does not
   cancel in-phase (it can even GROW). The fix: a cascaded complementary
   ONE-POLE pair — `LP1 + HP1 == x` holds sample-exactly, so
   `(1-dg)*y + dg*HP1(y)` twice is a phase-perfect crossfade toward a
   12 dB/oct highpass; at 70 Hz with fc=100 the fundamental drops to 32%
   at duck=100%. (This is also why the research record's §3 G chose to
   "document the split's phase response" — the honest requirement turned
   out to be: eliminate it.)
2. **The octave switch must let the sub's phase run.** The first
   implementation re-zeroed `subPhase_` at the switch — a one-sample
   step of the still-open generator (max_step 0.27 vs the 0.007 steady
   slope; the click the gate caught). The fix: only the gate dip (~10 ms)
   hides the frequency change; a free-running wrapped accumulator is
   continuous across the switch by construction.

## 4. Honest limits (unchanged from the research record §6)

The sub consumes headroom (the level parameter is the user's
responsibility); the onset lag (62.5 ms measured) is the tracker
settling; the monophonic-bass assumption holds on the default f0 source;
the psychoacoustic harmonics are a mix decision (on a sub-capable system
the layer is flavor); the active stage's cross-platform bit-identity is
NOT claimed (libm sin may differ — same-binary reruns are bit-identical,
gated); macOS remains unimplemented; Windows is cross-built and
machine-code verified only (the standing honesty note).

## 5. Package

`PitchLab_R35_LowEnd_VST3.zip` — the Linux bundle
(PitchLab_Lagrange6_Balanced.vst3), the Windows x64 bundle, the research
record, this delivery record, the verification evidence set, and the two
editor screenshots (default + demo). SHA-256 in the sidecar
(`PitchLab_R35_LowEnd_VST3.zip.sha256`).
