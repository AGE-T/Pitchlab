# OCTAVOX native DSP core build (15.0.0)
# [R16-P1 CORRECTION, 2026-10-28: header was "round 12" — superseded; the
# project() version below has been 15.0.0 since the round-15 delivery.]
# Requires CMake >= 3.16 and a C++17 compiler. Builds:
#   octavox_dsp      static library (the DSP core)
#   octavox_tests    correctness + unity regression suite (JSON results)
#   octavox_bench    release benchmark (JSON results)
#
# Standard build:
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build -j
#   ./build/octavox_tests --json results.json
#   ./build/octavox_bench --json bench.json
#
# Sanitizer build (address + undefined, GCC or Clang):
#   cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug \
#         -DENABLE_SANITIZERS=ON
#   cmake --build build-asan -j
#   ./build-asan/octavox_tests --json results_asan.json
#
# R15-P2 SALVAGE NOTE (2026-10-26, historical record): this CMakeLists was
# restored from the intact 15.0.0 tree after the second environment reset,
# minus the octavox_r14probe target (its source cli/r14recovery_probe.cpp
# was lost with the tree; see evidence/analysis_round15/NOTES_R15P2.md).
# At salvage time src/dsp.cpp was missing and had to be recovered before
# anything built.
# [R16-P1 CORRECTION, 2026-10-28: the MISSING-dsp.cpp statement above is
# SUPERSEDED — src/dsp.cpp was re-implemented by R15-REB1 (verified
# bit-neutral vs 12.0.0 by the four reference hashes in
# r15_reference_hashes.txt) and the tree builds and passes 85/85
# (release + ASan/UBSan). Kept for the correction history; see
# evidence/analysis_round16/R16_P1_RECONCILIATION_LOG.md.]

cmake_minimum_required(VERSION 3.16)
project(octavox_native LANGUAGES CXX VERSION 16.0.0)

option(ENABLE_SANITIZERS "Build with ASan+UBSan" OFF)
# R19: stage-attribution instrumentation (a SEPARATE profiling build; the
# default/plain build is bit-exact and ships). Adds OCTAVOX_STAGE_TIMERS to
# the DSP core and the bench so bench --stages collects per-stage cycle
# counters (pure observer; see include/octavox/stageprof.hpp).
option(OCTAVOX_STAGE_TIMERS "Instrument the core with stage cycle counters" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(octavox_dsp STATIC src/dsp.cpp src/simd_dispatch.cpp src/stereo_width.cpp src/low_end.cpp src/chord.cpp src/dynamics.cpp)
target_include_directories(octavox_dsp PUBLIC include src)
if(OCTAVOX_STAGE_TIMERS)
    target_compile_definitions(octavox_dsp PUBLIC OCTAVOX_STAGE_TIMERS=1)
endif()

# ---------------------------------------------------------------------------
# R52 (the Bank Kernel): the collector engine-kit extraction (exteng/) —
# verbatim engine sources (the pitchlab namespace) + the wrapper-side
# kernel. Own code -Werror, vendored/extraction code -w where applicable.
# ---------------------------------------------------------------------------
# R55: the vendored WORLD vocoder library (modified-BSD, WORLD v1.0.1 by
# M. Morise, the ORIGIN.toml pin under exteng/world/) — a SEPARATE static
# library, the collector's own pitchlab_world target mirrored verbatim
# (the vendored -w lane; -ffp-contract=off pins our builds' determinism).
add_library(octavox_world STATIC
    exteng/world/src/cheaptrick.cpp
    exteng/world/src/codec.cpp
    exteng/world/src/common.cpp
    exteng/world/src/d4c.cpp
    exteng/world/src/dio.cpp
    exteng/world/src/fft.cpp
    exteng/world/src/harvest.cpp
    exteng/world/src/matlabfunctions.cpp
    exteng/world/src/stonemask.cpp
    exteng/world/src/synthesis.cpp
    exteng/world/src/synthesisrealtime.cpp)
target_include_directories(octavox_world SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/exteng/world/src)
target_compile_features(octavox_world PRIVATE cxx_std_20)
set_target_properties(octavox_world PROPERTIES
    POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(octavox_world PRIVATE /W0)
    target_compile_definitions(octavox_world PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(octavox_world PRIVATE -w -ffp-contract=off)
endif()

add_library(octavox_exteng STATIC
    exteng/exteng.cpp
    exteng/core/engine_registry.cpp
    exteng/core/resampler.cpp
    exteng/engines/vardelay_engine.cpp
    exteng/engines/pv_classic_engine.cpp
    exteng/engines/pv_phaselocked_engine.cpp
    exteng/engines/varispeed_engine.cpp
    exteng/engines/timepitch_engine.cpp
    exteng/engines/signalsmith_engine.cpp
    exteng/engines/world_engine.cpp
    exteng/analysis/spectral.cpp
    exteng/analysis/pitch_tracker.cpp
    exteng/analysis/pitch_tracker_streaming.cpp
    src/voice_bank_host.cpp)
target_include_directories(octavox_exteng PUBLIC include src exteng)
target_link_libraries(octavox_exteng PUBLIC octavox_world)
# R54: the Signalsmith Stretch 1.4.0 + signalsmith-linear 0.6.4 vendoring
# (MIT, the ORIGIN.toml pins under exteng/signalsmith-{stretch,linear}/).
# Header-only, consumed as SYSTEM headers (the collector's own third-party
# rule: the library is NOT warning-clean under -Wall -Wextra; the engine
# wrapper additionally guards its include with pragma diagnostic push/pop).
target_include_directories(octavox_exteng SYSTEM PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/exteng/signalsmith-stretch/include
    ${CMAKE_CURRENT_SOURCE_DIR}/exteng/signalsmith-linear/include)
# R53: pocketfft (header-only, BSD-3, the ORIGIN.toml pin under
# exteng/pocketfft/) resolves through the exteng/ include root — it is
# warning-clean under the collector's own -Werror CI at the pinned commit
# (002f8ed1), so it rides the normal include path (no vendored -w lane
# needed; the collector's own third-party rule applies only if it ever warns).
# C++20: the pool's atomic::wait/notify (the collector's own language level;
# the frozen WORLD pattern). The rest of the project stays C++17.
set_target_properties(octavox_exteng PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_compile_options(octavox_exteng PRIVATE -Wall -Wextra -Werror)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # the frozen determinism law (the collector's §7.5): no FMA contraction
    target_compile_options(octavox_exteng PRIVATE -ffp-contract=off)
endif()

# ---------------------------------------------------------------------------
# R24 (PitchLab SIMD round): the ISA-extended kernel units. They link INTO
# the baseline library but are compiled with their own ISA flags:
#   src/simd_avx2.cpp  -mavx2        -ffp-contract=off  (no FMA anywhere)
#   src/simd_fma.cpp   -mavx2 -mfma  -ffp-contract=off  (explicit fused ops)
# The library still loads and runs on EVERY x86-64 processor: the dispatch
# table (src/simd_dispatch.cpp, baseline ISA) only hands these entry points
# to code after CPUID clears the feature. On non-x86 targets the units are
# absent from the build and every non-Scalar mode is rejected at prepare()
# (simd::isaUnitsCompiled() == false). MSVC: /arch:AVX2 is the closest
# switch (it enables AVX2+FMA together); the kernels are explicit-intrinsic
# code and MSVC's default /fp:precise does not contract scalar expressions.
# ---------------------------------------------------------------------------
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86|x86)$")
    target_sources(octavox_dsp PRIVATE src/simd_avx2.cpp src/simd_fma.cpp)
    if(MSVC)
        set_source_files_properties(src/simd_avx2.cpp src/simd_fma.cpp
            PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    else()
        set_source_files_properties(src/simd_avx2.cpp PROPERTIES
            COMPILE_OPTIONS "-mavx2;-ffp-contract=off")
        set_source_files_properties(src/simd_fma.cpp PROPERTIES
            COMPILE_OPTIONS "-mavx2;-mfma;-ffp-contract=off")
    endif()
endif()

if(ENABLE_SANITIZERS)
    message(STATUS "octavox: sanitizers ON (address+undefined)")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address,undefined)
else()
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        # R17-P2: MSVC uses CMake's own Release defaults (/O2); the explicit
        # -O2 stays for GCC/Clang (unchanged behaviour on the verified path).
        if(NOT MSVC)
            add_compile_options(-O2)
        endif()
    endif()
endif()

# ---------------------------------------------------------------------------
# Test harness (correctness + unity regression; gated by exit code)
# R16-P2: build-type / sanitizer compile definitions so the JSON environment
# record reports them (-DOCTAVOX_BUILD_TYPE="Release", -DOCTAVOX_SANITIZERS=1).
# ---------------------------------------------------------------------------
add_executable(octavox_tests
    tests/test_main.cpp
    tests/wav_io.cpp
    tests/alloc_counter.cpp
)
target_link_libraries(octavox_tests PRIVATE octavox_dsp)
target_compile_definitions(octavox_tests PRIVATE
    OCTAVOX_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
)
if(ENABLE_SANITIZERS)
    target_compile_definitions(octavox_tests PRIVATE OCTAVOX_SANITIZERS=1)
endif()

# ---------------------------------------------------------------------------
# Native WAV->WAV demo CLI (harness utility for cross-language metrics)
# (round-12 version restored from the round-12 evidence package)
# ---------------------------------------------------------------------------
add_executable(octavox_cli
    cli/octavox_cli.cpp
    tests/wav_io.cpp
)
target_link_libraries(octavox_cli PRIVATE octavox_dsp)
target_include_directories(octavox_cli PRIVATE tests)
if(NOT MSVC)  # R17-P2: -Wall/-Wextra are GCC/Clang options
    target_compile_options(octavox_cli PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R15-REB1 neutrality reference capture: four deterministic configs ->
# FNV-1a-64 hashes over the output float bits. The 12.0.0-vs-15.0.0
# bit-identity gate (uses only the round-12 public API so the identical
# logic links against both cores). Recorded hashes:
# native/r15_reference_hashes.txt. --probe96 = detector-at-96kHz probe.
# ---------------------------------------------------------------------------
add_executable(octavox_r15refcap
    cli/r15ref_capture.cpp
)
target_link_libraries(octavox_r15refcap PRIVATE octavox_dsp)
if(NOT MSVC)  # R17-P2: -Wall/-Wextra are GCC/Clang options
    target_compile_options(octavox_r15refcap PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R19 offline click scanner (discontinuity + wrap/commit correlation report;
# WAV + JSON outputs). Harness tool like the CLI above.
# ---------------------------------------------------------------------------
add_executable(octavox_r19_clickscan
    cli/r19_clickscan.cpp
    tests/wav_io.cpp
)
target_link_libraries(octavox_r19_clickscan PRIVATE octavox_dsp)
target_include_directories(octavox_r19_clickscan PRIVATE tests)
if(NOT MSVC)
    target_compile_options(octavox_r19_clickscan PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R19 deterministic Lagrange6-vs-ObsKernel6 null test (32-bit float WAVs +
# metric JSON; the dual-interpolation verification tool).
# ---------------------------------------------------------------------------
add_executable(octavox_r19_nulltest
    cli/r19_nulltest.cpp
    tests/wav_io.cpp
)
target_link_libraries(octavox_r19_nulltest PRIVATE octavox_dsp)
target_include_directories(octavox_r19_nulltest PRIVATE tests)
if(NOT MSVC)
    target_compile_options(octavox_r19_nulltest PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R19 dual-variant performance/quality comparison (interp-specific CPU,
# total CPU, pitch accuracy, THD+N, max step -- Lagrange6 vs ObsKernel6).
# ---------------------------------------------------------------------------
add_executable(octavox_r19_variant_metrics
    cli/r19_variant_metrics.cpp
)
target_link_libraries(octavox_r19_variant_metrics PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r19_variant_metrics PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R20-P2: the real-material three-detector comparison tool (see the file
# header for the corpus + metrics contract). Optional trajectory CSVs for
# visualisation; JSON record for the evidence archive.
# ---------------------------------------------------------------------------
add_executable(octavox_r20_detcompare
    cli/r20_detcompare.cpp
)
target_link_libraries(octavox_r20_detcompare PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r20_detcompare PRIVATE -Wall -Wextra)
endif()

# R20-P3: the deterministic dual-mono / stereo integrity tool.
add_executable(octavox_r20_dualmono
    cli/r20_dualmono.cpp
)
target_link_libraries(octavox_r20_dualmono PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r20_dualmono PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R21 tools:
#  * r21_realaudio -- the real-audio (external WAV) three-detector
#    comparison harness (the synthetic R20 corpus stays a SEPARATE
#    category via octavox_r20_detcompare).
#  * r21_fmin -- the configurable minimum detection frequency battery
#    (Config::f0_min candidates 32.7/41.2/55/60/80/110 Hz).
#  * r21_stereo -- the deterministic stereo/voice-delay/harmony-map matrix
#    (the four distinguished behaviour classes; corrects the R20
#    "equal default delays" reading).
#  * r21_harmony -- the independent harmony mapper's reference-vector
#    verifier (docs/R21_HARMONY_MAPPER_SPEC.md).
# ---------------------------------------------------------------------------
add_executable(octavox_r21_realaudio
    cli/r21_realaudio.cpp
    tests/wav_io.cpp
)
target_link_libraries(octavox_r21_realaudio PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r21_realaudio PRIVATE -Wall -Wextra)
endif()

add_executable(octavox_r21_fmin
    cli/r21_fmin.cpp
)
target_link_libraries(octavox_r21_fmin PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r21_fmin PRIVATE -Wall -Wextra)
endif()

add_executable(octavox_r21_stereo
    cli/r21_stereo.cpp
    tests/wav_io.cpp
)
target_link_libraries(octavox_r21_stereo PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r21_stereo PRIVATE -Wall -Wextra)
endif()

add_executable(octavox_r21_harmony
    cli/r21_harmony.cpp
    src/harmony.cpp
)
target_include_directories(octavox_r21_harmony PRIVATE include src)
if(NOT MSVC)
    target_compile_options(octavox_r21_harmony PRIVATE -Wall -Wextra)
endif()

# R22-P1: the Minimum Pitch signal-path battery (10 tones x 4 floors x
# 3 transpositions x 3 detectors; the 8-level chain measured end-to-end
# with the verdict taxonomy).
add_executable(octavox_r22_minpitch
    cli/r22_minpitch.cpp
)
target_link_libraries(octavox_r22_minpitch PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r22_minpitch PRIVATE -Wall -Wextra)
endif()


# ---------------------------------------------------------------------------
# Benchmark (release; deterministic LCG input identical to the Python side)
# R15-P2: 96 kHz variants + the per-voice-surface case (see bench_main.cpp).
# R16-P2: 13th case mono_8v_b128_96k_ctrl512 + case selection + the JSON
# environment record (build-type/sanitizer compile definitions as above).
# ---------------------------------------------------------------------------
add_executable(octavox_bench
    bench/bench_main.cpp
    tests/alloc_counter.cpp
)
target_link_libraries(octavox_bench PRIVATE octavox_dsp)
target_compile_definitions(octavox_bench PRIVATE
    OCTAVOX_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
)
if(ENABLE_SANITIZERS)
    target_compile_definitions(octavox_bench PRIVATE OCTAVOX_SANITIZERS=1)
endif()

# Silence the (intended) alloc-counter note in release builds.
# R17-P2: -Wall/-Wextra are GCC/Clang options (cl.exe accepts -Wall but not
# -Wextra); guarded so the same CMakeLists drives an MSVC build.
if(NOT MSVC)
    target_compile_options(octavox_tests PRIVATE -Wall -Wextra)
    target_compile_options(octavox_bench PRIVATE -Wall -Wextra)
    target_compile_options(octavox_dsp PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R23 (PitchLab YIN research round) instruments
# ---------------------------------------------------------------------------
add_executable(octavox_r23_minpitch_v2
    cli/r23_minpitch_v2.cpp
)
target_link_libraries(octavox_r23_minpitch_v2 PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r23_minpitch_v2 PRIVATE -Wall -Wextra)
endif()

add_executable(octavox_r23_yin_reference
    cli/r23_yin_reference.cpp
)
if(NOT MSVC)
    target_compile_options(octavox_r23_yin_reference PRIVATE -Wall -Wextra)
endif()

add_executable(octavox_r23_detector_compare
    cli/r23_detector_compare.cpp
)
target_link_libraries(octavox_r23_detector_compare PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r23_detector_compare PRIVATE -Wall -Wextra)
endif()

add_library(octavox_pitch_control STATIC src/pitch_control.cpp)
target_include_directories(octavox_pitch_control PUBLIC include)
# R23 packaging fix: src/dsp.cpp references PitchControlLayer (the
# tracking_gate integration), so the DSP core publicly depends on the
# control layer — every target linking octavox_dsp gets it transitively
# and a FRESH cmake build links (the delta package previously failed at
# `undefined reference to octavox::PitchControlLayer::*`).
target_link_libraries(octavox_dsp PUBLIC octavox_pitch_control)

add_executable(octavox_r23_control_battery
    cli/r23_control_battery.cpp
)
target_link_libraries(octavox_r23_control_battery PRIVATE octavox_pitch_control)
if(NOT MSVC)
    target_compile_options(octavox_r23_control_battery PRIVATE -Wall -Wextra)
endif()

add_executable(octavox_r23_artifacts
    cli/r23_artifacts.cpp
)
target_link_libraries(octavox_r23_artifacts PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r23_artifacts PRIVATE -Wall -Wextra)
endif()

add_executable(octavox_r23_integration_check
    cli/r23_integration_check.cpp
)
target_link_libraries(octavox_r23_integration_check PRIVATE octavox_dsp octavox_pitch_control)
if(NOT MSVC)
    target_compile_options(octavox_r23_integration_check PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R32-W: the EXPLICIT-CPUID CROSS-CHECK (ported from the R24-W corrective
# delta; validates the exact Windows detection algorithm on real Linux
# hardware). Compiles the dispatch TU with -DOCTAVOX_FORCE_EXPLICIT_CPUID
# and compares cpuid_explicit::detect() against the compiler's own
# __builtin_cpu_supports -- they must AGREE on both features (exit 0).
# ---------------------------------------------------------------------------
add_executable(octavox_r24w_cpuid_check
    cli/r24w_cpuid_check.cpp
    src/simd_dispatch.cpp
    src/simd_avx2.cpp
    src/simd_fma.cpp
)
target_include_directories(octavox_r24w_cpuid_check PRIVATE include src)
target_compile_definitions(octavox_r24w_cpuid_check PRIVATE
    OCTAVOX_FORCE_EXPLICIT_CPUID=1)
if(NOT MSVC)
    target_compile_options(octavox_r24w_cpuid_check PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R38: the harmonics-layer real-material flicker probe (the audit's
# measuring instrument; see cli/r38_flicker_probe.cpp).
# ---------------------------------------------------------------------------
add_executable(octavox_r38_probe
    cli/r38_flicker_probe.cpp
)
target_link_libraries(octavox_r38_probe PRIVATE octavox_dsp)
if(NOT MSVC)
    target_compile_options(octavox_r38_probe PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R52: the PACED BANK CAPACITY MATRIX + the zero-fallback admission gate
# (the §11.3/§11.4 instruments). Drives the VoiceBankHost kernel directly
# (octavox_exteng); C++20 like the kernel (the pool's atomics); POSIX
# clock_nanosleep/getrusage -- a LINUX/UNIX evidence tool (the CI leg).
# ---------------------------------------------------------------------------
# R58: the user-state probe (the owner's stutter report's own instrument)
add_executable(octavox_r58_user_state
    cli/r58_user_state_probe.cpp)
target_link_libraries(octavox_r58_user_state PRIVATE octavox_exteng)
target_include_directories(octavox_r58_user_state PRIVATE include src exteng)
target_compile_options(octavox_r58_user_state PRIVATE -O2)

add_executable(octavox_r52_capacity
    cli/r52_capacity.cpp
)
# R55: the WORLD bank offline drive probe (the round's evidence tool --
# the emission-pump saga's instrument: the offline drive that exposed the
# frozen-frontier deadlock and the destruction race; kept for R56+)
add_executable(octavox_r55_world_probe
    cli/r55_world_probe.cpp
)
# R55: the RAW WORLD engine probe (the saga's isolation instrument --
# drives the engine directly, no kernel: proved the engine's own pool
# completes chunks asynchronously and the emission lag; kept for R56+)
add_executable(octavox_r55_raw_world_probe
    cli/r55_raw_world_probe.cpp
)
# R54 investigation: the pv production-reach probe (temporary)
add_executable(octavox_r54_pv_reach_probe
    cli/r54_pv_reach_probe.cpp
)
target_link_libraries(octavox_r54_pv_reach_probe PRIVATE octavox_exteng)
set_source_files_properties(cli/r54_pv_reach_probe.cpp PROPERTIES
    COMPILE_OPTIONS "-std=c++20")
# R54 investigation: the timepitch any-block-split determinism probe (temporary)
add_executable(octavox_r54_tp_split_probe
    cli/r54_timepitch_split_probe.cpp
)
target_link_libraries(octavox_r54_tp_split_probe PRIVATE octavox_exteng)
set_source_files_properties(cli/r54_timepitch_split_probe.cpp PROPERTIES
    COMPILE_OPTIONS "-std=c++20")
add_executable(octavox_r54_kernel_pair_probe
    cli/r54_kernel_pair_probe.cpp
)
target_link_libraries(octavox_r54_kernel_pair_probe PRIVATE octavox_exteng)
set_source_files_properties(cli/r54_kernel_pair_probe.cpp PROPERTIES
    COMPILE_OPTIONS "-std=c++20")
target_link_libraries(octavox_r52_capacity PRIVATE octavox_exteng)
target_link_libraries(octavox_r55_world_probe PRIVATE octavox_exteng)
target_link_libraries(octavox_r55_raw_world_probe PRIVATE octavox_exteng)
if(MSVC)
    set_source_files_properties(cli/r52_capacity.cpp PROPERTIES
        COMPILE_OPTIONS "/std:c++20")
    set_source_files_properties(cli/r55_world_probe.cpp PROPERTIES
        COMPILE_OPTIONS "/std:c++20")
else()
    set_source_files_properties(cli/r52_capacity.cpp PROPERTIES
        COMPILE_OPTIONS "-std=c++20")
    set_source_files_properties(cli/r55_world_probe.cpp PROPERTIES
        COMPILE_OPTIONS "-std=c++20")
    target_compile_options(octavox_r52_capacity PRIVATE -Wall -Wextra)
endif()
