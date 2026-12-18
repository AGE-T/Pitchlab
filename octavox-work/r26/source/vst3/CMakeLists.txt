# ---------------------------------------------------------------------------
# OCTAVOX native core -- VST3 wrapper build (R16-P4b)
# ============================================================================
# Builds (Release by default):
#   octavoxnative               the VST3 plug-in module, bundled by the SDK's
#                               own packaging machinery as OctavoxNative.vst3
#                               (Contents/x86_64-linux/OctavoxNative.so +
#                               Contents/Resources/moduleinfo.json)
#   octavox_vst3_wrapper_tests  the in-process wrapper test suite
#   validator                   the VST3 SDK conformance validator (built by
#                               the SDK unconditionally; run it against the
#                               module -- see VST3_WRAPPER.md)
#
# Requirements: the VST3 SDK v3.7.12_build_20 at VST3_SDK_ROOT (default:
# ../../vst3sdk -- OUTSIDE this evidence tree; the SDK is NOT redistributed
# with the evidence package; see VST3_WRAPPER.md for the pinned-SHA
# acquisition record). The DSP core sources are compiled from ../ (the core
# tree itself stays untouched).
#
# The SDK's own examples and VSTGUI are disabled (no gtk/X11 dependency, no
# GUI -- this is a minimal processor+controller wrapper).
#
# Integration note: the smtg_* packaging macros must be visible in THIS
# scope, so after add_subdirectory(SDK) (which defines the sdk/sdk_hosting/
# moduleinfotool targets) we re-include SMTG_VST3_SDK here and repeat the
# SDK root's platform setup -- the documented external-consumer pattern.
# ---------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.19)
project(octavox_vst3 LANGUAGES CXX VERSION 1.0.0)

set(VST3_SDK_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../vst3sdk" CACHE PATH
    "VST3 SDK root (v3.7.12_build_20; see VST3_WRAPPER.md)")

if(NOT EXISTS "${VST3_SDK_ROOT}/CMakeLists.txt")
    message(FATAL_ERROR
        "VST3 SDK not found at ${VST3_SDK_ROOT}. Set -DVST3_SDK_ROOT=<path> "
        "(see native/vst3/VST3_WRAPPER.md for the pinned-SHA acquisition).")
endif()

# ---------------------------------------------------------------------------
# R18-WDB (Windows dual build): the wrapper's compile-time default
# interpolation -- the VARIANT selection. Exactly one of
#   OCTAVOX_VST3_INTERP_LAGRANGE6 / _LAGRANGE6Q / _OBSKERNEL6
# is defined for every wrapper consumer (module, wrapper reference tests,
# compiled-module integration tests; consumed ONLY via the central helper
# octavox_build_config.h). The GENERIC DSP CORE DEFAULT stays
# Interpolation::Lagrange6 (native/include/octavox/dsp.hpp is UNCHANGED).
#
# The variant also selects the bundle/package name and the VST3 identities
# (display name + per-variant processor class FUID / factory UID -- see
# octavox_build_config.h). The 38-parameter host surface is identical in
# every variant (no host parameter is added for the interpolation).
# ---------------------------------------------------------------------------
set(OCTAVOX_VST3_INTERPOLATION "LAGRANGE6" CACHE STRING
    "VST3 wrapper default interpolation kernel: LAGRANGE6 | LAGRANGE6Q | OBSKERNEL6")
string(TOUPPER "${OCTAVOX_VST3_INTERPOLATION}" OCTAVOX_VST3_INTERPOLATION)
if(NOT OCTAVOX_VST3_INTERPOLATION MATCHES "^(LAGRANGE6|LAGRANGE6Q|OBSKERNEL6)$")
    message(FATAL_ERROR "OCTAVOX_VST3_INTERPOLATION must be one of "
        "LAGRANGE6 | LAGRANGE6Q | OBSKERNEL6 (got: '${OCTAVOX_VST3_INTERPOLATION}')")
endif()

set(OCTAVOX_VST3_DETECTOR "DECIMATED" CACHE STRING
    "VST3 wrapper default pitch detector: DECIMATED | HYBRID | FULLRATE (offline/benchmark only)")
string(TOUPPER "${OCTAVOX_VST3_DETECTOR}" OCTAVOX_VST3_DETECTOR)
if(NOT OCTAVOX_VST3_DETECTOR MATCHES "^(DECIMATED|HYBRID|FULLRATE)$")
    message(FATAL_ERROR "OCTAVOX_VST3_DETECTOR must be one of "
        "DECIMATED | HYBRID | FULLRATE (got: '${OCTAVOX_VST3_DETECTOR}')")
endif()

set(OCTAVOX_VST3_VARIANT_DEF
    "OCTAVOX_VST3_INTERP_${OCTAVOX_VST3_INTERPOLATION}=1"
    "OCTAVOX_VST3_DET_${OCTAVOX_VST3_DETECTOR}=1")

# The bundle name mirrors build::kBundleName in octavox_build_config.h
# (the header is the single identity authority; a mismatch fails the
# module-integration tests, which locate the bundle via the header).
#
# R40 (the round-tag law): the DELIVERY ROUND TAG is parsed out of the same
# header (#define OCTAVOX_BUILD_TAG_STR) so the CMake bundle directory name
# can never drift from build::kBundleName -- every delivery round's bundle
# is PitchLab_<Variant>_<RoundTag>.vst3 and never overwrites a previous
# round's folder.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/octavox_build_config.h" _octavox_bc_hdr)
string(REGEX MATCH "#define[ \t]+OCTAVOX_BUILD_TAG_STR[ \t]+\"([^\"]+)\""
    _octavox_tag_match "${_octavox_bc_hdr}")
if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR "octavox_build_config.h: OCTAVOX_BUILD_TAG_STR not "
        "found -- the R40 round-tag identity law requires it")
endif()
set(OCTAVOX_VST3_BUILD_TAG "${CMAKE_MATCH_1}")
# NOTE: display-case mapping back from the validated uppercase selection.
string(TOUPPER "${OCTAVOX_VST3_DETECTOR}" _det_upper)
set(_interp_disp "Lagrange6")
if(OCTAVOX_VST3_INTERPOLATION STREQUAL "LAGRANGE6Q")
    set(_interp_disp "Lagrange6Q")
elseif(OCTAVOX_VST3_INTERPOLATION STREQUAL "OBSKERNEL6")
    set(_interp_disp "ObsKernel6")
endif()
set(_det_disp "Hybrid")
if(_det_upper STREQUAL "FULLRATE")
    set(_det_disp "FullRate")
elseif(_det_upper STREQUAL "DECIMATED")
    set(_det_disp "")
endif()
set(OCTAVOX_VST3_BUNDLE_NAME "PitchLab_${_interp_disp}_${_det_disp}_${OCTAVOX_VST3_BUILD_TAG}")
if(_det_upper STREQUAL "DECIMATED" AND (OCTAVOX_VST3_INTERPOLATION STREQUAL "LAGRANGE6" OR
                                          OCTAVOX_VST3_INTERPOLATION STREQUAL "OBSKERNEL6"))
    # the two recommended "Balanced" variants use the short suffix
    set(OCTAVOX_VST3_BUNDLE_NAME "PitchLab_${_interp_disp}_Balanced_${OCTAVOX_VST3_BUILD_TAG}")
elseif(_det_upper STREQUAL "DECIMATED")
    # LAGRANGE6Q auxiliary keeps its historical short name
    set(OCTAVOX_VST3_BUNDLE_NAME "PitchLab_${_interp_disp}_${OCTAVOX_VST3_BUILD_TAG}")
endif()
message(STATUS "OCTAVOX VST3 build variant: ${OCTAVOX_VST3_INTERPOLATION} + "
               "${OCTAVOX_VST3_DETECTOR} "
               "(bundle ${OCTAVOX_VST3_BUNDLE_NAME}.vst3; defines "
               "${OCTAVOX_VST3_VARIANT_DEF})")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# The DSP core (compiled from the parent tree; the core sources are FROZEN
# and untouched by the wrapper -- one static lib shared by module + tests).
# R23 delta applied here (was missed in the R23 package): pitch_control.cpp
# joins the core -- dsp.cpp has referenced PitchControlLayer since the R23
# tracking_gate integration (the native build fixed this via
# target_link_libraries(octavox_dsp PUBLIC octavox_pitch_control); the VST3
# core compiles the sources directly, so the file is listed here).
# R24: the SIMD capability layer joins too (dsp.cpp calls
# simd::kernels/resolve/detect since the R24 integration). Same per-TU ISA
# layout as the native CMakeLists: the dispatch TU at baseline ISA, the
# AVX2 / AVX2+FMA units with their own flags (the module still loads and
# runs on every x86-64 processor).
# ---------------------------------------------------------------------------
add_library(octavox_core_vst3 STATIC
    ../src/dsp.cpp
    ../src/pitch_control.cpp
    ../src/simd_dispatch.cpp
    # R31: the m02-style telemetry poller (SDK-free; see
    # include/octavox/telemetry.hpp for the provenance note) + the vendor
    # interface's single FUID definition (linked by the module AND the
    # test harnesses).
    ../src/telemetry.cpp
    octavox_telemetry_interface.cpp
    # R56: the BANK BAG vendor interface's single FUID definition (the
    # R31 IPitchTelemetry pattern, verbatim -- linked by the module AND
    # the test harnesses AND the editor's view).
    octavox_bag_surface.cpp
    # R57: the ENGINE-VOICE vendor interface's single FUID definition
    # (the same pattern -- linked by the module AND the test harnesses
    # AND the editor's view).
    octavox_engine_voice.cpp
    octavox_motor_load.cpp
    # R34: the chain-end stereo width stage (MultichannelShifter owns one;
    # include/octavox/stereo_width.hpp carries the full contract).
    ../src/stereo_width.cpp
    # R35: the chain-end low-end stage -- the pitch-tracked sub sine + the
    # bass-harmonic bank (include/octavox/low_end.hpp carries the full
    # contract; MultichannelShifter owns one, running BEFORE the width
    # stage).
    ../src/low_end.cpp
    # R42: the Chord Architecture recipe module -- the 13 fixed chord
    # presets + the seeded splitmix64 random generator (the static layer;
    # include/octavox/chord.hpp carries the full contract; the wrapper's
    # chord layer applies the recipes through the direct motor API).
    ../src/chord.cpp
    # R43: the Chord Architecture's DYNAMIC layer -- the Shepard glide +
    # the seeded per-voice drift + the per-voice pan law (pure pinned-
    # constant arithmetic; include/octavox/dynamics.hpp carries the full
    # contract; the wrapper's block scheduler drives it).
    ../src/dynamics.cpp
    # R52: the BANK KERNEL -- the exteng extraction (verbatim engine
    # sources, the pitchlab namespace) + the BankHost. Compiled into
    # this static lib directly (the vst3 tree is its own CMake project).
    # R53: the spectral engines (pv.classic/phaselocked + pocketfft under
    # exteng/pocketfft/, varispeed) + the §7.5 determinism flag on every
    # exteng TU (the collector's frozen law: no FMA contraction — the pv
    # engines' double-precision FFT arithmetic is bit-stable per binary).
    ../exteng/exteng.cpp
    ../exteng/core/engine_registry.cpp
    ../exteng/core/resampler.cpp
    ../exteng/engines/vardelay_engine.cpp
    ../exteng/engines/pv_classic_engine.cpp
    ../exteng/engines/pv_phaselocked_engine.cpp
    ../exteng/engines/varispeed_engine.cpp
    ../exteng/engines/timepitch_engine.cpp
    ../exteng/engines/signalsmith_engine.cpp
    ../exteng/engines/world_engine.cpp
    ../exteng/analysis/spectral.cpp
    ../exteng/analysis/pitch_tracker.cpp
    ../exteng/analysis/pitch_tracker_streaming.cpp
    ../src/voice_bank_host.cpp
)
set_source_files_properties(
    ../exteng/exteng.cpp ../exteng/core/engine_registry.cpp
    ../exteng/core/resampler.cpp ../exteng/engines/vardelay_engine.cpp
    ../exteng/engines/pv_classic_engine.cpp
    ../exteng/engines/pv_phaselocked_engine.cpp
    ../exteng/engines/varispeed_engine.cpp
    ../exteng/engines/timepitch_engine.cpp
    ../exteng/engines/signalsmith_engine.cpp
    ../exteng/engines/world_engine.cpp
    ../exteng/analysis/spectral.cpp
    ../exteng/analysis/pitch_tracker.cpp
    ../exteng/analysis/pitch_tracker_streaming.cpp
    ../src/voice_bank_host.cpp
    PROPERTIES COMPILE_OPTIONS "-std=c++20;-ffp-contract=off")
target_include_directories(octavox_core_vst3 PUBLIC ../include ../src ../exteng)
# R55: the vendored WORLD vocoder library (modified-BSD, the ORIGIN.toml
# pin under ../exteng/world/) — a SEPARATE static library, the collector's
# own pitchlab_world target mirrored (the vendored -w lane; PIC for the
# shared module; -ffp-contract=off pins our builds' determinism).
add_library(octavox_world_vst3 STATIC
    ../exteng/world/src/cheaptrick.cpp
    ../exteng/world/src/codec.cpp
    ../exteng/world/src/common.cpp
    ../exteng/world/src/d4c.cpp
    ../exteng/world/src/dio.cpp
    ../exteng/world/src/fft.cpp
    ../exteng/world/src/harvest.cpp
    ../exteng/world/src/matlabfunctions.cpp
    ../exteng/world/src/stonemask.cpp
    ../exteng/world/src/synthesis.cpp
    ../exteng/world/src/synthesisrealtime.cpp)
target_include_directories(octavox_world_vst3 SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../exteng/world/src)
target_compile_features(octavox_world_vst3 PRIVATE cxx_std_20)
set_target_properties(octavox_world_vst3 PROPERTIES
    POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(octavox_world_vst3 PRIVATE /W0)
    target_compile_definitions(octavox_world_vst3 PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(octavox_world_vst3 PRIVATE -w -ffp-contract=off)
endif()
target_link_libraries(octavox_core_vst3 PUBLIC octavox_world_vst3)
# R54: the Signalsmith Stretch 1.4.0 + signalsmith-linear 0.6.4 vendoring
# (MIT, the ORIGIN.toml pins) — SYSTEM headers (the collector's own
# third-party rule; the engine wrapper guards the include with pragmas).
target_include_directories(octavox_core_vst3 SYSTEM PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../exteng/signalsmith-stretch/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../exteng/signalsmith-linear/include)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|i.86|x86)$")
    target_sources(octavox_core_vst3 PRIVATE ../src/simd_avx2.cpp ../src/simd_fma.cpp)
    if(MSVC)
        set_source_files_properties(../src/simd_avx2.cpp ../src/simd_fma.cpp
            PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    else()
        set_source_files_properties(../src/simd_avx2.cpp PROPERTIES
            COMPILE_OPTIONS "-mavx2;-ffp-contract=off")
        set_source_files_properties(../src/simd_fma.cpp PROPERTIES
            COMPILE_OPTIONS "-mavx2;-mfma;-ffp-contract=off")
    endif()
endif()
# The core is linked into a SHARED VST3 module: it needs PIC (its
# thread-local VoiceStats scratch emits TPOFF32 relocations otherwise).
set_target_properties(octavox_core_vst3 PROPERTIES POSITION_INDEPENDENT_CODE ON)

# ---------------------------------------------------------------------------
# The VST3 SDK: targets (sdk, sdk_hosting, moduleinfotool, validator, ...)
# ---------------------------------------------------------------------------
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${VST3_SDK_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/vst3sdk"
                 EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# R33: the minimal editor's X11 dependency (Linux only). The editor needs
# exactly core Xlib (XOpenDisplay/XCreateSimpleWindow/XPutImage/... -- no
# Xext, no Xrender, no font stack); the Win32 path needs gdi32/user32 and
# is cross-compiled with the R32 zig toolchain.
# ---------------------------------------------------------------------------
if(UNIX AND NOT APPLE)
    find_package(X11 REQUIRED)
    set(OCTAVOX_UI_LIBS X11::X11)
    set(OCTAVOX_UI_SOURCES octavox_minimal_view.cpp)
elseif(WIN32)
    set(OCTAVOX_UI_LIBS user32 gdi32)
    set(OCTAVOX_UI_SOURCES octavox_minimal_view.cpp)
else()
    set(OCTAVOX_UI_LIBS)
    set(OCTAVOX_UI_SOURCES octavox_minimal_view.cpp)
endif()

# Bring the smtg_* macros into THIS scope + the SDK root's platform setup.
list(APPEND CMAKE_MODULE_PATH "${VST3_SDK_ROOT}/cmake/modules")
include(SMTG_VST3_SDK)
smtg_setup_platform_toolset()
smtg_setup_symbol_visibility()
set(ROOT "${VST3_SDK_ROOT}")
set(SDK_ROOT "${VST3_SDK_ROOT}")
set(public_sdk_SOURCE_DIR "${SDK_ROOT}/public.sdk")
set(pluginterfaces_SOURCE_DIR "${SDK_ROOT}/pluginterfaces")
include_directories(${ROOT} ${SDK_ROOT})

# ---------------------------------------------------------------------------
# R18-WDB MinGW (llvm-mingw + libc++) compatibility shims. The pinned SDK
# tree itself stays BYTE-UNTOUCHED (the pinned-SHA verification still
# passes); these only adjust compilation from OUR build scope:
#   1) public.sdk/source/common/threadchecker_win32.cpp uses std::terminate
#      without including <exception> (MSVC/libstdc++ provide it transitively;
#      libc++ does not) -> force-include <exception>.
#   2) public.sdk/source/vst/utility/alignedalloc.h guards its Windows path
#      with _MSC_VER, so MinGW takes the POSIX std::aligned_alloc branch,
#      which libc++ does not provide -> force-include
#      mingw_compat_aligned_alloc.h (see that file's header comment for the
#      full dormancy analysis of the alloc/free pairing caveat).
# Recorded in WINDOWS_DUAL_BUILD_REPORT.md.
# ---------------------------------------------------------------------------
if(MINGW)
    # a SINGLE -include flag per target (CMake deduplicates repeated
    # '-include' tokens, which would orphan a second file argument)
    set(OCTAVOX_MINGW_SHIM "${CMAKE_CURRENT_SOURCE_DIR}/mingw_compat_shim.h")
    foreach(octavox_sdk_target sdk sdk_hosting sdk_common)
        if(TARGET ${octavox_sdk_target})
            target_compile_options(${octavox_sdk_target} PRIVATE
                -include "${OCTAVOX_MINGW_SHIM}")
        endif()
    endforeach()
    if(TARGET moduleinfotool)
        target_compile_options(moduleinfotool PRIVATE
            -include "${OCTAVOX_MINGW_SHIM}")
    endif()
    #   3) the SDK validator's Windows entry point is wmain (main.cpp's
    #      SMTG_OS_WINDOWS branch); MSVC links it automatically, MinGW needs
    #      the -municode driver flag to select the wmainCRTStartup entry.
    #      Applied to the target from OUR scope (SDK tree untouched).
    if(TARGET validator)
        target_link_options(validator PRIVATE -municode)
    endif()
endif()

# ---------------------------------------------------------------------------
# The plug-in module (bundle name per VARIANT + ROUND:
# PitchLab_<Variant>_<RoundTag>.vst3 -- the R40 versioned-build law)
# ---------------------------------------------------------------------------
smtg_add_vst3plugin(octavoxnative
    PACKAGE_NAME "${OCTAVOX_VST3_BUNDLE_NAME}"
    SOURCES_LIST
        octavox_native_processor.cpp
        octavox_native_processor.h
        octavox_params.cpp
        octavox_params.h
        octavox_presets.cpp       # R45: the shared factory preset table
        octavox_presets.h
        octavox_build_config.h
        octavox_ids.h
        factory.cpp
        # R33: the minimal editor (IPlugView; platform layers compiled per
        # OS inside octavox_minimal_view.cpp) + its software renderer.
        ${OCTAVOX_UI_SOURCES}
        octavox_minimal_view.h
        octavox_ui_renderer.cpp
        octavox_ui_renderer.h
        octavox_ui_font.h
        ${VST3_SDK_ROOT}/public.sdk/source/vst/vstsinglecomponenteffect.cpp
)
target_link_libraries(octavoxnative PRIVATE octavox_core_vst3 sdk ${OCTAVOX_UI_LIBS})
target_include_directories(octavoxnative PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(octavoxnative PRIVATE ${OCTAVOX_VST3_VARIANT_DEF})
if(NOT MSVC)  # R17-P2: -Wall/-Wextra are GCC/Clang options
    target_compile_options(octavoxnative PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# The in-process wrapper test suite (drives the actual VST3 classes through
# their COM interfaces; host-side objects = the SDK hosting utilities; the
# allocation counter from the core's test harness gates zero allocations).
# ---------------------------------------------------------------------------
add_executable(octavox_vst3_wrapper_tests
    octavox_vst3_tests.cpp
    octavox_params.cpp
    octavox_presets.cpp       # R45: the model's factory table
    octavox_native_processor.cpp
    factory.cpp
    ${OCTAVOX_UI_SOURCES}   # R33: createView references MinimalView
    octavox_ui_renderer.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/vst/vstsinglecomponenteffect.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/parameterchanges.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
    ../tests/alloc_counter.cpp
)
target_link_libraries(octavox_vst3_wrapper_tests PRIVATE octavox_core_vst3
                                                         sdk sdk_hosting
                                                         ${OCTAVOX_UI_LIBS})
target_include_directories(octavox_vst3_wrapper_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(octavox_vst3_wrapper_tests PRIVATE ${OCTAVOX_VST3_VARIANT_DEF})
if(NOT MSVC)  # R17-P2: -Wall/-Wextra are GCC/Clang options
    target_compile_options(octavox_vst3_wrapper_tests PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R18-P6: the ACTUAL-COMPILED-MODULE integration harness.  Loads the built
# OctavoxRE_<Variant>.vst3 bundle through the pinned SDK's VST3::Hosting::Module
# loader (a real dlopen + GetPluginFactory) and drives the exported factory
# instances through the full host interface contract; outputs are compared
# bit-exactly with the hand-driven core reference.  This is an
# SDK-module-load + interface-contract test -- NOT a DAW compatibility
# claim (see the file header).
# ---------------------------------------------------------------------------
add_executable(octavox_module_integration_tests
    octavox_module_integration_tests.cpp
    octavox_params.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
target_compile_definitions(octavox_module_integration_tests PRIVATE ${OCTAVOX_VST3_VARIANT_DEF})
# the SDK keeps Module::create in the platform file
if(WIN32)
    target_sources(octavox_module_integration_tests PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_module_integration_tests PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_module_integration_tests PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
# (the Windows/macOS harness paths are AUTHORED, not executed -- the
#  R18 execution evidence is Linux-only, as stated in VST3_WRAPPER.md §7.)
target_link_libraries(octavox_module_integration_tests PRIVATE
    octavox_core_vst3 sdk sdk_hosting ${OCTAVOX_UI_LIBS})
target_include_directories(octavox_module_integration_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)  # R17-P2: -Wall/-Wextra are GCC/Clang options
    target_compile_options(octavox_module_integration_tests PRIVATE -Wall -Wextra)
endif()
add_dependencies(octavox_module_integration_tests octavoxnative)

# ---------------------------------------------------------------------------
# R19-P3b: the DETERMINISTIC DUAL-MODULE VST3 NULL TEST tool.  Loads TWO
# separately-built bundles (OctavoxRE_Lagrange6.vst3 + OctavoxRE_ObsKernel6.vst3)
# SIMULTANEOUSLY in one process through the pinned SDK's VST3::Hosting::Module
# loader (two real dlopens of distinct .so files with identical exported symbol
# names) and drives one processor instance from each factory in lockstep with
# identical stimulus; unity must be bit-identical (parked integer-tap path),
# non-unity MUST differ (different interpolation kernels engaged; a
# bit-identical non-unity result is a build-configuration defect -> exit 1).
#
# This tool is deliberately NOT variant-compiled (no
# ${OCTAVOX_VST3_VARIANT_DEF}, no octavox_core_vst3 link, no wrapper headers):
# both expected processor class FUIDs are hardcoded inside it, so ONE binary
# verifies BOTH module builds.  It only needs the SDK hosting stack + the
# harness wav_io (32-bit float A/B/diff output).
# ---------------------------------------------------------------------------
add_executable(octavox_dual_nulltest
    octavox_dual_nulltest.cpp
    ../tests/wav_io.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
# the SDK keeps Module::create in the platform file
if(WIN32)
    target_sources(octavox_dual_nulltest PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_dual_nulltest PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_dual_nulltest PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_dual_nulltest PRIVATE sdk sdk_hosting)
target_include_directories(octavox_dual_nulltest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
if(NOT MSVC)  # R17-P2: -Wall/-Wextra are GCC/Clang options
    target_compile_options(octavox_dual_nulltest PRIVATE -Wall -Wextra)
endif()
add_dependencies(octavox_dual_nulltest octavoxnative)

# ---------------------------------------------------------------------------
# R40: the ROUND-TAGGED COEXISTENCE PROBE.  Loads the previous delivery
# round's bundle (the retired lineage identity) and THIS round's bundle
# (the round-tagged mint) SIMULTANEOUSLY in one process -- the versioned-
# build law's crown proof: distinct class FUIDs, distinct names, identical
# 49-parameter surface, BIT-IDENTICAL audio (the round changed identity,
# not sound) and BYTE-IDENTICAL, cross-restorable state blobs.  Like the
# dual nulltest it is deliberately NOT variant-compiled (both expected
# class identities are hardcoded in the source).
# ---------------------------------------------------------------------------
add_executable(octavox_r40_coexistence
    octavox_r40_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r40_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r40_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r40_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r40_coexistence PRIVATE sdk sdk_hosting)
target_include_directories(octavox_r40_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r40_coexistence PRIVATE -Wall -Wextra)
endif()
add_dependencies(octavox_r40_coexistence octavoxnative)

# ---------------------------------------------------------------------------
# R41: the deep-harmonics coexistence probe (R40 vs R41 bundles: default
# lockstep bit-exact + the E3-ceiling fix measured on both real modules).
# ---------------------------------------------------------------------------
add_executable(octavox_r41_coexistence
    octavox_r41_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r41_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r41_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r41_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r41_coexistence PRIVATE sdk sdk_hosting)
target_include_directories(octavox_r41_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r41_coexistence PRIVATE -Wall -Wextra)
endif()
add_dependencies(octavox_r41_coexistence octavoxnative)

# ---------------------------------------------------------------------------
# R42: the chord-architecture coexistence probe (R41 vs R42 bundles: the
# append law in the surface, default lockstep bit-exact (the chord Off
# gate), the 16-partial Harmonic Series recipe measured on the real module,
# the R button's seed law, and the v6/v5 state compatibility chain).
# ---------------------------------------------------------------------------
add_executable(octavox_r42_coexistence
    octavox_r42_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r42_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r42_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r42_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r42_coexistence PRIVATE sdk sdk_hosting)
target_include_directories(octavox_r42_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r42_coexistence PRIVATE -Wall -Wextra)
endif()
add_dependencies(octavox_r42_coexistence octavoxnative)

# ---------------------------------------------------------------------------
# R43: the chord-dynamics coexistence probe (R42 vs R43 bundles: the append
# law in the surface, default lockstep bit-exact (the 0/0/0 gates), the
# motion/drift/pan laws measured on the real module, the v7/v6 state chain).
# ---------------------------------------------------------------------------
add_executable(octavox_r43_coexistence
    octavox_r43_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r43_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r43_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r43_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r43_coexistence PRIVATE sdk sdk_hosting)
target_include_directories(octavox_r43_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r43_coexistence PRIVATE -Wall -Wextra)
endif()
add_dependencies(octavox_r43_coexistence octavoxnative)

# ---------------------------------------------------------------------------
# R44: the choir-voicing coexistence probe (R43 vs R44 bundles: the
# UNCHANGED 55-parameter surface, default lockstep bit-exact (the Off
# gate), the choir laws measured on the real module (the re-voicing live,
# the register window's Goertzel lines, the singers' lateness in the burst
# envelope, the stage positions in stereo), the same-size v7 state chain).
# ---------------------------------------------------------------------------
add_executable(octavox_r44_coexistence
    octavox_r44_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r44_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r44_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r44_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r44_coexistence PRIVATE sdk sdk_hosting)
target_include_directories(octavox_r44_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r44_coexistence PRIVATE -Wall -Wextra)
endif()
add_dependencies(octavox_r44_coexistence octavoxnative)

# ---------------------------------------------------------------------------
# R48: the Morphing-Layer coexistence probe (the R44 pattern -- the REAL
# R47 + R48 bundles loaded simultaneously; the append law, the default
# lockstep, the morph laws incl. the cross-round endpoint law, the v8
# blob chain).
# ---------------------------------------------------------------------------
add_executable(octavox_r48_coexistence
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../r48/probe/r48_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r48_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r48_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r48_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r48_coexistence PRIVATE sdk sdk_hosting)
target_include_directories(octavox_r48_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r48_coexistence PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R49: the section-wandering-stage coexistence probe (R48 vs R49 bundles:
# the default lockstep, the wander live + deterministic, the cross-round
# morph-at-wander-0 law, the inert gates, the v9 blob chain -- the R44/R48
# hosting pattern).
# ---------------------------------------------------------------------------
add_executable(octavox_r49_coexistence
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../r49/probe/r49_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r49_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r49_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r49_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r49_coexistence PRIVATE sdk sdk_hosting)
target_include_directories(octavox_r49_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r49_coexistence PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R52: the BANK-KERNEL coexistence probe (R49 vs R52 bundles: the append
# law, the default lockstep 0/144000, the bank wet's live/deterministic/
# gate laws on the REAL module -- the offline lane -- the v10/v11 blob
# chain -- the R49 probe's hosting pattern).
# ---------------------------------------------------------------------------
add_executable(octavox_r52_coexistence
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../r52/probe/r52_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
# R55: the deep-bank coexistence probe (R49 vs R55 bundles: the WORLD
# selector 6 live + deterministic + the gates, beside the R52 law set).
# R55 FIXUP (THE WINDOWS LEG'S dlfcn.h): the base source list carried the
# LINUX hosting module UNCONDITIONALLY — the Zig cross-build (WIN32) died
# at module_linux.cpp's <dlfcn.h> (the leg was skipped in the first push's
# CI — the glide-crown failure masked it; the fixup's re-run surfaced it).
# The platform module follows the R52 pattern below — the per-platform
# target_sources block, never a hardcoded one.
add_executable(octavox_r55_coexistence
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../r55/probe/r55_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r52_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
    target_sources(octavox_r55_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r52_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
    target_sources(octavox_r55_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r52_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
    target_sources(octavox_r55_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r52_coexistence sdk sdk_hosting)
target_link_libraries(octavox_r55_coexistence sdk sdk_hosting)
target_include_directories(octavox_r52_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r52_coexistence PRIVATE -Wall -Wextra)
    target_compile_options(octavox_r55_coexistence PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R56: the surface-closure coexistence probe (R49 vs R56 bundles: the
# side-by-side load, the append law 67 -> 80, the default-surface
# lockstep, the bank wet + gates, the WORLD bank, the v10 -> v12 state
# chain, and THE BACKEND-NEUTRALITY LAW -- every engine choice at mix 0
# renders bit-identically to the R49 module's default, across the
# version line. The surviving source of the round's own delivery,
# committed verbatim: octavox-work/r56/probe/r56_coexistence.cpp).
# ---------------------------------------------------------------------------
add_executable(octavox_r56_coexistence
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../r56/probe/r56_coexistence.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
if(WIN32)
    target_sources(octavox_r56_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_win32.cpp)
elseif(APPLE)
    target_sources(octavox_r56_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_mac.mm)
else()
    target_sources(octavox_r56_coexistence PRIVATE
        ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/module_linux.cpp)
endif()
target_link_libraries(octavox_r56_coexistence sdk sdk_hosting)
target_include_directories(octavox_r56_coexistence PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_r56_coexistence PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R42: the factory preset pack generator (18 hand-tuned programs as
# .vstpreset files -- the "nagyobb preset pack" delivery).
# ---------------------------------------------------------------------------
add_executable(octavox_preset_pack
    octavox_preset_pack.cpp
    octavox_params.cpp
    octavox_presets.cpp)   # R45: the shared factory table
target_compile_definitions(octavox_preset_pack PRIVATE ${OCTAVOX_VST3_VARIANT_DEF})
target_link_libraries(octavox_preset_pack PRIVATE octavox_core_vst3 sdk)
target_include_directories(octavox_preset_pack PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT MSVC)
    target_compile_options(octavox_preset_pack PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R33: the minimal-editor logic + renderer test suite (platform-free model
# + pixel-identity attach test under a real X server; see the file header).
# ---------------------------------------------------------------------------
add_executable(octavox_ui_tests
    octavox_ui_tests.cpp
    octavox_params.cpp
    octavox_presets.cpp       # R45: the model's factory table
    octavox_native_processor.cpp
    factory.cpp
    ${OCTAVOX_UI_SOURCES}
    octavox_ui_renderer.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/vst/vstsinglecomponenteffect.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/parameterchanges.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
target_link_libraries(octavox_ui_tests PRIVATE octavox_core_vst3 sdk sdk_hosting
                                                     ${OCTAVOX_UI_LIBS})
target_include_directories(octavox_ui_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(octavox_ui_tests PRIVATE ${OCTAVOX_VST3_VARIANT_DEF})
if(NOT MSVC)
    target_compile_options(octavox_ui_tests PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# R33: the offscreen screenshot tool (renders the editor through the same
# model/renderer the live view uses; emits a deterministic PNG -- the
# report/web/demo images are the REAL renderer output, not mock-ups).
# ---------------------------------------------------------------------------
add_executable(octavox_ui_screenshot
    octavox_ui_screenshot.cpp
    octavox_params.cpp
    octavox_presets.cpp       # R45: the model's factory table
    octavox_native_processor.cpp
    factory.cpp
    ${OCTAVOX_UI_SOURCES}
    octavox_ui_renderer.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/vst/vstsinglecomponenteffect.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/vst/hosting/parameterchanges.cpp
    ${VST3_SDK_ROOT}/public.sdk/source/common/memorystream.cpp
)
target_link_libraries(octavox_ui_screenshot PRIVATE octavox_core_vst3 sdk sdk_hosting
                                                        ${OCTAVOX_UI_LIBS})
target_include_directories(octavox_ui_screenshot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(octavox_ui_screenshot PRIVATE ${OCTAVOX_VST3_VARIANT_DEF})
if(NOT MSVC)
    target_compile_options(octavox_ui_screenshot PRIVATE -Wall -Wextra)
endif()
