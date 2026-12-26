#!/bin/sh
# Compile and profile real application dependencies with the AMD64 hybrid JIT.
set -eu
cd "$(dirname "$0")/../.."
ROOT=$PWD
exe=
case "$(uname -s)/$(uname -m)" in
Linux/x86_64)
    test "${INFERNO_TEST_WIN_AMD64_JIT:-0}" = 1 || {
        echo 'Linux requires the Microsoft-ABI verification build' >&2; exit 1; }
    platform=Linux/amd64;;
MINGW*_NT-*/x86_64|MSYS_NT-*/x86_64)
    platform=Nt/amd64; exe=.exe
    ROOT=$(cygpath -m "$ROOT")
    export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*';;
*) echo 'profile requires the AMD64 hybrid backend' >&2; exit 1;;
esac
bin="$ROOT/$platform/bin"
emu="$bin/emu-headless$exe"
test -x "$emu"
unset EMU
export INFERNO_WIN_JIT_CACHE=${INFERNO_WIN_JIT_CACHE:-1}
printf 'Experimental AMD64 cache: %s\n' "$INFERNO_WIN_JIT_CACHE"
export INFERNO_WIN_JIT_MOVP=${INFERNO_WIN_JIT_MOVP:-2}
printf 'AMD64 MOVP helper: %s\n' "$INFERNO_WIN_JIT_MOVP"
export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-2}
printf 'AMD64 MFRAME helper: %s\n' "$INFERNO_WIN_JIT_MFRAME"
mkdir -p tmp/hosted64-profile
for probe in polyhedra tk-canvas tk-startup; do
    "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-profile/$probe.dis" "tests/hosted64/$probe-probe.b"
    INFERNO_HEADLESS_DRAW=1 "$emu" -r "$ROOT" -c3 -d "/tmp/hosted64-profile/$probe.dis" </dev/null > "tmp/hosted64-profile/$probe.out" 2> "tmp/hosted64-profile/$probe.log"
    case "$probe" in
    polyhedra) marker=POLYHEDRA;;
    tk-canvas) marker=TK-CANVAS;;
    tk-startup) marker=TK-STARTUP;;
    esac
    grep -Fx "HOSTED64-$marker PASS" "tmp/hosted64-profile/$probe.out"
done
# The in-Dis compiler may still target 32-bit Dis; compare its output under
# interpreter/JIT, but NEVER execute that output in a hosted64 process.
for mode in 0 3; do
    rm -f "tmp/hosted64-profile/limbo-$mode.dis"
    "$emu" -r "$ROOT" -c"$mode" /dis/limbo.dis -I /module -o "/tmp/hosted64-profile/limbo-$mode.dis" /tests/hosted64/probe.b </dev/null > "tmp/hosted64-profile/limbo-$mode.out" 2> "tmp/hosted64-profile/limbo-$mode.log"
    test -s "tmp/hosted64-profile/limbo-$mode.dis"
done
cmp tmp/hosted64-profile/limbo-0.dis tmp/hosted64-profile/limbo-3.dis
echo 'HOSTED64-LIMBO-DIS-COMPILE PROFILE PASS (output not executed)'
for name in polyhedra tk-canvas tk-startup limbo-3; do
    awk -v name="$name" '
        /^AMD64 JIT PROFILE total /{delete rows; n=i=0; total=$5; found=1}
        /^AMD64 JIT BLOCKS total /{blocks=$5; fused=$7}
        /^AMD64 JIT MFRAME fused /{mframe=$5}
        /^AMD64 JIT PROFILE [a-z]+ [0-9]+ [0-9]+$/ {rows[$4]=$5; i+=$5; n+=$6}
        END {
            if(!found || n+i==0) exit 1
            printf "%s: %d interpreted, %d native (%.2f%% native)\n",name,i,n,100*n/(n+i)
            printf "  %d native dispatches, %d fused MOVP terminals, %d fused MFRAME terminals\n",blocks,fused,mframe
            for(k=0;k<8;k++){
                best=0; key=""
                for(op in rows) if(rows[op]>best){best=rows[op];key=op}
                if(best==0) break
                printf "  %-12s %d interpreted\n",key,best
                delete rows[key]
            }
        }' "tmp/hosted64-profile/$name.log"
done
echo 'HOSTED64-APPLICATION-PROFILE PASS'
