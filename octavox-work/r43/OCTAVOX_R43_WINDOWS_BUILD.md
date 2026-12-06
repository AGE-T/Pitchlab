# OCTAVOX R43-W — WINDOWS x64 BUILD OF THE CHORD DYNAMICS DELIVERY

**Scope note (standing):** clean-room PitchLab research line
(octavox-native 16.8.0, wrapper identity 1.6.0, R43 round tag). The original
Ox.vst3 was **never executed** in this project — every original-behaviour
claim cites the published static-audit record (R26–R30). This round
**ports the delivered R43 feature set to Windows x64**; it changes no DSP
law and no parameter.

## 0. What this round delivers

The R43 Chord Dynamics VST3 was **Linux-only** at delivery time. This round
restores the recorded Windows cross pipeline (the R21/R22/R24-W/R32
toolchain deviation) and delivers
**`PitchLab_Lagrange6_Balanced_R43.vst3` for Windows x64** — the complete
R43 feature set on the platform the original Octavox RE target runs on:

- the **Chord Architecture**: the static layer (Chord Mode id 50, Off + 13
  seeded presets; the R button id 51 random chord with the splitmix64 seed
  law) and the **dynamic layer** — the Shepard glide (id 52, the 4-octave
  tent window riding the motor's own glide), the seeded per-voice drift
  (id 53) and the per-voice pan (id 54, the equal-power-x2 pinned tables);
- the **55-parameter surface** (ids 0..54, the append law intact) and the
  **versioned state blob v7** (`'OVR1'`, 592 bytes; every v1..v6 blob
  restores at the dynamic defaults 0/0/0);
- the R31 **pitch telemetry** vendor interface
  (IPitchTelemetry IID D1A60F31-8C4B-4E39-9A67-31D1-8E4F5A21);
- the R33 **minimal editor** — for the FIRST TIME on Windows: the Win32
  platform layer (RegisterClassExW/CreateWindowExW + the DIB renderer
  through gdi32/user32) that had been authored since R33 and is now
  actually shipped and structurally verified;
- the **24-program factory preset pack** (.vstpreset, byte-identical to
  the Linux delivery's) installed in
  `Contents/Resources/Presets/PitchLab/` **and** shipped as a standalone
  `PresetPack/` folder;
- the R24 SIMD capability layer with **runtime CPUID+XGETBV detection**
  (AVX2 auto, FMA opt-in) — present in the Windows binary (§3).

Package: `public/PitchLab_R43_ChordDynamics_Windows_x64.zip` (bundle +
PDB + PresetPack + README + this report + the R43 round report + the
verification logs; SHA-256 sidecar alongside).

## 1. Toolchain restoration (the third re-acquisition)

The sandbox resets had lost the Zig toolchain again (it never lives in the
repo). Re-downloaded **Zig 0.13.0** from ziglang.org
(`zig-linux-x86_64-0.13.0.tar.xz`, 47 MB, installed at `~/toolchains/`
outside the repository) — the exact recorded toolchain deviation behind
the accepted R21/R22/R24-W/R32 Windows deliveries: `zig c++ -target
x86_64-windows-gnu` (clang/LLVM 18.1.6 frontend, lld, mingw-w64 headers,
static libc++) producing genuine PE32+ x64 modules with the Microsoft x64
ABI. The env-driven wrapper scripts (`octavox-work/r24/win-zig/`:
zig-cc.sh/zig-cxx.sh resolve `$ZIG_BIN` or `~/toolchains/…`) worked
unchanged; `zig-win-toolchain.cmake` (MINGW=1, the SDK shim path) and the
two host bridges (`moduleinfotool-host.sh` with
`OCTAVOX_TWIN_MODULEINFO`, the no-op `host-shims/attrib`) worked unchanged.
No MSVC, no Windows SDK, no wine in this sandbox (PE execution BLOCKED;
same honesty note as R24-W/R32-W).

One environment defect found and fixed this round: the `host-shims/attrib`
no-op had lost its execute bit in the sandbox copy — the SDK post-build
(`attrib +s` on desktop.ini/PlugIn.ico) failed with "Permission denied"
AFTER the module had already linked. `chmod +x` restored it; the build
then completed. (Recorded so the next restoration checks the bit first.)

## 2. The two R32-W defect classes — NOT present (already in-tree)

R32-W had to port two Windows-portability fixes (the missing compiler-rt
`cpu_model` runtime -> the explicit CPUID+XGETBV detection path; the stale
`OCTAVOX_X86_MSVC` capability gates that would have dead-stripped the
SIMD kernels). Both fixes have been part of the source line since R32
(`src/simd_cpuid_explicit.h`, the `OCTAVOX_X86_EXPLICIT` gates), so this
round only had to **verify** them:

- the on-hardware cross-check (`octavox_r24w_cpuid_check`: the exact
  Windows algorithm vs the compiler's own resolver on the same silicon):
  **AGREE** (avx2=1 fma=1 both paths);
- the machine-code gate (§3): the final DLL carries
  **ymm=275 vfmadd=26 cpuid=3 xgetbv=1** — the IDENTICAL counts to the
  R32-W record and to every R35–R43 Linux machine-code record: every
  256-bit instruction originates from the two ISA kernel units, the
  explicit detection is the Windows path, and nothing regressed.

## 3. Verification (all gates green; fresh builds, no cache reuse)

| gate | result |
|---|---|
| core suite (Release, fresh build_r43w) | **163/163** (29.0 s); 16.8.0 |
| core suite (ASan/UBSan, fresh build_r43w_asan) | **163/163, zero sanitizer reports** (206 s) |
| explicit-cpuid cross-check (Linux hardware) | **AGREE** (avx2=1 fma=1 both paths) |
| VST3 wrapper tests (Linux twin) | **30/30** (incl. the chord-dynamics apply/bit-exact/pan/determinism cases) |
| module integration (fresh twin bundle) | **19/19** (55 parameters, blob 592 B, bit-exact process, latency 2304) |
| Steinberg validator (Linux twin) | **47/47** |
| UI tests (Linux twin, real X11) | **13/13** |
| R43 coexistence probe (R42 delivery bundle vs the fresh R43 twin) | **ALL LAWS HOLD** (append law, default lockstep bit-identical, motion/drift/pan laws, v7/v6 state chain) |
| preset pack regeneration | **24/24 byte-identical** to the delivered R43 pack |
| Windows module machine-code + structure | per-TU ISA flags exact; **ymm=275 vfmadd=26 cpuid=3 xgetbv=1** (arithmetic closes: 207 simd_avx2 + 68 simd_fma; chord/dynamics/low_end/stereo_width objects contribute ZERO); 119/123 kernel byte-sequences verbatim; PE32+ x86-64 DLL, 712 192 bytes; single export `GetPluginFactory`; imports = **12 Windows system DLLs** (kernel32 + ucrt api-sets + USER32 + GDI32 + ole32 — GDI32 is new vs R32-W: the editor's Win32 layer); processor FUID {204236E4-…} FOUND 3x; IPitchTelemetry IID FOUND; moduleinfo.json byte-identical to the twin's |

The GDI32/USER32 import pair is the editor: R32-W shipped a processor-only
module (the editor did not exist yet); R43-W ships the full R43 surface
including the minimal editor's Win32 platform layer (the same
`octavox_minimal_view.cpp` `_WIN32` branch that has compiled in every
round's cross-configuration check since R33 — now linked and structurally
verified in a shipped module for the first time).

## 4. The package

`public/PitchLab_R43_ChordDynamics_Windows_x64.zip`:
`PitchLab_Lagrange6_Balanced_R43.vst3` (the Windows bundle:
`Contents/x86_64-win/` binary + PDB, `Contents/Resources/moduleinfo.json`
+ `Contents/Resources/Presets/PitchLab/` with all 24 programs, PlugIn.ico,
desktop.ini) + the standalone `PresetPack/` folder + README (install to
the VST3 folder; the preset locations; the IPitchTelemetry spec pointer;
the toolchain honesty note) + the R43 round report + this report + the
full verification logs (`verification/`). SHA-256 sidecar alongside. The
Linux R43 package remains available unchanged.

## 5. Honest limits

- The Windows binary is **cross-built** (the recorded zig deviation), not
  MSVC-native; the sources remain MSVC-ready (the R24-W MSVC instructions
  apply unchanged — the only new MSVC-relevant surface is the editor's
  Win32 layer, plain `<windows.h>`/`<windowsx.h>` code). PE execution was
  not possible in this sandbox — the verification method is the documented
  Linux-twin + machine-code record (the same evidence class behind the
  accepted R24-W/R32-W deliveries). On-target verification remains the
  owner's step.
- Byte-identical rebuilds are not claimed (PE timestamps/checksums, link
  order); the R43-W module is functionally pinned by the twin gates + the
  structural record.
- The editor's Win32 layer is structurally verified (imports, the window
  class registration string, the R43 footer identity in the binary) but —
  like every editor behaviour claim on Linux — its pixel output is
  verified on the twin's X11 path, not on a live Windows host.
- No DAW was involved (standing scope note): validator + SDK loader +
  machine-code accounting are the compatibility evidence.
