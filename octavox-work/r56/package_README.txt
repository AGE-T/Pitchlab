PitchLab R56 -- the Surface Closure (the bank line's final round)
================================================================

WHAT'S NEW (R56):
  THE BANK BAG: the per-engine knobs (WORLD DIO/Harvest + formant, the
  timepitch fd/fixed modes, the varispeed envelope, the pv FFT/hop, the
  vardelay excursion/crossfade, the signalsmith preset) surface as a fixed
  canonical coordinate space -- NOT host parameters (the R52 iron rule 3
  intact: the parameter count stays 80), but a v12 STATE SECTION every
  v1..v11 blob restores with the R55 constants exactly (the
  default-neutrality law, pinned on both sides of the version line).

  THE GENERATED BANK PANELS: the editor grew 784x776 -> 784x952 -- the
  BANKS panel (the MASTER gate + the B1..B4 rows: enable, the engine
  cycler, the wet MIX bar, and the GENERATED bag fields of the selected
  engine -- the collector's descriptor-driven pattern, ONE code path for
  every engine; a Choice cycles on click, a Real drags, the double-click
  resets to the canonical default).

  THE CONFIG EPOCH: a bag edit is a config swap at the same engine index
  -- the R53 retire/fade/adopt machinery reused unchanged; the live L
  report follows mid-stream (the wrapper test's crown: the pv FFT edit
  2048 -> 4096 mid-render, the L 10,848 -> 12,896, the wet changes, the
  past stays bit-identical).

  THE PRESET PACK (32 -> 37): the five curated bank recipes -- World Bank
  Harvest, World Formant Warp, Character FD Choir, TimePitch Fixed, Tight
  Varispeed (the 12 st envelope: the 3.0 s worst-case Lambda drops to
  0.2 s -- the reach-for-latency trade). The matcher compares the bag too
  (a hand tweak on any canonical slot drops the strip to Custom).

  THE BACKEND-NEUTRALITY LAW (the probe's crown): for EVERY engine choice
  at mix 0, the R56 module renders bit-identically to the R49 module's
  default -- 0/144000, engine by engine, across the version line. The
  r56 coexistence probe: ALL LAWS HOLD (47 checks), including the v10 ->
  v12 state chain and the new law.

CONTENTS:
  PitchLab_Lagrange6_Balanced_R56.vst3/   the Linux x64 VST3 bundle
      Contents/x86_64-linux/              the module (R56 FUIDs, 1.17.0)
      Contents/Resources/Presets/PitchLab/  the 37 factory programs
  PresetPack/                             the standalone .vstpreset pack
  PITCHLAB_ROUND56_FINDINGS.md            the findings (English)
  r56_coexistence.cpp                    the R49-vs-R56 probe source
  r56_editor.png                          the 784x952 editor (the BANKS panel)
  Verification/                           the full local verification logs:
      r56_core_suite_release.json         the 177-case core suite
      wrapper_tests.txt                   the 60-case wrapper suite
      module_integration.json             the 19-case module suite
      ui_tests.txt                        the 19-case UI suite (real X11)
      validator.txt                       the 47-test SDK conformance
      dual_nulltest.txt + .json           the R56 FUID-pair nulltest
      coexistence.txt                     the probe's ALL LAWS HOLD
      linux_machinecode.txt              the SIMD gates (ymm/vfmadd/cpuid)

IDENTITY: the R56 FUID matrix (mint law v1) -- hosts key plugins by the
processor class FUID, so the R56 installs SIDE BY SIDE with every earlier
round (A/B inside one host). The state blob stays 'OVR1'-family: every
older round's session restores into R56 (the v1..v11 chain; the bag
section takes the R55 constants).
