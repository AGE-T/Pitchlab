PITCHLAB R43 — CHORD ARCHITECTURE II: THE DYNAMIC LAYER
=======================================================
The Shepard glide | the seeded per-voice drift | the per-voice pan

WHAT THIS IS
------------
The PitchLab Harmonizer's forty-third research round: the accepted Chord
Architecture plan's second stage (R42 = the static layer, delivered; R43 =
THIS round, the dynamic layer; R44 = morphing). Three new laws, all pure
pinned-constant arithmetic (bit-exact on every platform):

  * CHORD MOTION (id 52, [-1,+1], default 0 = off): the Shepard glide.
    Every recipe voice rides a 4-octave window [0,+48] st with a tent
    envelope (silent at the edges, full at the center); the lattice glides
    at 48*m*|m| st/s (the sign is the direction). A voice crossing an edge
    wraps at ZERO envelope -- the inaudible Risset crossing -- so the chord
    keeps its intervals mod 4 octaves while gliding FOREVER. On the
    octave-spaced recipes (Powerchord Wall, Cathedrals) this is the classic
    Shepard-tone illusion.
  * CHORD DRIFT (id 53, [0,1], default 0 = off): each voice wanders up to
    +-50*drift cents on its own triangle LFO (periods 21..34 s) SEEDED FROM
    THE CHORD SEED -- the same seed that fixes the recipe fixes its drift.
    Press R for a new cloud.
  * CHORD PAN (id 54, [0,1], default 0 = unity): the voices spread evenly
    across the stereo field on the equal-power-x2 law (gainL^2+gainR^2 = 2:
    a panned voice keeps its energy; hard-panned sides carry sqrt(2) vs 0).
    Works in BOTH layers (chord AND manual); mono ignores it.

THE ROUND IN ONE MINUTE
-----------------------
* All three defaults are 0: the dynamic layer touches the engine ZERO
  times -- the default surface's audio is BIT-IDENTICAL to R42, measured
  144000/144000 samples on the real shipped bundles (the coexistence probe,
  included with its source).
* The block scheduler (the wrapper's per-process() tick) applies the moving
  targets through the SAME one-bit-exact ratio path; the motor's own glide
  (0.9995/sample) + gain ramps make the motion CLICK-FREE by construction
  (the core case pins the continuity: worst local-outlier ratio 1.12).
* Same (surface, block sequence) -> bit-identical audio: the schedule is
  DETERMINISTIC (measured on the real module: a fresh instance pair renders
  0 differing samples). Every layer-defining edit restarts the cycle at the
  recipe's home position.
* The state blob rolls v6 -> v7 (v7 = v6 + 3 plain doubles). Every older
  blob (v1..v6) restores with the dynamic slots at their bit-neutral
  defaults -- your R42 sessions and presets load unchanged.
* 24 factory programs as .vstpreset files (the PresetPack folder + the
  bundle's Contents/Resources/Presets/PitchLab/): the R42 pack's 18 + six
  dynamic-layer programs (Risset Rise, Falling Cathedral, Ever-Rising
  Cloud, Drifting Cluster, Panoramic Wall, Shepard Bells).
* The editor's CHORD panel grows a second row (MOTION / DRIFT / PAN); the
  view grew 784x624 -> 784x656 (the golden frame deliberately re-pinned).

INSTALL (A/B WITH THE PREVIOUS ROUNDS)
--------------------------------------
Copy PitchLab_Lagrange6_Balanced_R43.vst3 next to the R42/R41 builds and
rescan. Hosts key a plugin by its class FUID: every round is its own plugin
("...Balanced R42" / "...Balanced R43"), nothing is overwritten, and the
R42/R41 sessions + presets load into R43 unchanged (the state chain is
round-independent, verified in both directions by the included probe).

Linux x64 bundle. Core 16.7.0 -> 16.8.0 (one API addition, zero behavior
change: all four r15 reference hashes and every pre-R43 gate unchanged,
163/163 Release AND ASan/UBSan). Identity 1.5.0 -> 1.6.0. Matrix: core
163/163 (7 new r43 gates), wrapper 30/30, module 19/19, UI 13/13 under real
X11, validator 47/47, dual-nulltest PASS, machine-code record with identical
SIMD counts, CPU: the full dynamic tick costs 2.3% (mono 16v+dyn 24.38x
realtime at 48 kHz).

THE FULL RECORD
---------------
OCTAVOX_R43_CHORD_DYNAMICS.md -- the round's complete engineering record
(the laws, the gates, the coexistence proof, the honest scope labels).
