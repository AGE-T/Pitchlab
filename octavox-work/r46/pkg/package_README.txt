PITCHLAB R46 — THE STEREO LINK + THE EQUAL-POWER VOICE LAW
==========================================================

This is the R46 delivery of the PitchLab Harmonizer research line (the
user's audit request + two bug reports: the moving Haas-like stereo image
from mono/dual-mono material, and the drastic loudness drop with more
voices).

CONTENTS
--------

PitchLab_Lagrange6_Balanced_R46.vst3/
    The plugin (Linux x64, VST3 single-component). The round-tagged
    identity ({EC8B2D30-1D8B4EEC-32381707-4B5F695B}) makes it a DISTINCT
    plugin from every earlier round — install side by side and A/B them.
    The 28 factory programs are installed in
    Contents/Resources/Presets/PitchLab/ (host preset browsers find them
    there) AND reachable from the editor's PRESET strip.

    WHAT CHANGED (see PITCHLAB_ROUND46_FINDINGS.md for the full record):

    1. THE STEREO LINK (the moving-Haas fix). Every mirror engine's
       DETECTOR now analyzes the reference channel's input, so the whole
       control law (pitch estimates, spacing targets, commit timing,
       grain phases) is bit-identical across L and R. MEASURED: a 1-LSB
       inter-channel input difference (the float32 granularity of any
       real "dual mono" render) used to be amplified 25x RMS / 400x peak
       into a continuously wandering inter-channel delay — the "moving
       stereo image + Haas effect" report. Now it propagates at ~1x
       (63..134x reduction; the residual is the output quantization
       itself). Bit-neutral on true dual-mono (0 differing samples,
       re-measured). This is the mature-project law (signalsmith-stretch:
       one shared energy decision summed over all channels; SoundTouch:
       one WSOLA seek offset for the whole interleaved frame).

    2. THE EQUAL-POWER VOICE LAW (the loudness fix). The voice-count
       normalisation changes 1/nActive -> 1/sqrt(nActive): the
       decorrelated voice stacks keep the SOLO's power. MEASURED: the
       8-voice spread chord was -9.1 dB below the solo (the "drastic
       volume drop"), the 12-singer choir -13.7 dB; now -0.1 dB and
       -2.9 dB. The coherent unison worst case is bounded at sqrt(N)
       (16 aligned unison voices = +12.04 dB; float output, no internal
       clipping). Every single-voice render is BIT-IDENTICAL to before.

    3. THE DOUBLER MICRO-DETUNE (the ensemble scatter). A choir singer
       trailing 8..40 ms behind its leader carries a small fixed detune
       (+4/-3/+5/-4 cents): the static comb of exactly-pitched doubling
       smears into a gentle ensemble wash (the "too much phase"
       cancellation the report hypothesized). Leaders and the spectral
       family stay EXACT.

PITCHLAB_ROUND46_FINDINGS.md
    The full round record: the audit method (the measured probe + the
    signalsmith-stretch/SoundTouch reference audit), both root causes,
    the fix laws, the before/after measurement tables, the honest CPU
    ledger (mono 27.45x, stereo 13.79x realtime — the link costs +3.8%
    on the stereo path), and every re-pinned gate.

Probe/
    The audit probe (source + both runs): P1 determinism, P2 the
    divergence amplifier (before: 25x/400x; after: ~1x), P3-P7 the choir
    stereo structure, the loudness law, the section, the presets.

Verification/
    The full local matrix, re-captured at the FINAL 16.11.0 build:
    core 172/172 Release (32 s) AND 172/172 ASan/UBSan (sanitizers:
    true, zero reports), wrapper 31/31, module 19/19, UI 14/14 under
    real X11 (golden 0x0e6f68fcfdd798d1), SDK validator 47/47, the
    bench (mono 27.45x / stereo 13.79x realtime, 0 allocations).

PresetPack/
    The 28 factory programs (.vstpreset) — the same shared table the
    editor's PRESET strip serves.

The Windows x64 twin: the recorded cross-build method (Zig 0.13.0, the
win-zig tree) runs in CI on this exact source; the machine-code gates
verify the twin (the CI log of the delivery push).

CORE 16.10.0 -> 16.11.0 · PLUGIN 1.8.0 -> 1.9.0 · the 55-param surface
and the v7 state blob UNCHANGED (blobs restore across rounds).
