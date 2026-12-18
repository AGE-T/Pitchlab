# PITCHLAB ROUND58 FINDINGS — THE LOAD GOVERNANCE + THE UI/UX REDESIGN

**Round:** R58 — the general admission law (the owner's stutter report's fix) + the UI/UX redesign + the R58 identity roll.
**Branch:** `r58-load-and-ui` (cut from `origin/r57-engine-voice-wip` @ `e85dad7b`, the R57 closure).
**The owner's directive (verbatim):** "A fenti beállítások mellett akadozik a hang. Ha a master kapcsoló be van kapcsolva, akkor minden motor akad, amin nem a legrand. A UI-t is jó lenne újra gondoloni, most nem annyira jól érthető. pl. nem egyértelmű mikor melyik motor van bekapcsolva, azoknál hol állítom a pitch értékekeket. Szeretném, ha a ui/ux alaposan át lenne tervezve. R57" + "Ez már legyen r58, ne keveredjenek."

## 1. THE DIAGNOSIS (measured — the round's own instrument, NOT a guess)

The user-state probe (`cli/r58_user_state_probe.cpp` — the owner's reported configuration driven verbatim: 16 configured instances, the VOICES parameter ladder, realtime lane, wall-clock-paced 512-frame blocks), run on the 2-core sandbox:

- **VOICES=1 (the screenshot's exact state): CLEAN** — 100% wet, 0 dry frames, RTF 0.045. The kernel at that state is not the problem on this class.
- **THE 96 k COLLAPSE (the smoking gun):** pv.classic, 16 active voices at 96 k: **wet 16.0%, 84% dry-fallback, 7,740,702 dry voice-frames, 1170 starvation events, RTF 1.018** — the single pool thread saturates and the engine layer disintegrates; the realtime lane's dry fallback IS the audible stutter ("akad").
- The pv-family seam band at 4+ active voices (48 k): 672–2352 dry frames, 1–6 starvation events — the R53-recorded deterministic hand-over residual (see §5).
- **THE PERCEPTION LAW (why the owner hears it NOW):** the R57 ENGINE-VOICE mode UNMASKS the dry fallback — the muted core no longer renders the same voice alongside, so every fallback band pops out as a pitch drop; in the additive chain the core's wet masked exactly these bands. The stutter was always the dry-fallback law; the mode made it audible.
- **THE ROOT CAUSE:** no admission law for the non-WORLD engines — `cfg.instances = kMaxBankVoices` (16) ALWAYS, whatever the machine's cores, the sample rate, or the concurrent load. The R55/R57 admission (measured caps) covered WORLD alone.

## 2. THE FIX — THE GENERAL ADMISSION LAW (the R55/R57 WORLD law generalised)

`voice_bank_host.h/.cpp`:

- **`engineInstanceCap(engineId)` — THE SINGLE DEFINITION** (the wrapper's display, the kernel's prepare clamp, the tests' expectations). WORLD delegates to `worldInstanceCap()` (its own R57 calibrated law); every other engine reads the process-wide admission table.
- **The per-engine calibration drive**: ONE PER ENGINE PER PROCESS at the bank's FIRST prepare (on the activation worker — absorbed by the warm-up): a 1-instance drive (~0.5 s of 220 Hz sine at the session rate, offline, wall-timed) with the bank's OWN preset bag (`bankEngineBag` — buildJob's parameter law lifted verbatim into ONE shared function, so the drive measures the bank's true class) installs the measured cap.
- **`capFromRtf(pool, rtf) = clamp(floor(pool/(rtf×1.44)), 1, 16)`** — the R57 worldCapFromRtf's own formula, the general name (the 1.44× safety factor; the ceiling at the voice count).
- **The static table** (the R51 study's published per-instance rows, the conservative worst) stands when no calibration lands — the drive's failure prints, never silent. An explicit pin (`setEngineInstanceCap`, tests/tools) ALWAYS wins; the drive is SKIPPED under a pin (the determinism contract + the suite's wall-time economy).
- **The kernel's prepare clamps EVERY bank's instance count** to the cap (a voice over the cap stays on bank 0 — the frozen core's path, never a fault; the R55 WORLD kernel law, generalised).

**The measured verdict (the same probe, the admission law in):**

| cell (pv.classic) | BEFORE | AFTER |
|---|---|---|
| 96 k / 16 active | **16% wet, 84% dry, 1170 starve events, RTF 1.02** | **99.7% wet, 0.3% dry, 28 events, RTF 0.79** (cap ≈ 12 admitted of the 16 ask) |
| 96 k / 8 active | 160 dry frames | 1751 dry frames over 6 s (the seam band class; uncapped 16) |
| 48 k / 1 active (the screenshot) | 100% wet | 100% wet (uncapped — the law never binds where the machine carries it) |

The collapse is GONE; the law bites exactly where the machine cannot carry the ask.

## 3. THE UI/UX REDESIGN (the owner's clarity report)

- **THE CHAIN SENTENCE (the BANKS title row)**: one line states WHAT SINGS — `ENGINE-VOICE - <engines> - the PITCH panel is the motors' pitch` (mode ON), `ADDITIVE - the core + <engines> wet layers` (master ON, mode OFF), the R56 subtitle at the default. The "mikor melyik motor van bekapcsolva" answer, at the panel's own title.
- **THE ENGINE NAME'S STATE BINDING** (each bank row): ACCENT while SINGING (master ON + bank ON — audible), DIM while ARMED (bank ON, master closed — settings stand, nothing sounds), faint while OFF. The three visual states answer "which motor is on" at the row's own place.
- **THE LOAD LINE (the panel's bottom row, live)**: `LOAD · <engine> <admitted>/<16> d<dry%> s<starve>` per singing bank — the admission caps made visible (the "no silent fallback" law generalised from WORLD to every capped engine) + the LIVE dry-fallback percent and starvation events (the stutter as a number: the owner's "akadozik a hang" becomes a meter). Data: the new **IMotorLoad vendor interface** (the R56/R57 pattern: `getBankAdmission` + `getMotorLoad`, the 80-parameter surface untouched), fed by the wrapper's 50 ms duty poll (the telemetry deltas).
- **THE PITCH ROW'S DESTINATION ARROW**: `-> MOTOR` in the engine-voice mode / `-> CORE + MOTOR` in the additive chain, drawn at the PITCH knob's own row while any motor sings — the "hol állítom a pitch értékekeket" answer in place (the coherence law's own truth: the SAME PITCH slider and the SAME per-voice TRANSPOSE fields drive the motors).
- **THE MIX ROW'S MOTOR MARK**: `(MOTOR)` beside the 0.00 value in the mode — the R57 macro's effect explained at the value the user sees.
- **THE R58 IDENTITY ROLL** (the header's own law, the R57's recorded leftover closed): `OCTAVOX_BUILD_TAG_STR` "R56"→"R58", the 18 DECLARE_UID constants re-minted (`tools/mint_round_fuids.sh R58`, the deterministic sha256 law), `kPluginVersion` 1.17.0→1.18.0, the dual-nulltest class constants, the golden re-pin `0xe595ada7da2acfd9` (the deliberate layout change of the round).

## 4. THE WRAPPER'S OWN LAWS (the round's pinned cases)

- `engine_admission_law` (the wrapper suite, 65th): the pure capFromRtf rows, the pin override + clamps, the WORLD delegation, the unknown-engine pass-through, and the KERNEL CLAMP itself (a pinned cap of 2 admits exactly 2 instances of the 16 ask — the measured collapse's own regression gate). The suite's binary pins every engine at 16 at startup (the global determinism contract — the R57 world pin's precedent, generalised; the drive is skipped under the pin).
- `chain_states` (the UI suite): the singing/armed/off render states — the frame changes per state, the restore returns the default.

## 5. WHAT IS DELIBERATELY NOT HERE / THE HONEST LEDGER

- **The seam band** (the deterministic hand-over residual): 672 dry frames @48 k/4+ voices, 1751 @96 k/8 — the R53/R54-recorded class. A per-claim production QUANTUM (8×maxBlock — the fairness hypothesis) was implemented, MEASURED (band unchanged, 672), and REVERTED (only measured wins are kept). The band is the round's recorded open item: the next lever is the hand-over's readiness boundary in readWet/readyForMix, not the claim fairness.
- The per-voice base delays/pan/etc. surfaces, the blob v13, the core (16.15.0) and the 7 engines: UNTOUCHED (the RC2b DO-NOT-TOUCH discipline holds).
- The WORLD voices over the admitted cap still fall back to the frozen core (inaudible in engine-voice mode — the N/16 banner's own honest trade, the directive's recorded rejection of silent cap-lifting).
- The 96k WORLD envelope, the unison-share refinement, the kernel-level 360-frame observation, the MPL-2.0 decision: still the recorded open items.

## 6. THE VERIFICATION (this machine, this round)

- The user-state probe (the instrument + the evidence): `octavox-work/r58/verification/user_state_probe_48k.txt` + `user_state_probe_96k.txt`.
- Core suite 177/177; wrapper 65/65 (64 + `engine_admission_law`); UI 19 passed + 1 skip (the golden re-pin `0xe595ada7da2acfd9` + `chain_states`); module integration 19/19 (the R58-tagged moduleinfo, CID `A6A9B312…`); the SDK validator 47/47 (the module post-build).
- The CI (the three legs) verifies the round end-to-end on the push.
