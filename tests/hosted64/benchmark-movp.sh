#!/bin/sh
# A/B/C/D steady-state helper timing using the real Polyhedra workload.
# Other benchmark-* wrappers select their respective helpers.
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
*) echo 'Helper benchmark requires the AMD64 hybrid backend' >&2; exit 1;;
esac
reps=${1:-5}
batches=${2:-5}
case "$reps" in 3|5|7|9) ;; *) echo "usage: $0 [3|5|7|9] [1|5|10|20]" >&2; exit 1;; esac
case "$batches" in 1|5|10|20) ;; *) echo "usage: $0 [3|5|7|9] [1|5|10|20]" >&2; exit 1;; esac
bin="$ROOT/$platform/bin"
emu="$bin/emu-headless$exe"
test -x "$emu"
unset EMU
export INFERNO_WIN_JIT_CACHE=${INFERNO_WIN_JIT_CACHE:-1}
helper=${INFERNO_JIT_BENCH_HELPER:-MOVP}
if [ "$helper" != FRAME ] && [ "$helper" != CALL ] && [ "$helper" != CHAIN ] && [ "$helper" != DIRECT ] && [ "$helper" != LINK ] && [ "$helper" != RETLINK ] && [ "$helper" != MULTILINK ] && [ "$helper" != TRANSFERLINK ] && [ "$helper" != FRAMEINLINE ] && [ "$helper" != MFRAMEINLINE ]; then
    export INFERNO_WIN_JIT_FRAME=${INFERNO_WIN_JIT_FRAME:-0}
fi
if [ "$helper" != CALL ] && [ "$helper" != CHAIN ] && [ "$helper" != DIRECT ] && [ "$helper" != LINK ] && [ "$helper" != RETLINK ] && [ "$helper" != MULTILINK ] && [ "$helper" != TRANSFERLINK ] && [ "$helper" != FRAMEINLINE ] && [ "$helper" != MFRAMEINLINE ]; then
    export INFERNO_WIN_JIT_CALL=${INFERNO_WIN_JIT_CALL:-0}
fi
if [ "$helper" != CHAIN ]; then
    export INFERNO_WIN_JIT_CHAIN=${INFERNO_WIN_JIT_CHAIN:-0}
fi
if [ "$helper" = LINK ] || [ "$helper" = RETLINK ] || [ "$helper" = MULTILINK ] || [ "$helper" = TRANSFERLINK ]; then
    export INFERNO_WIN_JIT_DIRECT=${INFERNO_WIN_JIT_DIRECT:-1}
elif [ "$helper" != DIRECT ]; then
    export INFERNO_WIN_JIT_DIRECT=${INFERNO_WIN_JIT_DIRECT:-0}
fi
if [ "$helper" = RETLINK ] || [ "$helper" = MULTILINK ] || [ "$helper" = TRANSFERLINK ]; then
    export INFERNO_WIN_JIT_LINK=${INFERNO_WIN_JIT_LINK:-1}
elif [ "$helper" != LINK ]; then
    export INFERNO_WIN_JIT_LINK=${INFERNO_WIN_JIT_LINK:-0}
fi
if [ "$helper" = MULTILINK ] || [ "$helper" = TRANSFERLINK ]; then
    export INFERNO_WIN_JIT_RETLINK=${INFERNO_WIN_JIT_RETLINK:-1}
elif [ "$helper" != RETLINK ]; then
    export INFERNO_WIN_JIT_RETLINK=${INFERNO_WIN_JIT_RETLINK:-0}
fi
if [ "$helper" = TRANSFERLINK ]; then
    export INFERNO_WIN_JIT_MULTILINK=${INFERNO_WIN_JIT_MULTILINK:-1}
elif [ "$helper" != MULTILINK ]; then
    export INFERNO_WIN_JIT_MULTILINK=${INFERNO_WIN_JIT_MULTILINK:-0}
fi
if [ "$helper" != TRANSFERLINK ]; then
    export INFERNO_WIN_JIT_TRANSFERLINK=${INFERNO_WIN_JIT_TRANSFERLINK:-0}
fi
case "$helper" in
    MOVP)
        modevar=INFERNO_WIN_JIT_MOVP
        export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-0}
        export INFERNO_WIN_JIT_MCALL=${INFERNO_WIN_JIT_MCALL:-0}
        export INFERNO_WIN_JIT_RET=${INFERNO_WIN_JIT_RET:-0}
        fixed="MFRAME=$INFERNO_WIN_JIT_MFRAME MCALL=$INFERNO_WIN_JIT_MCALL RET=$INFERNO_WIN_JIT_RET";;
    MFRAME)
        modevar=INFERNO_WIN_JIT_MFRAME
        export INFERNO_WIN_JIT_MOVP=${INFERNO_WIN_JIT_MOVP:-3}
        export INFERNO_WIN_JIT_MCALL=${INFERNO_WIN_JIT_MCALL:-0}
        export INFERNO_WIN_JIT_RET=${INFERNO_WIN_JIT_RET:-0}
        fixed="MOVP=$INFERNO_WIN_JIT_MOVP MCALL=$INFERNO_WIN_JIT_MCALL RET=$INFERNO_WIN_JIT_RET";;
    MCALL)
        modevar=INFERNO_WIN_JIT_MCALL
        export INFERNO_WIN_JIT_MOVP=${INFERNO_WIN_JIT_MOVP:-3}
        export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-3}
        export INFERNO_WIN_JIT_RET=${INFERNO_WIN_JIT_RET:-0}
        fixed="MOVP=$INFERNO_WIN_JIT_MOVP MFRAME=$INFERNO_WIN_JIT_MFRAME RET=$INFERNO_WIN_JIT_RET";;
    RET)
        modevar=INFERNO_WIN_JIT_RET
        export INFERNO_WIN_JIT_MOVP=${INFERNO_WIN_JIT_MOVP:-3}
        export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-3}
        export INFERNO_WIN_JIT_MCALL=${INFERNO_WIN_JIT_MCALL:-3}
        fixed="MOVP=$INFERNO_WIN_JIT_MOVP MFRAME=$INFERNO_WIN_JIT_MFRAME MCALL=$INFERNO_WIN_JIT_MCALL";;
    FRAME)
        modevar=INFERNO_WIN_JIT_FRAME
        export INFERNO_WIN_JIT_MOVP=${INFERNO_WIN_JIT_MOVP:-3}
        export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-3}
        export INFERNO_WIN_JIT_MCALL=${INFERNO_WIN_JIT_MCALL:-3}
        export INFERNO_WIN_JIT_RET=${INFERNO_WIN_JIT_RET:-3}
        fixed="MOVP=$INFERNO_WIN_JIT_MOVP MFRAME=$INFERNO_WIN_JIT_MFRAME MCALL=$INFERNO_WIN_JIT_MCALL RET=$INFERNO_WIN_JIT_RET";;
    CALL)
        modevar=INFERNO_WIN_JIT_CALL
        export INFERNO_WIN_JIT_MOVP=${INFERNO_WIN_JIT_MOVP:-3}
        export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-3}
        export INFERNO_WIN_JIT_MCALL=${INFERNO_WIN_JIT_MCALL:-3}
        export INFERNO_WIN_JIT_RET=${INFERNO_WIN_JIT_RET:-3}
        export INFERNO_WIN_JIT_FRAME=${INFERNO_WIN_JIT_FRAME:-3}
        fixed="MOVP=$INFERNO_WIN_JIT_MOVP MFRAME=$INFERNO_WIN_JIT_MFRAME MCALL=$INFERNO_WIN_JIT_MCALL RET=$INFERNO_WIN_JIT_RET FRAME=$INFERNO_WIN_JIT_FRAME";;
    CHAIN|DIRECT|LINK|RETLINK|MULTILINK|TRANSFERLINK|FRAMEINLINE|MFRAMEINLINE)
        modevar=INFERNO_WIN_JIT_$helper
        export INFERNO_WIN_JIT_MOVP=${INFERNO_WIN_JIT_MOVP:-3}
        export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-3}
        export INFERNO_WIN_JIT_MCALL=${INFERNO_WIN_JIT_MCALL:-3}
        export INFERNO_WIN_JIT_RET=${INFERNO_WIN_JIT_RET:-3}
        export INFERNO_WIN_JIT_FRAME=${INFERNO_WIN_JIT_FRAME:-3}
        export INFERNO_WIN_JIT_CALL=${INFERNO_WIN_JIT_CALL:-3}
        fixed="MOVP=$INFERNO_WIN_JIT_MOVP MFRAME=$INFERNO_WIN_JIT_MFRAME MCALL=$INFERNO_WIN_JIT_MCALL RET=$INFERNO_WIN_JIT_RET FRAME=$INFERNO_WIN_JIT_FRAME CALL=$INFERNO_WIN_JIT_CALL";;
    *) echo 'unknown helper benchmark' >&2; exit 1;;
esac
if [ "$helper" != FRAME ] && [ "$helper" != CALL ] && [ "$helper" != CHAIN ] && [ "$helper" != DIRECT ] && [ "$helper" != LINK ] && [ "$helper" != RETLINK ] && [ "$helper" != MULTILINK ] && [ "$helper" != TRANSFERLINK ] && [ "$helper" != FRAMEINLINE ] && [ "$helper" != MFRAMEINLINE ]; then
    fixed="$fixed FRAME=$INFERNO_WIN_JIT_FRAME"
fi
if [ "$helper" != CALL ] && [ "$helper" != CHAIN ] && [ "$helper" != DIRECT ] && [ "$helper" != LINK ] && [ "$helper" != RETLINK ] && [ "$helper" != MULTILINK ] && [ "$helper" != TRANSFERLINK ] && [ "$helper" != FRAMEINLINE ] && [ "$helper" != MFRAMEINLINE ]; then
    fixed="$fixed CALL=$INFERNO_WIN_JIT_CALL"
fi
if [ "$helper" != CHAIN ]; then
    fixed="$fixed CHAIN=$INFERNO_WIN_JIT_CHAIN"
fi
if [ "$helper" != DIRECT ]; then
    fixed="$fixed DIRECT=$INFERNO_WIN_JIT_DIRECT"
fi
if [ "$helper" != LINK ]; then
    fixed="$fixed LINK=$INFERNO_WIN_JIT_LINK"
fi
if [ "$helper" != RETLINK ]; then
    fixed="$fixed RETLINK=$INFERNO_WIN_JIT_RETLINK"
fi
if [ "$helper" != MULTILINK ]; then
    fixed="$fixed MULTILINK=$INFERNO_WIN_JIT_MULTILINK"
fi
if [ "$helper" != TRANSFERLINK ]; then
    fixed="$fixed TRANSFERLINK=$INFERNO_WIN_JIT_TRANSFERLINK"
fi
if [ "$helper" != FRAMEINLINE ]; then
    export INFERNO_WIN_JIT_FRAMEINLINE=${INFERNO_WIN_JIT_FRAMEINLINE:-0}
    fixed="$fixed FRAMEINLINE=$INFERNO_WIN_JIT_FRAMEINLINE"
fi
if [ "$helper" != MFRAMEINLINE ]; then
    export INFERNO_WIN_JIT_MFRAMEINLINE=${INFERNO_WIN_JIT_MFRAMEINLINE:-0}
    fixed="$fixed MFRAMEINLINE=$INFERNO_WIN_JIT_MFRAMEINLINE"
fi
export INFERNO_WIN_JIT_LINKFAST=${INFERNO_WIN_JIT_LINKFAST:-0}
fixed="$fixed LINKFAST=$INFERNO_WIN_JIT_LINKFAST"
mkdir -p tmp
sed "s/^Benchrepeats: con 0;$/Benchrepeats: con $batches;/" tests/hosted64/polyhedra-probe.b > tmp/hosted64-movp-bench.b
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-movp-bench.dis" tmp/hosted64-movp-bench.b
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
printf '%s benchmark: %s, cache=%s, %s, %s runs/mode, %s scans/run after warmup\n' "$helper" "$platform" "$INFERNO_WIN_JIT_CACHE" "$fixed" "$reps" "$batches"
if [ "$helper" = MFRAMEINLINE ]; then
    printf 'Modes: 0 shared MFRAME helper, 1 inline MFRAME allocation (both -c1)\n'
    allmodes='0 1'
elif [ "$helper" = FRAMEINLINE ]; then
    printf 'Modes: 0 shared FRAME helper, 1 inline FRAME allocation (both -c1)\n'
    allmodes='0 1'
elif [ "$helper" = CHAIN ]; then
    printf 'Modes: 0 ordinary dispatch, 1 chained native dispatch (both -c1)\n'
    allmodes='0 1'
elif [ "$helper" = DIRECT ]; then
    printf 'Modes: 0 shared CALL/RET helpers, 1 direct local transfers (both -c1)\n'
    allmodes='0 1'
elif [ "$helper" = LINK ]; then
    printf 'Modes: 0 return to C, 1 static native successor jump (both -c1)\n'
    allmodes='0 1'
elif [ "$helper" = TRANSFERLINK ]; then
    printf 'Modes: 0 leaf-only multi-linking, 1 direct CALL/RET successors (both -c1)\n'
    allmodes='0 1'
elif [ "$helper" = MULTILINK ]; then
    printf 'Modes: 0 one native jump, 1 bounded multiple native jumps (both -c1)\n'
    allmodes='0 1'
elif [ "$helper" = RETLINK ]; then
    printf 'Modes: 0 static links only, 1 dynamic simple RET links (both -c1)\n'
    allmodes='0 1'
else
    printf 'Modes: 0 interpreted %s, 1 standalone, 2 fused terminals, 3 fused-only (all -c1)\n' "$helper"
    allmodes='0 1 2 3'
fi
printf 'mode run elapsed_ms\n'
i=1
while [ "$i" -le "$reps" ]; do
    # Rotate first mode and order to limit load/thermal bias.
    case $((i % 4)) in
        0) modes='0 1 2 3';; 1) modes='1 2 3 0';;
        2) modes='2 3 0 1';; 3) modes='3 0 1 2';;
    esac
    if [ "$helper" = CHAIN ] || [ "$helper" = DIRECT ] || [ "$helper" = LINK ] || [ "$helper" = RETLINK ] || [ "$helper" = MULTILINK ] || [ "$helper" = TRANSFERLINK ] || [ "$helper" = FRAMEINLINE ] || [ "$helper" = MFRAMEINLINE ]; then
        case $((i % 2)) in 0) modes='0 1';; 1) modes='1 0';; esac
    fi
    for mode in $modes; do
        out=$(env "$modevar=$mode" INFERNO_HEADLESS_DRAW=1 "$emu" -r "$ROOT" -c1 -d /tmp/hosted64-movp-bench.dis </dev/null)
        ms=$(printf '%s\n' "$out" | awk '
            $1 == "MOVP-BENCH" && $2 == "polyhedra" && NF == 3 && $3 ~ /^[0-9]+$/ && $3 > 0 { n++; ms=$3 }
            $0 == "HOSTED64-POLYHEDRA PASS" { ok++ }
            END { if(NR != 2 || n != 1 || ok != 1) exit 1; print ms }')
        printf '%s %s %s\n' "$mode" "$i" "$ms" | tee -a "$work/results"
    done
    i=$((i+1))
done
printf 'mode median_ms speedup_vs_mode0\n'
mid=$((reps/2+1))
base=0
for mode in $allmodes; do
    median=$(awk -v m="$mode" '$1==m {print $3}' "$work/results" | sort -n | sed -n "${mid}p")
    if [ "$mode" = 0 ]; then base=$median; fi
    awk -v m="$mode" -v t="$median" -v b="$base" 'BEGIN {printf "%d %d %.3fx\n",m,t,b/t}'
done
printf 'HOSTED64-AMD64-%s-BENCHMARK PASS\n' "$helper"
