# OCTAVOX / PitchLab — R42 CHORD ARCHITECTURE I: the static layer
## 16 voices, 13+1 chord presets, the R (random) button, the factory preset pack

**Round:** R42 · **Core:** octavox-native 16.7.0 · **Plugin identity:** 1.5.0 · **Branch:** r31-telemetry-demo

**User requests this round serves (verbatim):**
1. „Szeretném kipróbálni 16 hanggal is." — the engine's voice capacity opens to SIXTEEN.
2. „A chord mód egy R gomb megnyomására mindig egy új chordot adjon random." — the R button.
3. „Ezeket össze kellene rakni egy nagyobb preset packból." — the 18-program factory preset pack.
4. The accepted Chord Architecture split: R42 = the static layer (this round); R43 = the dynamic
   layer (Shepard glide, drift, per-voice pan); R44 = morphing.

---

## 1. WHAT THE CODE ALREADY ALLOWED (the measured starting point)

* **The engine's voice capacity was never the bottleneck**: `Config::max_voices` validates
  `[1, 64]` (dsp.cpp:1550) and every per-voice API (`setVoiceRatio/Gain/Mute/BaseDelay`,
  `setVoices`) is capacity-generic — the activation ramps, the 1/n normalisation and the ring
  law (`256 + 32·15 + 3·4096 + 8 = 13032 << 262144`) all hold at 16.
* **`setVoiceRatio` accepts ANY positive ratio** — the ±24 st bound is the MANUAL surface's,
  never the engine's. The chord presets ride the direct motor API: the 16th harmonic lands at
  +48 st (ratio 16), the 16th subharmonic at −48 st (ratio 1/16).
* **The spread table was 8-deep by construction, not by law** (`kSpreadSemitones[8]` with an
  explicit `i < 8` guard) — the extension to 16 keeps rows 1..8 BIT-UNCHANGED.

## 2. THE SURFACE (append-only; ids 0..49 and every domain UNCHANGED)

| id | name | domain | default | meaning |
|---|---|---|---|---|
| 50 | `Chord Mode` | integer 0..14 | 0 = Off | 0 Off · 1 Powerchord Wall · 2 Cathedrals · 3 Suspended · 4 Maj9 · 5 Quartal · 6 Polychord · 7 Altered · 8 Cluster · 9 Harmonic Series · 10 Subharmonic · 11 Bell Cloud · 12 Chord Cloud · 13 Natural Harmonic · 14 **Random** |
| 51 | `Chord Seed` | integer 0..4095 | 0 | the Random recipe's seed (inert unless mode 14) |

* `kNumParams` 50 → 52; the state blob rolls **v5 → v6** (v6 = v5 + 2 plain doubles; every
  v1..v5 blob restores with the chord slots at their bit-neutral defaults — the read chain
  gated by `chord_params_and_blob_v6` and `state_v4_backcompat`).
* The MANUAL voice surface (ids 6..37, the Voices stepper, Harmony Map) keeps its 8-voice
  domain: **the manual surface is the pre-R42 instrument; the chord layer is the 16-voice
  instrument on the same engine.** A manual extension to 16 is the recorded R43+ decision
  point (§5 of the protocol).
* The Chord unit (id 3) registered in `registerUnits` (the validator's IUnitInfo gate).

## 3. THE CORE MODULE (`octavox/chord.hpp` + `src/chord.cpp`)

* **`ChordRecipe`** = `{nActive 1..16; semi[16]; gain[16]}` — per-voice semitones vs the
  GLOBAL pitch (the application law `setVoiceRatio(v, globalRatio·2^(semi/12))` — the SAME
  formula as the manual offset path: ONE bit-exact ratio path through the whole plugin) and a
  per-voice linear gain profile (the engine's 1/nActive normalisation applies on top).
* **The 13 fixed presets** are compile-time 16-slot tables; the inharmonic families carry
  their exact laws as 6-decimal constants (the core test re-derives and pins them at
  0.001 st): Harmonic Series `12·log2(n)` with gain 1/n; Subharmonic `−12·log2(n)` with the
  1/√n acoustic recede; Bell Cloud the uniform-beam stretched-partial law
  `12·log2(((2n+1)/3)²)` (partial 2 at 2.78×, partial 3 at 5.44× — the measured
  2.76×/5.4× family); Natural Harmonic = the user's original 8-voice +36 st table.
* **Random (mode 14)**: `chordRecipe(14, seed)` — splitmix64 (integer-only) drives the
  decision tree: nActive 6..16 · structure family (scale-run / quartal / third-run /
  scatter) · scale (ionian / aeolian / dorian) · octave dispersion (≤1 / ≤2 / ≤3 octaves) ·
  gain family (flat / decay / arch). Every decision is an integer draw and every semitone
  lands on the integer grid inside **[0, +47 st]** — the anti-aliasing domain law: with the
  1200 Hz input ceiling, the widest recipe's top voice is 14.3× → 17.2 kHz < Nyquist at
  every supported rate. A seed is bit-exact reproducible on every platform.
* **The R button = the seed step**: `(seed + 1) mod 4096` and the mode switches to Random —
  every press is a new deterministic chord (the `r42_chord_random_determinism` case pins:
  128/128 seed steps differ; the same seed bit-identical; 256 seeds ≥ 230 distinct recipes).
* **The spread-table extension**: rows 9..16 = {+5, +9, +2, +14, −7, −10, +16, −14} (the
  table's own diatonic logic continued); rows 1..8 bit-unchanged (the whole pre-R42 matrix
  untouched — `r42_spread_table_sixteen` measures every row alone, |cents| ≤ 1).

## 4. THE PROCESSOR INTEGRATION (the precedence laws)

* The wrapper prepares the engine with **`max_voices = 16` ALWAYS** (`kEngineVoiceCapacity`;
  a restored pre-R42 blob's 8 is normalised up — capacity is plumbing, the ACTIVE voice
  count restores as saved). **Bit-exactness proof:** at chord Off the processing prefix
  never exceeds the manual count — the default surface's audio is BIT-IDENTICAL to R41
  (the coexistence probe's 144000/144000 gate).
* **`applyChordToEngine()`**: all 16 slots get ratio + gain (a preset switch can never leave
  stale state), LAST `setVoices(nActive)` — the motor's ramps make the switch click-free
  (the `r42_chord_switch_clickfree` case: the switch window's worst step ≤ the steady
  slew × 1.2; measured 0.994 — no click, by construction).
* **Precedence:** in chord mode the chord OWNS the voice layer (ratios, gains, count,
  delays); the GLOBAL layer stays live (Pitch transposes the whole chord through the glide;
  Feedback/Mix/Width/Low End untouched). The manual voice parameters mirror their values
  and take effect the moment the mode returns to Off (`applyManualVoices()`).
* **The Off gate:** mode 0 → the chord layer touches the engine ZERO times (the
  `chord_off_bitexact` wrapper case: an explicit mode-0 automation event vs the untouched
  default — bit-identical, 2 s, 0 differing samples).

## 5. THE UI (the CHORD panel + the R button)

A new panel between Low End and Voice (`frame(16,256,752,96)`; the view grows 784×520 →
**784×624**, the voice/telemetry/footer panels shift +104 px): the mode cycler (the
solo-cycler pattern, 15 states), the seed value field (drag, 2 seeds/px; dimmed unless
Random), **the R button** (highlighted in Random mode; a press performs the two-parameter
edit through begin/perform/end — the host-legal path), the recipe's live voice count, and
the precedence state line. Golden frame re-pinned `0xad367e7b63b86c71 → 0x0a28770ffe17a931`
(the pin-lineage law: documented deliberate layout + identity change).

## 6. THE FACTORY PRESET PACK (the "nagyobb preset pack")

18 programs as **.vstpreset files** (the SDK's documented format: the 'VST3' header + the
ASCII class id + the chunk list; our `'OVR1'` v6 blob as both the component and the
controller chunk — the single-component law), generated by
`octavox_preset_pack` and shipped in the bundle's `Contents/Resources/Presets/PitchLab/` +
the delivery zip's `PresetPack/` folder: the 13 chord presets as full instruments, Random
Cloud (seed 1977), and 4 combinations (Deep Powerchord + sub; Wide Cathedrals; Subharmonic
Bass Stack — the maximum-depth R41-doctrine configuration; Bell Shimmer). All 18 files
structurally validated (header + 3 chunks + 568-byte v6 blobs + the R42 class mint).

## 7. THE FULL MATRIX (all green; `octavox-work/r42/evidence/`)

| leg | result |
|---|---|
| core suite | **156/156 Release** (28.2 s) **AND 156/156 ASan/UBSan** (31.8 s) — the four r15 hashes and every pre-R42 pin UNCHANGED; 6 new r42 cases green |
| wrapper suite | **26/26** (23 + the 3 chord cases: params+blob v6, the apply law, the Off bit-exactness) |
| module integration (the shipped .so) | **19/19** |
| UI suite (real X11 under Xvfb) | **13/13** — incl. the golden re-pin + the R button's hit/gesture law |
| Steinberg validator | **47/47** (the Chord unit law included) |
| dual-nulltest (R42 Lagrange6 + ObsKernel6) | **PASS** (3/3, identity checks OK) |
| coexistence probe (R41 vs R42, the REAL bundles) | **ALL LAWS HOLD** — see §8 |
| machine-code record | ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1 — IDENTICAL counts to the R35–R41 twins (size 507664 → 515856: the chord module + the panel) |
| CPU (the bench, 3 new 16-voice rows) | mono 16v 48k **24.96× realtime** (835 ns/frame; the 8v row: 36.10×) · stereo 16v 12.48× · mono 16v 96k **12.36×** — comfortably real-time on the Balanced (Decimated) build |

## 8. THE CROWN PROOF (the coexistence probe, `octavox_r42_coexistence.cpp`)

On the REAL shipped bundles (the delivered R41 zip's module and this round's), loaded
simultaneously:

1. **The append law, visible**: R42 exposes 52 parameters, R41 its own 50 — no id
   renumbered; the FUIDs differ (the side-by-side law), the names differ exactly by the tag.
2. **DEFAULT lockstep BIT-IDENTICAL**: 144000/144000 samples (the chord Off gate + the
   capacity-is-plumbing law, measured).
3. **The chord, measured on the real module**: Harmonic Series (mode 9) on a 220 Hz input —
   the n·f0 lines present through partial 16 (3520 Hz, the +48 st wide-ratio law; the
   top-partials' band 2e-4..5e-4 against the 1/n·(1/16) recipe expectation), nothing
   between the rows (the between-row leakage below the weakest on-series line).
4. **The R button's law**: seed 7 vs seed 8 — 144000/144000 samples differ (every press is
   a new chord); the same seed on a fresh instance PAIR — bit-identical (deterministic).
5. **State round-independence**: the default blobs 568 vs 552 bytes (the v6 append);
   the old round's v5 blob restores into the new instance (the read chain) and drives it
   BIT-IDENTICALLY on the unchanged surface (fresh-instance lockstep, 0 differing).

## 9. WHAT THIS ROUND DELIBERATELY DID NOT DO (recorded for R43/R44)

* No dynamic layer: Shepard-tone gain automation, chord drift, per-voice pan — R43 (the
  gain-ramp infrastructure the recipes warm is exactly the path they will ride).
* No morphing: A/B/C recipe matrices, a continuous Morph parameter — R44 (state v7).
* No manual-voice surface extension (host parameters for voices 9..16): the recorded R43+
  decision point — the chord layer already exercises all 16 engine voices.
* No IUnitInfo program-list interface (the host-combo factory list): the .vstpreset pack
  serves every host today with zero interface risk; the program-list is an R43+ option.

## 10. FOR THE USER (the practical hearing test)

1. Install `PitchLab_Lagrange6_Balanced_R42.vst3` next to the R41 build — both appear in the
   host („…Balanced R41" / „…Balanced R42"), no overwrite, A/B-able; the R41 sessions and
   presets load into R42 unchanged.
2. Open the editor: the new **CHORD panel** sits above the voice columns. Click the MODE box:
   it cycles Off → Powerchord Wall → … → Random → Off. Play a note: the whole 16-voice
   recipe sounds; the Global Pitch slider transposes the entire chord; the panel shows the
   recipe's live voice count.
3. Press **R**: every press is a NEW random chord (deterministic — the same seed always
   returns the same chord; the seed field is draggable and host-automatable).
4. Try the presets: the host's preset browser (or the PresetPack folder) offers the 18
   factory programs — from the Powerchord Wall through the Subharmonic Bass Stack (the
   maximum-depth deep configuration) to Bell Shimmer.
5. Mode back to OFF: the manual 8-voice surface returns exactly as it was.
