PitchLab R48 -- the Morphing Layer (the Chord Architecture's third stage)
==========================================================================

WHAT'S NEW (R48):
  The continuous recipe morph: the live chord (Chord Mode + Chord Seed)
  is the A side; the MORPH TARGET (a second recipe) is the B side; the
  MORPH parameter walks the whole stage picture between them -- every
  voice glides to its seat in the target, the singer lateness and stage
  positions travel, the gain profiles crossfade at EQUAL POWER with the
  count compensation (a crossfading choir must not dip: the R46 doctrine
  carried to the morph). The endpoint laws are bit-exact: morph 0 is the
  live recipe, a full morph IS the target, the identity morph (target ==
  mode) changes nothing.

CONTENTS:
  PitchLab_Lagrange6_Balanced_R48.vst3/   the Linux x64 VST3 bundle
      Contents/x86_64-linux/              the module (R48 FUIDs, 1.11.0)
      Contents/Resources/Presets/PitchLab/  the 30 factory programs
  PresetPack/                             the standalone .vstpreset pack
  OCTAVOX_R48_MORPHING_LAYER.md           the round doc (Hungarian)
  PITCHLAB_ROUND48_FINDINGS.md            the findings (English)
  r48_coexistence.cpp                     the R47-vs-R48 probe source
  Verification/                           the full local verification logs:
      r48_core_suite_release.json/.txt    core 175/175 (Release)
      r48_core_suite_asan.json/.txt       core 175/175 (ASan/UBSan, zero)
      wrapper.txt                         wrapper 34/34
      module.txt / module_integration.json  module 19/19 (real bundle)
      ui.txt                              UI 16/16 (real X11)
      validator.txt                       Steinberg validator 47/47
      coexistence.txt                     the probe: ALL LAWS HOLD
      r48_bench.json                      the 23-row CPU ledger
      linux_machinecode.txt               ymm=230 vfmadd=11 (R47-identical)
  r48_editor.png                          the editor (784x744, the MORPH row)

INSTALL (Linux):
  Copy the .vst3 directory into ~/.vst3/ (or /usr/lib/vst3/). The presets
  install with the bundle (Contents/Resources/Presets/PitchLab/) -- hosts
  that read factory presets from the bundle serve all 30 programs; for
  hosts that want files, copy PresetPack/ into the host's preset folder.

IDENTITY:
  PitchLab Harmonizer Lagrange6 Balanced R48, version 1.11.0
  processor class FUID {9F1D258A-ADD94896-5E66F254-7AA94123}
  core octavox-native 16.13.0; state blob 'OVR1' v9 (v1..v8 restore)

COMPATIBILITY:
  The default surface is bit-identical to R47; every automation id is
  unchanged (ids 63..65 appended); the blob chain v1..v8 restores; the
  28 existing presets are unchanged (the pack grew to 30).
