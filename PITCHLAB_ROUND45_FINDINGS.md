# PITCHLAB ROUND 45 — FINDINGS (the design protocol of the round)

**The user's two reports:** (1) crackle in the deep voice at transport
start ("not the CPU limit, we broke something in the processing");
(2) "preset handling nowhere to be seen."

## Finding 1 — measure the REAL bundles before theorizing

The A/B probe (params pushed ONCE at block 0, DAW-realistic — NOT the
coexistence probes' every-block push, which resets dynSamplePos_ and
freezes the dynamic layer at home) localized the regression in ONE
evening: the choir modes (S4 Deep Powerchord: R44 17-19 spikes vs R43 0),
block-size independent, all inside the first 180 ms. The sub, the duck,
the harmonics were exonerated by bisection ("mode 1 alone" carried the
same 19). The spectral modes were bit-identical — the crackle was NOT in
the R44 chord layer at all.

## Finding 2 — the defect was latent since R15; R44 made it audible

The engine's engaged voices structurally need base + 2S of ring history
(the B tap at base + frac*S + S is a WEIGHTED read mid-phase — the
"deepest WEIGHTED tap is base+S" first guess was WRONG and measurably
so: a base+S gate still popped at the fade-in). During the cold window
the taps sweep the unpushed zero region: gap, blip, unramped restart.
The R42/R43 ladders carried the same pops at 1/n gains (below the
adaptive detector's gate); R44's loud high section (+7..+16 st at
0.5-0.9 gain — the anti-thinness law the user asked for) exposed it.
**Lesson: "we broke it" can mean "we made an old wound audible" — the
fix belongs to the wound, not the bandage.**

## Finding 3 — the three wrong first designs of the gate (all caught)

1. **Block-boundary ramp arming only**: a single giant process() call
   (offline render!) rendered fully SILENT — the gate never re-checked.
   → the per-sample factor in slewGain.
2. **Block-frozen bound**: broke block-size invariance (a core contract;
   the suite's block_size_invariance case caught it). → the bound is
   recomputed from the live per-sample state.
3. **Gate-off must force cold_ = 1**: a shifted voice prepared with
   cfg.ratio != 1 starts at cold_ 0 and would NEVER open with the law
   off (the legacy pins failed). → the reset() init checks the config.

Plus the honest-bound lesson: the window is base + 2*max(S, grain) + 64
with S committable up to 1.5*grain — the identity test's first hand-bound
(2*grain) was 3 samples short of the measured last-diff.

## Finding 4 — the probe's own state discipline (the R43 lesson re-learned)

The coexistence probe's sections must run on FRESH sessions: a session
that has already rendered carries its own motor history, and after a
cold-start-divergent section the two rounds' histories differ FOREVER —
mode 0 "failed" with 96606 differing samples purely from history, while
fresh sessions give 0/144000. The R43 probe recorded this same law; the
R45 probe re-hit it. **Every comparison section gets its own fresh
pair.**

## Finding 5 — the stale ASan evidence of R44

The R45 ASan run caught a real global-buffer-overflow in chordRecipe
(kBellSemi[12] read to 16 slots — the R44 spectral-carrier rewrite
introduced it, gain-0 slots so inaudible but nondeterministic across
builds). The R44 evidence's ASan JSON shows 171/171 — it must predate
the carrier rewrite (the R23 stale-bundle class of gap). **Lesson: the
evidence capture must be the LAST build, and the round's own ASan run is
a delivery gate, not a formality.** The fix: inactive slots carry the
identity semitone 0 (the R42 no-stale-state doctrine).

## Finding 6 — preset handling: one table, two consumers

The 28 factory programs moved to a shared parameter-space table
(octavox_presets.h) consumed by BOTH the .vstpreset pack writer and the
new editor PRESET strip — the shipped files and the UI list can never
drift. The live name matcher compares EVERY parameter (a host-side load
resolves to the name; any hand edit drops to "Custom"). The refactored
pack's 28 payloads are byte-identical to the R44 delivery (only the
round-tagged class id + file prefix changed) — measured.
