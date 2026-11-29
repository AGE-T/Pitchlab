# OCTAVOX R36 -- THE LOW-END AUDIT (SUB + HARMONICS) + THE AUDITION DELIVERY

Version: octavox-native 16.5.1 (the R35 stage, audited and fixed)
Date (UTC): 2026-11-29
Branch: r31-telemetry-demo (main untouched, per the standing instruction)
User mandate (verbatim): "Sub es a harmonikus generátor dsp-khez kellene egy
belehallgatás funkció, hogy kipróbálhatóak, hallgathatóak legyenek önálló
effektként. Kellene rájuk egy alapos audit is, sajnos van velük valami
probléma."

Round type: audit + fix + delivery. No new features on the DSP side; the
web audition surface (Part B) is the round's user-facing addition.

---

## 0. EXECUTIVE SUMMARY

The user reported an audible problem with the R35 sub + bass-harmonics
generators. The audit found **two critical, user-audible defects and three
moderate ones**, all in `LowEndStage` (the R35 round's new code; nothing
outside it was touched except the version string):

| # | finding | severity | audible symptom | fixed |
|---|---------|----------|-----------------|-------|
| F1 | Goertzel re-seed rotation runs backwards -> the phase estimate is REFLECTED (returns `Pi - Phi` instead of `Phi`) | CRITICAL | harmonics inconsistent/hollow note-by-note (constructive vs destructive interference is a coin flip per onset) | YES (r36_reseed_phase_law) |
| F2 | Both generated layers HARD-STOP in one sample when the confidence hold expires (the gate ramp is bypassed entirely) | CRITICAL | a pop/click on every tracker confidence dip -- note changes, transients, vibrato | YES (r36_conf_dip_clickfree) |
| F3 | The re-seed can fire while the gates are still mid-slew (~100-105 ms dip window) -> phase resets become clicks | moderate | occasional tick at dip recovery | YES (covered by the same gate) |
| F4 | The raw id-7 pitch estimate is consumed unsmoothed: detector jitter becomes sub/harmonics FM | moderate | warble / instability on real (non-clean) material | YES (r36_pitch_smoothing) |
| F5 | The Goertzel history stored the LP2-filtered key: the seed carried the key filter's phase rotation (~-60 deg at 70 Hz vs a 100 Hz crossover) | minor | the "constructive at onsets" intent weakened even with a correct seed | YES (analysis-pinned) |
| F6 | Envelope AM ripple (~11 % at 2*f0, ca -19 dB) from the 5 ms attack on `|key|` | observation | sidebands collide with harmonic lines (n±2)*f0 -- not separately audible; no change | kept (documented) |
| F7 | Default generating windows are narrow (sub: tracked f0 in [60,120] Hz; harmonics: [60,100] Hz) and shape=1 headroom can push peaks > 0 dBFS on hot material | observation | "does nothing" on some material (by design, R-Bass band-edge semantics); hot levels can clip downstream | kept (documented; the audition tool surfaces the live gate states) |

Every fix is pinned by a dedicated regression gate in the suite (now 141
cases; was 138), and the full pre-R36 matrix stays green -- the R35
bit-neutral default, the r15 reference hashes, wrapper/UI/module/validator
counts all unchanged.

---

## 1. METHOD

1. **Line-by-line law verification** of `low_end.hpp` (the R35 contract)
   against `low_end.cpp`, and of the chain integration in `dsp.cpp`
   (engines -> wet/dry -> lowend -> width -> out), including the R34
   width-stage mid-path claim (`L'+R' = k*(L+R)` verified in
   `stereo_width.cpp`: the sub passes any width setting with exactly the mid
   treatment -- the R35 placement argument holds).
2. **Isolated numeric probes** of the Goertzel re-seed algorithm (exact
   replica of `keyPhaseEstimate`): 12 ground-truth phases.
3. **End-to-end probes on the real `LowEndStage` class** (compiled from the
   shipped `src/low_end.cpp`): phase-law differentials with settled
   history, confidence-dip timelines with gate logging, jitter renders,
   before/after builds (the pre-fix `low_end.cpp` extracted from the
   pushed branch).
4. **Wrapper/param surface re-check** (`octavox_params.cpp`,
   `octavox_native_processor.cpp`, `octavox_minimal_view.cpp`): the id-7
   law feed, the 10 Low End parameters, the octaves toggle -- no defects
   found (the wrapper was not the problem).
5. **Full matrix re-run** on the fixed code: core 141/141 Release AND
   141/141 ASan/UBSan, wrapper 22/22, module integration 19/19, UI 12/12
   under Xvfb, Steinberg validator 47/47, both machine-code records.

Probe sources are preserved in the R36 evidence set with their outputs
(`r36_probe_*.txt`).

---

## 2. THE FINDINGS, DERIVED AND MEASURED

### F1 (CRITICAL): the Goertzel re-seed phase is REFLECTED

The re-seed ("PHASE RE-SEED ON RE-LOCK" in the R35 contract) correlates the
key history against `e^{-i*w*j}` over the last tracked period and extracts
the phase as `atan2(Re, Im)`. The rotation recurrence was written as

```
ncs = cs*dcs + sn*dsn;  nsn = sn*dcs - cs*dsn;    // rotates BACKWARD
```

which computes `(cos(wj), -sin(wj))` -- the kernel runs at `e^{+iwj}`, and
with `im += -s*sn` the effective correlation becomes
`C = sum s[j] * e^{+iwj}`. For an age-ordered history
`s[j] = P*sin(Phi - w*j)` (the physical convention: older samples lag),
this yields `C = (P*N/2)(sin Phi - i cos Phi)`, so

```
atan2(Re, Im) = Pi - Phi        (a REFLECTION), not Phi.
```

The header's own derivation ("Re(C) ~ (P/2) sin(Phi), Im(C) ~ (P/2)
cos(Phi) => Phi = atan2(Re, Im)") is correct -- the implementation rotated
the wrong way.

**Measured (isolated probe, 12 ground-truth phases at 82.41 Hz):** 10/12
fail, errors exactly the reflection `-2*Phi` mod 2*pi: Phi=0 -> returns
pi (180 deg off), Phi=pi/4 -> 3*pi/4 (90 deg off), Phi=pi/6 -> 5*pi/6 (120
deg off). Only Phi = pi/2 and 3*pi/2 pass -- exactly where `Pi - Phi ==
Phi` mod 2*pi, i.e. where the reflection is INVISIBLE.

**Measured end-to-end (the real class, settled history, confidence edge
after 300 ms of settle):** shifting the input's onset phase by +15 deg
moved the generated 2nd harmonic by -30.0 deg (the correct law is +30 deg
= 2*delta). After the fix: +30.0 deg (0.024 deg residual error, pinned by
the `r36_reseed_phase_law` gate with a convention-calibrated extractor).

**Why the user heard it:** at every (re)lock the harmonic bank was seeded
at an essentially arbitrary phase (error `2*Phi - pi`, uniform over
onsets). The generated harmonics then beat against the input's real
harmonics -- constructive on some notes, destructive on others, varying
per note and per take: the classic "phasey / inconsistent / sometimes
hollow" description of a mis-seeded psychoacoustic-bass generator.

**Why the R35 suite missed it:** every R35 gate is PHASE-BLIND -- Goertzel
amplitudes (purity, missing-fundamental, range gates) and autocorrelation
(onset latency, the residue-pitch proxy). The differential phase law was
simply never asserted. The new `r36_reseed_phase_law` gate asserts it with
a calibrated-extractor method that cannot be fooled by a sign convention
(the same trap that hid the bug also hid in my first probe's display --
the test calibrates the convention on synthetic reference sines).

**The fix** (one line, `keyPhaseEstimate`): rotate forward,
`ncs = cs*dcs - sn*dsn; nsn = sn*dcs + cs*dsn;`.

### F2 (CRITICAL): the layers HARD-STOP when the confidence hold expires

Both generator outputs lived inside `if (subRun && subStep > 0)` /
`if (harmRun && harmStep > 0)`. When the tracker loses confidence longer
than the 100 ms hold, `track` goes false -> `subF = 0` -> `subStep = 0` ->
**the entire layer vanishes in ONE SAMPLE**, bypassing the 5 ms gate ramp
that was supposed to own the amplitude. The gate then ramps an output that
is already gone.

**Measured (11-block/110 ms confidence dip on an 82.41 Hz input):** the
maximum output sample-step in the dip window is **0.1055 vs the input's
own 0.0054 slew (19.6x)**, and it lands exactly at the first sample of the
block where `track` drops (sample 52800 in the timeline evidence; the
gates were still 1.000 at the previous block boundary). The steady-state
max step of the same render is 0.0339 (the harmonic bank's natural 6*f0
slew) -- the pop is 3.1x above it.

**Why the user heard it:** the raw detector's periodicity score
(`1 - cmndf_min`) dips below the 0.80 gate on real material all the time
-- note transitions, attacks, vibrato, noisy synth bass. Every dip longer
than 100 ms popped. This is the most likely direct cause of the report
"sajnos van velük valami probléma": random pops correlated with playing.

**The fix (the flywheel):** the oscillators NEVER stall. `subStepHold_` /
`harmStepHold_` remember the last tracked phase step; while the gates slew
closed the generators keep advancing at the last frequency, and the GATE
(never the phase advance) owns the amplitude. A pitch change during the
dip is corrected by the re-seed at the re-lock edge. After the fix the
dip-window max step is 0.03394 -- equal to the steady slew (pinned by
`r36_conf_dip_clickfree`).

### F3 (moderate): the re-seed could fire while the gates were mid-slew

The re-lock edge sets `reseedPending_`, consumed at the next `process()`
-- but if the confidence dip lasted only ~100-105 ms, the gates (5 ms
ramp) are still partially open when tracking returns. The re-seed then
hard-resets `subPhase_ = 0` and jumps `theta_` -- a discontinuity of up to
the full layer amplitude (measured 19.5x step in the same probe family).

**The fix:** the re-seed defers until BOTH gates have settled at exactly
0. If they never settle (the dip ended before closing the layer), the
pending flag simply survives and the frequency-lock continues -- the
correct behavior for a dip that never really ended the note.

### F4 (moderate): raw pitch-source jitter passed straight through

The stage consumed the id-7 raw estimate (`lastEstimateHz()`, the default
gate-off configuration) sample-exactly at block rate. The R31 detector's
estimate on real material is a step sequence that jitters; the generators
followed it exactly.

**Measured:** with a +-2.5 Hz white block-rate source jitter around
82.41 Hz, the generated sub's phase wandered up to **32 deg** from a
steady-pitch render (time-domain layer difference; layer peak 0.375,
max |jittery - steady| 0.201). The 50 ms-windowed frequency-spread probe
measured 34.2 cents p2p against a 14.1-cent measurement floor (the
method's own noise) -- the honest statement is "the wander is real and
material under extreme jitter; the floor hides the exact number".

**The fix:** the consumed f0 is now a block-rate Euler one-pole
(`kSmoothSeconds = 25 ms`) that SNAPS on the re-lock edge (a fresh note
starts at its own pitch -- no cross-note glide) and steadies the sustained
tone. After the fix: the same extreme-jitter render wanders 24 deg max
(0.1535), and the reported generating frequency moves at most 0.73 Hz
block-to-block where the unsmoothed path moved up to 1.25 Hz (pinned by
`r36_pitch_smoothing`, which also pins the snap: the first re-locked block
after a pitch change reports the NEW sub frequency exactly).

### F5 (minor): the LP2's phase rotation was baked into the seed

The Goertzel history stored `keyLP_.tick(mid)` -- the FILTERED key. The
seed therefore carried the key filter's rotation (~-60 deg at 70 Hz vs a
100 Hz crossover), so even a correct seed misaligned the bank against the
input's real harmonics by `n * Delta`. The history now stores the RAW mid:
the Goertzel's one-period correlation at f0 is itself the band selector
(harmonics cancel over an integer-period window), so the seed is the raw
fundamental's phase. `keyHist_` feeds nothing else (verified: the
envelope uses the filtered `key` directly).

### F6 (observation, no change): envelope AM ripple

The key-envelope follower (5 ms attack on `|key|`) leaves ~11 % ripple at
2*f0 (ca -19 dB) on sustained tones. The AM sidebands land at
`(n +- 2)*f0` -- exactly on other harmonic lines -- so they are not
separately audible as tones; they slightly alter the harmonic amplitudes.
Every commercial design of this class has the same property. Kept as is,
documented here.

### F7 (observations, no change): windows and headroom

* The default generating windows are narrow BY DESIGN (the R-Bass-class
  band-edge semantics, R35 research section 4): the sub generates for
  tracked f0 in [60, 120] Hz (detector floor 60, sub range 20-60 at 1
  octave down), the harmonics for f0 <= the 100 Hz crossover. On material
  outside these windows the sections correctly do nothing -- but the user
  cannot SEE that from the plugin. The R36 audition tool (Part B) shows
  the live gate states, the detected f0 and the confidence, making the
  behavior visible and tunable.
* With `shape = 1` the normalised bank's worst-case peak is ~2.2x the
  key-band envelope; on hot material the added layer can push the output
  past 0 dBFS downstream. The levels default to 0 dB; the audition tool
  includes an output safety limiter and a peak readout.

---

## 3. THE FIX SET (all in the R35 stage; nothing else touched)

`src/low_end.cpp` / `include/octavox/low_end.hpp`, version 16.5.0 ->
16.5.1 (also `versionString()` in `dsp.cpp`):

1. `keyPhaseEstimate`: the rotation recurrence now runs FORWARD
   (`ncs = cs*dcs - sn*dsn; nsn = sn*dcs + cs*dsn`).
2. The re-seed defers until `subGate_ == 0 && harmGate_ == 0`.
3. The Goertzel history stores the RAW mid (`keyHist_[keyPos_] = mid`).
4. Block-rate pitch smoothing (`kSmoothSeconds = 25 ms`, Euler law, snap
   on the re-lock edge) of the consumed f0 -- `smoothHz_`.
5. The flywheel (`subStepHold_` / `harmStepHold_`): the oscillators keep
   running at the last tracked frequency while the gates slew; the gate
   owns the amplitude.

Design contracts verified unchanged: bit-neutral default (both sections
off -> byte-identical output), feed-forward filter topology, RT-safety
(no allocation; `r35_rt_allocfree` green), determinism (`r35_determinism`
green), bypass gating, mono discipline, the R23 confidence/hold laws, the
R34 mid-path exactness at the stage position.

---

## 4. THE NEW GATES (test_main.cpp, group `r36`)

* `r36_reseed_phase_law` -- a +15 deg onset-phase shift must move the
  generated 2nd harmonic by a TRUE +30 deg; the extractor's sign
  convention is CALIBRATED on synthetic reference sines (a reflected seed
  reports -cal and fails the 6 deg tolerance).
* `r36_conf_dip_clickfree` -- an 11-block (110 ms) confidence dip must
  not exceed 2x the steady-state max step (before the fix: 3.1x), with an
  engagement guard against a vacuous pass.
* `r36_pitch_smoothing` -- (a) a +-2.5 Hz white block-rate source jitter
  must not move the reported generating frequency more than 0.8 Hz
  block-to-block (unsmoothed: up to 1.25 Hz); (b) a pitch change landing
  while the gates are closed is adopted EXACTLY at the first re-locked
  block (the snap).

The suite: **138 -> 141 cases** (unit 113 -> 116).

---

## 5. THE VERIFICATION MATRIX (16.5.1, this round's runs)

* Core: **141/141 Release** (25.4 s) and **141/141 ASan/UBSan** (151 s),
  including the four r15 reference hashes (compiler-sensitivity gates).
* Wrapper: **22/22**. Module integration: **19/19** on the shipped Linux
  bundle (incl. `low_end_module`: sub dominant 41.5 Hz, mono-center 0
  non-mono samples, bypass bit-exact). UI: **12/12** under Xvfb (incl. the
  x11_pixel_identity attach). Steinberg validator: **47/47**.
* Linux `.so` machine-code record: ymm=230 vfmadd=11 cpuid=13 xgetbv=1
  X11=1, size 503536 -- **identical counts and size to the R35 twin**.
* Windows PE32+ (Zig 0.13.0 cross-build): ymm=275 vfmadd=26 cpuid=3
  xgetbv=1, GetPluginFactory exported, the same 12 system-DLL imports
  (allow-list clean), moduleinfo byte-identical to the Linux twin --
  **the R32-W/R33-W/R34-W/R35-W record, unchanged**.
* Editor screenshots: byte-identical to the delivered R35 PNGs (the
  deterministic renderer; the UI surface is unchanged this round).

## 6. PART B -- THE AUDITION SURFACE (the belehalgatás)

The user asked to be able to TRY and LISTEN to the two generators as
standalone effects. The R36 web page section ("R36 -- Audit + Audition")
embeds a browser-native mirror of the FIXED stage (an AudioWorklet
implementing the same laws: the R31-style CMNDF pitch tracker with the
0.80 confidence gate and the 100 ms hold, the key-band envelope, the
flywheel oscillators, the corrected Goertzel re-seed, the smoothing, the
complementary-pair duck) with:

* a source selector (internal oscillator: sine/triangle/saw/square,
  30-400 Hz, with a stepped bass-line pattern; or any uploaded audio
  file, decoded and looped),
* full Low End parameter control (sub on/octaves/level/range, harmonics
  on/level/shape, duck, crossover),
* SOLO modes to hear each generator AS A STANDALONE EFFECT (Sub only /
  Harmonics only / Full chain / Dry bypass),
* live telemetry: detected f0, confidence, sub frequency, gate states,
  output peak -- the F7 observation made visible,
* a spectrum + waveform display and an output safety limiter,
* a headphone notice (sub content is not reproducible on laptop
  speakers).

The DSP constants are mirrored 1:1 from `low_end.hpp` (kConfidenceGate
0.80, kConfHoldSeconds 0.100, kAttackSeconds 5 ms, kReleaseSeconds
100 ms, kRampSeconds 5 ms, kEnvHoldSeconds 30 ms, kMaxHarmonic 6,
kSmoothSeconds 25 ms), so the audition is an honest preview of the
plugin's behavior, not an approximation.

**Browser-verified (headless Chromium, OfflineAudioContext render of the
real worklet, 3 s of the pattern source):** 93 telemetry messages; the
tracker locked the pattern's current note at f0 = 73.62 Hz (the 73.42 Hz
step) with confidence 0.993; the sub generated at 36.81 Hz = f0/2 with
both gates fully open; the output peak 0.983 (limiter untouched). The
component flow (Play -> engine ready -> Stop) verified end-to-end with
zero console errors, on desktop and 390 px viewports.

## 7. REMAINING KNOWN LIMITS (documented, unchanged from R35)

* Frequency-locked, not phase-locked: after the (now correct) re-seed the
  bank drifts against a sustained input if the tracked f0 differs from
  the true pitch; the full PLL remains the deferred Option F.
* The HP2 on the bank applies its (fixed, known) phase rotation per
  harmonic; a perfectly constructive onset is therefore approximate.
* The tracker runs on the INPUT; with the engine transposing, the
  generated layers reinforce the SOURCE bass note (R35 research section
  6).
* The detector domain floors at 60 Hz: the lowest bass notes are tracked
  an octave up or not at all (the R12+ detector law).
