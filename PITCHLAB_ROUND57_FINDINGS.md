# PITCHLAB ROUND57 FINDINGS — THE ENGINE-VOICE MODE (the owner's switch)

**Round:** R57 — the ENGINE-VOICE mode + the pan audit fixes + the WORLD admission calibration.
**Branch:** `r57-engine-voice-wip` (cut from `r56-surface-closure-wip` @ `699df7b3`).
**The owner's directive (verbatim):** "a 7 modell... nem a magot váltotta ki — hanem egy 4 bankos additív WET réteget alkot. Ezt akkor rosszul definiáltam. Itt az kellene, hogy a 16 hang, ha tud ilyet mindegyik modell, akkor úgy kellene kinézzen a lánc, hogy: mondjuk PV Classic + 16 voice. Tehát a 16 voice az egyes motorokon szólana. Az tetszik, hogy ez tud additív lenni, de szeretném, ha lenne egy egyértelmű kapcsoló ahol a lánc a fenti példával fut." + "World módban ne legyen silent fallback, ameddig felhúzható, addig menjen. Aztán korlátozás." + "menjen!"

## 1. WHAT WAS ASKED, WHAT IT REALLY WAS (the audit's finding)

The R56 state was NEVER "the engines failed to replace the core" — the engines were correctly additive (the neutrality law). What was missing for the owner's mental model was ONE THING: **a switch that mutes the core's wet so the chain reads `dry + ENGINE × 16 voices`**. The audit (the round's first act) established the exact state: the per-voice surface (ratio/gain/PAN/delay) already drives every bank instance; the pan law applies at the emission (PAN-PONT 2); the core's read suppression at wet=0 is already CPU-quiet and bit-exact on the dry.

## 2. THE ENGINE-VOICE MODE (the delivered switch)

- **The switch**: the BANKS title row's `MOTOR` gate (the MASTER gate's own pattern). Press order = the vendor contract: `IEngineVoiceControl::setMode()` FIRST (the processor remembers the CURRENT WetDry as the OFF macro's restore value — the surface still carries the pre-mode value), THEN the parameter macro through the host-legal gesture path (`WetDry → 0`). OFF restores the remembered value.
- **The chain when ON**: input → dry (latency-aligned, bit-exact) + THE BANKS' WET (the per-voice surface on the selected engine, the emission's equal-power pan) → low-end → stereo width → out. The core's 16 Lagrange6 voices are muted (wet=0; the R19-e read suppression: the core's reads die, CPU-quiet; the dry path untouched).
- **The additive character SURVIVES as the blend**: pulling the WetDry knob back up re-blends the core voices under the engine voices — the mode is a macro-state, not a bypass of the engines.
- **The coherence law (pinned)**: the mode flag carries NO audio path of its own — the mode-ON render is BIT-IDENTICAL to the same bank surface with WetDry=0 set by hand (`engine_voice_coherence_law`); a flag set without the macro is inert.
- **The banner**: the title row's subtitle becomes `ENGINE-VOICE · <the enabled banks' engine names> · WORLD N/16 (machine cap)` when ON — the visible chain statement.

## 3. THE PAN AUDIT (the owner's "a pannolás nekem úgy tűnik nem működik")

**The verdict: the wiring is NOT broken.** Two real causes, both fixed this round:

1. **The Spread gate (the most likely report class, R47 since):** the effective deviation is `|pan| × Spread` and the whole layer is gated by `panActive() = Spread > 0 && stereo` — at the default (Spread 0) every PAN knob is BIT-DEAD, and the UI gave no indication. **The R57 fix (UI-level, the law untouched):** the FIRST touch of a PAN knob auto-arms the Spread (a discreteEdit to 0.25 before the drag — the ChordRandom two-gesture precedent) + the pan bars/letters DIM while dead. The law itself is unchanged: Spread 0 still collapses every placed voice to center (the pinned wrapper case stands).
2. **The R52 bank-mirror staleness (a real code defect since R52):** in manual mode, the PAN/Spread/gain/mute/delay handlers updated ONLY the core (`applyManualGains()` = `pushVoiceGains`); the active banks' `gainL/gainR` surface stayed stale (the banks rendered the pre-edit, unpanned gains) until a transition re-pushed. Untested until now. **The R57 fix:** `applyManualGains()` now also pushes the banks (`banksPushManual()` — idempotent at unchanged values, the delay push cache-gated, the R43 spectral-neutrality class). **The regression gate:** `bank_pan_live_law` — a mid-render pan flip INVERTS the bank wet's L/R balance within the next blocks (measured: −0.099 dB → +0.216 dB).

## 4. THE WORLD ADMISSION CALIBRATION (the owner's directive)

- **The directive locked:** no silent fallback; as far as the machine can raise it, it goes; then the cap — visibly.
- **The delivered law:** `calibrateWorldAdmission(rate)` runs ONCE PER PROCESS at `setupProcessing` (main thread, before audio — the same class as WORLD's own declared latency): a 1-instance WORLD drive (~0.25 s of 220 Hz sine, offline, wall-timed) measures THIS machine's RTF; `worldCapFromRtf(pool, rtf) = clamp(floor(pool / (rtf × 1.44)), 1, 16)` — the R55 law's own 1.44× safety factor, the ceiling now THE VOICE COUNT (16; the static table's 6 was the pre-measurement bound — the §11.2 amendment, honestly recorded). The static table remains the law when no calibration lands (an unsupported rate, a drive failure — the reason printed, never silent).
- **The pin wins:** `setWorldInstanceCap(n)` (tests/tools) always overrides the calibration — the determinism contract. `worldInstanceCap()` stays THE single definition (the wrapper's baked `cfg.instances`, the kernel's prepare clamp, the banner, the tests' expectations all read it).
- **The banner's N/16** (the "no silent fallback" display): `getWorldAdmission()` serves the admitted/requested pair; the view renders `WORLD N/16 (machine cap)` when a WORLD bank is enabled.
- **The measured row on THIS machine (the honest record):** RTF 0.463 → cap 1 (the 2-core sandbox class — consistent with the static table's row; the CI's 4-vCPU runner measures its own, the R55 pattern).
- **The pure law pinned:** `world_admission_calibration_law` — the R55 table's rows reproduce through `worldCapFromRtf` at the reference RTF 0.416 (1/3/5/6 at pool 1/2/3/4); a fast machine's cap EXCEEDS the old 6 (`worldCapFromRtf(12, 0.416) == 16` — the directive's law); the defensive floor 1.

## 5. THE BLOB v13 (the state section)

Version 12 → 13 appends the ENGINE-VOICE section (2 doubles: the mode flag 0/1 + the remembered pre-mode WetDry). Every v1..v12 blob restores with the pair at {0, 1} (mode OFF — the default-neutrality law, the bag's own precedent: a restored pre-R57 session is bit-identical to a pre-R57 build). A restored mode-ON session comes back exactly as saved (the surface's WetDry carries the macro's own 0; the OFF macro restores the remembered value from the same section). The v13 blob is the 1,128-byte layout (the v12 1,112 + 16).

## 6. WHAT IS DELIBERATELY NOT HERE

- The core (frozen, RC2b DO-NOT-TOUCH) and the 7 engines are UNTOUCHED — every R57 law lives in the wrapper (the interface, the processor's orchestration, the view) or the bank host's admission law. The one engine-level drive in the round is the CALIBRATION harness (a measurement, a new consumer of the engines — zero engine edits).
- The parameter count stays 80 (the R52 iron rule 3): the mode rides the vendor interface + the blob, never the host params.
- The neutrality law unchanged: bankMix=0 still folds every engine to the bank-less default bit-exactly; the auto-arm is a UI macro (the law at Spread 0 is pinned unchanged).
- The 96k WORLD envelope, the unison-share refinement, the kernel-level 360-frame observation, the MPL-2.0 decision: still the recorded open items (the honest ledgers of the prior rounds).
- The WORLD voices over the admitted cap still fall back to the frozen core (the R55 kernel law — "never a fault"); in engine-voice mode with the core muted they are inaudible — the N/16 banner is the honest display of exactly that trade (the alternative — silent-cap-lifting — is the directive's own rejection).

## 7. THE VERIFICATION (this machine, this round)

- Wrapper suite: **64/64** (60 + the four new: `engine_voice_coherence_law`, `engine_voice_blob_v13_law`, `bank_pan_live_law`, `world_admission_calibration_law`).
- UI suite: 18 passed + 1 skip (the golden re-pin `0x7a060887e408f4bd` — the MOTOR switch + the pan dimming + the R57 round tag; the deliberate layout change of the round).
- Module integration: 19/19. SDK validator: 47/47. Core suite: (the push record below).
- The CI (the three legs) verifies the round end-to-end on the push.
