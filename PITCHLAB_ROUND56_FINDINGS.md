# PITCHLAB ROUND 56 — THE SURFACE CLOSURE (findings + decision record)

**Round:** R56 · **Branch:** `r56-surface-closure-wip` (from `r31-telemetry-demo` @ `17548d3f`, the R55 closure)
**Scope (the §11 plan's R56 row, the line's FINAL round):** the surface closure — the generated bank panels in the choir editor (the collector's descriptor-driven pattern) · the preset pack (curated bank recipes) · the coexistence probe's backend-neutrality law · the web delivery.
**State:** exteng 7 engines · **blob v12** (the BANK BAG section — the parameter surface UNCHANGED at 80, the R52 iron rule 3 intact) · plugin **1.17.0** · bundle `PitchLab_Lagrange6_Balanced_R56` · FUIDs re-minted (R56) · core 16.15.0 (no core change) · preset pack 37 (32 + the five recipes).

---

## 0. THE DELIVERED VERDICT (this 2-core sandbox class, 1 pool thread)

| suite | verdict |
|---|---|
| octavox_tests (core) | **177/177** Release (the R56 kernel additions re-verified) |
| wrapper tests | **60/60** (the R56 five: the bag blob chain, the bag surface + swap, the backend-neutrality, the WORLD bag axes, the preset pack bag) |
| module integration | **19/19** on `PitchLab_Lagrange6_Balanced_R56.vst3` (the 784x952 re-pin) |
| UI tests | **19/19** under real X11 (the golden re-pin `0x7fe2b11bade0974d`, the BANKS panel's deliberate layout change) |
| SDK validator | **47/47** |
| dual nulltest | **PASS** (the R56 FUID pair: Lagrange6 `{EB753197-…}` vs ObsKernel6 `{E39884A9-…}`) |
| **the R56 coexistence probe** | **ALL LAWS HOLD (47 checks)** — incl. **[6] THE BACKEND-NEUTRALITY LAW**: every engine choice (all seven) at mix 0 renders bit-identically to the R49 module's default (0/144000, engine by engine) |
| preset pack | 37/37 written (the five curated bank recipes baked with their bag edits) |

## 1. THE BANK BAG (the round's core law)

The per-engine configuration knobs are NOT host parameters (the R52 surface law: the param schema landed ids 67..79 in ONE step and only the ENGINE-CHOICE domain ever appends). R56 surfaces them as the **BANK BAG**: a fixed canonical coordinate space — **10 slots** (`BagKey`: excursion, crossfade, FFT size, hop, envelope, timepitch mode, timepitch window, signalsmith preset, WORLD F0 method, WORLD formant) — one value array per bank, carried by the **blob v12 section** (4 banks × 10 doubles appended; every v1..v11 blob restores with the canonical defaults), edited through a **vendor interface** (`IBagSurface`, the R29 IPitchTelemetry pattern — `queryInterface` next to the base chain), and driven by the editor's generated panels (§2).

**The canonical defaults are EXACTLY the R55 preset-baked constants** — the default-neutrality law: the default bag reproduces the R55 configuration bit-exactly at every engine choice (the blob chain law pins it on both sides of the version line: a v11-shaped blob restores with the whole bag at defaults, the wrapper test's cut-blob case).

**The descriptor table** (`octavox_bank_bag.h`) is the wrapper-side single source: the per-engine field lists (domains, quantisation grids, choices, display names), the value laws (clamp/quantise/cycle), the hop constraint (the registry's constrainKey pattern, product-side: clamp DOWN into H ≤ N/2), and the per-engine short display names. Every consumer is GENERATED from the table — the editor's panel rows, the matcher, the preset pack's recipes, the blob sanitiser — **no component holds engine-parameter membership knowledge** (the collector's descriptor-driven pattern, delivered).

## 2. THE GENERATED BANK PANELS (the collector's pattern, in the choir editor)

The view grew **784x776 → 784x952**: the BANKS panel (176 px) sits between the CHORD panel (the voice layer's macro) and the Voice panel. The title row: the panel title + the **MASTER** gate (the single neutrality toggle). Four bank rows (B1..B4), each: the enable toggle, the **engine cycler** (the registry's stable 0..6 domain, wrapping), the wet **MIX** bar, and the **GENERATED bag fields** of the row's selected engine — the rows iterate the engine's field table: a Choice field cycles on every click (the discrete-control law — never a double-click reset), a Real field drags at the generic sensitivity law ((max−min)/150 per px), the double-click resets to the canonical default. One code path for every engine; the hit-testing, the drag/cycle protocol and the rendering are generic field machinery. The panel's own hit protocol and the matcher's bag law are pinned by the two new UI cases (`bank_panel`, `bank_bag_fields`).

The **golden re-pin** (`0x7fe2b11bade0974d`): the layout change + the R56 round tag in the header — the deliberate re-pin of the round (the R43/R47/R49 pattern; the VLM visual check of the round's screenshots verified the panel: the four rows, the values, no overlaps).

## 3. THE BAG SURFACE + THE CONFIG EPOCH (the swap machinery, reused)

A bag edit bumps the bank's **config epoch**; the swap detection compares it with the active host's adopted epoch — **a bag edit is a config swap at the same engine index**, delivered through the R53 retire/fade/adopt machinery unchanged (the engine swap and the bag swap take the SAME construction path: the duty timer reads the live bag under the writer lock). The wrapper test pins it end-to-end: the **pv.classic mid-render FFT edit** (2048 → 4096) — the epoch bumps, the duty constructs, the retire/fade/adopt lands, and the plugin's **live L report follows mid-stream (10,848 → 12,896 @ this drive's 4096-declared setup)**, the post-edit region's wet differs (the FFT resolution axis is LIVE through the swap: 14k+ diffs) while the pre-edit region stays bit-identical (the swap never disturbs the past), and a fresh pair of the edited drive renders bit-identically.

**The live-bag seqlock**: the audio thread's initial-activation path reads the LIVE bag (not a stale snapshot) through a seqlock (the writer pair under the writer mutex, the reader wait-free with a bounded retry) — a bag edited before the first activation reaches the FIRST host construction (the pre-set law: the varispeed envelope 12 st pre-set → the live Λ 9,696 immediately; the wrapper test's (a) — the tight-preset axis live: 12 st = one octave = envMax 2.0, Λ ceil((2−1)·9600)+96 = 9,696 = 0.2 s vs the ±48 st default's 3.0 s).

## 4. THE PRESET PACK (the curated bank recipes)

Five new programs (the pack 32 → 37), each driving bank 0 with the master on (the frozen core sings underneath, the external engine's wet blended on top — the choir philosophy):

| program | engine | the bag axis |
|---|---|---|
| **World Bank Harvest** | world (6) | F0 = **Harvest** (the accurate axis) |
| **World Formant Warp** | world (6) | formant **1.30** (the FD warp's sibling) |
| **Character FD Choir** | timepitch (4) | mode = **pitch_formant** (the FD axis — the R54 FD-identity's own foundation) |
| **TimePitch Fixed** | timepitch (4) | mode = **fixed** (the OLA wet-grid axis) |
| **Tight Varispeed** | varispeed (3) | envelope **12 st** (Λ 3.0 s → 0.2 s: the reach-for-latency trade, the R53 note's own axis) |

The `FactoryPreset` table gained the bag edits (`PresetBagEdit`); `applyFactoryPresetFull` applies both spaces (the pack's law on both: an unlisted parameter keeps its default, an unlisted bag slot its canonical default); the pack writer bakes the recipes into the v12 blob; the UI's preset strip applies the bag edits through the vendor surface, and **the matcher compares the bag too** — a hand tweak on ANY canonical slot (even one the bank's engine never reads) drops the strip to "Custom" (the honest matcher law, pinned by the UI case).

## 5. THE BACKEND-NEUTRALITY LAW (the probe's crown, the plan's own wording)

**The law**: for EVERY engine selector choice (all seven), with the bank enabled and the MIX at 0, the R56 module renders **bit-identically to the R49 module's default** — 0/144000, engine by engine, across the version line. The surface is neutral to the backend through the mix gate: no engine selection ever disturbs the frozen core's output. In the same probe section, the wrapper test's generic loop pins the same law in-process (every engine at mix 0 folds back to the default bit-exactly). This is the surface closure's own coherence statement — the §11 plan's "full-surface coherence" row, delivered as a checkable law.

The probe (47 checks total): the side-by-side load, the append law (67 → 80 — the bag rides the state section, never the param count), the default-surface lockstep (0/144000 — the default bag = the R55 constants), the bank wet live + deterministic, the gates (mix 0 / master 0), the WORLD bank section, the v10 → v12 state chain (an R49 blob restores into R56 with the whole bag at defaults; the restored session drives both rounds bit-identically), and the new backend-neutrality law.

## 6. THE HONEST LEDGER

- **The deep-axes' offline-wait ledger (recorded, not a defect)**: a mid-render bag edit on the deep-Λ geometries is wait-heavy in the OFFLINE lane — the varispeed envelope edit realigns the emission L mid-stream (144,096 → 9,696) and the re-based reads wait (measured ~0.3 s/block); the vardelay excursion 0.10 → 0.30 tightens the production window similarly (~2.5 s/block measured on the loaded sandbox). Both are the two-lane determinism law's own cost (the bounded waits by design — the R53 deferral law's class); the laws themselves are pinned on the FAST observables (the pre-set Λ law; the pv FFT swap; the wrapper suite). A preset user on a deep-Λ axis should prefer the PRE-SET path (the state restore / the program load) or accept the realignment's wait. The wrapper test records the class in its (c) note.
- **The kernel-level 360-frame probe observation STAYS OPEN** (carried from R55's ledger onto this round's instrument list, as the R55 closure directed): the psync feed's frontier-timed split determinism under synthetic protocol load — kernel level only, not reproduced by the wrapper's own protocol (70/70 loaded wrapper runs clean at R55); no delivery blocker; the instrument for it belongs to the kernel-line's next investigation.
- **The tight varispeed's envelope reach**: 12 st caps the runtime curve at 2.0 (±12 st reach) — the recipe trades the ±48 st reach for the 0.2 s Λ. The preset is a deliberate, honest trade (the PDC hosts compensate the latency; the curve domain is the recorded scoping decision).
- **The WORLD formant axis does not move Λ** (both headroom constants are the engine's own 80 ms law — the collector's measured record); the F0 axis (DIO/Harvest) does not either. Only the varispeed envelope and the pv FFT/hop axes move the latency — the L report follows them live through the swap.
- **The engines stay verbatim** throughout: every R56 law lives in the wrapper (the bag schema, the interface, the panel, the matcher, the pack writer), the kernel (the BankConfig bag field, the formant plumbing), or the build wiring — the collector's engines were NOT edited (the one registry append excepted — no, not even that this round: the registry is untouched; the R55 subset stands).
- **The float doctrine untouched** (the R54 gates stand); Bungee still NOT CARRIED (the MPL-2.0 gate open — the standing decision); granular not carried (the R54 standing disposition).

## 7. WHAT IS DELIBERATELY NOT HERE

The §11 plan's round table is COMPLETE (R52 seam/pool → R53 spectral → R54 character → R55 deep → R56 surface closure): the bank line's scope — the kernel, the engines, the surface — is closed. The remaining recorded open items (the kernel-level 360-frame observation, the MPL-2.0 decision, the 96k WORLD envelope, the unison-share refinement) live in the honest ledgers of the rounds' findings — each with its own record of what it would take.

The line's NEXT decisions are the owner's: the closed rounds' recorded open items, or new directions on the delivered surface.
