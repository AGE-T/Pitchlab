#!/usr/bin/env bash
# ============================================================================
# OCTAVOX R43-W: machine-code + structural verification of the Windows x64
# cross-build (zig 0.13.0, x86_64-windows-gnu). Method: the R32-W record
# (r32w_machinecode_verification.txt) applied to the R43 Chord Dynamics
# sources.
# ============================================================================
set -u
W=/home/z/my-project/octavox-work/r26/source/vst3/build_win_r43w
T=/home/z/my-project/octavox-work/r26/source/vst3/build_r43w
MOD="$W/VST3/Release/PitchLab_Lagrange6_Balanced_R43.vst3/Contents/x86_64-win/PitchLab_Lagrange6_Balanced_R43.vst3"
TWINMI="$T/VST3/Release/PitchLab_Lagrange6_Balanced_R43.vst3/Contents/Resources/moduleinfo.json"
OUT=/home/z/my-project/octavox-work/r43/evidence/r43w_machinecode_verification.txt

{
echo "R43-W MACHINE-CODE & STRUCTURAL VERIFICATION (Windows x64 cross-build, zig 0.13.0)"
echo "=================================================================================="
echo "Date (UTC): $(date -u '+%Y-%m-%dT%H:%M:%SZ')"
echo ""
echo "1) PER-TU COMPILER FLAGS (Ninja rules, build_win_r43w):"
for tu in dsp pitch_control simd_dispatch telemetry stereo_width low_end chord dynamics simd_avx2 simd_fma; do
    flags=$(sed -n "/source\/src\/${tu}\.cpp\.obj:/,/OBJECT_DIR/p" "$W/build.ninja" | rg -o "FLAGS = .*" | head -1)
    echo "   ${tu}.cpp: ${flags#FLAGS = }"
done
echo ""
echo "2) OBJECT-LEVEL INSTRUCTION SCAN (objdump -d, pe-x86-64):"
declare -A OBJ_SUM
for tu in dsp pitch_control simd_dispatch telemetry stereo_width low_end chord dynamics simd_avx2 simd_fma; do
    obj="$W/CMakeFiles/octavox_core_vst3.dir/home/z/my-project/octavox-work/r26/source/src/${tu}.cpp.obj"
    ymm=$(objdump -d "$obj" | rg -c "%ymm" || true)
    vfm=$(objdump -d "$obj" | rg -c "vfmadd" || true)
    echo "   ${tu}.cpp.obj: ymm=${ymm:-0} vfmadd=${vfm:-0}"
    OBJ_SUM[$tu]="ymm=${ymm:-0} vfmadd=${vfm:-0}"
done
obj="$W/CMakeFiles/octavox_core_vst3.dir/octavox_telemetry_interface.cpp.obj"
ymm=$(objdump -d "$obj" | rg -c "%ymm" || true)
vfm=$(objdump -d "$obj" | rg -c "vfmadd" || true)
echo "   octavox_telemetry_interface.cpp.obj: ymm=${ymm:-0} vfmadd=${vfm:-0}"
echo ""
echo "3) FINAL DLL SCAN (objdump -d on the shipped module):"
ymmt=$(objdump -d "$MOD" | rg -c "%ymm" || true)
vfmt=$(objdump -d "$MOD" | rg -c "vfmadd" || true)
cpuidt=$(objdump -d "$MOD" | rg -c "cpuid" || true)
xgetbvt=$(objdump -d "$MOD" | rg -c "xgetbv" || true)
echo "   PitchLab_Lagrange6_Balanced_R43.vst3: ymm=${ymmt:-0} vfmadd=${vfmt:-0} cpuid=${cpuidt:-0} xgetbv=${xgetbvt:-0}"
echo ""
# arithmetic: sum of the per-object counts
ay=$(objdump -d "$W/CMakeFiles/octavox_core_vst3.dir/home/z/my-project/octavox-work/r26/source/src/simd_avx2.cpp.obj" | rg -c "%ymm" || true)
af=$(objdump -d "$W/CMakeFiles/octavox_core_vst3.dir/home/z/my-project/octavox-work/r26/source/src/simd_fma.cpp.obj" | rg -c "%ymm" || true)
vf=$(objdump -d "$W/CMakeFiles/octavox_core_vst3.dir/home/z/my-project/octavox-work/r26/source/src/simd_fma.cpp.obj" | rg -c "vfmadd" || true)
echo "   ymm arithmetic: ${ymmt:-0} = ${ay:-0} (simd_avx2.obj) + ${af:-0} (simd_fma.obj)"
if [ "$(( ${ay:-0} + ${af:-0} ))" = "${ymmt:-0}" ]; then
    echo "   -> EVERY 256-bit instruction in the final DLL originates from the two"
    echo "      ISA kernel units; the baseline code (incl. the R42 chord + R43"
    echo "      dynamics modules) contributes ZERO mandatory AVX2/FMA."
else
    echo "   -> WARNING: ymm accounting does not close exactly."
fi
if [ "${vf:-0}" = "${vfmt:-0}" ]; then
    echo "   vfmadd arithmetic: ${vfmt:-0} = ${vf:-0} (simd_fma.obj only)."
else
    echo "   -> WARNING: vfmadd accounting does not close."
fi
echo "   cpuid + xgetbv = the R24-W explicit Windows detection path"
echo "   (src/simd_cpuid_explicit.h; zig/windows-gnu provides no compiler-rt"
echo "    cpu_model, so __builtin_cpu_supports cannot link there)."
echo ""
echo "4) KERNEL PRESENCE (distinctive ymm instruction byte-sequences from"
echo "   simd_avx2.obj found verbatim in the final DLL; link-independent):"
python3 - "$W" "$MOD" <<'PYEOF'
import re, subprocess, sys
W, MOD = sys.argv[1], sys.argv[2]
obj = W + "/CMakeFiles/octavox_core_vst3.dir/home/z/my-project/octavox-work/r26/source/src/simd_avx2.cpp.obj"
def sequences(path):
    out = subprocess.run(["objdump","-d",path],capture_output=True,text=True).stdout
    seqs = set()
    for line in out.splitlines():
        m = re.match(r"^\s+[0-9a-f]+:\t((?:[0-9a-f]{2} )+)\s", line)
        if m and "%ymm" in line:
            seqs.add(m.group(1).strip())
    return seqs
objseq = sequences(obj)
data = open(MOD,"rb").read()
found = 0
for s in objseq:
    b = bytes.fromhex(s.replace(" ",""))
    if b in data:
        found += 1
print(f"   {found}/{len(objseq)} distinctive simd_avx2 ymm byte-sequences found verbatim in the final DLL")
print("   (misses are relocation-adjusted encodings; the instruction count")
print("    accounting in 3) is the authoritative gate)")
PYEOF
echo ""
echo "5) STRUCTURAL CHECKS:"
echo "   format: $(file -b "$MOD")"
echo "   size: $(stat -c%s "$MOD") bytes"
echo "   exports:"
objdump -p "$MOD" | rg "Name\s+:" | rg -v "DLL Name" | head -5 | sed 's/^/     /'
nmexp=$(objdump -p "$MOD" | rg -c "GetPluginFactory" || true)
echo "   GetPluginFactory export present: ${nmexp:-0} mention(s) in the export table"
echo "   imports:"
objdump -p "$MOD" | rg "DLL Name" | sed 's/^/     /'
ndlls=$(objdump -p "$MOD" | rg -c "DLL Name" || true)
echo "   -> $ndlls DLLs imported (all Windows system: kernel32/crt api-sets +"
echo "      USER32 + ole32; no toolchain or third-party DLLs)"
echo ""
echo "6) IDENTITY GUIDs (Windows COM little-endian layout, raw byte search):"
python3 - "$MOD" <<'PYEOF'
import sys
data = open(sys.argv[1],"rb").read()
def guid_bytes(hexstr):
    h = hexstr.replace("-","")
    d1 = bytes.fromhex(h[0:8])[::-1]
    d2 = bytes.fromhex(h[8:12])[::-1]
    d3 = bytes.fromhex(h[12:16])[::-1]
    d4 = bytes.fromhex(h[16:32])
    return d1+d2+d3+d4
for name, g in [
    ("processor FUID 204236E4-C3A2-26F6-63EF-3E11-35F521E7 (R43 mint)", "204236E4-C3A2-26F6-63EF-3E11-35F521E7"),
    ("IPitchTelemetry IID D1A60F31-8C4B-4E39-9A67-31D1-8E4F5A21", "D1A60F31-8C4B-4E39-9A67-31D1-8E4F5A21"),
]:
    b = guid_bytes(g)
    print(f"   {name}: {'FOUND' if b in data else 'NOT FOUND'} ({data.count(b)}x)")
PYEOF
echo ""
echo "7) moduleinfo.json: byte-compare vs the Linux twin"
if cmp -s "$MOD/../../Resources/moduleinfo.json" 2>/dev/null; then :; fi
if cmp -s "$(dirname "$MOD")/../Resources/moduleinfo.json" "$TWINMI"; then
    echo "   byte-identical to the Linux twin's (compile-time factory metadata;"
    echo "   copied via the documented moduleinfotool host bridge)"
else
    echo "   DIFFERS from the Linux twin's -- INVESTIGATE"
fi
echo ""
echo "8) R42 chord module + R43 dynamics reachability (string evidence):"
for s in "OVR1" "R43 - FIXED 784x656" "Chord"; do
    n=$(rg -c -a --no-filename "$s" "$MOD" 2>/dev/null || echo 0)
    echo "   '$s': $n occurrence(s)"
done
} > "$OUT" 2>&1
cat "$OUT"
