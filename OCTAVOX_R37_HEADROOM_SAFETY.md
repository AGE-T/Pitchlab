# OCTAVOX R37 -- HEADROOM SAFETY + THE STATUS ROW + THE AUDITION EXPORT

Version: octavox-native 16.5.2 (the R36-audited stage, hardened)
Date (UTC): 2026-11-29
Branch: r31-telemetry-demo (main untouched, per the standing instruction)
User mandate (verbatim): "lehet még bármit javítani a programon?"

Round type: hardening + visibility. The R36 audit's two KEPT observations
(F7a, F7b) are promoted to fixes, and the audition surface gains a record
+ export path. No new DSP features; the core change is 16.5.1 -> 16.5.2
with a BIT-NEUTRAL guarantee on clip-free material.

---

## 0. EXECUTIVE SUMMARY

The R36 audit deliberately kept two observations as documented limits.
This round turns both into fixes and adds the audition export:

| # | item | was | now |
|---|------|-----|-----|
| F7b | shape=1 bank peak ~2.2x the key-band envelope (plus the sub at full gain) could push the stage output past 0 dBFS on hot material -- downstream clipping; the plugin had NO protection (the web audition tool shipped with a limiter) | observation | FIXED: the hybrid auto-headroom law on the ADDED layers (16.5.2); measured 2.98 -> 1.00 peak on the defect render, bit-identical on clip-free renders |
| F7a | "on material outside the generating windows the sections correctly do nothing -- but the user cannot SEE that from the plugin" | observation | FIXED: the Low End STATUS row in the plugin editor (f0, the conf reference, the live SUB/HARM range-window indicators) |
| -- | the audition tool could only be heard live, never saved | -- | NEW: the WAV record + export (record what you hear, download 16-bit stereo WAV) |

The whole pre-R37 suite passed UNCHANGED (141/141 -> 143/143 with the two
new gates; every existing pinned number identical) -- the transparency of
the safety law is proven two ways: the in-suite gate (safetyGain() ==
1.0 EXACTLY on the standard battery) and the cross-version probe
(sample-exact diffs against the SHIPPED 16.5.1 sources, 0/48000
differing samples on 4/4 configurations).

---

## 1. THE F7b FIX -- THE HYBRID HEADROOM SAFETY (low_end.{hpp,cpp})

### 1.1 The defect, quantified

With both sections at +6 dB and shape = 1 on a 0.60-peak 70 Hz input, the
shipped 16.5.1 stage renders a settled output peak of **2.9765
(+9.47 dBFS)** -- the added layers (sub ~1.0, bank ~2.2x envelope) simply
ride on top of the dry signal with no ceiling anywhere. The float path
does not clip internally; the HOST's DAC/limiter stage does, harshly.
The R36 web audition tool included a safety limiter precisely because the
plugin lacked one; this fix gives the plugin its own, with a stricter
contract than a limiter: the pass-through is NEVER touched.

### 1.2 The law (all feed-forward; the stage output is never read back)

```
per sample (dry = the post-duck, pre-addition signal; add = the
PRE-GAIN layer):

(1) the instantaneous UNITY-NEED:
      need = (am > eps && dm + am > 1) ? max(0, 1 - dm)/am : 1
    (would THIS sample clip with the layer at full gain?)
(2) the smooth target: a MIN-HOLD of the deficit (1 - need)
    (instant capture, 150 ms exponential release) -- anticipates the
    sustained overload with zero per-sample wiggle;
(3) the smooth gain safety_ slews toward the target
    (down 10 ms full-scale, up 300 ms -- no pumping);
(4) a sample-exact residual clamp: if |dry| + |add|*safety_ would still
    exceed 1, THIS sample's gain is the exact needed value (<= safety_).
```

**Engagement happens exactly when the actual sum would exceed the
ceiling.** The first design (peak-hold envelope pair, target
(ceil-dryPk)/addPk) was REJECTED by our own transparency gate during the
round: on a 0.5-amp shape-0 render whose actual sum peaks at 0.84, the
envelope pair engaged at 0.63 (non-coincident envelope peaks are NOT
coincident signal peaks). The unity-need min-hold replaced it; the gate
now passes and the engagement condition is exact.

### 1.3 The two regression gates (the suite: 141 -> 143)

* `r37_headroom_safety` -- the ceiling law: the hot render's settled
  peak is **exactly 1.000000** (measured; the pre-fix 2.9765 is the
  probe's headline), the safety engaged (min gain 0.284), the layers
  SURVIVE (RMS 0.312 -- attenuated, not deleted), the quiet tail respects
  the ceiling while the envelopes drain, and the gain RECOVERS to
  >= 0.999 after 1.5 s of headroom.
* `r37_safety_transparent` -- the transparency law: on the standard
  battery (sub-only 0 dB @ 0.50; harm shape 0 @ 0.50; harm shape 1 @
  0.25; both shape 0.5 @ 0.25; silence) the safety gain stays EXACTLY
  1.0 (the multiply is skipped entirely -- multiplication by 1.0 is
  IEEE-exact, so the render is bit-identical to 16.5.1).

### 1.4 The cross-version probe (octavox-work/r37/probe/)

The SHIPPED 16.5.1 low_end.{hpp,cpp} were extracted verbatim from
origin/r31-telemetry-demo (namespace-wrapped) and compiled against the
fixed sources:

```
[HOT]  16.5.1 settled peak : 2.976501  (+9.47 dBFS)  <-- the defect
       16.5.2 settled peak : 1.000000  ( 0.00 dBFS)  (ceiling held)
[CLIPFREE] 4/4 configurations: 0 / 48000 differing samples
```

### 1.5 Honest limits

* The residual clamp (4) engages per-sample during the ~10 ms the smooth
  gain is still slewing down; on such samples the layer is momentarily
  gain-modulated (strictly better than the hard clip it prevents).
* The safety guards the ADDED layers only: an input that clips ITSELF
  (> 1.0 dry) simply gets no addition (the correct behavior -- garbage
  in, nothing on top).
* The 0 dBFS ceiling is the float-sample convention (1.0), not a DAW
  bus-law; hosts with different full-scale conventions see the same
  linear law.

---

## 2. THE F7a FIX -- THE STATUS ROW (octavox_minimal_view.cpp)

A new row E at the bottom of the Low End panel (y = 236, inside the
existing 96 px panel -- no geometry moved, no view-size change):

```
STATUS  f0 82.4 Hz  conf 0.93  SUB 41.2 Hz  HARM on
```

* `f0` -- the reference voice's live id 7 (the SAME engine-level f0 the
  stage consumes via the R31 id-7 law; every voice carries it, voice 0
  is the reference). The -65535 sentinel renders `f0 --`.
* `conf` -- the id-11 value as a DIM REFERENCE (deliberately no
  green/red: id 11 = periodicity x STATE WEIGHT, and the stage's actual
  gate input is the RAW periodicity, which is not in the frozen id
  space; a red id-11 would claim the gate closed when it may be wide
  open -- e.g. 0.5 while merely locking).
* `SUB 41.2 Hz` -- green when the computed window law holds (subF =
  f0/2^octaves inside [rangeLo, rangeHi]); red with the reason when it
  does not (`SUB off (82.5 > 60)`); faint when the section is off.
* `HARM on` -- green when f0 <= crossover; red with the reason
  (`HARM off (165.0 > 100)`); faint when off.

The window law mirrors low_end.cpp exactly. The row is a WINDOW
indicator, honestly labeled: it does not mirror the stage's internal
gate slewing or envelope silence (those require the section ON and audio
flowing; the conf reference and the section LEDs cover the rest).

**UI suite: 12 -> 13 cases.** The new `low_end_status` case drives the
REAL processor with a tracked 110 Hz sine and asserts the band's pixel
semantics: defaults -> SUB green (55.0 in [20,60]) + HARM red (110 >
100); xover 100 -> 150 -> NO red anywhere in the band; rangeHi 60 -> 50
-> the sub turns red (55 > 50); sections off -> the window reds vanish.
The golden frame hash re-pinned DELIBERATELY (R35/R36 pin
0xea44928190814605 -> 0x4898ce21e7af3b01; the R34/R35 re-pin lineage
comment extended in the test). The editor screenshots regenerated
(r37_editor_default/demo.png -- the R36 "byte-identical to R35" statement
ends here by design).

---

## 3. PART C -- THE AUDITION WAV EXPORT (web)

The R36 audition component gained a record path: a parallel tap on the
worklet node's output (a ScriptProcessorNode pulled through a zero-gain
sink -- exactly the signal the user hears, post-DSP), a 120 s cap with a
hard cap inside the audio callback (robust to background-tab timer
throttling), a 0.25 s minimum, and a client-side 16-bit stereo WAV
encoder (44-byte RIFF header, ctx.sampleRate, clamped + rounded) with a
timestamped download. The button lives next to Play/Stop with Hungarian
labels and live elapsed-time badges; stopping the playback auto-finalizes
the recording. Verified: lint + tsc clean, dev recompile clean, and the
browser verification in section 5.

---

## 4. THE VERIFICATION MATRIX (16.5.2)

* Core: **143/143 Release** (25.4 s) AND **143/143 ASan/UBSan** (the
  four r15 reference hashes unchanged -- the compiler-sensitivity gates).
* Wrapper: **22/22**. Module integration: **19/19** on the shipped Linux
  bundle (low_end_module incl. the bypass bit-exact path).
* UI: **13/13** under Xvfb (the new low_end_status + the golden re-pin +
  the x11_pixel_identity attach).
* Steinberg validator: **47/47** (exit 0).
* Linux .so machine-code record: ymm=230 vfmadd=11 cpuid=13 xgetbv=1
  X11=1 (identical counts to the R35/R36 twins; size 503536 -> 507632 --
  the safety law + the status row).
* Windows PE32+ (Zig 0.13.0 cross-build): ymm=275 vfmadd=26 cpuid=3
  xgetbv=1, GetPluginFactory exported, the same 12 system-DLL imports
  (allow-list clean), moduleinfo byte-identical to the Linux twin -- the
  R32-W..R36-W record, unchanged.
* Cross-version probe: HOT 2.9765 -> 1.000000; CLIP-FREE 4/4
  sample-exact vs the shipped 16.5.1.

## 5. THE BROWSER VERIFICATION (the web round bump)

The page header/badges -> 37. kor, the R37 report is the new page H1
(the R36 audit demoted), the R37 delivery card first (the R36 card
re-labeled as the audit baseline the hardening builds on), layout.tsx
metadata updated, lint clean.

**A layout defect caught and fixed during the verification (a real
improvement to the page):** the round-summary META table lived INSIDE
the sticky header -- with the longer R37 texts the header grew to 633 px
(taller than the test viewport), covering the audition panel's controls
(the Play button's click point was covered). The meta table moved out of
the sticky header into the main content (the header is now 201 px at
desktop / 93 px at 390 px); the header badge bumped ROUND 36 -> ROUND 37.

**The audition + the record flow, end-to-end (headless Chromium, real
trusted clicks):** Play (a real user gesture -- the autoplay policy
accepts it) -> the engine starts, the live telemetry tracks the pattern
source (f0 82.4 Hz, the sub generating at 41.3 Hz = f0/2), the record
button enables ONLY while playing -> a 3-4 s recording -> stop ->
"WAV mentve (0:03, 576 KB)" (0:04, 736 KB on the first run -- 48 kHz
stereo 16-bit, the size matches) -> Stop clean. Desktop (1440 px) and
mobile (390 px: no horizontal overflow, header 93 px) screenshotted
(octavox-work/r37/browser_{desktop,mobile}.png); ZERO page errors.

**One honest note:** a single React dev-mode "unique key" warning
remains in the console on the FULL document concatenation (the ~15
report documents chained on the page). Both this round's documents were
verified CLEAN in isolation (0 warnings each); the warning comes from
the older documents' chain and predates this round. Recorded as a known
item for a future web-cleanup pass.

## 6. REMAINING KNOWN LIMITS (the honest list)

* Frequency-locked, not phase-locked (the full PLL remains the deferred
  Option F) -- unchanged.
* The HP2 on the bank applies its fixed phase rotation per harmonic --
  unchanged.
* The tracker runs on the INPUT (the layers reinforce the SOURCE bass
  note with the engine transposing) -- unchanged.
* The detector domain floors at 60 Hz -- unchanged.
* NEW: the safety's residual clamp modulates the layer per-sample during
  the 10 ms down-slew window on material that jumps straight to
  overload (strictly better than the clip it prevents; section 1.5).
* NEW: id 11 cannot serve as the stage's gate indicator (the state
  weight); the STATUS row shows it as a dim reference only -- publishing
  the raw periodicity would extend the frozen vendor id space and was
  deliberately not done this round.
