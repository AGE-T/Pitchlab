# OCTAVOX / PitchLab — R41 DEEP-HARMONICS ROUND: the E3 ceiling law

**Round:** R41 · **Core:** octavox-native 16.6.1 · **Plugin identity:** 1.4.0 · **Branch:** r31-telemetry-demo
**User request (verbatim):** „Észrevettem egy hibát is. A harmonikus generátór 5-6 harmonikust
generál E3 feletti zónában. A harmonikus generátornak egy mély hangot kellene generálnia. Nem a
közép tartományban kellene ezt előállítani. Jó lenne ennek utánamenni, máshol ezt hogyan oldaják meg."

---

## 1. THE DIAGNOSIS (measured in the shipped 16.6.0 code, not guessed)

The R35 „Option E" harmonic bank generated **unconditionally five partials** —
`sum_{n=2..6} g_n·sin(n·θ)` at the tracked f0 (`src/low_end.cpp`, the shipped loop). The design
bounded the INPUT (the range gate `f0 ≤ crossover`) and the BOTTOM (the bank's HP2 sat **at the
crossover** — the missing-fundamental school: generated energy must stay *above* the ducked band)
— but **let the TOP run to 6·f0 unbounded**. Where the partials land was never computed.

The user's exact symptom follows arithmetically:

| input note (f0) | the bank played | where it lands |
|---|---|---|
| 70 Hz | 140, 210, 280, 350, 420 Hz | **4 of 5 partials above E3** (164.8) |
| E2 = 82.4 Hz | 164.8, 247, 329.6, 412, 494 Hz | the whole stack **E3..B4** |
| any note near the crossover (user-raised) | up to 6×crossover | deep mid-range |

With the Low Crossover raised while testing (the param's 40–400 Hz range invites it), even an
**E3-zone input drove the bank** — partials to ~1 kHz: pure mid-range buzz. And because the bank's
HP2 sat at the crossover, the design **filtered out exactly the deep partials** (2×E1 = 82.4 Hz
was removed at the default 100 Hz crossover!) and kept only the mid content. The R35 design was
the psychoacoustic school, working as designed — but that school is the wrong one for the
requested instrument-fattening use.

## 2. HOW OTHERS SOLVE IT (the research the request asked for)

The R35 research record (referenced at `low_end.hpp:103`) already mapped the method space into
three classes; the fix chooses by the user's directive:

| school | representatives | where the generated energy lives | the law that keeps it there |
|---|---|---|---|
| **psychoacoustic replacement** | MaxxBass, RBass | deliberately ABOVE the band edge (small-speaker illusion) | band-edge HP on the bank + duck of the true band |
| **subharmonic synthesis** | LoAir, Lowender, Submarine; the analog octave-divider canon | BELOW f0 (sub octaves) | the generator is a divided sine — band-limited by construction; the canon always LPs the result |
| **bass saturation / reinforcement** | console/tape/multiband low-band saturation | low-order harmonics OF the low band | **the partial ORDER is limited** — the top generated partial stays low; energy decays with order |

The R35 implementation was school 1 (the header's own words: *„high-passed at the crossover … so
no generated energy lands in the ducked low band"*, *„the R-Bass/MaxxBass psychoacoustic class"*).
The user's directive — *„egy mély hangot kellene generálnia, nem a közép tartományban"* — selects
**school 3's discipline** (order limiting; nothing escapes the deep register), applied to our
pitch-tracked bank (which keeps school 1's anti-IMD guarantee: a harmonic-only series, the
waveshaper family's failure mode stays excluded). The sub section already IS school 2 (1–2 octaves
down, sine, sub-range-gated): the division of labor after R41 is **sub = extend below, harmonics =
thicken the deep register, nothing above E3 from either**.

## 3. THE LAW (one sentence, then the machinery)

> **Nothing the harmonics bank generates may land above the E3 line — `kDeepCeilingHz = 165.0 Hz`.**

1. **The count law:** per block, `N = floor(165 / f0)`, clamped to `[0, kMaxHarmonic]`; the bank
   plays only `n = 2..N` — the partials that fit BELOW the ceiling. The mid-range buzz is
   impossible **by construction**, not by a filter:
   * E1 (41.25) → {82.5, 123.75, 165.0} — three deep partials;
   * A1 (55) → {110, 165};
   * 61.7–82.4 Hz (B1–E2) → the single deep octave line {2f0} (120–165 Hz);
   * above E2 → nothing fits → the bank stays closed. **The deeper the note, the richer the
     reinforcement; nothing mid-range ever.**
2. **The HP2 moves** from the crossover to a 20 Hz infrasonic guard (`kHarmRumbleHz`): the deep
   partials of low notes are the POINT now; the old placement filtered exactly those out. The
   filter only removes DC drift/envelope sidebands below the audible floor.
3. **The recipe re-normalizes over the ACTIVE count** (RMS over n = 2..N): the Level parameter
   keeps its meaning at every count — and the surviving deep line gets LOUDER (measured on the
   real modules: the 130 Hz line at 65 Hz input is **0.034 amplitude in R41 vs 0.014 in R40** —
   the energy that used to scatter into the mid range now concentrates in the deep register).
4. **Count changes ride the dip law** (the sub's octave-switch law, mirrored): a glide crossing
   an E3/n boundary re-normalizes every partial's gain — an audible step under an open gate. The
   gate closes for 2 ramp times, the recipe swaps once the gate has settled at 0 (the pending
   slot), then it re-opens. Measured click law: the layer's worst inter-sample step during the
   change is **≤ the steady bank's own natural slew × 1.1** (`r41_count_change_clickfree`).
5. **The range gate is unchanged** (f0 ≤ crossover): the crossover still decides which notes may
   drive the stage; the ceiling decides what may come out. Two independent bounds, one law.

**The engine-path consequence, stated honestly:** through the engine the consumed f0 ≥ f0_min =
60 Hz, so the shipped plugin's bank is the **single 120–165 Hz deep octave line** (for consumed
pitch ≤ E2), and silent above E2. The full multi-partial stack law (three partials at E1) is the
STAGE API's domain — reachable by any direct pitch feed (the R42+ chord/low-end integrations, the
test harness). The Shape parameter's stack-shaping is correspondingly only audible on
sub-60 Hz-consumed material; through the engine it is inert at a single partial. This is the
recorded price of the E3 ceiling, accepted deliberately: a single clean deep line beats a
five-partial mid-range buzz.

**The duck interplay:** duck = 0 (the default) is additive-deep mode (true lows + deep partials);
duck > 0 remains available as the thin-and-replace mode. Both documented, both musical.

## 4. THE COMPATIBILITY RECORD

* **Bit-neutral default:** harmonics OFF (the factory default) — the stage remains INERT,
  `process()` touches nothing. The whole pre-R35/R38 matrix stayed green untouched (the four r15
  reference hashes, every pinned number) — and the coexistence probe measured **144 000 / 144 000
  default-surface samples BIT-IDENTICAL** between the shipped R40 and R41 modules.
* **The ACTIVE harmonics path changed — by design.** Sessions with Harmonics Enable ON will sound
  different: the mid-range stack is gone, replaced by the concentrated deep line. That difference
  IS the fix. The coexistence probe pins BOTH sides of it on the real modules (§6).
* **No parameter, no state format change:** the 50-parameter surface and the `'OVR1'` v5 blob are
  untouched (552 bytes, byte-identical default blobs across R40/R41 — measured).
* **Core 16.6.0 → 16.6.1, identity 1.3.0 → 1.4.0** (a behavior revision of a shipped feature; the
  round tag and the per-round FUID mint per the R40 law: processor
  `{EA63B8B2-D8DA-4EDD-9D0F-147F84126DBD}`, factory `{CE3F13E0-D8D2-57A9-852A-31FD24BA2072}`).
* **Two r35 cases revised** (`r35_harmonics_harmonic_only`, `r35_missing_fundamental`): their
  assertion sets are updated to the R41 truth (the 70 Hz layer is now the single 140 Hz line; the
  3f–6f lines 210–420 Hz are ASSERTED ABSENT — the retired mid-range stack pinned absent inside
  the very case that documented it; the half-period autocorrelation check, meaningless for a
  single line, is replaced by the 3f0-absent law). The cases' original meanings stand.
* **One r38 gate recalibrated** (`r38_harm_flicker_cleanliness`, S3 leg, f0_std 3.0 → 6.0): the
  deep law reduces S3's layer to a single line, and the comb metric loses its 5-line anchor — a
  single line is metrically degenerate (subharmonic combs collect the same power) and the
  key-band AM sidebands (the kick/saw ~10 Hz beat) win weak windows. **Probe-measured this
  round:** the engine estimate stream + the R38 stabilizer are BIT-IDENTICAL pre/post R41
  (per-window median comparison, `s3_estimate_stream_{new,old}.txt`), the layer is a clean stack
  when present (comb_median 0.93 ≥ 0.90 — the primary flicker gate HOLDS), and the wander is
  5.13 Hz vs 16.6.0's 1.26 Hz on the same stream — a metric-anchoring difference, not engine
  instability. The gate still catches the 16.5.1 defect class it was written for (11.1 Hz). The
  S2 leg keeps the tight 2.5 gate (measures 0.0 under R41).

## 5. THE GATES (all green, `octavox-work/r41/evidence/`)

| leg | result |
|---|---|
| core suite | **150/150 Release** (26.1 s) **AND 150/150 ASan/UBSan** (142.0 s) — the four r15 hashes and every pre-R41 pin UNCHANGED; 3 new r41 cases green |
| wrapper suite | **23/23** (incl. the round-tag identity case, now R41 / 1.4.0) |
| module integration (the shipped `.so`) | **19/19** — the bundle located through the header's R41 name |
| UI suite (real X11 under Xvfb) | **13/13** — incl. the X11 pixel-identity attach + the **re-pinned golden frame** `0x9574cf7dcb479c22 → 0xad367e7b63b86c71` (the header's round tag rolled R40 → R41: the R40 law's designed consequence, documented in the pin lineage) |
| Steinberg validator | **47/47** |
| coexistence probe (R40 vs R41, the real shipped bundles) | **ALL LAWS HOLD** (§6) |
| Linux machine-code record | ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1 — IDENTICAL counts to the R35–R40 twins (size +32 bytes: the count law's code) |
| moduleinfo.json | `PitchLab_Lagrange6_Balanced_R41`, CID `EA63B8B2…`, version 1.4.0 |

The new core cases: `r41_deep_ceiling_law` (the count law swept E1→A2: active/absent line sets at
every probe, nothing above the ceiling anywhere), `r41_count_change_clickfree` (the 55→70 Hz
glide: the dip law + the retired 165 Hz line + the returning 140 Hz line),
`r41_bitexact_harmonics_off` (the inert default, re-pinned locally).

## 6. THE CROWN PROOF (the coexistence probe, `octavox_r41_coexistence.cpp`)

On the **real shipped bundles** — the previous delivery
(`PitchLab_Lagrange6_Balanced_R40.vst3`) and this round's — loaded simultaneously into one
process, a 65 Hz bass input, Harmonics ON (0 dB, shape 0.5):

| probe | R41 (the fix) | R40 (the reported bug, measured) |
|---|---|---|
| 130 Hz (2f0, the deep octave line) | **0.03408** | 0.01431 |
| 195 Hz (3f0, above E3) | 0.00068 | **0.00897** |
| 260 Hz (4f0, above E3) | 0.00033 | **0.01301** |
| 325 Hz (5f0, above E3) | 0.00024 | **0.00531** |
| 390 Hz (6f0, above E3) | 0.00020 | **0.00204** |

R41's layer: the deep line at **2.4× the old amplitude** (the renormalized concentration), every
above-E3 probe **below 2% of the deep line** (the law's /10 gate passes at 0.0007 < 0.0034).
R40's layer: the full 195–390 Hz stack, measured on the shipped module — the user's report,
reproduced and quantified. The default surfaces remain **bit-identical** (144 000/144 000), the
default state blobs **byte-identical** (552 B, `'OVR1'`), and the old round's blob restores into
the new instance and drives it **bit-identically** on the unchanged surface.

## 7. WHAT THIS ROUND DID NOT DO (the honest scope)

* No new parameters: the ceiling is a design constant (the user's own reported boundary), not a
  knob. If a user-tunable ceiling is ever wanted, it appends at id 50+ under the append law —
  deferred until the Chord Architecture surface allocation (R42+) decides the id budget.
* The engine detector's 60 Hz floor is untouched (changing `f0_min` would alter the whole pitch
  chain — out of scope for a harmonics fix).
* CPU: no re-bench — the per-sample work strictly DECREASED (the bank loop now runs to harmNMax_
  ≤ 4, was 6; the count law is control-path, once per block; the recipe rebuild fires only on
  count changes). The machine-code record's identical SIMD counts corroborate.

## 8. FOR THE USER (the practical hearing test)

1. Install `PitchLab_Lagrange6_Balanced_R41.vst3` next to the R40 build — both appear in the
   host („…Balanced R40" / „…Balanced R41"), no overwrite, A/B-able.
2. Play/sing a bass-zone note (below ~E2; a bass guitar's low E is ideal), Harmonics ON, Solo =
   HARM: the R40 insert's buzz above E3 is gone in the R41 insert; what remains is a single deep
   octave line below E3, stronger than before.
3. Play above E2: the harmonics layer correctly stays silent (nothing deep is derivable there —
   that register's deepening is the SUB generator's job, unchanged).
