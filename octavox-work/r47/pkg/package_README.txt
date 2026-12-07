PITCHLAB R47 — THE PER-VOICE PAN + THE CENTERED STAGE
=====================================================

This is the R47 delivery of the PitchLab Harmonizer research line (the
user's left-bias report on the PAN control + the per-voice pan
request).

CONTENTS
--------

PitchLab_Lagrange6_Balanced_R47.vst3/
    The plugin (Linux x64, VST3 single-component). The round-tagged
    identity (processor {4B076C76-513E-7745-1A1B-83303A89017C}) makes
    it a DISTINCT plugin from every earlier round — install side by
    side and A/B them. The 28 factory programs are installed in
    Contents/Resources/Presets/PitchLab/ (host preset browsers find
    them there) AND reachable from the editor's PRESET strip.

    WHAT CHANGED (see PITCHLAB_ROUND47_FINDINGS.md for the full
    record):

    1. THE CENTERED STAGE (the left-bias fix). The old automatic
       even-slot grid anchored voice 0 — the FUNDAMENTAL, the series'
       dominant partial — at HARD LEFT at every spread (measured
       energy-weighted centroid of the Harmonic Series preset:
       -0.849 on a [-1,+1] stage — essentially mono left; Natural
       Harmonic -0.896; a single manual voice was hard left too,
       regardless of the active count). THE FIX: the spectral
       family's CENTERED-FAN grid — the fundamental dead center, the
       partials unfolding in symmetric pairs (the loud low partials
       near the center, the quiet high ones at the edges; centroid
       now -0.02..-0.05 on every spectral recipe) — and the manual
       layer's auto grid RETIRED: a manual voice stands dead center
       until you place it.

    2. THE PER-VOICE PAN (the user's request). Eight new parameters
       (ids 55..62, appended — DAW automation compatible): one
       L/R position per voice, [-1,+1], default 0 = dead center
       (bit-neutral). On the UI: a PAN row in the voice panel — one
       center-anchored L [bar] R per voice, double-click = dead
       center. Manual mode: the voice's own position. Chord mode:
       the knob OFFSETS the recipe slot's position — nudge any
       preset voice without leaving the preset.

    3. THE HONEST RENAME. The old single "Chord Pan" knob was never
       a balance — it is the stage WIDTH scaler. R47 retitles it
       "Voice Spread" (title-only: ids, domains and state layout
       unchanged; v7 sessions and all automation load unchanged —
       blob v8 appends the eight pan doubles at their neutral 0).

    Equal-power-x2 pan law throughout (gainL^2+gainR^2 = 2): a panned
    voice keeps its energy; every default-surface render is
    bit-identical to R46. Core 16.12.0, plugin 1.10.0.

PresetPack/
    The 28 factory programs as standalone .vstpreset files (the same
    set installed inside the bundle).

Verification/
    The full local matrix (the CI gates): core 173/173 Release +
    173/173 ASan/UBSan (zero reports; the new r47_centered_fan_stage
    case — the centroid/mirror/equal-power gates), wrapper 31/31 (the
    single-voice-dead-center fix gate: bit-exact dual mono at full
    spread), module integration 19/19 on this bundle, UI 15/15 under
    real X11 (the per_voice_pan interaction case), SDK validator
    47/47, the machine-code record (ymm=230 vfmadd=11 — identical
    SIMD counts to R46), the bench JSON.

PITCHLAB_ROUND47_FINDINGS.md
    The full round record: the old PAN control's real role (answered),
    the measured root cause, the fan law, the per-voice pan contract,
    bit-neutrality and blob compatibility, the honest CPU ledger.

The Windows x64 twin is built by CI on the push (Zig 0.13.0
cross-build, the documented R43-W path).
