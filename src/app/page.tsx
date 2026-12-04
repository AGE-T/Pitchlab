// R40 (current round): VERSIONED NAMES — the round-tagged plugin identity,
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

const ZIP_NAME = "Octavox_RE_evidence_round23.zip";
const R22_ZIP_NAME = "Octavox_RE_evidence_round22.zip";
const R21_ZIP_NAME = "Octavox_RE_evidence_round21.zip";
// R40: the versioned-names round build (the current delivery: Linux; the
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
  if (r40Report)
    parts.push(r40Report.trim()); // R40 first (current round) — keeps the page H1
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
  for (const name of [R40_DEMO_ZIP, R38_DEMO_ZIP, R37_DEMO_ZIP, R36_DEMO_ZIP, R35_DEMO_ZIP, R34_DEMO_ZIP, R33_DEMO_ZIP, R32_DEMO_ZIP, R31_DEMO_ZIP, ZIP_NAME, R22_ZIP_NAME, R21_ZIP_NAME]) {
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
      audition={<LowEndAudition />}
    />
  );
}
