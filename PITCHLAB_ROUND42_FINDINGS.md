# PITCHLAB / OCTAVOX — ROUND 42 RESEARCH & DESIGN PROTOCOL
## The Chord Architecture, Part I: the static layer — 16 voices, 13+1 chord presets, the R (random) button, the factory preset pack

**Branch:** r31-telemetry-demo · **Predecessor:** R41 (DEEP HARMONICS, core 16.6.1, identity 1.4.0)

**User requests this round serves (verbatim, from the accepted plan):**
1. „Szeretném kipróbálni 16 hanggal is." — the 8-voice ceiling opens to SIXTEEN.
2. „A chord mód egy R gomb megnyomására mindig egy új chordot adjon random." — the R button.
3. „Ezeket össze kellene rakni egy nagyobb preset packból." — the factory preset pack.
4. The accepted Chord Architecture split: R42 = static layer (this round), R43 = dynamic layer
   (Shepard glide, drift, per-voice pan), R44 = morphing (A/B/C matrices, continuous morph).

---

## 0. WHAT R41 ALREADY SETTLED (the constraints we inherit)

* The parameter-surface allocation question is deferred TO THIS ROUND: „If a user-tunable
  ceiling is ever wanted, it appends at id 50+ under the append law — deferred until the
  Chord Architecture surface allocation (R42+) decides the id budget."
* The harmonics/sub division of labor: „sub = extend below, harmonics = thicken the deep
  register". The Subharmonic chord preset must respect this (it multiplies the WHOLE voice
  stack downward — the coexistence with the Low End stage is additive, not conflicting).
* The 50-parameter surface and the `'OVR1'` v5 blob are frozen until this round's append.

## 1. THE MEASURED STARTING POINT (what the code already allows)

* **The engine's voice capacity is NOT the bottleneck.** `Config::max_voices` is validated
  `[1, 64]` (dsp.cpp:1550) and every per-voice API (`setVoiceRatio/Gain/Mute/BaseDelay`,
  `setVoices`) is `max_voices`-bound, voice-count-generic: the activation/deactivation ramp
  law (`setVoices`: active = i < n, norm_target = 1/n) and the 1/n gain normalisation work
  for ANY n. The ring law `base_delay + 32*(max_voices-1) + 3*grain + 8 < 2^18` holds at
  16 voices with the default grain (256 + 480 + 12288 + 8 = 13032 << 262144).
* **The spread table is 8-deep by construction, not by law**: `kSpreadSemitones[8]` with an
  explicit `i < 8` guard at the three application sites (dsp.cpp:1749, 1810, 1841). Voices
  9..16 currently get a 0.0 offset (unison) when the capacity is raised.
* **`setVoiceRatio` accepts ANY positive ratio** (dsp.cpp:1853 — no ±24 st engine-side
  clamp). The host-surface Transpose (±24 st, 1-cent grid) is a MANUAL-surface bound only.
  The chord preset engine rides the direct motor API — a preset may place a voice at +48 st
  (ratio 16, the 16th harmonic) or −48 st (ratio 1/16, the 16th subharmonic).
* **The wrapper's manual voice surface stays 8** (`kMaxVoices = 8`: params 6..37, the
  Voices stepper 1..8). This is a DELIBERATE decision, not an omission — see §3.

## 2. HOW OTHERS DO CHORD MODES (the research the request implies)

| family | representatives | the mechanism | what we adopt / reject |
|---|---|---|---|
| pitch-envelope chord engines (hardware) | Eventide H3000/H9 «Diatonic/Chord» modes, VoiceLive harmony | a fixed interval TABLE keyed by a musical mode; voices = table rows; a manual surface rarely exceeds 4–6 voices | ADOPT the table-per-preset mechanism (a recipe = a row of per-voice intervals); our 16-voice depth exceeds the hardware canon the same way our ±24 manual transpose does |
| harmonizer plugins | Octaver/Octavox-class: 4–8 fixed octaves/fifths | unison-duplicated stacks, gain profiles per row | ADOPT unison duplication (the Powerchord wall needs it: one interval per column is thin at 16 voices) |
| orchestral/theory voicing | quartal stacks, polychords, altered dominants | the voicing IS the identity | ADOPT as presets 5–8 (Quartal, Polychord, Altered, Cluster) — the user's accepted list |
| spectral/physical models | bell partial sets (Rossing), harmonic/subharmonic series | INHARMONIC ratios (2.76×, not 19.02 st) as direct frequency multipliers | ADOPT for Harmonic Series / Subharmonic / Bell Cloud: the recipe stores SEMITONES (12·log2(n), 6-decimal constants) so the whole engine keeps ONE bit-exact ratio path (`globalRatio * pow(2, semi/12)` — the same formula as the manual offset path) |
| randomisers | hardware glitch/random modes (Mopho/OTTO randomiser, Modular S&H quantisers) | a SEEDED PRNG drives musical structure choices (structure family > scale > octave dispersion > gain profile), all INTEGER decisions, so the result is reproducible and automatable | ADOPT the seeded-recipe pattern: `recipe = f(mode, seed)`; a seed CHANGE is a new chord; a seed AUTOMATION is a deterministic musical sequence. The PRNG is splitmix64 (integer-only, no floats — bit-exact across platforms) |
| preset packs | the .vstpreset factory convention (Cubase/REAPER/Studio One read `Contents/Resources/Presets/…`) | a file per program: header + the SAME state blob the host would save | ADOPT: the pack = .vstpreset files generated from hand-tuned full Surfaces (the SDK's own vstpresetfile writer format); no new plugin interface needed — every host loads them from the browser |

**The one thing nobody does that we must:** the bit-exact OFF gate. A chord mode is a
MACRO over the voice layer; when it is OFF (the default) the macro layer must touch the
engine ZERO times, so the entire pre-R42 pinned matrix (150 core cases, the R41
coexistence bit-identity) survives untouched. This is the round's hardest law and it is
enforced by construction: `chordMode == 0` short-circuits every chord code path.

## 3. THE DESIGN (the laws of R42)

### 3.1 The surface allocation (append-only; ids 0..49 and every domain UNCHANGED)

| id | name | domain | default | meaning |
|---|---|---|---|---|
| 50 | `kChordMode` | integer 0..14 (stepCount 14) | 0 = Off | 0 Off · 1 Powerchord Wall · 2 Cathedrals · 3 Suspended · 4 Maj9 · 5 Quartal · 6 Polychord · 7 Altered · 8 Cluster · 9 Harmonic Series · 10 Subharmonic · 11 Bell Cloud · 12 Chord Cloud · 13 Natural Harmonic · 14 **Random** |
| 51 | `kChordSeed` | integer 0..4095 (stepCount 4095) | 0 | the Random recipe's seed. Inert unless mode = 14. Every seed is a different, deterministic, bit-exact chord |

* **`kNumParams` 50 → 52; state blob v5 → v6** (v6 = v5 + 2 plain doubles; v5 and older
  blobs restore with mode = 0, seed = 0 — the old sessions are chord-inert, exactly as
  pre-R42). The blob layout, versioning law and the read-compatibility chain (v1..v5)
  are unchanged in mechanism.
* The manual voice surface (ids 6..37, the Voices stepper, the spread toggle) keeps its
  8-voice domain: **the manual surface is the pre-R42 instrument; the chord layer is the
  16-voice instrument on top of the same engine.** A manual-voice surface extension to 16
  would cost 32 new parameters and a UI re-layout of the voice panel — deferred until the
  user asks for hand-tuned voices 9..16 (R43+ decision, recorded here).

### 3.2 The engine capacity law

* The wrapper prepares the engine with **`max_voices = 16`** (a new constant
  `kEngineVoiceCapacity`), ALWAYS — the capacity is not a user parameter. A restored blob
  carrying an older `max_voices` (8 from pre-R42 saves) is normalised to 16 at restore:
  capacity is engine plumbing, not musical state (the ACTIVE voice count — `voices`,
  1..8 manual, chord-driven up to 16 — is the musical state and restores as saved).
* **Bit-exactness proof (default surface):** with mode = 0 the active voice count comes
  from the manual Voices parameter (1..8) — the engine's processing prefix (`proc_hi`)
  never exceeds 8, the 1/n normalisation is unchanged, the extra 8 allocated-but-inactive
  voices are never read: the per-sample work and the output are BIT-IDENTICAL to R41.
  Gated by the R42 coexistence probe on the real shipped R41+R42 bundles.
* **CPU:** 16 ACTIVE voices double the voice-loop work. The R24 measurement law is
  re-run for the record (FullRate 96 kHz 16v vs 8v) and documented in the delivery; the
  Balanced variant's Decimated detector path is unaffected (voice-loop only).

### 3.3 The spread-table extension (8 → 16)

`kSpreadSemitones` gains 8 entries — the existing 8 are UNCHANGED (bit-exact for every
max_voices ≤ 8 configuration, i.e. the whole pre-R42 matrix), the guard becomes
`i < 16`. The extension continues the table's own musical logic (a diatonic spread:
the original {P1, P5, M3, P8, P4, P8−, m3, m3−} continues with the second octave's
voices): `{5, 9, 2, 14, −7, −10, 16, −14}` (P4, M6, M2, M9, P5−, m7−, M10, M9−).
This matters when a chord preset leaves spread ON and the user drops to manual mode with
16 — the deep voices spread musically instead of piling up in unison. (In chord mode
itself the recipe's ratios override the spread table per voice — the spread toggle is
inert there, documented in the parameter help.)

### 3.4 The chord recipe (the core module `octavox/chord.hpp/.cpp`)

```cpp
struct ChordRecipe {
    int    nActive;     // 1..16
    double semi[16];    // per-voice semitone offset vs the GLOBAL pitch (may exceed ±24)
    double gain[16];    // per-voice linear gain profile (the engine's 1/nActive still applies on top)
};
ChordRecipe chordRecipe(int mode, uint32_t seed);   // mode 1..14 (0 = never called)
const char* chordModeName(int mode);                 // "Off", "Powerchord Wall", ... "Random"
```

* The 13 fixed presets are compile-time tables (16 slots each: `{semi, gain}`; unused
  slots carry `semi = 0, gain = 0` — so a recipe application NEVER leaves stale ratio/gain
  state in the voice bank from a previously-wider preset).
* Preset pitch law: `engine.setVoiceRatio(v, globalRatio * pow(2.0, semi/12.0))` — the
  SAME formula as the manual offset path (one bit-exact ratio path through the whole
  plugin; the inharmonic families are semitone constants at 6 decimals: the 3rd harmonic
  is 19.019550 st, the bell tierce 12·log2(2.4) = 15.174936 st, ...).
* **Harmonic Series (9):** semi_n = 12·log2(n), n = 1..16 (0 .. 48 st — the ratio-16
  16th partial rides the direct motor API past the manual ±24 bound; this is the preset
  the user's R41 research anticipated). Gain 1/n (the natural partial roll-off).
* **Subharmonic (10):** semi_n = −12·log2(n), n = 1..16, gain 1/√n (the deep partials
  recede — the acoustic law the R41 round codified for the Low End stage, applied to the
  subharmonic series; the −48 st tail is physically quiet, never a mud source).
* **Natural Harmonic (13):** n = 1..8, semi = 12·log2(n), gain 1/n — the user's original
  8-voice "+36 st" table (the one that cannot fit the manual ±24 surface; now a preset).
* **Random (14):** `chordRecipe(14, seed)` — splitmix64(seed) drives integer decisions:
  nActive = 6 + rnd%11 (6..16); structure family (4): diatonic-scale stack / quartal
  stack / third stack / chromatic scatter; scale (3): ionian, aeolian, dorian (7-degree
  integer tables); octave dispersion (3): narrow (≤1 oct), medium (≤2), wide (≤3);
  gain profile (3): flat, 1/√(i+1), sin^0.5 arch. All decisions integer → the recipe is
  bit-exact reproducible for a given seed on every platform (no floats in the PRNG path).
* **The R button = the seed step.** The UI button (and any host-bound control) performs
  `seed → (seed+1) mod 4096` (and switches mode to 14 if it is not there): every press is
  a NEW random chord, deterministic, automatable, undoable — exactly the requested
  behaviour, without an unparameterised side channel.

### 3.5 The processor integration law (the precedence rules)

* `chordActive()` = `surface_.chordMode >= 0.5`.
* **`applyChordToEngine()`** (audio thread, no allocation): fetch the recipe; for all 16
  voices `setVoiceRatio` + `setVoiceGain`; LAST `setVoices(nActive)` (one normalisation
  step; the activation/deactivation and gain ramps are the motor's existing laws — a
  preset switch is click-free BY CONSTRUCTION, gated by a new core case).
* **`applyManualVoices()`**: the inverse — the manual surface's voice layer re-applied
  (retargetRatios + the 8 gains + mutes + delays + `setVoices(surface_.voices)`), used
  when the chord mode turns OFF (the manual state was mirroring all along; nothing stale).
* **Precedence (documented in the parameter help):** in chord mode the chord layer OWNS
  the voice layer (ratios, gains, count). The GLOBAL layer stays live: Pitch (the chord
  transposes with the global pitch — `globalRatio` is inside the recipe application),
  Feedback, Mix, Bypass, Stereo Width, the Low End section: all live. The manual voice
  parameters (6..37, Voices, Spread) keep mirroring into the surface and take effect the
  moment the chord mode returns to Off.
* `retargetRatios()` (the Pitch/Spread change path, which clears per-voice overrides by
  the core contract) ends with `if (chordActive()) applyChordToEngine();` — a Pitch move
  in chord mode re-derives the recipe on the new global ratio (the glide law smooths it).
* `applyFullSurface()` (restore/activate) gains the same final clause — the canonical
  application order extends by exactly one rule: chord mode wins the voice layer.
* **The Off gate:** mode = 0 → none of the above paths call the engine; the surface's two
  new fields are inert doubles. The pre-R42 matrices (core 150, wrapper, coexistence) are
  untouched by construction.

### 3.6 The UI (the CHORD panel + the R button)

A new panel between Low End and the Voice panel (`frame(16, 256, 752, 96)` — the Voice,
Telemetry and Footer panels shift down by 104 px; the view grows 784×520 → 784×624):
* the mode name field (the 14-value cycler, the R38 solo-cycler interaction pattern:
  click to step, the value drawn in the panel), 
* the seed value field (drag-adjustable, the R35 range-field pattern; only meaningful in
  Random mode),
* **the R button**: a drawn push-button; a press performs the §3.4 R-button law through
  beginEdit/performEdit/endEdit (the host-legal path — the same as every other control);
  the button highlights in Random mode.
* The golden frame re-pin (0xad367e7b63b86c71 → new) is the designed, documented
  consequence (the R40 pin-lineage law: an identity-visible UI change re-pins with the
  reason recorded).

### 3.7 The factory preset pack (the "nagyobb preset pack")

* Format: **.vstpreset files** (the SDK's documented preset-file format: header + the
  component/controller chunks carrying our exact `'OVR1'` v6 blob) — generated by a small
  build-time tool from hand-tuned full Surfaces, shipped in the bundle's
  `Contents/Resources/Presets/PitchLab/` and in the delivery zip's `PresetPack/` folder.
* The pack (18 programs): the 13 chord presets as full instruments (each with its musical
  pitch/mix/width/low-end voicing), `Random Cloud` (mode 14, seed 1977), and 4
  combination programs: `Deep Powerchord` (mode 1 + sub), `Wide Cathedrals` (mode 2 +
  width 0.7 + feedback 0.3), `Subharmonic Bass Stack` (mode 10 + sub + harmonics),
  `Bell Shimmer` (mode 11 + pitch +7 + feedback 0.35).
* Every preset restores on the v6 blob; every preset's OFF-mode siblings (the same file
  with mode 0) verify the pack's bit-exactness against the manual surface (a pack gate).

### 3.8 Identity (the R40 law)

Build tag `R42`, `kPluginVersion 1.4.0 → 1.5.0`, core `16.6.1 → 16.7.0`, the per-round
FUID mint (`tools/mint_round_fuids.sh R42`), the bundle `PitchLab_Lagrange6_Balanced_R42.vst3`,
the UI header tag rolls (golden re-pin), moduleinfo + the wrapper identity case re-tagged.

## 4. THE GATE PLAN (the round is green when all hold)

| gate | leg | law |
|---|---|---|
| core suite 150 → ~157 | Release + ASan/UBSan | the 13 preset recipe laws (nActive/semi/gain domains, the per-preset structure invariants), the random determinism (seed → bit-identical recipe; 64-seed diversity), the wide-ratio law (the 16th harmonic lands: the DFT line-probe pattern), 16-voice lockstep hash, the spread-table extension (rows 9..16 live; rows 1..8 bit-unchanged), the chord-switch click law |
| wrapper suite 23 → ~26 | in-process | the id 50/51 metadata + conversions + defaults; the v6 blob round-trip; the v5 (and older) blob read → chord-inert; **chord-off bit-exactness** (default surface: zero engine calls from the chord layer, lockstep audio bit-identical to the R41 law); the chord apply law through the real processor (the telemetry voice frames carry the recipe) |
| module integration 19/19 | the shipped .so | the bundle located through the R42 header name |
| UI suite 13/13 | Xvfb | incl. the golden re-pin and the new panel's hit-testing (the R button law: two performEdits in one gesture when entering Random from a preset) |
| validator 47/47 | Steinberg | unchanged surface laws + the two new parameters |
| coexistence probe | R41 vs R42 real bundles | default lockstep BIT-IDENTICAL (the Off gate, measured); the chord layers each pinned on their own module |
| CPU record | the R24 bench law | FullRate 96k 16v vs 8v measured, documented |

## 5. WHAT THIS ROUND DELIBERATELY DOES NOT DO (recorded for R43/R44)

* No dynamic layer: Shepard-tone gain automation, chord drift, per-voice pan — R43
  (ids 52+; the gain-ramp infrastructure is already in the motor, the R42 recipe
  application warms the exact path they will ride).
* No morphing: A/B/C recipe matrices, a continuous Morph parameter — R44 (state v7).
* No manual-voice surface extension (params for voices 9..16): recorded as the R43+
  decision point §3.1.
* No IUnitInfo program-list interface (the host-combo factory list): the .vstpreset
  pack serves every host today with zero interface risk; the program-list is an R43+
  option if the user wants the in-plugin preset menu.
