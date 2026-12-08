PitchLab R49 -- the Section-Wandering Stage (the Chord Architecture's fourth stage)
===================================================================================

WHAT'S NEW (R49):
  The choir's spatial breath: each register SECTION of the choir slowly
  trades its place on the stage (the section block walk, +-0.40, one shared
  LFO per section) while each singer drifts around the moving section (the
  within-section shuffle, +-0.15), and each section doubler's Haas trail
  breathes WITHIN the section band [8, 40] ms (never combs into the leader,
  never detaches into an echo) -- the whole standing picture on ONE Chord
  Wander knob [0,1], default 0 = bit-neutral. The morph's endpoint law
  SURVIVES the wander layer (probe-measured across rounds: R49 at morph 1.0
  + wander 0 == R48 running the plain target, 0/144000).

  THE ROUND'S OWN FINDINGS (the honest audit): the R48 morph presets
  shipped with their morph edits silently dropped (the setter lacked the
  ids; "Choir Morph" sounded as plain Maj9) -- FIXED here, decode-verified;
  the R48 coexistence probe's [6] was vacuous (its "active surface" never
  reached the audio mirror) -- the R49 probe drives the surface the way a
  host does and the chain law holds on the restore path, 0/144000.

CONTENTS:
  PitchLab_Lagrange6_Balanced_R49.vst3/   the Linux x64 VST3 bundle
      Contents/x86_64-linux/              the module (R49 FUIDs, 1.12.0)
      Contents/Resources/Presets/PitchLab/  the 32 factory programs
  PresetPack/                             the standalone .vstpreset pack
  OCTAVOX_R49_SECTION_WANDERING.md        the round doc (Hungarian)
  PITCHLAB_ROUND49_FINDINGS.md            the findings (English)
  r49_coexistence.cpp                     the R48-vs-R49 probe source
  Verification/                           the full local verification logs:
      r49_core_suite_release.json/.txt    core 177/177 (Release)
      r49_core_suite_asan.json/.txt       core 177/177 (ASan/UBSan, zero)
      wrapper.txt                         wrapper 36/36
      module.txt / module_integration.json  module 19/19 (real bundle)
      ui.txt                              UI 17/17 (real X11)
      validator.txt                       Steinberg validator 47/47
      coexistence.txt                     the probe: ALL LAWS HOLD
      dual_nulltest.txt                   the nulltest: PASS 3/3
      r49_bench.json                      the 22-row CPU ledger
      linux_machinecode.txt               ymm=230 vfmadd=11 (R48-identical)
  r49_editor.png                          the editor (784x776, the WANDER row)

INSTALL (Linux):
  Copy the .vst3 directory into ~/.vst3/ (or /usr/lib/vst3/). The presets
  install with the bundle (Contents/Resources/Presets/PitchLab/) -- hosts
  that read factory presets from the bundle serve all 32 programs; for
  hosts that want files, copy PresetPack/ into the host's preset folder.

IDENTITY:
  Core 16.14.0, plugin 1.12.0, R49 FUIDs (Lagrange6 Balanced processor
  {39D5EB3E-140662C1-4CF51779-8EC99CDD}), blob v10 (every v1..v9 blob
  restores). Installs side by side with every earlier round (the R40
  versioned-build law).
