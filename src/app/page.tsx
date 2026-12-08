// R45 (current round): THE COLD-START GATE + THE PRESET STRIP — the user's
// two reports of the round answered with measured root causes: (1)
// "Valami pattogás hallható most a -24 félhangos hangban. Nem a cpu limit
// okozza, valamit eltörtünk a feldolgozásban." — an A/B probe on the REAL
// R43/R44 bundles (params pushed ONCE at block 0, DAW-realistic) localized
// the crackle to the CHOIR presets (Deep Powerchord: R44 17-19 spikes vs
// R43 0, block-size independent, all in the first 180 ms; the sub/duck
// exonerated by bisection; the spectral modes bit-identical) — a LATENT
// engine defect since R15: an engaged voice's dual taps read the ring up
// to base+2S deep (the B tap at base+frac*S+S is a WEIGHTED read
// mid-phase) and during the cold window sweep the unpushed zero region:
// gap, blip, UNRAMPED restart (the +12 st singer: silent to 40 ms, blip,
// 14 ms gap, a 0.06-amplitude restart at 88 ms; the spikes scale with the
// shift: +48 st -> 44; the R42/R43 ladders carried them below audibility
// at 1/n gains — R44's loud high section made them audible). THE FIX:
// Config::cold_start_gate (default ON) — a per-sample output factor (0 =
// held, 1 = open; x*1.0 BIT-NEUTRAL) holding an engaged voice silent
// until stream_pos covers max(base, base_old) + 2*max(S, grain) + 64,
// then the 15 ms gain ramp opens it; parked unity voices are EXEMPT (the
// default surface bit-identical, 0/144000 on the real bundles); past the
// window every render is BIT-IDENTICAL to the ungated law (the gate never
// touches the voice state); the bound is recomputed PER SAMPLE (block
// invariance + single-giant-call offline renders both hold — two wrong
// first designs caught by the suite). (2) "Preset kezelést sehol nem
// látom." — the PRESET STRIP in the editor (784x656 -> 784x688, every
// panel +32 px, the golden frame re-pinned 0x8cd815cdec01781e ->
// 0x01c048f2373dbc2d): [<] NAME [>] stepping the 28 factory programs from
// ONE shared table (octavox_presets.h — the .vstpreset pack writer and
// the UI consume the same rows; the 28 payloads byte-identical to the
// R44 delivery, measured), the live name resolving from the WHOLE
// parameter surface (a host-side preset load names itself; any hand edit
// drops to "Custom"). The round's own ASan pass also caught the BellCloud
// recipe's out-of-bounds read (kBellSemi[12] read to 16 slots — gain-0
// slots, inaudible but nondeterministic across builds; the R44 ASan
// evidence predated the spectral-carrier rewrite): the inactive slots now
// carry the identity semitone 0. Core 16.9.0 -> 16.10.0, identity 1.7.0
// -> 1.8.0, R45 FUIDs minted ({C83D5D7A-...}); the 4 r15 legacy reference
// hashes UNCHANGED (the legacy config pins the pre-R45 cold-start law),
// the 2 r19-default shifted-config hashes re-pinned (the documented
// cause). Matrix: core 172/172 Release AND ASan/UBSan (the new
// r45_cold_start_gate case: the crackle law, the steady-state
// bit-identity, the unity exemption, the mid-stream neutrality, the
// gate-opens law), wrapper 31/31, module 19/19, UI 14/14 (the new
// preset_strip case), validator 47/47, dual-nulltest PASS, coexistence
// R44 vs R45 ALL LAWS HOLD (the crackle 19 -> 2; the spectral modes
// bit-identical past the window; the default lockstep 0/144000). CPU: the
// choir tick 28.60x realtime (the gate ~0.7%). Delivery:
// PitchLab_R45_ColdStartGate_VST3.zip.

// R44 (current round): THE CHOIR VOICING — the chord system re-voiced as a
// CHOIR on the user's own laws ("Chord rendszerünket finomjtani kellene.
// Nem lenne szabad hagyni, hogy a hangok -24+24 félhang felé menjenek...
// A 16 hang lehet úgy is, hogy egy adott hang ugyanabban a tartományban
// szól, csak vagy időben kissé el van tolva, vagy a pan-ja el van tolva
// kissé. Pl. -3 félhangból szól egyszerre három. Egy 30 ms-el eltolva, egy
// 0ban egy pedig pannolva jobbra vagy balra... Képzeld azt, mintha egy
// énekes kar lenne előtted. Mély hangok, közép, magas hangok a szinpadon.
// Adj magadnak erre időt kérlek, nem egyszerű feladat ez!"): (1) THE
// REGISTER WINDOW [-14, +16] st — the 9 chordal presets + the Random
// generator live inside a 2.5-octave SATB spread around the input (deep
// [-14,-5] / middle [-4,+7] / high [+8,+16] sections) — never the full
// +-24 scale, never the R42 [0,+47] upward ladder (the reported thinness);
// the 4 SPECTRAL modes keep their physical partial series BIT-COMPATIBLE
// (delay 0, the R43 pan grid, the R43 Shepard window — probe-measured
// 0/144000 samples differ on ALL FOUR). (2) THE SECTIONAL DOUBLING: a
// chord tone sung by SEVERAL voices in the SAME register — the section
// LEADER at 0 ms near center (|pan| <= 0.55), the DOUBLERS trailing 8..40
// ms (the Haas region) on the stage sides (|pan| >= 0.4, either
// direction) — the user's example VERBATIM in the Powerchord's middle
// root: 3 singers on ONE pitch, one at 0, one at 30 ms panned left, one
// at 16 ms panned right (core-pinned: the 30 ms lands as 1440+-8 samples
// of REAL audio delay). (3) nActive IS THE MUSIC'S COUNT: the presets
// carry 10..14 singers, the random generator draws 7..16 with the mass at
// 9..12 and only 0.5% full-16 (measured over 4096 seeds). THE RECIPE grew
// into the full stage picture {semi, gain, delayMs, pan, windowCenter};
// the position pan law panGainsPos(pos, spread) rides the SAME IEEE path
// as the R43 index law (the spectral grid reproduces the R43 field
// BIT-EXACTLY, core-pinned); the Shepard window is the RECIPE's own (24 =
// the R43 law bit-exact at the default; 0 = the choir's CENTERED [-24,+24)
// window, full envelope AT the input's pitch — the -3 st voice keeps
// 0.875 env where the R43 window would have folded it to 0.125, measured
// and pinned). NO host parameter changed (kNumParams 55, blob v7 592
// bytes — the choir is the recipe's law, never the surface's). THE
// ROUND'S DEEPEST FINDING: the engine's setVoiceBaseDelay is NOT a no-op
// at an unchanged value (a pending apply re-computes the parking voices'
// park targets from their current fractional phase) — the wrapper now
// CHANGE-GATES the chord delay pushes (chordDelayCache_); the spectral
// neutrality is probe-proven bit-exact. Preset pack 24 -> 28 (Sunday
// Choir, Chamber Choir, Antiphonal Choir, Cathedral Choir). Core 16.8.0
// -> 16.9.0, identity 1.6.0 -> 1.7.0, R44 FUIDs minted ({7AD6AE2F-...}).
// Editor: the recipe census line "N voices - M tones"; the footer identity
// "R44 - FIXED 784x656"; golden re-pin 0x963dd137d244d82a ->
// 0x8cd815cdec01781e (the layout 784x656 unchanged). Matrix: core
// 171/171 Release AND ASan/UBSan (8 new r44 gates), wrapper 31/31 (the
// crown: the processor's choir application BIT-IDENTICAL to the
// hand-driven law, 0/48000), module 19/19, UI 13/13, validator 47/47,
// dual-nulltest PASS, coexistence probe R43 vs R44 ALL LAWS HOLD; CPU:
// the 12-singer choir tick 28.79x realtime. Delivery:
// PitchLab_R44_ChoirVoicing_VST3.zip.

// R43 (current round): CHORD ARCHITECTURE II — the dynamic layer, delivered
// on the accepted plan's second stage (R42 = static, R43 = THIS, R44 =
// morphing): the SHEPARD GLIDE (Chord Motion, id 52, [-1,+1], default 0 =
// off — every recipe voice rides a 4-octave window [0,+48] st with a tent
// envelope; the lattice glides at 48*m*|m| st/s; a voice crossing an edge
// wraps at ZERO envelope, the inaudible Risset crossing — the chord keeps
// its intervals mod 4 octaves forever; on the octave-spaced recipes this
// is the TRUE Shepard-tone illusion), the SEEDED DRIFT (Chord Drift, id
// 53, [0,1], default 0 — per-voice triangle LFOs, periods 21..34 s, the
// periods + phases are integer splitmix64 draws from the CHORD SEED: the
// same seed that fixes the recipe fixes its drift), and the PER-VOICE PAN
// (Chord Pan, id 54, [0,1], default 0 — the voices spread evenly across
// the field on the equal-power-x2 law gainL^2+gainR^2=2 over two pinned
// 129-entry cos tables, carried by the NEW setVoiceGainChannel core API;
// works in BOTH layers, mono ignores it). All three laws are pure
// pinned-constant arithmetic (no libm transcendental at runtime — bit-
// exact on every platform). THE SCHEDULER: the wrapper's per-process()
// block tick applies the moving targets through the SAME one-bit-exact
// ratio path and advances the phase; the motor's own glide (0.9995/sample)
// + gain ramps make the motion CLICK-FREE by construction (worst
// local-outlier step ratio measured 1.12). Same (surface, block sequence)
// -> bit-identical audio (measured on the real module: a fresh instance
// pair renders 0 differing samples). THE SURFACE (append-only): ids
// 52/53/54; kNumParams 52 -> 55; state blob v6 -> v7 (v7 = v6 + 3 plain
// doubles; every v1..v6 blob restores with the dynamic slots at 0/0/0 —
// the default audio is BIT-IDENTICAL to R42, proven 144000/144000 on the
// real bundles). THE PRESET PACK grows 18 -> 24 (six dynamic-layer
// programs: Risset Rise, Falling Cathedral, Ever-Rising Cloud, Drifting
// Cluster, Panoramic Wall, Shepard Bells). Core 16.7.0 -> 16.8.0 (one API
// addition, zero behavior change), identity 1.5.0 -> 1.6.0, R43 FUIDs
// minted ({204236E4-...}). Editor: the CHORD panel's second row
// (MOTION/DRIFT/PAN), 784x624 -> 784x656, golden re-pin
// 0x0a28770ffe17a931 -> 0x963dd137d244d82a. Matrix: core 163/163 Release
// AND ASan/UBSan (7 new r43 gates), wrapper 30/30, module 19/19, UI 13/13,
// validator 47/47, dual-nulltest PASS, coexistence probe R42 vs R43 ALL
// LAWS HOLD; CPU: the full dynamic tick costs 2.3% (mono 16v+dyn 24.38x
// realtime). Delivery: PitchLab_R43_ChordDynamics_VST3.zip.
//
// R43-W (the platform-port follow-up, delivered on the user's request
// "Buildeljünk majd egy friss windows vst3-at is."): the SAME R43 feature
// set cross-built for WINDOWS x64 (the recorded zig 0.13.0 toolchain
// deviation, re-acquired after the sandbox reset) — a genuine PE32+ x86-64
// DLL (712 192 bytes, MS x64 ABI) with the 55-parameter surface, blob v7,
// the IPitchTelemetry vendor interface, the 24-preset pack in the bundle,
// and the Win32 editor layer's FIRST SHIPPED BINARY (user32+gdi32). The
// verification: the fresh Linux twin's FULL matrix (core 163/163 Release
// AND ASan/UBSan, wrapper 30/30, module 19/19, validator 47/47, UI 13/13,
// the R42-vs-R43 coexistence probe ALL LAWS HOLD, preset regeneration
// 24/24 byte-identical) + the Windows module's machine-code + structural
// record (ymm=275 vfmadd=26 cpuid=3 xgetbv=1 — IDENTICAL counts to the
// R32-W record; 119/123 kernel byte-sequences; 12 Windows system DLL
// imports only; the R43 FUID + the telemetry IID found; moduleinfo.json
// byte-identical to the twin's). Delivery:
// PitchLab_R43_ChordDynamics_Windows_x64.zip.

// R42 (previous round): CHORD ARCHITECTURE I — the static layer, delivered
// on the user's requests ("Szeretném kipróbálni 16 hanggal is." + "A chord
// mód egy R gomb megnyomására mindig egy új chordot adjon random." +
// "Ezeket össze kellene rakni egy nagyobb preset packból."): the engine's
// voice capacity opens to SIXTEEN (the wrapper prepares max_voices 16 —
// capacity is plumbing: at chord Off the processing prefix never exceeds
// the manual count, so the default audio is BIT-IDENTICAL to R41, proven
// 144000/144000 on the real bundles), 13 fixed chord presets + the seeded
// RANDOM mode address all 16 slots through the DIRECT motor API (the
// recipe semitones may exceed the manual +-24 st surface: the 16th
// harmonic is +48 st, the 16th subharmonic -48; ONE bit-exact ratio path —
// the same formula as the manual offsets), and the inharmonic families
// carry their exact laws as pinned constants (Harmonic Series 12*log2(n)
// gain 1/n; Subharmonic -12*log2(n) gain 1/sqrt(n) — the R41 acoustic
// recede doctrine; Bell Cloud the uniform-beam stretched-partial law
// 12*log2(((2n+1)/3)^2) — partial 2 at 2.78x, partial 3 at 5.44x, the
// measured 2.76x/5.4x family; Natural Harmonic = the user's original
// 8-voice +36 st table). THE R BUTTON: the seed steps (seed+1) mod 4096
// and the mode switches to Random — every press is a NEW DETERMINISTIC
// chord (splitmix64, integer decisions only: structure family x scale x
// octave dispersion x gain family; every semitone on the integer grid in
// [0, +47 st] — the anti-aliasing domain law); pinned: 128/128 seed steps
// differ, the same seed bit-identical, 256 seeds >= 230 distinct recipes.
// THE SURFACE (append-only): id 50 Chord Mode (0..14, default 0 = Off —
// the chord layer is INERT, bit-neutral), id 51 Chord Seed (0..4095);
// kNumParams 50 -> 52; the state blob rolls v5 -> v6 (v6 = v5 + 2 plain
// doubles; every v1..v5 blob restores with the chord slots at their
// bit-neutral defaults). The spread table extends 8 -> 16 (rows 1..8
// BIT-UNCHANGED — the whole pre-R42 matrix untouched). The editor gained
// the CHORD panel (784x520 -> 784x624; the mode cycler, the seed field,
// the R button, the live recipe voice count; golden re-pin
// 0xad367e7b63b86c71 -> 0x0a28770ffe17a931). THE PRESET PACK: 18
// hand-tuned factory programs as .vstpreset files (the SDK's documented
// format, our 'OVR1' v6 blob as both the component and the controller
// chunk) — the 13 chord presets as full instruments + Random Cloud (seed
// 1977) + 4 combinations (Deep Powerchord, Wide Cathedrals, Subharmonic
// Bass Stack, Bell Shimmer), shipped in the bundle's Resources/Presets +
// the delivery zip's PresetPack. Core 16.6.1 -> 16.7.0, identity 1.4.0 ->
// 1.5.0, FUIDs re-minted per the R40 law (processor
// {873F1EDC-CA01-DD3E-E016-3EB3085A469D}). THE CROWN PROOF
// (vst3/octavox_r42_coexistence.cpp): the real shipped R41 and R42
// bundles loaded side by side — the append law visible (52 vs 50
// parameters, no id renumbered), default lockstep BIT-IDENTICAL, the
// 16-partial Harmonic Series measured on the real module (the 3520 Hz
// partial-16 line = the +48 st wide-ratio law), the R button's seed law
// (seed 7 vs 8: 144000/144000 samples differ; the same seed on a fresh
// pair: bit-identical), and the v6/v5 state chain (the old round's blob
// restores into the new instance, bit-identical lockstep). Matrix: core
// 150 -> 156 Release AND ASan/UBSan (6 new r42 gates), wrapper 23 -> 26,
// module 19/19, UI 13/13 under real X11, validator 47/47, dual-nulltest
// PASS, machine-code record identical SIMD counts to the R35-R41 twins,
// CPU: mono 16v 48k 24.96x realtime / 96k 12.36x (the Balanced build —
// comfortably real-time). Delivery: PitchLab_R42_ChordArchitecture_VST3.zip
// (Linux bundle + the 18-preset pack + report + README + logs + the probe
// output + screenshots).

// R41 (previous round): DEEP HARMONICS — the E3 ceiling law, delivered on
// the user's bug report ("A harmonikus generátór 5-6 harmonikust generál E3
// feletti zónában. A harmonikus generátornak egy mély hangot kellene
// generálnia. Nem a közép tartományban kellene ezt előállítani. Jó lenne
// ennek utánamenni, máshol ezt hogyan oldaják meg."). THE DIAGNOSIS
// (measured in the shipped 16.6.0): the R35 harmonic bank generated five
// partials (n = 2..6) at the tracked pitch UNCONDITIONALLY — a 70 Hz note
// put its stack at 140..420 Hz (four of five partials above E3), an E2
// note at E3..B4 entirely — and the bank's high-pass sat AT the crossover
// (the missing-fundamental school), filtering out exactly the deep
// partials it should have kept. THE RESEARCH (the request's explicit
// ask): three industry classes — psychoacoustic replacement (MaxxBass,
// RBass: harmonics deliberately above the band edge — what we had),
// subharmonic synthesis (LoAir/Lowender/Submarine: below f0 — our SUB
// section), bass saturation (order-limited low harmonics of the low band).
// THE LAW: nothing the bank generates may land above the E3 line
// (kDeepCeilingHz = 165.0 Hz): the partial count is floor(E3/f0) per
// block (E1 -> {82.5, 123.75, 165}; A1 -> {110, 165}; B1..E2 -> the
// single deep octave line; above E2 the bank stays closed — the mid-range
// buzz is impossible BY CONSTRUCTION), the bank's HP2 moves to a 20 Hz
// infrasonic guard, the recipe re-normalizes over the active count (the
// deep line measures 2.4x louder — the energy concentrates), and count
// changes ride a click-free dip (the sub's octave-switch law mirrored).
// Core 16.6.0 -> 16.6.1, identity 1.3.0 -> 1.4.0, FUIDs re-minted per the
// R40 law (processor {EA63B8B2-D8DA-4EDD-9D0F-147F84126DBD}). THE CROWN
// PROOF (vst3/octavox_r41_coexistence.cpp): the real shipped R40 and R41
// bundles loaded side by side, a 65 Hz bass with Harmonics ON — R41's
// layer is the deep 130 Hz line at 0.034 amplitude with every above-E3
// probe below 2% of it; R40's layer carries the full 195..390 Hz stack
// (the reported bug, quantified on the shipped module). Default-surface
// audio BIT-IDENTICAL between the rounds (144000/144000), state blobs
// byte-identical, cross-restorable. Matrix: core 147 -> 150 Release AND
// ASan/UBSan (3 new r41 gates; two r35 cases revised to the new law; one
// r38 S3 gate recalibrated with the probe-measured justification — the
// estimate stream is bit-identical pre/post R41, the wander is a metric
// anchoring difference of the single-line layer, not engine instability),
// wrapper 23/23, module 19/19, UI 13/13 under real X11 (golden re-pin
// 0x9574cf7dcb479c22 -> 0xad367e7b63b86c71 for the round tag), validator
// 47/47, machine-code record identical SIMD counts to the R35-R40 twins.
// Delivery: PitchLab_R41_DeepHarmonics_VST3.zip (Linux bundle + report +
// README + logs + the coexistence probe output + screenshots).

// R40 (previous round): VERSIONED NAMES — the round-tagged plugin identity,
// delivered on the user's request ("PitchLab_Lagrange6_Balanced.vst3 -
// szeretném, ha bevezetnénk egy vst verziózást a névbe. A probléma az, hogy
// mindig felül kell írjam a régit és a vst sem jelenik meg ugyanazzal a
// névvel, nem tudom őket összehasonlítani."). The root cause: the plugin's
// VST3 identity was round-INDEPENDENT — the same bundle folder name (every
// new round OVERWROTE the previous install), the same factory display name
// (the host list cannot tell two rounds apart) and the same processor CLASS
// FUID (the value hosts actually key a plugin by: two builds sharing one
// FUID can never coexist as two plugins — renaming the folder by hand
// changes nothing the host shows). THE LAW: every delivery round is now
// part of the identity, stamped from ONE place (OCTAVOX_BUILD_TAG_STR in
// octavox_build_config.h; CMake parses it FROM the header): the display
// name carries the tag ("PitchLab Harmonizer Lagrange6 Balanced R40"), the
// bundle is PitchLab_Lagrange6_Balanced_R40.vst3 (no round ever overwrites
// a previous one's folder), and the class FUIDs are MINTED PER ROUND
// (tools/mint_round_fuids.sh — the deterministic sha256 law of the R21
// mint, reproduced byte-exactly first, applied to all NINE build variants;
// processor {2463B082-0D3A-BAAD-5CB5-B374A4A5F9BE}). The state blob
// 'OVR1' v5 is round-INDEPENDENT (byte-identical across rounds, proven)
// and the DSP core (16.6.0) + the 50-parameter surface are UNCHANGED —
// plugin identity 1.2.0 -> 1.3.0. THE PROOF (vst3/octavox_r40_
// coexistence.cpp): the delivered R38 bundle and the R40 bundle loaded
// SIMULTANEOUSLY in one process — distinct class FUIDs, names differing
// exactly by the round tag, identical 50-param surface, lockstep audio
// BIT-IDENTICAL (144000/144000 samples — the round changed the identity,
// not the sound), state blobs BYTE-IDENTICAL (552 bytes) + cross-restorable
// (the old round's session drives both engines identically). Suite:
// wrapper 22 -> 23 (identity_round_tag_r40), UI golden re-pin
// 0x6ea5817f05d2f2a9 -> 0x9574cf7dcb479c22 (the editor header's variant
// label gains " R40"). Matrix: core 147/147 Release AND ASan/UBSan (every
// pinned number unchanged), module 19/19, validator 47/47, machine-code
// record identical counts to the R35-R38 twins (ymm=230 vfmadd=11 cpuid=13
// xgetbv=1 X11=1). Delivery: PitchLab_R40_VersionedNames_VST3.zip (Linux
// bundle + report + README + logs + the probe output + screenshots; the
// Windows PE twin built by CI — no Zig toolchain in this environment).

// R38 (previous round): REAL-MATERIAL HARMONICS FIX + THE SOLO LAW —
// delivered on the user's report ("harmonics generátor furcsa
// középtartományos zajt generál. Solozni nem tudom a sub és harmonics
// részt, nem tudom ezeket külön meghallgatni."). The R36 audit was
// validated on synthetic probes; the R38 instrument
// (cli/r38_flicker_probe.cpp) measured the REAL engine-detector stream on
// real-material-class signals and reproduced the symptom end to end: on
// polyphonic/mixed material the raw estimate flickers between candidates
// block-to-block (a 55+82.41 Hz bass fifth: p5/p50/p95 = 66/76/139 Hz; a
// mix: 60..219 Hz) with the confidence crossing the 0.80 gate constantly
// — and the 16.5.1 consumption law turned it into the reported
// "strange mid-range noise" two ways: the linear EMA averaged the flicker
// into in-between pitches + FM smear (the layer only 58.6-73.0 %
// harmonic-comb coherent, the comb f0 wandering up to 11.1 Hz) and every
// confidence-dip re-lock snapped the generator to whichever candidate
// happened to be current. THE FIX (16.6.0, all in the stage): the PITCH
// STABILIZER (a rolling 7-slot median ring over the raw estimates + the
// robust median re-lock seed + a 20-cent deadband with a 60 cents/s creep
// + a 2500 cents/s LOG-domain slew + a target-stability freeze + a
// beyond-band jump confirm-then-snap — a flickering stream can never drag
// the generator to in-between pitches; measured: S3 comb 0.586 -> 0.962,
// comb f0 std 11.12 -> 1.26 Hz; the alternating 60/90 flip parks at the
// in-between 75 Hz -> holds 60.0 EXACTLY), the LAYER AM SMOOTHER (the
// layers ride a 15 ms one-pole copy of the key envelope; the AM
// cross-talk at the missing fundamental -40.9 -> -51.8 dB), and the SOLO
// LAW (Low End Solo 0=off/1=sub/2=harm/3=layers: the dry fades to EXACTLY
// zero with the 5 ms gate-slew; parameter id 49, state blob v5, v1-v4
// sessions stay loadable; the editor's Low End panel gained the SOLO
// cycler — golden re-pin 0x4898ce21e7af3b01 -> 0x6ea5817f05d2f2a9; the
// web audition gained the "Rétegek" mode + the stabilizált-f0 telemetry).
// Suite 143 -> 147 (four r38 gates), every pre-R38 number UNCHANGED.
// Matrix: core 147/147 Release AND ASan/UBSan, wrapper 22/22, module
// 19/19, ui 13/13 under Xvfb, validator 47/47, Linux .so record identical
// to the R35-R37 twins (ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1).
// Delivery: PitchLab_R38_RealMaterial_VST3.zip (the Linux bundle + README
// + the report + logs + the probe + screenshots; the Windows PE twin
// deferred — the Zig toolchain is absent in this environment, documented
// honestly in the report).

import fs from "node:fs";
import path from "node:path";
import { ReportViewer } from "../components/report-viewer";
import { LowEndAudition } from "../components/lowend-audition";

// R37 (current round): HEADROOM SAFETY + THE STATUS ROW + THE AUDITION
// EXPORT — delivered on the user's request ("lehet még bármit javítani a
// programon?"). The R36 audit's two KEPT observations promoted to fixes:
// (F7b) with shape=1 the bank's worst-case peak is ~2.2x the key-band
// envelope — on hot material the ADDED layers pushed the stage output
// past 0 dBFS (measured on the shipped 16.5.1: a settled peak of 2.9765
// = +9.47 dBFS) and clipped downstream. Fixed with a HYBRID auto-headroom
// law on the ADDED layers only (the pass-through is never touched): the
// instantaneous UNITY-NEED per sample, a MIN-HOLD of its deficit as the
// smooth target (instant capture, 150 ms release; down 10 ms / up 300
// ms), and a sample-exact residual clamp. Engagement happens EXACTLY
// when the actual sum would exceed the ceiling — the first design (a
// peak-hold envelope pair) was REJECTED BY OUR OWN TRANSPARENCY GATE
// during the round (it engaged at 0.63 on a render whose sum peaks at
// 0.84 — non-coincident envelope peaks are not signal peaks). On
// clip-free material the gain stays EXACTLY 1.0 (the multiply is
// skipped) — proven bit-identical against the SHIPPED 16.5.1 sources
// (0/48000 differing samples, 4/4 configurations, the cross-version
// probe). Pinned by r37_headroom_safety (the ceiling: settled peak
// exactly 1.000000, the layers survive at RMS 0.312, the gain recovers)
// and r37_safety_transparent (safetyGain() == 1.0 EXACTLY on the
// standard battery). (F7a) the STATUS ROW in the plugin editor: live f0
// (the id-7 law value the stage consumes), the conf reference (id 11,
// deliberately DIM — it carries the state weight, not the stage's raw
// gate input), and the SUB/HARM range-window indicators (green
// in-window / red with the reason / faint off) — "why does nothing
// happen" made visible. The UI suite grew low_end_status (12 -> 13; the
// golden frame re-pinned 0xea44928190814605 -> 0x4898ce21e7af3b01, no
// geometry moved). Plus the AUDITION WAV EXPORT (record what you hear,
// 16-bit stereo, 120 s cap, 0.25 s minimum). The suite: 141 -> 143 with
// every pre-R37 number UNCHANGED. Matrix: core 143/143 Release AND
// ASan/UBSan (the four r15 hashes), wrapper 22/22, module 19/19, ui
// 13/13 under Xvfb, validator 47/47, both machine-code records
// (Linux ymm=230 vfmadd=11 cpuid=13 xgetbv=1 X11=1; Windows
// ymm=275 vfmadd=26 cpuid=3 xgetbv=1, moduleinfo byte-identical twin).
// Delivery: PitchLab_R37_Headroom_VST3.zip (Linux + Windows bundles +
// PDB + README + the report + logs + the probe + screenshots).

// R36 (previous round): THE LOW-END AUDIT + THE AUDITION DELIVERY — delivered
// on the user's request ("Sub és a harmonikus generátor dsp-khez kellene egy
// belehallgatás funkció, hogy kipróbálhatóak, hallgathatóak legyenek önálló
// effektként. Kellene rájuk egy alapos audit is, sajnos van velük valami
// probléma."). The audit found TWO CRITICAL user-audible defects in the R35
// stage plus three moderate ones, all fixed in 16.5.1: (F1) the Goertzel
// re-seed rotated BACKWARDS — the phase estimate was REFLECTED (returned
// Pi - Phi), so the harmonic bank was seeded at an essentially random phase
// per note onset (constructive/destructive against the input's real
// harmonics was a coin flip — the "phasey/inconsistent/hollow" sound);
// (F2) BOTH generated layers HARD-STOPPED in one sample when the tracker's
// confidence hold expired (the output lived inside `if (subStep > 0)` —
// bypassing the gate ramp entirely; a measured 0.105 output step vs the
// 0.0054 input slew = a POP on every confidence dip: note changes,
// transients, vibrato — the most likely direct cause of the report);
// (F3) the re-seed could fire while the gates were mid-slew (~100-105 ms
// dip window); (F4) the raw id-7 pitch estimate was consumed unsmoothed
// (detector jitter became sub/harmonics FM); (F5) the Goertzel history
// stored the LP2-filtered key (the seed carried the filter's ~-60 deg
// rotation). Fixes: the FORWARD rotation, the re-seed deferral until the
// gates settle, the RAW-mid history, the 25 ms block-rate smoothing with a
// re-lock SNAP, and the FLYWHEEL (the oscillators never stall — the gate
// owns the amplitude, never the phase advance). Every fix pinned by a new
// r36 gate (the suite 138 -> 141; the re-seed phase law asserted with a
// convention-CALIBRATED extractor). The R35 matrix stays green end to end
// (core 141/141 Release AND ASan/UBSan incl. the four r15 hashes, wrapper
// 22/22, module 19/19, ui 12/12, validator 47/47; Linux .so record
// IDENTICAL to the R35 twin; the Windows PE32+ record IDENTICAL to
// R32-W..R35-W). PART B (the belehallgatás): the web audition surface — a
// browser-native 1:1 mirror of the FIXED stage (AudioWorklet), with SOLO
// modes to hear each generator AS A STANDALONE EFFECT, an internal test
// source (sine/triangle/saw/square + a stepped bass-line) or any uploaded
// audio file, the full 10-parameter Low End surface, a live telemetry panel
// (detected f0, confidence, sub Hz, gate states, output peak — the audit's
// F7 observation made visible), a spectrum+waveform display and an output
// safety limiter. Delivery: PitchLab_R36_Audit_VST3.zip (Linux + Windows
// bundles + PDB + README + the audit report + logs + screenshots).

// R35 (current round): THE LOW END STAGE — SUB + BASS HARMONICS — delivered
// on the user's request ("A láncba kellene egy sub, és egy bass harmonikusokat
// generáló dsp" — the LOVEND/R-Bass product class; research first (Part A),
// then the approved implementation: "az ajánlottat választom, mehet az
// implementáció és a vst build"). The approved decision: Option B (the
// pitch-tracked sub sine) + Option E (the pitch-tracked harmonic bank) in the
// Option-G arrangement, driven by the EXISTING R31 telemetry (the id-7 pitch
// law + the id-11 periodicity, gated at 0.80 with the R23 100 ms hold — zero
// new analysis on the golden path). The stage (include/octavox/low_end.hpp,
// core 16.5.0) runs at the chain end BEFORE the R34 width stage (the layers
// are mono-centered and ride the width stage's exact mid path). 10 appended
// parameters (ids 39..48, the "Low End" unit): Sub Enable/Level/Octaves(1|2)/
// Range-Lo/Range-Hi, Harmonics Enable/Level/Shape(1/n..equal), Low Duck,
// Low Crossover. State blob v4 (v3/v2/v1 restore bit-neutrally). The editor
// gained the LOW END panel (rows C/D) — the view grew 784x416 -> 784x520 (the
// documented re-pin; the golden frame re-pinned to 0xea44928190814605).
// BIT-NEUTRAL DEFAULT: both sections off + duck 0 = the pre-R35 output is
// bit-identical (the four r15 reference hashes unchanged). Verification: core
// 138/138 Release AND ASan/UBSan/LSan (126 pre-R35 + 12 new r35 gates),
// wrapper 22/22 (49-param surface, state v4/v3/v2 back-compat), ui 12/12
// (low_end_controls: all 10 controls), module integration 19/19 (the new
// low_end_module case on the SHIPPED .so: the sub octave 41.5 Hz measured
// through a real parameter queue, mono-center, bypass gate bit-exact),
// validator 47/47, Windows cross-build machine-code record IDENTICAL to
// R32-W/R33-W/R34-W (ymm=275 vfmadd=26 cpuid=3 xgetbv=1). TWO implementation
// truths the gates forced (kept as documentation): the LOW DUCK must be a
// PHASE-EXACT complementary one-pole pair (a naive 2nd-order subtraction
// rotates the band ~64 deg at 0.7*fc and leaves the fundamental untouched —
// measured 0.7% vs 68% reduction), and the octave switch must let the sub's
// phase accumulator run through the gate dip (a phase re-zero at a still-open
// gate = a one-sample click, 0.27 vs the 0.007 steady slope). Delivery:
// PitchLab_R35_LowEnd_VST3.zip (Linux + Windows bundles + PDB + README +
// reports + logs + the real-render screenshots).
// R34 (previous round): THE CHAIN-END STEREO WIDTH STAGE — delivered on the
// user's request ("a stereo kep szelessege allithato, teljesen monora
// osszehuzhato, a hang energiaja megtartva" — research first, then
// implement): a correlation-adaptive energy-preserving width stage at the
// very END of the DSP chain (inside MultichannelShifter::process, after
// every per-channel engine; the mono engines are untouched). One new
// parameter "Stereo Width" (id 38, [0,1], default 1.0 = BIT-NEUTRAL — the
// r15acc determinism hash 0x35fe0d51a4372ac8 is IDENTICAL to R31/R32/R33;
// 0.0 = full mono collapse BITWISE: L'==R'). The law (mid-only-gain
// structure): k(w,rho) = sqrt((2 - w^2*(1-rho))/(1+rho)) with rho measured
// feed-forward on the stage input (a 200 ms one-pole on E[L2],E[R2],E[LR];
// NO transcendental in the block path — the ACTIVE stage is IEEE-exact
// deterministic). Dual-mono collapses at EXACT unity (the property that
// rejects the static equal-power law), uncorrelated at +3 dB, out-of-phase
// honestly clamped at +6 dB. Slew-limited (a,b) matrix (10 ms) for
// click-free drags; bypass gates the stage off; state blob v3 (v1/v2
// restore with the width at the bit-neutral default). The R33 editor
// gained a WIDTH slider (golden re-pinned DELIBERATELY: 0x929df78511dc9220).
// The r34_energy_uncorrelated gate at w=0.5 CAUGHT the research doc's first
// derivation error (-0.343 dB measured = the wrong law's prediction to the
// digit) — corrected + documented. Verification: core 126/126 Release
// (115 pre-R34 unchanged + 11 new r34 cases) AND ASan/UBSan/LSan, wrapper
// 22/22 (+ state v3/v2 back-compat), ui 11/11 (hit-map 39/39, X11 pixel
// identity), module integration 18/18 (the stereo_width_module case:
// bitwise mono, +0.013 dB energy, bypass gate bit-exact on the SHIPPED
// .so), validator 47/47, Windows cross-build machine-code record identical
// to R32-W/R33-W (stereo_width.obj baseline-ISA). Delivery:
// PitchLab_R34_Stereo_Width_VST3.zip (Linux + Windows bundles + PDB +
// README + reports + logs + the real-render screenshots).
// R33 (previous round): THE MINIMAL EDITOR — the wrapper's first GUI surface,
// delivered on the user's request ("tudnál neki egy minimalista ui-t is
// készíteni?"): a fixed-size 784x416 software-rendered IPlugView served by
// createView("Editor") — all 38 parameters reachable (sliders, voices
// stepper, harmony-map toggle, per-voice transpose/gain/delay/mute, bypass
// LED), the R31 vendor telemetry displayed LIVE (per-voice Hz/cents/
// confidence/ratio + dirty-bit LEDs), embedded classic 5x7 font, NO VSTGUI
// and no font stack (core Xlib on Linux / user32+gdi32 on Windows). The
// Linux layer runs on the host's thread via the VST 3.6.8+ IRunLoop
// contract (no private thread); the Windows layer is a WS_CHILD + DIB on
// the host thread (cross-built with the R32 zig pipeline, machine-code
// verified: GDI32 new import, zero X11 refs, ymm accounting IDENTICAL to
// R32-W). Verification: core 115/115 Release+ASan (r15acc hash unchanged
// = core-neutral), wrapper 21/21, NEW ui tests 11/11 incl. the X11
// PIXEL-IDENTITY proof (server-side pixels memcmp-identical to the render
// buffer under a real Xvfb X server) + a golden full-frame render pin
// (FNV-1a 0x0f80c7f43a8358ad), module integration 17/17 (new 17th case:
// the shipped module's view attach + painted-pixel probe; also fixed the
// pre-existing IPtr double-own leak the LSan gate exposed), validator
// 47/47. Delivery: PitchLab_R33_Minimal_UI_VST3.zip (Linux + Windows
// bundles + PDB + README + report + logs + the real-render screenshots).
// R32 (previous round): WINDOWS x64 BUILD OF THE TELEMETRY DEMO — the R31
// demo ported to Windows x64 with the R24-W cross method restored: Zig
// 0.13.0 re-acquired (outside the repo), the win-zig wrappers recreated
// (env-driven, committed), and TWO Windows-portability defects closed —
// (a) the lost R24-W corrective delta (simd_cpuid_explicit.h: zig's
// windows-gnu has no compiler-rt cpu_model, so __builtin_cpu_supports
// fails to link) and (b) the stale OCTAVOX_X86_MSVC capability gates that
// would have dead-stripped the AVX2/FMA kernels (final DLL ymm=0, silently
// scalar-only — caught by the machine-code gate; fixed → ymm=275 vfmadd=26
// cpuid=3 xgetbv=1). Linux-neutral proof: fresh twin re-ran every gate
// (115/115 Release+ASan, hash 0x35fe0d51a4372ac8 identical to R31,
// wrapper 21/21, integration 16/16, validator 47/47, cpuid cross-check
// AGREE). Delivery: PitchLab_R32_Telemetry_Demo_Windows_x64.zip.
// R31 (previous round): TELEMETRY & LATENCY-TRUTH DEMO VST3 — built from the
// R26-R30 audit findings: the m02 telemetry semantics (ids 7..13) through
// the IPitchTelemetry vendor interface, the per-voice block-rate poller
// with atomic dirty-bit fanout, the latency-truth notification; the
// 38-parameter surface and state blob v2 byte-frozen (wrapper 21/21).
// R30 (previous round): FINAL UNK CLOSURE — the last two standing UNKs closed
// with numbers. U-2: the "slot 17 (+0x88)" premise was a phantom (the SDK's
// IAudioProcessor has 11 slots; getLatencySamples = slot 6, +0x30 = 0x18000E540)
// → host latency = max(0, [VoxAudioProcessor+0x3C]), set by the 'live'-mode
// prepare to flag ? 8 : round(0.04·sr)+8 (40 ms pitch window + 8 samples);
// the R29 "aggregation path" withdrawn (the VST3ClientExtensions cast is dead
// code — zero deriving classes). U-3: the m02 ids-12/13 feed is the per-voice
// block-rate poller 0x1800E5160 → modpp::simple::env_t::get_child_float
// (slot 16, +0x80, id IMMEDIATE in r8d — the fifth dispatch shape no earlier
// census scanned) → the voice's engine m02 → atomic dirty-bit fanout. The
// R26–R29 UNK ledger is fully resolved.
// R29 (previous round): HOST COM SURFACE & NON-IMMEDIATE ID CENSUS — the U-2
// COM hunt executed to the last hop (true GetPluginFactory pinned, the juce::
// JuceVST3Component broker decoded with its dual-path queryInterface, the
// fallback IAudioProcessor surface proven non-viable, the host-facing service
// located on the engine aggregation path) and the U-3 immediate surface
// exhausted across all four dispatch slot shapes (the demux argument shift
// covered; 1337-site non-immediate census delivered).
// R28 (previous round): EVENT/QUERY PROTOCOL & PARAMETER GRAPH — the event system
// reclassified (the router = report-tree observer, NOT the DSP feed), m02 fully
// decoded (ids 7..13: cents/ratio/Q23/confidence/±cents-corrections), userscale
// closed as a UI-legacy parameter (zero readers), c_minmax closed as a min/max
// aggregator (ms, int16 scale; Q23 deglitch ramp), the host-latency false lead
// eliminated (the diagnostic serialises a never-written field).
// R27 (previous round): RESIDUAL UNK CLOSURE — the live pan law recovered (LINEAR
// 0.5·(1∓p)·G — R26's trig verdict corrected as unreachable library code), the mix
// audio (4-sample cadence, double accumulation), the softclip (tanh mean-value
// clipper), Live-Mode 40 = ms, hungarian = index-clamped, m01 id0 reader found,
// m02 = event-system consumer, kernel = fractional-delay bank (delay 2+r/256).
// R26 (previous round): OCTAVOX COMPLETE STATIC RECONSTRUCTION — the deepest
// static audit of the original binary (record ring resolved, kernel generator
// eliminations, host-latency verdict corrected). No new archive zip this round
// (static-audit round); the delivery cards below remain the R23/R22/R21
// evidence packages.
// R48 (previous round): THE MORPHING LAYER — the recorded third stage of
// the Chord Architecture (deferred since the R44-era plan by the user's
// bug reports), shipped on the user's "mehet az r48": the continuous
// RECIPE MORPH. The live chord (Chord Mode + Chord Seed) is the A side;
// the MORPH TARGET (a second recipe, id 63) is the B side; the MORPH
// parameter (id 65, [0,1]) walks the whole stage picture between them —
// every voice glides to its seat in the target (the motor's own 15 ms
// ratio glide carries the travel), the singer lateness and stage
// positions travel linearly, and the gain profiles crossfade at EQUAL
// POWER with the COUNT COMPENSATION. THE ENDPOINT LAWS ARE BIT-EXACT
// (morph 0 = the live recipe; a FULL morph IS the target). Surface: ids
// 63..65 appended (kNumParams 66, blob v9); the MORPH row 784x744; two
// NEW presets (the pack 30). Core 16.13.0, plugin 1.11.0, R48 FUIDs.
// Delivery: PitchLab_R48_MorphingLayer_VST3.zip.
const R48_REPORT =
  "/home/z/my-project/octavox-work/r48/pkg/PITCHLAB_ROUND48_FINDINGS.md";
const R48_REPORT_LOCAL = path.join(
  process.cwd(),
  "PITCHLAB_ROUND48_FINDINGS.md",
);
// R49 (current round): THE SECTION-WANDERING STAGE — the recorded fourth
// stage of the Chord Architecture, shipped on the user's "R49 mehet" (the
// recorded decision points: the section-wandering stage + the
// morph-presets' deeper exploration): the choir's SPATIAL BREATH. A
// SECOND pure recipe-space transform applied AFTER the morph
// (chord::wanderRecipe): only pan[] and the doublers' delayMs[] move, on
// THREE INDEPENDENT seeded splitmix64 stream families — the SECTION
// BLOCK WALK (each register section trades its place across the stage as
// ONE body, +-0.40, one shared LFO per section, 25..44 s), the
// WITHIN-SECTION SHUFFLE (+-0.15, 31..52 s) and the DOUBLER TRAIL WALK
// (+-12 ms clamped INTO [8, 40] ms — never combs into the leader, never
// detaches into an echo); the leaders and the spectral family stay exact
// in time. One CHORD WANDER parameter (id 66, [0,1], default 0 =
// bit-neutral); blob v9 -> v10 (every v1..v9 blob restores, the wander
// slot inert); the edit is layer-defining (the cycle restarts home, like
// the drift). THE CROSS-ROUND MORPH-AT-WANDER-0 LAW (the coexistence
// probe's crown, 0/144000 across two different modules): the morph's
// endpoint law SURVIVES the wander layer's insertion. THE ROUND'S OWN
// TWO CAUGHT REGRESSIONS (the honest decode audit): the R48 morph
// presets shipped with their morph edits silently dropped
// (setSurfaceFieldPlain lacked the R48 ids — "Choir Morph" sounded as
// plain Maj9; FIXED here, decode-verified) and the R48 coexistence
// probe's [6] was vacuous (setParamNormalized reaches the container,
// never the audio mirror — the R49 probe drives the surface through the
// host queue and the chain law holds on the restore path, 0/144000).
// UI: the CHORD panel's WANDER row (160 -> 192 px, 784x744 -> 784x776,
// the golden re-pin 0x6aafba2d0a27333a); two NEW presets (Wandering
// Choir, Processional Morph — the pack 32). Matrix: core 177/177
// Release + ASan/UBSan, wrapper 36/36 (the walked application
// BIT-IDENTICAL to the hand-driven core over two blocks), module 19/19,
// UI 17/17, validator 47/47, nulltest PASS; machine-code ymm=230
// vfmadd=11 (R48-identical SIMD); the 12-singer choir+dyn 27.91x
// realtime. Core 16.14.0, plugin 1.12.0, R49 FUIDs. Delivery:
// PitchLab_R49_SectionWandering_VST3.zip.
const R49_REPORT =
  "/home/z/my-project/octavox-work/r49/pkg/PITCHLAB_ROUND49_FINDINGS.md";
const R49_REPORT_LOCAL = path.join(
  process.cwd(),
  "PITCHLAB_ROUND49_FINDINGS.md",
);
// R47 (previous round): THE PER-VOICE PAN + THE CENTERED STAGE — the
// user's left-bias report on the single PAN control ("HARMONIC SERIES
// mellett és PAN1-nél a hang bal oldalról szól. Ezt máshol is
// tapasztaltam. Egy hang mellett is ilyen. Nem teljesen értem az egy
// szem PAN kapcsoló szerepét.") + the per-voice pan request ("Tudnánk
// pannolást adni minden egyes hanghoz a UI-on, ne csak egy globálisat?").
// ROOT CAUSE (measured): the old PAN (id 54) was never a balance — it is
// the stage WIDTH scaler, and the AUTO EVEN-SLOT GRID it scaled anchored
// voice 0 — the FUNDAMENTAL, the series' dominant partial — at HARD LEFT
// at every spread: the Harmonic Series preset's energy-weighted centroid
// measured -0.849 on a [-1,+1] stage (essentially mono left; Natural
// Harmonic -0.896 — all 8 voices at/left of center), and a single manual
// voice was hard left regardless of the active count. THE FIXES: (a) the
// CENTERED-FAN grid for the spectral family — the fundamental dead
// center, the partials unfolding in symmetric pairs (centroid now
// -0.02..-0.05 on every spectral recipe); (b) the manual layer's auto
// grid RETIRED — a manual voice stands dead center until placed; (c) the
// PER-VOICE PAN: eight new parameters (ids 55..62, appended — DAW
// automation compatible; kNumParams 55 -> 63), one [-1,+1] position per
// voice, default 0 = dead center (bit-neutral), a center-anchored
// L [bar] R row on the UI (double-click = dead center); in chord mode
// the knob OFFSETS the recipe slot's position; (d) the honest RENAME
// "Chord Pan" -> "Voice Spread" (title-only — the control is the width
// scaler). Equal-power-x2 pan law unchanged; blob v7 -> v8 (v7 sessions
// load unchanged). Core 16.12.0, plugin 1.10.0, R47 FUIDs; matrix: core
// 173/173 Release + ASan/UBSan, wrapper 31/31, module 19/19, UI 15/15,
// validator 47/47; zero per-sample cost added. Delivery:
// PitchLab_R47_PerVoicePan_VST3.zip.
const R47_REPORT =
  "/home/z/my-project/octavox-work/r47/pkg/PITCHLAB_ROUND47_FINDINGS.md";
const R47_REPORT_LOCAL = path.join(
  process.cwd(),
  "PITCHLAB_ROUND47_FINDINGS.md",
);
// R46 (previous round): THE STEREO LINK + THE EQUAL-POWER VOICE LAW — the
// user's audit request + two bug reports. THE AUDIT: a measured 7-part
// probe on the REAL core + the reference projects (signalsmith-stretch:
// one shared energy decision summed over all channels; SoundTouch: one
// WSOLA seek offset per interleaved frame) — the mature law is SHARED
// control, per-channel audio; our engine had per-channel DETECTORS.
// BUG #1 (mono -> moving Haas stereo): MEASURED a 25x RMS / 400x peak
// AMPLIFICATION of a 1-LSB inter-channel input difference (the float32
// granularity of any real "dual mono" render) into a continuously
// wandering inter-channel delay — the detectors' borderline decisions
// diverge, the spacing commits walk apart, the dual-tap crossfades (S ~
// 42..128 ms apart) run at different phases in L vs R. THE FIX: the
// STEREO LINK — the mirror engines' detectors analyze the reference
// channel (setDetectionSource); bit-neutral on true dual-mono (0
// differing samples, re-measured); the amplifier collapses to ~1x
// (63..134x reduction). BUG #2 (drastic loudness drop with more voices):
// the 1/nActive law dropped the 8-voice spread chord -9.1 dB and the
// 12-singer choir -13.7 dB below the solo (the decorrelated sum under
// 1/n carries 1/n power); the same-pitch doubling combed another ~8 dB
// (the section measured 0.47x the solo — the R44 law inverted). THE
// FIXES: the EQUAL-POWER VOICE LAW (norm = 1/sqrt(nActive): the 8-voice
// spread chord now -0.1 dB, the choir -2.9 dB; every single-voice render
// BIT-IDENTICAL) + the DOUBLER MICRO-DETUNE (+4/-3/+5/-4 cents on the
// 8..40 ms trailers — the ensemble scatter; leaders + the spectral
// family stay EXACT). Core 16.11.0, identity 1.9.0, R46 FUIDs; the
// honest CPU ledger: mono 27.45x / stereo 13.79x realtime (the link
// costs +3.8% on the stereo path). Delivery:
// PitchLab_R46_StereoLink_VST3.zip.
const R46_REPORT =
  "/home/z/my-project/octavox-work/r46/PITCHLAB_ROUND46_FINDINGS.md";
const R46_REPORT_LOCAL = path.join(
  process.cwd(),
  "PITCHLAB_ROUND46_FINDINGS.md",
);
const R45_REPORT =
  "/home/z/my-project/OCTAVOX_R45_COLD_START_GATE.md";
const R45_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R45_COLD_START_GATE.md");
const R44_REPORT =
  "/home/z/my-project/OCTAVOX_R44_CHOIR_VOICING.md";
const R44_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R44_CHOIR_VOICING.md");
const R43_REPORT =
  "/home/z/my-project/OCTAVOX_R43_CHORD_DYNAMICS.md";
const R43_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R43_CHORD_DYNAMICS.md");
// R43-W: the Windows-build round report (the same round's platform port:
// the toolchain restoration, the twin gates, the machine-code record).
const R43W_REPORT =
  "/home/z/my-project/octavox-work/r43/OCTAVOX_R43_WINDOWS_BUILD.md";
const R43W_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R43_WINDOWS_BUILD.md");
const R42_REPORT =
  "/home/z/my-project/OCTAVOX_R42_CHORD_ARCHITECTURE.md";
const R42_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R42_CHORD_ARCHITECTURE.md");
const R41_REPORT =
  "/home/z/my-project/OCTAVOX_R41_DEEP_HARMONICS.md";
const R41_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R41_DEEP_HARMONICS.md");
const R40_REPORT =
  "/home/z/my-project/OCTAVOX_R40_VERSIONED_NAMES.md";
const R40_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R40_VERSIONED_NAMES.md");
const R38_REPORT =
  "/home/z/my-project/OCTAVOX_R38_REAL_MATERIAL.md";
const R38_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R38_REAL_MATERIAL.md");
const R37_REPORT =
  "/home/z/my-project/OCTAVOX_R37_HEADROOM_SAFETY.md";
const R37_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R37_HEADROOM_SAFETY.md");
const R36_AUDIT =
  "/home/z/my-project/OCTAVOX_R36_AUDIT.md";
const R36_AUDIT_LOCAL = path.join(process.cwd(), "OCTAVOX_R36_AUDIT.md");
const R34_REPORT =
  "/home/z/my-project/OCTAVOX_R34_STEREO_WIDTH.md";
const R34_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R34_STEREO_WIDTH.md");
const R34_RESEARCH =
  "/home/z/my-project/OCTAVOX_R34_STEREO_WIDTH_RESEARCH.md";
const R34_RESEARCH_LOCAL = path.join(process.cwd(), "OCTAVOX_R34_STEREO_WIDTH_RESEARCH.md");
const R35_REPORT =
  "/home/z/my-project/OCTAVOX_R35_SUB_BASS.md";
const R35_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R35_SUB_BASS.md");
const R35_RESEARCH =
  "/home/z/my-project/OCTAVOX_R35_SUB_BASS_RESEARCH.md";
const R35_RESEARCH_LOCAL = path.join(process.cwd(), "OCTAVOX_R35_SUB_BASS_RESEARCH.md");
const R33_REPORT =
  "/home/z/my-project/OCTAVOX_R33_MINIMAL_UI.md";
const R33_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R33_MINIMAL_UI.md");
const R32_REPORT =
  "/home/z/my-project/OCTAVOX_R32_WINDOWS_BUILD.md";
const R32_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R32_WINDOWS_BUILD.md");
const R31_REPORT =
  "/home/z/my-project/OCTAVOX_R31_TELEMETRY_DEMO.md";
const R31_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R31_TELEMETRY_DEMO.md");
const R30_REPORT =
  "/home/z/my-project/OCTAVOX_R30_FINAL_UNK_CLOSURE.md";
const R30_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R30_FINAL_UNK_CLOSURE.md");
const R29_REPORT =
  "/home/z/my-project/OCTAVOX_R29_HOST_SURFACE_CLOSURE.md";
const R29_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R29_HOST_SURFACE_CLOSURE.md");
const R28_REPORT =
  "/home/z/my-project/OCTAVOX_R28_EVENT_QUERY_CLOSURE.md";
const R28_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R28_EVENT_QUERY_CLOSURE.md");
const R27_REPORT =
  "/home/z/my-project/OCTAVOX_R27_RESIDUAL_UNK_CLOSURE.md";
const R27_REPORT_LOCAL = path.join(process.cwd(), "OCTAVOX_R27_RESIDUAL_UNK_CLOSURE.md");
const R26_AUDIT =
  "/home/z/my-project/OCTAVOX_R26_COMPLETE_STATIC_AUDIT.md";
const R26_AUDIT_LOCAL = path.join(process.cwd(), "OCTAVOX_R26_COMPLETE_STATIC_AUDIT.md");
const R26_CHAIN =
  "/home/z/my-project/OCTAVOX_ORIGINAL_DSP_CHAIN.md";
const R26_CHAIN_LOCAL = path.join(process.cwd(), "OCTAVOX_ORIGINAL_DSP_CHAIN.md");
const ROUND24_FINDINGS =
  "/home/z/my-project/PITCHLAB_ROUND24_FINDINGS.md";
const ROUND24_BENCH =
  "/home/z/my-project/octavox-work/r24/source/PITCHLAB_R24_SIMD_BENCHMARK_RESULTS.md";
const ROUND23_PATH =
  "/home/z/my-project/octavox-work/r23/docs/PITCHLAB_R23_YIN_RESEARCH.md";
const ROUND23_ALT =
  "/home/z/my-project/octavox-work/r23/docs/PITCHLAB_R23_DECISION_RECORD.md";
const LOCAL_FALLBACK = path.join(process.cwd(), "PITCHLAB_R23_YIN_RESEARCH.md");

// R49: the section-wandering round build (the current delivery: Linux;
// the Windows twin built by CI on the push).
const R49_DEMO_ZIP = "PitchLab_R49_SectionWandering_VST3.zip";
// R48: the morphing-layer round build (the previous delivery: Linux; the
// Windows twin built by CI on the push).
const R48_DEMO_ZIP = "PitchLab_R48_MorphingLayer_VST3.zip";
// R47: the per-voice-pan round build (the previous delivery: Linux; the
// Windows twin built by CI on the push).
const R47_DEMO_ZIP = "PitchLab_R47_PerVoicePan_VST3.zip";
// R46: the stereo-link round build (the previous delivery: Linux; the
// Windows twin built by CI on the push).
const R46_DEMO_ZIP = "PitchLab_R46_StereoLink_VST3.zip";
// R45: the cold-start-gate round build (the previous delivery: Linux; the
// Windows twin built by CI on the push).
const R45_DEMO_ZIP = "PitchLab_R45_ColdStartGate_VST3.zip";
// R44: the choir-voicing round build (the previous delivery: Linux; the
// Windows twin built by CI on the push).
const R44_DEMO_ZIP = "PitchLab_R44_ChoirVoicing_VST3.zip";
const ZIP_NAME = "Octavox_RE_evidence_round23.zip";
const R22_ZIP_NAME = "Octavox_RE_evidence_round22.zip";
const R21_ZIP_NAME = "Octavox_RE_evidence_round21.zip";
// R43-W: the chord-dynamics round's WINDOWS x64 build (the user's request
// "Buildeljünk majd egy friss windows vst3-at is." — the full R43 surface
// cross-built with the recorded zig 0.13.0 deviation, the Win32 editor
// layer's first shipped binary, the 24-preset pack, machine-code verified).
const R43_WIN_ZIP = "PitchLab_R43_ChordDynamics_Windows_x64.zip";
// R43: the chord-dynamics round build (the Linux delivery of the same
// round — the Windows build above is its platform twin).
const R43_DEMO_ZIP = "PitchLab_R43_ChordDynamics_VST3.zip";
// R42: the chord-architecture round build (the previous delivery: Linux; the
// Windows twin built by CI — no Zig toolchain in this environment).
const R42_DEMO_ZIP = "PitchLab_R42_ChordArchitecture_VST3.zip";
// R41: the deep-harmonics round build (the previous delivery: Linux; the
// Windows twin built by CI — no Zig toolchain in this environment).
const R41_DEMO_ZIP = "PitchLab_R41_DeepHarmonics_VST3.zip";
// R40: the versioned-names round build (the previous delivery: Linux; the
// Windows twin built by CI — no Zig toolchain in this environment).
const R40_DEMO_ZIP = "PitchLab_R40_VersionedNames_VST3.zip";
// R38: the real-material round build (the previous delivery: Linux; the
// Windows twin deferred — no Zig toolchain in this environment).
const R38_DEMO_ZIP = "PitchLab_R38_RealMaterial_VST3.zip";
// R37: the hardening round build (the previous delivery: Linux + Windows).
const R37_DEMO_ZIP = "PitchLab_R37_Headroom_VST3.zip";
// R36: the audit round build (the previous delivery).
const R36_DEMO_ZIP = "PitchLab_R36_Audit_VST3.zip";
// R35: the Low End build (the previous delivery).
const R35_DEMO_ZIP = "PitchLab_R35_LowEnd_VST3.zip";
// R34: the stereo-width build (the previous delivery).
const R34_DEMO_ZIP = "PitchLab_R34_Stereo_Width_VST3.zip";
// R33: the minimal-editor demo (the previous delivery).
const R33_DEMO_ZIP = "PitchLab_R33_Minimal_UI_VST3.zip";
// R32: the Windows x64 telemetry demo (the previous delivery).
const R32_DEMO_ZIP = "PitchLab_R32_Telemetry_Demo_Windows_x64.zip";
// R31: the Linux telemetry/latency-truth demo VST3 build.
const R31_DEMO_ZIP = "PitchLab_R31_Telemetry_Demo_VST3.zip";

function readFirstExisting(paths: string[]): string | null {
  for (const p of paths) {
    try {
      return fs.readFileSync(p, "utf8");
    } catch {
      // try next
    }
  }
  return null;
}

function readMarkdown(): string {
  const r49Report = readFirstExisting([R49_REPORT, R49_REPORT_LOCAL]);
  const r48Report = readFirstExisting([R48_REPORT, R48_REPORT_LOCAL]);
  const r47Report = readFirstExisting([R47_REPORT, R47_REPORT_LOCAL]);
  const r46Report = readFirstExisting([R46_REPORT, R46_REPORT_LOCAL]);
  const r45Report = readFirstExisting([R45_REPORT, R45_REPORT_LOCAL]);
  const r44Report = readFirstExisting([R44_REPORT, R44_REPORT_LOCAL]);
  const r43Report = readFirstExisting([R43_REPORT, R43_REPORT_LOCAL]);
  const r43wReport = readFirstExisting([R43W_REPORT, R43W_REPORT_LOCAL]);
  const r42Report = readFirstExisting([R42_REPORT, R42_REPORT_LOCAL]);
  const r41Report = readFirstExisting([R41_REPORT, R41_REPORT_LOCAL]);
  const r40Report = readFirstExisting([R40_REPORT, R40_REPORT_LOCAL]);
  const r38Report = readFirstExisting([R38_REPORT, R38_REPORT_LOCAL]);
  const r37Report = readFirstExisting([R37_REPORT, R37_REPORT_LOCAL]);
  const r36Audit = readFirstExisting([R36_AUDIT, R36_AUDIT_LOCAL]);
  const r35Report = readFirstExisting([R35_REPORT, R35_REPORT_LOCAL]);
  const r35Research = readFirstExisting([R35_RESEARCH, R35_RESEARCH_LOCAL]);
  const r34Report = readFirstExisting([R34_REPORT, R34_REPORT_LOCAL]);
  const r34Research = readFirstExisting([R34_RESEARCH, R34_RESEARCH_LOCAL]);
  const r33Report = readFirstExisting([R33_REPORT, R33_REPORT_LOCAL]);
  const r32Report = readFirstExisting([R32_REPORT, R32_REPORT_LOCAL]);
  const r31Report = readFirstExisting([R31_REPORT, R31_REPORT_LOCAL]);
  const r30Report = readFirstExisting([R30_REPORT, R30_REPORT_LOCAL]);
  const r29Report = readFirstExisting([R29_REPORT, R29_REPORT_LOCAL]);
  const r28Report = readFirstExisting([R28_REPORT, R28_REPORT_LOCAL]);
  const r27Report = readFirstExisting([R27_REPORT, R27_REPORT_LOCAL]);
  const r26Audit = readFirstExisting([R26_AUDIT, R26_AUDIT_LOCAL]);
  const r26Chain = readFirstExisting([R26_CHAIN, R26_CHAIN_LOCAL]);
  const r24Findings = readFirstExisting([
    ROUND24_FINDINGS,
    path.join(process.cwd(), "PITCHLAB_ROUND24_FINDINGS.md"),
  ]);
  const r24Bench = readFirstExisting([
    ROUND24_BENCH,
    path.join(process.cwd(), "PITCHLAB_R24_SIMD_BENCHMARK_RESULTS.md"),
  ]);
  const r23 = readFirstExisting([ROUND23_PATH, ROUND23_ALT, LOCAL_FALLBACK]);
  const parts: string[] = [];
  if (r49Report)
    parts.push(r49Report.trim()); // R49 first (current round) — keeps the page H1
  if (r48Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r48Report
          .replace(/^# /m, "## ") // demote the R48 H1 (the R49 keeps the page H1)
          .trim(),
    );
  if (r47Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r47Report
          .replace(/^# /m, "## ") // demote the R47 H1 (the R48 keeps the page H1)
          .trim(),
    );
  if (r46Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r46Report
          .replace(/^# /m, "## ") // demote the R46 H1 (the R48 keeps the page H1)
          .trim(),
    );
  if (r45Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r45Report
          .replace(/^# /m, "## ") // demote the R45 H1 (the R47 keeps the page H1)
          .trim(),
    );
  if (r44Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r44Report
          .replace(/^# /m, "## ") // demote the R44 H1 (the R46 keeps the page H1)
          .trim(),
    );
  if (r43Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r43Report
          .replace(/^# /m, "## ") // demote the R43 H1 (one page, one H1)
          .trim(),
    );
  if (r43wReport)
    parts.push(
      "\n\n---\n\n" +
        r43wReport
          .replace(/^# /m, "## ") // demote the R43-W H1 (one page, one H1)
          .trim(),
    );
  if (r42Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r42Report
          .replace(/^# /m, "## ") // demote the R42 H1 (one page, one H1)
          .trim(),
    );
  if (r41Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r41Report
          .replace(/^# /m, "## ") // demote the R41 H1 (one page, one H1)
          .trim(),
    );
  // (the R40 and older report chain continues unchanged below)
  if (r40Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r40Report
          .replace(/^# /m, "## ") // demote the R40 H1 (one page, one H1)
          .trim(),
    );
  if (r38Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r38Report
          .replace(/^# /m, "## ") // demote the R38 H1 (one page, one H1)
          .trim(),
    );
  if (r37Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r37Report
          .replace(/^# /m, "## ") // demote the R37 H1 (one page, one H1)
          .trim(),
    );
  if (r36Audit)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r36Audit
          .replace(/^# /m, "## ") // demote the R36 H1 (one page, one H1)
          .trim(),
    );
  if (r35Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r35Report
          .replace(/^# /m, "## ") // demote the R35 H1 (one page, one H1)
          .trim(),
    );
  if (r35Research)
    parts.push(
      "\n\n---\n\n" +
        r35Research
          .replace(/^# /m, "## ") // demote the R35 research H1
          .trim(),
    );
  if (r34Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r34Report
          .replace(/^# /m, "## ") // demote the R34 H1 (previous round)
          .trim(),
    );
  if (r34Research)
    parts.push(
      "\n\n---\n\n" +
        r34Research
          .replace(/^# /m, "## ") // demote the research record H1
          .trim(),
    );
  if (r33Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r33Report
          .replace(/^# /m, "## ") // demote the R33 H1 (one page, one H1)
          .trim(),
    );
  if (r32Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r32Report
          .replace(/^# /m, "## ") // demote the R32 H1 (one page, one H1)
          .trim(),
    );
  if (r31Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r31Report
          .replace(/^# /m, "## ") // demote the R31 H1 (one page, one H1)
          .trim(),
    );
  if (r30Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r30Report
          .replace(/^# /m, "## ") // demote the R30 H1 (one page, one H1)
          .trim(),
    );
  if (r29Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r29Report
          .replace(/^# /m, "## ") // demote the R29 H1 (one page, one H1)
          .trim(),
    );
  if (r28Report)
    parts.push(
      (parts.length ? "\n\n---\n\n" : "") +
        r28Report
          .replace(/^# /m, "## ") // demote the R28 H1 (one page, one H1)
          .trim(),
    );
  if (r27Report)
    parts.push(
      "\n\n---\n\n" +
        r27Report
          .replace(/^# /m, "## ") // demote the R27 H1 (one page, one H1)
          .trim(),
    );
  if (r26Audit)
    parts.push(
      "\n\n---\n\n" +
        r26Audit
          .replace(/^# /m, "## ") // demote the R26 H1 (one page, one H1)
          .trim(),
    );
  if (r26Chain)
    parts.push(
      "\n\n---\n\n" +
        r26Chain.replace(/^# /m, "## ") // demote the chain doc H1 (one page, one H1)
          .trim(),
    );
  if (r24Findings)
    parts.push(
      "\n\n---\n\n" +
        r24Findings.replace(/^# /m, "## ").trim(),
    );
  if (r24Bench)
    parts.push(
      "\n\n---\n\n" +
        r24Bench.replace(/^# /m, "## ").trim(),
    );
  if (r23)
    parts.push(
      "\n\n---\n\n" +
        r23.replace(/^# /m, "## ").trim(),
    );
  if (parts.length === 0)
    return "# PITCHLAB\n\nAz R30/R29/R28/R27/R26/R24/R23 kutatási dokumentumok nem találhatók.";
  return parts.join("\n\n");
}

function readDelivery() {
  const entries: { fileName: string; url: string; sizeBytes: number; sha256: string | null }[] = [];
  for (const name of [R49_DEMO_ZIP, R48_DEMO_ZIP, R47_DEMO_ZIP, R46_DEMO_ZIP, R45_DEMO_ZIP, R44_DEMO_ZIP, R43_WIN_ZIP, R43_DEMO_ZIP, R42_DEMO_ZIP, R41_DEMO_ZIP, R40_DEMO_ZIP, R38_DEMO_ZIP, R37_DEMO_ZIP, R36_DEMO_ZIP, R35_DEMO_ZIP, R34_DEMO_ZIP, R33_DEMO_ZIP, R32_DEMO_ZIP, R31_DEMO_ZIP, ZIP_NAME, R22_ZIP_NAME, R21_ZIP_NAME]) {
    try {
      const zipPath = path.join(process.cwd(), "public", name);
      const sizeBytes = fs.statSync(zipPath).size;
      let sha256: string | null = null;
      try {
        const sidecar = fs.readFileSync(`${zipPath}.sha256`, "utf8");
        const match = /^[0-9a-f]{64}/i.exec(sidecar.trim());
        sha256 = match ? match[0].toLowerCase() : null;
      } catch {
        sha256 = null;
      }
      entries.push({ fileName: name, url: `/${name}`, sizeBytes, sha256 });
    } catch {
      // this delivery is not published
    }
  }
  return entries.length > 0 ? entries : null;
}

export default function Home() {
  const markdown = readMarkdown();
  const delivery = readDelivery();

  return (
    <ReportViewer
      markdown={markdown}
      delivery={delivery}
      audition={<LowEndAudition key="audition" />}
    />
  );
}
