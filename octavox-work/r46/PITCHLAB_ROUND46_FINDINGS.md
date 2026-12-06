# PITCHLAB ROUND 46 — THE STEREO LINK + THE EQUAL-POWER VOICE LAW

**The round's mandate** (the user's two reports + the audit request):

> "Kellene fussunk egy alapos auditot a kódbázison. Ne vakon menjünk, akár
> más már elkészült projektek hasonló kódjait is nézzük át."
>
> "Találtam egy hibát... Egy mono vagy dual mono hangból is stereo jelet
> csinál a vst 1 hang mellett is. Valamiért van egy folyamatos eltolás a
> két csatorna között. És ez nem is stabil, mivel folyamatosan mozog a
> stereo kép. Valamiféle haas effekt van a hangon."
>
> "Másik hiba. Ha több hangunk van, a hangerő drasztikusan csökken. Sokkal
> hangosabb a jel, ha egy hangunk van, mint amikor 8. Lehet a
> végfeldolgozásnál a kioltással is kellene foglalkozni. Lehet túl sok
> phase alakul ki ennyi hangnál? De lehet a haas effekt mellékterméke ez
> is!"

---

## 1. THE AUDIT METHOD (not blind: measured probes + reference projects)

### 1.1 The measured probe (octavox-work/r46/probe/r46_stereo_audit.cpp)

A 7-part empirical battery driving the REAL core (MultichannelShifter +
chordRecipe + dynamics — the wrapper's exact application law) on a
singing-like 220 Hz input (vibrato ±30 ct, 3 harmonics, breath floor):

* **P1** dual-mono determinism (identical channels in, L vs R bit-exact),
* **P2** the divergence amplifier (R = L + 1-LSB TPDF noise — the float32
  granularity of a "dual mono" render; control legs: both channels
  perturbed, 8-voice spread),
* **P3** the choir recipe end-to-end (the Powerchord's 12 singers, pan 1.0),
* **P4** the drift tick (Sunday Choir: mode 4, pan 0.65, drift 0.18),
* **P5** the loudness law (N = 1/2/4/8/16, spread chord + same-pitch stack),
* **P6** the same-pitch section (the Powerchord middle: 0/30/16 ms),
* **P7** the full choir presets (13 modes, total wet RMS vs the solo).

### 1.2 The reference projects (the mature-design audit)

* **signalsmith-stretch** (Signalsmith-Audio, MIT): ONE instance handles
  all channels; the silence/energy decision is a SINGLE shared decision
  computed over the SUM of all channels (`totalEnergy` in stretch());
  control parameters are instance-level. Per-channel state exists only
  for the spectral audio content.
* **SoundTouch** (LGPL): the WSOLA time-stretcher seeks ONE best-overlap
  offset for the whole INTERLEAVED stereo frame (the cross-correlation
  sums over all channels: `refPos + channels*i`), and applies ONE
  `ovlPos` to every channel. The control decision never diverges per
  channel.

**The shared law:** in mature stereo DSP code, CONTROL decisions are
shared across channels; only the audio paths are per-channel. Our engine
(independent mono engines, one per channel) had per-channel DETECTORS —
the exact divergence vector both reference designs avoid.

---

## 2. BUG #1 ROOT-CAUSED: the divergence amplifier

### 2.1 The measurements (r46 probe P1/P2, on 16.10.0)

| Leg | Result |
|---|---|
| P1 identical dual-mono in (unity, shifted, 8v, 16v) | **0 differing samples** — the engines are bit-deterministic |
| P2 R = L + 2e-8 TPDF, 1 shifted voice | **rmsDiff 4.97e-07, maxDiff 7.98e-06 — a 25x RMS / 400x PEAK amplification of a 1-LSB input difference** |
| P2 both channels perturbed identically | 0 (determinism holds) |
| P2 R = L + 2e-8, 8 voices | rmsDiff 1.53e-07 (amplified) |

### 2.2 The mechanism

Each channel engine runs its OWN pitch detector and OWN spacing tracker.
On a quasi-dual-mono source (any real "dual mono" render: float32
quantization, dither, a codec, slightly different channel processing),
the two detectors make borderline-different decisions (accept gates,
period medians) → the spacing commits walk apart → the voices' grain
phases advance at different rates → the dual-tap crossfades (two reads
S ≈ 42..128 ms apart!) run at different phases in L vs R → **a
continuously wandering inter-channel time offset: the user's "folyamatosan
mozgó stereo kép" + "Haas effekt" from mono material.** The taps being a
grain apart is what makes the divergence sound like Haas rather than a
simple level difference.

Bit-identical dual-mono inputs never diverge (P1) — which is why the
R44/R45 matrices (dual-mono driven) never caught it.

### 2.3 THE FIX: the stereo link (core 16.11.0)

`MultichannelShifter::process` now routes every MIRROR engine's (channel
1..N-1) DETECTOR to the reference channel's input
(`AlignedDelayLine::setDetectionSource`, a new public API): the whole
control law — estimates, spacing targets, commit timing, grain phases —
is bit-identical across engines. The AUDIO paths (ring, dry ring,
feedback) stay per-channel.

* **Bit-neutral on identical channels** (P1 re-measured: 0 differing
  samples — the mirrors analyze the same stream they always did).
* **The amplifier collapses** (P2 re-measured on 16.11.0):
  rmsDiff 4.97e-07 → **7.86e-09** (63x better), maxDiff 7.98e-06 →
  **5.96e-08** (134x better) — the residual is the float32 output
  quantization itself (the direct linear propagation of the input noise).
  The 8-voice leg: 8.45e-09.
* Mono engines: untouched (nullptr source = the pre-R46 law bit-exactly).

---

## 3. BUG #2 ROOT-CAUSED: the 1/nActive law + the static comb

### 3.1 The measurements (r46 probe P5/P6/P7, on 16.10.0)

| Case | 16.10.0 (pre-R46) |
|---|---|
| P5 spread chord N=8 vs N=1 | **-9.13 dB** |
| P5 spread chord N=16 vs N=1 | **-12.24 dB** |
| P5 same-pitch stack N=8 vs N=1 | **-16.78 dB** (the comb) |
| P6 the 3-singer section (0/30/16 ms) vs solo | **L 0.47 / R 0.50** |
| P7 the choir presets vs the solo | **-12.6 .. -16.1 dB** (choir), -19..-22 dB (spectral) |

### 3.2 The two stacked causes

1. **The voice-count normalisation 1/nActive** (an R15-era law built for
   the fully-coherent unison worst case). The shipped voices are
   DECORRELATED in practice (the per-voice 32-sample base-delay spread,
   the choir's 8..40 ms doublers, the different pitches) — for
   uncorrelated sources the total power under 1/n is 1/n: the 8-voice
   spread chord measured -9.1 dB.
2. **The static comb on same-pitch sections.** An exactly-pitched doubler
   sums with its leader into a FIXED comb pattern (the 0.67..30 ms
   offsets notch the harmonics): the same-pitch 8-stack lost another
   ~7.7 dB vs the spread chord, and the R44 law "a section is somewhat
   louder than a solo, never 3x" was INVERTED (the section measured 0.47
   of the solo).

### 3.3 THE FIXES

**(a) The equal-power voice law (core 16.11.0).** `norm = 1/sqrt(nActive)`
(the `voiceNorm()` law in dsp.cpp). The decorrelated sum's power stays
equal to the solo's — the same equal-power doctrine the R43 pan law
already carries (gainL²+gainR² = 2). The coherent unison worst case is
bounded at sqrt(N)·A (16 aligned unison voices = +12.04 dB — the
pathological config the r42_sixteen_voices_engine gate constructs;
re-pinned to the new law).

**(b) The doubler micro-detune (the ensemble scatter).** A choir singer
trailing behind the leader (delayMs > 0) carries a small FIXED per-slot
detune (+4/-3/+5/-4 cents; the shared `doublerDetuneCents()` law in
octavox_params.h) — the scatter real choirs sing with. Each doubler's
phase rotates against its leader at ~0.5 Hz (220 Hz at 4 cents): the
comb notches smear into a gentle ensemble wash instead of sitting still.
LEADERS (delayMs == 0) and the whole SPECTRAL family (delayMs == 0
everywhere — the physical partial series, exactness is their identity)
stay EXACT. Deterministic, seed-free (the R42 doctrine).

### 3.4 The results (re-measured on 16.11.0)

| Case | 16.10.0 | 16.11.0 |
|---|---|---|
| P5 spread chord N=8 | -9.13 dB | **-0.10 dB** |
| P5 spread chord N=16 | -12.24 dB | **-0.19 dB** |
| P5 same-pitch N=8 | -16.78 dB | **-7.75 dB** (the intrinsic Haas-doubling comb remains; the detune addresses the sections) |
| P6 the 3-singer section | 0.47/0.50 of solo | **0.81/0.87 of solo** |
| P7 the choir presets | -12.6..-16.1 dB | **-2.2..-4.9 dB** |
| P7 the spectral presets | -19..-22 dB | -7..-10 dB (their own 1/n gain roll-off is the physical partial series' identity) |
| P2 the divergence amplifier | 25x/400x | **~1x (63..134x reduced)** |
| P1 dual-mono determinism | 0 | **0 (bit-neutral)** |

**The user's "8 voices drastically quieter than 1" is fixed: the 8-voice
spread chord now measures within 0.1 dB of the solo; the 12-singer choir
-2.9 dB (was -13.7).**

---

## 4. THE HONEST COST LEDGER

* **CPU** (the bench, 12-singer choir + the dynamic tick): mono
  28.60x → **27.45x** realtime (the equal-power law's sqrt + ramps,
  -4.0%); stereo 14.31x → **13.79x** (the stereo link's mirror-detector
  run on the reference channel's input, +3.8% on the stereo path). Zero
  steady-state allocations unchanged.
* **The coherent unison bound moves from 1x to sqrt(N)x** (16 voices
  +12.04 dB at pathological alignment). The engine outputs float32 —
  no internal clipping; a host mixing at unity may need its own gain
  staging at the pathological configs. The shipped recipes' measured
  peaks stay below 1.0 at the standard input level.
* **The law changes re-pinned** (every one deliberate, documented in the
  suite): the r15 reference hashes cfg2/cfg3/cfg4 (multi-voice + stereo;
  cfg1 single-voice BIT-IDENTICAL — the single-voice law is unchanged),
  the r19 hashes (same), the cold-start 8v analytics (1/sqrt(nv), the
  float32-rounding convention), unity_8voice (the equal-power mix),
  r15acc level accuracy (g/sqrt(voices)), r42 sixteen-voices
  (sqrt(16) = +12.04 dB), stereo_independence (REWRITTEN as the
  stereo-link law: audio isolation + spacing equality + dual-mono
  neutrality), r34/r35 bit-exactness reference models (the hand-driven
  reference now mirrors the link), the choir application law (the
  wrapper test's hand-driven reference carries the shared detune), the
  version identity (R46 FUIDs minted by the deterministic law, plugin
  1.9.0, core 16.11.0, footer "R46 - FIXED 784x688", golden re-pin
  0x0e6f68fcfdd798d1).

## 5. THE MATRIX (all green, local + the same gates the CI runs)

* Core: **172/172 Release** (32.2 s) and **172/172 ASan/UBSan**
  (sanitizers: true, ZERO reports).
* Wrapper: **31/31** (incl. the re-pinned identity + the choir
  application law with the detune).
* Module integration (the real bundle): **19/19**.
* UI (real X11 under Xvfb): **14/14** (incl. the golden frame).
* SDK validator: **47/47**.
* Machine-code record: ymm=230, vfmadd=11 (identical SIMD counts — no
  kernel change).
* Machine-code counts + all verification logs + both probe runs
  (before/after) in the package's Verification/ and Probe/ folders.

## 6. WHAT THIS DOES NOT CHANGE

* The single-voice law (1/sqrt(1) == 1): every 1-voice render is
  bit-identical (the r15 cfg1 hash holds untouched).
* The 55-parameter surface, the v7 state blob (592 bytes), the preset
  pack (28 programs), the UI layout (784x688).
* The spectral family's exact partial series (their identity).
* The R45 cold-start gate (the choir crackle fix holds; the new r46
  gates run in the same suite).
