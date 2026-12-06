PitchLab (OCTAVOX) -- R41 DEEP-HARMONICS ROUND (core 16.6.1, identity 1.4.0)
=============================================================================

THE USER REQUEST
  "Eszrevettem egy hibat is. A harmonikus generator 5-6 harmonikust
  general E3 feletti zonaban. A harmonikus generatornak egy mely hangot
  kellene generalnia. Nem a kozep tartomanyban kellene ezt elozallitani.
  Jo lenne ennek utanamenni, mashol ezt hogyan oldjak meg."

WHAT WAS WRONG (measured, not guessed -- see OCTAVOX_R41_DEEP_HARMONICS.md)
  The R35 harmonic bank generated five partials (n = 2..6) at the tracked
  pitch UNCONDITIONALLY: a 70 Hz note put its stack at 140..420 Hz (four of
  five partials above E3), an E2 note at E3..B4 entirely, and any note near
  a raised Low Crossover drove the bank deep into the mid range. The design
  bounded the INPUT (f0 <= crossover) and the BOTTOM (the bank's high-pass
  sat AT the crossover -- the missing-fundamental psychoacoustic school)
  but never computed WHERE THE PARTIALS LAND: the top ran to 6*f0 free.
  The high-pass placement even filtered out exactly the deep partials it
  should have kept (2*E1 = 82.4 Hz was removed at the default 100 Hz
  crossover).

HOW OTHERS SOLVE IT (the research the request asked for)
  Three industry classes: (1) psychoacoustic replacement (MaxxBass, RBass)
  -- harmonics deliberately ABOVE the band edge, for small speakers: what
  we had; (2) subharmonic synthesis (LoAir, Lowender, Submarine) -- below
  f0, band-limited by construction: our SUB section; (3) bass
  saturation/reinforcement -- low-order harmonics of the low band, the
  ORDER LIMITED so the top partial stays low. The R41 law applies class
  3's discipline to our pitch-tracked bank (keeping class 1's anti-IMD
  guarantee: a harmonic-only series).

THE LAW (one sentence)
  Nothing the harmonics bank generates may land above the E3 line
  (kDeepCeilingHz = 165.0 Hz). The partial count is floor(E3/f0) per
  block: E1 -> {82.5, 123.75, 165}; A1 -> {110, 165}; B1..E2 -> the
  single deep octave line {2f0}; above E2 nothing fits -> the bank stays
  closed. The mid-range buzz is impossible BY CONSTRUCTION. The bank's
  high-pass moves to a 20 Hz infrasonic guard (the deep partials are the
  point now), the recipe re-normalizes over the active count (the deep
  line gets ~2.4x louder -- the energy concentrates), and count changes
  ride a click-free dip (the sub's octave-switch law, mirrored).

THE PROOF (on the real shipped R40 and R41 modules, loaded side by side;
  65 Hz bass, Harmonics ON):
                   R41 (the fix)    R40 (the bug, measured)
    130 Hz deep      0.03408          0.01431
    195 Hz (E3+)     0.00068          0.00897
    260 Hz (E3+)     0.00033          0.01301
    325 Hz (E3+)     0.00024          0.00531
    390 Hz (E3+)     0.00020          0.00204
  R41: everything above E3 below 2% of the deep line. R40: the full
  195..390 Hz stack -- the reported symptom, quantified on the shipped
  module. Default-surface audio: BIT-IDENTICAL between the rounds
  (144000/144000 samples); state blobs byte-identical ('OVR1' v5,
  552 bytes); old sessions restore and drive the new round identically.

COMPATIBILITY
  * Harmonics OFF (the default): bit-neutral -- nothing changed anywhere
    (every pre-R41 hash and gate green, 150/150 Release + ASan).
  * Harmonics ON: the sound CHANGES -- that is the fix. Old sessions with
    harmonics enabled will render the new deep layer instead of the
    mid-range stack.
  * No parameter, no state-format change (50 params, 'OVR1' v5).
  * Round-tagged identity per the R40 law: bundle
    PitchLab_Lagrange6_Balanced_R41.vst3, display name "... Balanced R41",
    freshly minted FUIDs (processor {EA63B8B2-D8DA-4EDD-9D0F-147F84126DBD})
    -- installs NEXT TO the R40 build, nothing overwritten, A/B-able.

THE HEARING TEST
  1. Install both rounds side by side (R40 + R41) -- the host list shows
     both names.
  2. Bass-zone note (below E2; the bass guitar's low E is ideal),
     Harmonics ON, Solo = HARM: the R40 insert's E3+ buzz is gone in the
     R41 insert; one deep octave line remains, stronger than before.
  3. Above E2 the harmonics layer correctly stays silent (that register's
     deepening is the SUB generator's job, unchanged).

GATES (octavox-work/r41/evidence/)
  core 150/150 Release + 150/150 ASan/UBSan; wrapper 23/23; module
  integration 19/19 (the shipped .so); UI 13/13 under real X11 (the
  golden frame re-pinned for the round tag); Steinberg validator 47/47;
  coexistence probe ALL LAWS HOLD; machine-code record identical SIMD
  counts to the R35-R40 twins; moduleinfo.json carries the R41 identity.

CORE 16.6.1 -- IDENTITY 1.4.0 -- BRANCH r31-telemetry-demo
