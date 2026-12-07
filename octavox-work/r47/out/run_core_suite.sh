#!/bin/bash
# R47 core suite (cmake-free; the sandbox reset lost cmake -- the same
# workaround as r45/close_suite.sh, mirrored VERBATIM). Rebuilds the core
# case suite from the FINAL 16.12.0 source and runs both legs
# (Release + ASan/UBSan). Per-TU flags mirror CMakeLists.txt exactly:
#   core TUs        -std=c++17 -O2 (Release) / -g (Debug, sanitized)
#   simd_avx2.cpp   -mavx2        -ffp-contract=off
#   simd_fma.cpp    -mavx2 -mfma  -ffp-contract=off
# pitch_control.cpp linked per the R23 CMake fix (the r45/r46 pattern).
set -e
SRC=/home/z/my-project/octavox-work/r26/source
OUT=/home/z/my-project/octavox-work/r47/out/suite
mkdir -p "$OUT"
cd "$SRC"

CORE="src/dsp.cpp src/simd_dispatch.cpp src/stereo_width.cpp src/low_end.cpp src/chord.cpp src/dynamics.cpp src/pitch_control.cpp"
TESTS="tests/test_main.cpp tests/wav_io.cpp tests/alloc_counter.cpp"
COMMON="-std=c++17 -Iinclude -Isrc -Wall -Wextra"

leg () {  # leg <name> <mode: rel|asan>
    local name="$1" mode="$2"
    echo "== $name leg =="
    local FLAGS BTYPE EXTRA
    if [ "$mode" = rel ]; then
        FLAGS="-O2"; BTYPE="Release"; EXTRA=""
    else
        FLAGS="-g -fsanitize=address,undefined -fno-omit-frame-pointer"
        BTYPE="Debug"; EXTRA="-DOCTAVOX_SANITIZERS=1"
    fi
    mkdir -p "$OUT/$name"
    # core library TUs
    for tu in $CORE; do
        obj="$OUT/$name/$(basename "$tu" .cpp).o"
        g++ $COMMON $FLAGS -DOCTAVOX_BUILD_TYPE="\"$BTYPE\"" -c "$tu" -o "$obj"
    done
    # the ISA-extended units keep their own flags (CMake per-TU wiring)
    g++ $COMMON $FLAGS -mavx2        -ffp-contract=off -DOCTAVOX_BUILD_TYPE="\"$BTYPE\"" -c src/simd_avx2.cpp -o "$OUT/$name/simd_avx2.o"
    g++ $COMMON $FLAGS -mavx2 -mfma  -ffp-contract=off -DOCTAVOX_BUILD_TYPE="\"$BTYPE\"" -c src/simd_fma.cpp -o "$OUT/$name/simd_fma.o"
    # the harness
    g++ $COMMON $FLAGS -DOCTAVOX_BUILD_TYPE="\"$BTYPE\"" $EXTRA $TESTS \
        "$OUT/$name"/*.o -o "$OUT/$name/octavox_tests" -lpthread -lm
    echo "built $OUT/$name/octavox_tests"
}

leg release rel
leg asan    asan
echo "BOTH LEGS BUILT"

# run both legs with the Verification JSON names
VER=/home/z/my-project/octavox-work/r47/pkg/Verification
mkdir -p "$VER"
"$OUT/release/octavox_tests" --json "$VER/r47_core_suite_release.json" > "$VER/r47_core_suite_release.txt" 2>&1
tail -3 "$VER/r47_core_suite_release.txt"
"$OUT/asan/octavox_tests" --json "$VER/r47_core_suite_asan.json" > "$VER/r47_core_suite_asan.txt" 2>&1
tail -3 "$VER/r47_core_suite_asan.txt"
echo "BOTH LEGS RUN"
