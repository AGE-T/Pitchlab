# PITCHLAB ROUND 47 — THE PER-VOICE PAN + THE CENTERED STAGE

**The round's mandate** (the user's report + request):

> "HARMONIC SERIES mellett és PAN1-nél a hang bal oldalról szól. Ezt
> máshol is tapasztaltam. Egy hang mellett is ilyen. Nem teljesen értem
> az egy szem PAN kapcsoló szerepét."
>
> "Ha már pannolás. Tudnánk pannolást adni minden egyes hanghoz a
> UI-on, ne csak egy globálisat?"

Two deliveries in one round: the ROOT CAUSE of the left-biased image
(measured, not guessed), and the user's requested feature — one PAN
control per voice on the UI, with the old single control's role made
honest by a rename.

---

## 1. WHAT THE OLD "PAN" ACTUALLY WAS (the user's confusion, answered)

The single PAN knob (param id 54, R43 "Chord Pan") was **never a
left/right balance**. It was — and is — a **WIDTH scaler**: `[0,1]`,
0 = every voice dead center at unity gain (bit-neutral), 1 = the stage
opened to its full width. What a voice's "full width" MEANT was decided
by an **automatic even-slot grid** (`dynamics::panGains(voice, nSlots,
pan)`):

```
a(v) = (2v - (n-1)) / (n-1)     n = 8 (manual layer) or 16 (spectral)
```

Voice 0 always sat at `a = -1` — **hard left** — whether 1 voice or 16
was active; the last voice sat hard right; the rest evenly between.
The knob then scaled the DEVIATION from center: `dev = |a| * pan`.

So at "PAN 1" the grid opened fully, and the image's position was
whatever the grid said — the knob itself had no "toward left" or
"toward right" meaning at all. That is the honest answer to "Nem
teljesen értem az egy szem PAN kapcsoló szerepét": it was a width
control wearing a balance control's name. **R47 renames it "Voice
Spread"** (title-only: ids, domains and the persisted state layout are
unchanged — hosts persist ids, not titles).

## 2. WHY THE SOUND SAT LEFT (the root cause, measured)

### 2.1 The two left-bias vectors

* **The spectral family** (Harmonic Series, Subharmonic, Bell Cloud,
  Natural Harmonic) carried the even-index grid `(2i-15)/15` over all
  16 slots. Slot 0 — **the fundamental, gain 1.0, the series' dominant
  partial, the perceived tone** — was anchored at **hard left**. The
  harmonic gains decay 1/n, so the energy-weighted centroid of the
  Harmonic Series preset sat at **-0.849** on a [-1,+1] stage: the
  sound was essentially MONO LEFT. Natural Harmonic's 8 active voices
  ALL stood at or left of center (the widest at +1/15 = +0.067).
* **The manual layer** ran the same law over the 8-slot grid: voice 0
  hard left **regardless of the active count**. One voice + PAN 1 =
  one hard-left voice. Exactly the user's "Egy hang mellett is ilyen."

### 2.2 The measurement (the new core case `r47_centered_fan_stage`)

Energy-weighted stage centroid (gain-weighted position; 0 = dead
center), before → after:

| Recipe | pre-R47 | R47 |
|---|---|---|
| Harmonic Series | **-0.849** | **-0.021** |
| Natural Harmonic | **-0.896** | -0.044 |
| Subharmonic | -0.502 | -0.037 |
| Bell Cloud | -0.618 | -0.050 |

"Somewhere else too" ("Ezt máshol is tapasztaltam") — confirmed: every
spectral recipe leaned left; the choir family's own standing picture
was already balanced by design (its positions are hand-set constants,
not the grid).

## 3. THE FIXES

### 3.1 The CENTERED-FAN grid (the spectral family)

`chord::spectralFanPos(i, nActive)` — the partial series unfolds the
way it does around its root:

* `pos(0) = 0` — the **fundamental stands dead center**;
* `pos(i) = side * pair/maxPair` for i >= 1 — the partials unfold in
  **symmetric pairs** around it (the 2nd+3rd partials are pair 1, the
  4th+5th pair 2, ...; the lower of each pair stands left);
* `maxPair = nActive/2` — the widest pair reaches the field edge: the
  loud low partials near the center, the quiet high partials at the
  sides.

Exact IEEE arithmetic, no control flow on floats (the module's
determinism law); a single-voice spectral recipe stands dead center
(the old grid put it hard left at every spread). Gate:
`fan_violations = 0`, `mirror_violations = 0` (symmetric pairs),
`fan_equalpower_worst = 1.6e-06` (the equal-power-x2 law holds on the
fan positions), `choir_pan_domain_violations = 0`.

### 3.2 The manual layer's auto grid RETIRED

A manual voice now stands where **its own PAN knob** says:
`panGainsPos(pan_v, spread)` — the user draws the stage, Voice Spread
sets its width. At the default pans (all 0) a full-spread surface
renders **L == R bit for bit** (the wrapper gate:
`manual_singlevoice_center_diffs = 0` — one voice, PAN/Spread 1,
default pans → bit-exact dual mono). Placed voices open the field
(V1 at -0.8, V2 at +0.8 → decorrelated L/R, balance within the mirror
law).

### 3.3 The PER-VOICE PAN controls (the user's request)

Eight new host parameters, **ids 55..62, ALL APPENDED** (every pre-R47
id and domain unchanged — DAW automation compatibility;
`kNumParams` 55 → 63):

* `Voice v Pan`, [-1,+1] continuous, default 0 = dead center —
  bit-neutral (`panGainsPos(0, s)` is exactly {1.0, 1.0} at every
  spread).
* **Manual mode**: the voice's own position, scaled by Voice Spread.
* **Chord mode**: the knob **offsets the recipe slot's stage position**
  (clamped into [-1,+1]) — nudge any of the first 8 preset voices
  without leaving the preset.
* **The UI**: a PAN row in the voice panel (the panel grew
  784x688 → 784x712) — one `L [====|====] R` bar per voice,
  center-anchored: the fill grows from the center notch toward the
  thumb; double-click = dead center (the SliderAbs default law). The
  hit zone covers the flanking L/R letters.

The pan law is unchanged from R43/R44 — the equal-power-x2 table
(`gainL^2 + gainR^2 = 2`): a panned voice keeps its energy, the center
carries unity, a hard-panned side carries sqrt(2). `panGainsPos`
walks the same tables with the same two IEEE operations as the old
`panGains`, so a recipe carrying the old grid's `a_v` reproduces the
old field bit for bit (the r44 equivalence battery still pins this).

## 4. BIT-NEUTRALITY + COMPATIBILITY

* **Default surface**: every new pan 0, Spread 0 → the pan layer
  touches the engine ZERO times; every pre-R47 render is bit-identical
  (the pre-R47 matrices untouched by construction, gated).
* **State blob v7 → v8**: v8 appends the eight per-voice pan doubles;
  a v7 blob loads unchanged (the pans default 0 = dead center) —
  sessions, factory presets and DAW automation survive. Older versions
  (6..4) keep loading as before.
* **The 28 factory presets** regenerated with the pan slots (all at
  the neutral 0 — the presets place no voices; the user does). The
  preset matcher is COMPLETE over all 63 ids (any hand edit →
  "Custom", as before).
* **Identity**: R47 FUIDs minted (the side-by-side law — every round a
  distinct plugin: processor {4B076C76-513E-7745-1A1B-83303A89017C},
  factory {A470EB11-151AC4F7-3A531D9D-B607B54E}); plugin 1.9.0 →
  **1.10.0**, core 16.11.0 → **16.12.0**, the editor footer
  "R47 - FIXED 784x712".

## 5. THE VERIFICATION MATRIX (all local, the CI gates)

* **Core**: 172 → **173/173 Release** (37.2 s) AND **173/173
  ASan/UBSan** (306.3 s, zero sanitizer reports) — the new case
  `r47_centered_fan_stage` (the centroid table above + the fan/mirror/
  equal-power/domain gates).
* **Wrapper**: **31/31** — the manual-layer R47 gates (the fix gate:
  single voice + full spread + default pans = bit-exact dual mono;
  placed voices open the field; the pan params inert in mono) + the
  chord_pan_stereo re-pin under the fan grid.
* **Module integration**: **19/19** on the shipped bundle.
* **UI**: 14 → **15/15** under real X11 (Xvfb) — the new `per_voice_pan`
  case: click left quarter → negative, right quarter → positive, the
  exact track-mapped normalized value, double-click → 0, the bar's
  exact middle → plain 0, V8's bar reachable, the L/R letters inside
  the hit zone. The golden re-pin 0x784c5ff0b4f6143e (DELIBERATE
  layout change: the PAN row + the SPREAD retitle; 784x712).
* **SDK validator**: **47/47**.
* **Machine code**: ymm=230, vfmadd=11 — IDENTICAL SIMD counts to R46
  (no new SIMD paths); size 544592 → 548688 bytes (the PAN row + the
  per-voice plumbing).

## 6. THE HONEST COST LEDGER

The R47 laws add **zero per-sample work**: the fan positions are
recipe-build constants (exact integer/IEEE arithmetic, computed when
the recipe is built), and the per-voice pan law runs at the gain-push
boundary (parameter-change time), not in the mix loop — the per-channel
gain carriers exist since R43.

Same-suite bench, r46_bench.json (Dec 6 22:47) vs r47_bench.json
(Dec 7 08:30), this sandbox's shared 2-core Xeon, a day apart:

| Leg | R46 | R47 |
|---|---|---|
| mono 12-singer choir + dyn | 35.66x | 34.18x |
| stereo 12-singer choir + dyn | 17.78x | 17.11x |
| mono 8v surface | 4392x | 4252x |

The few-percent deltas are the machine's day-to-day variance class
(the same shared Xeon measured 28.60x and 27.45x for the R45/R46
builds of one law two days apart); the R47 source adds no mix-loop
work, and the bench legs (pan inactive) exercise no R47 path at all.
Zero steady-state allocations unchanged.

## 7. DELIVERY

`PitchLab_R47_PerVoicePan_VST3.zip` — the Linux x64 bundle (the
28-program preset pack installed in `Contents/Resources/Presets/
PitchLab/` AND as a standalone `PresetPack/` folder), the full
verification logs (core Release + ASan, wrapper, module, UI,
validator, machine-code, bench), and this findings record. The
Windows x64 twin is built by CI on the push (the Zig 0.13.0
cross-build, the documented R43-W path).

---

**The user's report, closed**: the left side is no longer where the
fundamental lives — Harmonic Series at Spread 1 now measures a
-0.021 centroid (was -0.849: essentially mono-left); a single manual
voice stands dead center until placed; every voice has its own PAN
knob on the UI; and the one global control finally has the name of
the thing it does: **Voice Spread**.
