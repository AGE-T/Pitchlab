#!/bin/bash
# R46 audit probe build (the close_suite.sh pattern, Release -O2).
# Robust: absolute SRC/OUT, full rebuild of changed TUs only.
set -e
SRC=/home/z/my-project/octavox-work/r26/source
OUT=/home/z/my-project/octavox-work/r46/out
mkdir -p "$OUT"
cd "$SRC"
CORE="src/dsp.cpp src/simd_dispatch.cpp src/stereo_width.cpp src/low_end.cpp src/chord.cpp src/dynamics.cpp src/pitch_control.cpp"
COMMON="-std=c++17 -Iinclude -Isrc -Wall -Wextra -O2"
for tu in $CORE; do
    obj="$OUT/$(basename "$tu" .cpp).o"
    if [ ! -f "$obj" ] || [ "$SRC/$tu" -nt "$obj" ]; then
        echo "compile $tu"
        g++ $COMMON -DOCTAVOX_BUILD_TYPE='"Release"' -c "$SRC/$tu" -o "$obj"
    fi
done
build_isa() {  # name flags...
    local name="$1"; shift
    local obj="$OUT/$name.o"
    if [ ! -f "$obj" ] || [ "$SRC/src/$name.cpp" -nt "$obj" ]; then
        echo "compile $name.cpp $*"
        g++ $COMMON -DOCTAVOX_BUILD_TYPE='"Release"' "$@" -ffp-contract=off -c "$SRC/src/$name.cpp" -o "$obj"
    fi
}
build_isa simd_avx2 -mavx2
build_isa simd_fma -mavx2 -mfma
echo "link r46_stereo_audit"
g++ $COMMON -DOCTAVOX_BUILD_TYPE='"Release"' \
    /home/z/my-project/octavox-work/r46/probe/r46_stereo_audit.cpp \
    "$OUT"/*.o -o "$OUT/r46_stereo_audit" -lm
echo "built $OUT/r46_stereo_audit"
