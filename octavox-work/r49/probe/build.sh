#!/bin/bash
# R49 coexistence probe build (the R46/R48 pattern: the SDK hosting loader
# + the two REAL bundles; Release -O2).
set -e
SRC=/home/z/my-project/octavox-work/r26/source
OUT=/home/z/my-project/octavox-work/r49/probe
SDK=/home/z/my-project/octavox-work/vst3sdk
mkdir -p "$OUT"
cd "$OUT"

g++ -std=c++17 -O2 -Wall -Wextra \
    -I"$SDK" \
    r49_coexistence.cpp \
    "$SDK/public.sdk/source/common/memorystream.cpp" \
    "$SDK/public.sdk/source/vst/hosting/module_linux.cpp" \
    "$SDK/public.sdk/source/vst/hosting/parameterchanges.cpp" \
    "$SDK/public.sdk/source/vst/hosting/hostclasses.cpp" \
    -ldl -lpthread -o r49_coexistence 2> build_err.txt || {
    cat build_err.txt | head -30
    exit 1
}
echo "built $OUT/r49_coexistence"
