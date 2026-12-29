#!/bin/sh
# Combined steady-state tuning; never inherit experimental switch settings.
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
*) echo 'AMD64 hybrid backend required' >&2; exit 1;;
esac
reps=${1:-5}
batches=${2:-5}
profiles=${3:-'interp reference cache fused2 fused3 inline chain direct link multi transfer linkfast'}
case "$reps" in 3|5|7|9) ;; *) echo "Invalid run count" >&2; exit 1;; esac
case "$batches" in 1|5|10|20) ;; *) echo "Invalid batch count" >&2; exit 1;; esac
seen=' '
for p in $profiles; do
    case "$p" in interp|reference|cache|fused2|fused3|inline|chain|direct|link|multi|transfer|linkfast|default) ;; *) echo "Unknown profile $p" >&2; exit 1;; esac
    case "$seen" in *" $p "*) echo "Duplicate profile $p" >&2; exit 1;; esac
    seen="$seen$p "
done
test "$seen" != ' '
bin="$ROOT/$platform/bin"
emu="$bin/emu-headless$exe"
test -x "$emu"
unset EMU
mkdir -p tmp
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
for source in jit-bench jit-call-bench; do
    sed "s/^Repeats: con 1;$/Repeats: con $batches;/" "tests/hosted64/$source.b" > "tmp/hosted64-tune-$source.b"
    "$bin/limbo" -I "$ROOT/module" -I "$ROOT/tests/hosted64" -o "$ROOT/tmp/hosted64-tune-$source.dis" "tmp/hosted64-tune-$source.b"
done
"$bin/limbo" -I "$ROOT/module" -I "$ROOT/tests/hosted64" -o "$ROOT/tmp/hosted64-jit-mframe-target.dis" tests/hosted64/jit-mframe-target.b
# At least five complete application scans to reduce timer quantization.
scans=$((batches*5))
sed "s/^Benchrepeats: con 0;$/Benchrepeats: con $scans;/" tests/hosted64/polyhedra-probe.b > tmp/hosted64-tune-polyhedra.b
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-tune-polyhedra.dis" tmp/hosted64-tune-polyhedra.b

configure()
{
    mode=1
    if [ "$1" = default ]; then
        unset INFERNO_WIN_JIT_CACHE INFERNO_WIN_JIT_MOVP INFERNO_WIN_JIT_FRAME INFERNO_WIN_JIT_MFRAME INFERNO_WIN_JIT_CALL INFERNO_WIN_JIT_MCALL INFERNO_WIN_JIT_RET
        unset INFERNO_WIN_JIT_FRAMEINLINE INFERNO_WIN_JIT_MFRAMEINLINE INFERNO_WIN_JIT_CHAIN INFERNO_WIN_JIT_DIRECT INFERNO_WIN_JIT_LINK INFERNO_WIN_JIT_RETLINK INFERNO_WIN_JIT_MULTILINK INFERNO_WIN_JIT_TRANSFERLINK INFERNO_WIN_JIT_LINKFAST
        # On native Windows also measure the real implicit startup mode.
        # The Linux verification build still needs explicit -c1.
        if [ "$platform" = Nt/amd64 ]; then mode=default; fi
        return
    fi
    export INFERNO_WIN_JIT_CACHE=0 INFERNO_WIN_JIT_MOVP=0 INFERNO_WIN_JIT_FRAME=0 INFERNO_WIN_JIT_MFRAME=0 INFERNO_WIN_JIT_CALL=0 INFERNO_WIN_JIT_MCALL=0 INFERNO_WIN_JIT_RET=0
    export INFERNO_WIN_JIT_FRAMEINLINE=0 INFERNO_WIN_JIT_MFRAMEINLINE=0 INFERNO_WIN_JIT_CHAIN=0 INFERNO_WIN_JIT_DIRECT=0 INFERNO_WIN_JIT_LINK=0 INFERNO_WIN_JIT_RETLINK=0 INFERNO_WIN_JIT_MULTILINK=0 INFERNO_WIN_JIT_TRANSFERLINK=0 INFERNO_WIN_JIT_LINKFAST=0
    case "$1" in interp) mode=0; return;; reference) return;; esac
    export INFERNO_WIN_JIT_CACHE=1
    case "$1" in cache) return;; fused2) h=2;; *) h=3;; esac
    export INFERNO_WIN_JIT_MOVP=$h INFERNO_WIN_JIT_FRAME=$h INFERNO_WIN_JIT_MFRAME=$h INFERNO_WIN_JIT_CALL=$h INFERNO_WIN_JIT_MCALL=$h INFERNO_WIN_JIT_RET=$h
    case "$1" in fused2|fused3) return;; esac
    export INFERNO_WIN_JIT_FRAMEINLINE=1 INFERNO_WIN_JIT_MFRAMEINLINE=1
    case "$1" in inline) return;; chain) export INFERNO_WIN_JIT_CHAIN=1; return;; esac
    # Keep C dispatch chaining off, isolating the native jump optimizations.
    export INFERNO_WIN_JIT_DIRECT=1
    case "$1" in direct) return;; esac
    export INFERNO_WIN_JIT_LINK=1
    case "$1" in link) return;; esac
    export INFERNO_WIN_JIT_RETLINK=1 INFERNO_WIN_JIT_MULTILINK=1
    case "$1" in multi) return;; esac
    export INFERNO_WIN_JIT_TRANSFERLINK=1
    case "$1" in linkfast) export INFERNO_WIN_JIT_LINKFAST=1;; esac
}

printf 'Hosted64 AMD64 tuning: %s, %s runs, %s batches, %s Polyhedra scans\n' "$platform" "$reps" "$batches" "$scans"
printf 'Call counts per run: localcall=%s modulecall=%s (localcall uses ten times the batches)\n' "$((500000*batches*10))" "$((500000*batches))"
uname -a
printf '%s\n' "${PROCESSOR_IDENTIFIER:-}"
for p in $profiles; do
    configure "$p"
    if [ "$mode" = default ]; then
        printf 'profile %s implicit startup\n' "$p"
    else
        printf 'profile %s -c%s\n' "$p" "$mode"
    fi
    if [ "$p" = default ]; then
        printf '%s\n' 'All JIT tuning switches unset (compiled-in defaults)'
    else
        env | grep '^INFERNO_WIN_JIT_' | sort
    fi
done
# Rotate starting profile each round; reverse alternating rounds.
printf 'profile run workload ms checksum\n'
i=1
set -- $profiles
while [ "$i" -le "$reps" ]; do
    order=$(printf '%s\n' "$@" | awk -v rev="$((i%2))" '{a[NR]=$0} END {for(j=1;j<=NR;j++) print a[rev ? j : NR+1-j]}')
    for p in $order; do
        configure "$p"
        copt=
        if [ "$mode" != default ]; then copt="-c$mode"; fi
        attempt=1
        while :; do
            out=$(
                "$emu" -r "$ROOT" ${copt:+"$copt"} -d /tmp/hosted64-tune-jit-bench.dis </dev/null &&
                "$emu" -r "$ROOT" ${copt:+"$copt"} -d /tmp/hosted64-tune-jit-call-bench.dis </dev/null &&
                "$emu" -r "$ROOT" ${copt:+"$copt"} -d /tmp/hosted64-tune-polyhedra.dis </dev/null
            )
            # Validate every checksum/marker before deciding whether to
            # retry a zero-duration sample. Do not retry incorrect results.
            if printf '%s\n' "$out" | awk -v p="$p" -v run="$i" '
                BEGIN {want["scalar"]=46638; want["real"]=4091; want["mixed"]=152384; want["localcall"]=58208; want["modulecall"]=500000}
                $1=="BENCH" && NF==4 && $2 in want && $3~/^[0-9]+$/ && $4==want[$2] {seen[$2]++; if($3==0) zero=1; print p,run,$2,$3,$4; next}
                $1=="MOVP-BENCH" && $2=="polyhedra" && NF==3 && $3~/^[0-9]+$/ {poly++; if($3==0) zero=1; print p,run,$2,$3,"PASS"; next}
                $0=="HOSTED64-POLYHEDRA PASS" {pass++; next}
                {bad=1}
                END {
                    for(w in want) if(seen[w]!=1) bad=1
                    if(bad || poly!=1 || pass!=1) exit 1
                    if(zero) exit 2
                }
            ' > "$work/sample"; then
                # Preserve valid rows in the console/tee log even if a
                # later run fails. Only validated samples enter medians.
                tee -a "$work/results" < "$work/sample"
                break
            else
                rc=$?
                if [ "$rc" = 2 ] && [ "$attempt" -lt 3 ]; then
                    printf 'Zero-duration sample (%s run %s, attempt %s); retrying\n' "$p" "$i" "$attempt" >&2
                    attempt=$((attempt+1))
                    continue
                fi
                if [ "$rc" = 2 ]; then
                    printf 'Timer resolution insufficient; increase the batch count.\n' >&2
                fi
                printf 'Invalid benchmark (%s run %s):\n%s\n' "$p" "$i" "$out" >&2
                exit 1
            fi
        done
    done
    # One-position rotation, independent of the order used above.
    first=$1; shift; set -- "$@" "$first"
    i=$((i+1))
done
printf '\n%-12s %10s %10s %10s %10s %10s %10s\n' profile scalar real mixed localcall modulecall polyhedra
for p in $profiles; do
    printf '%-12s' "$p"
    for w in scalar real mixed localcall modulecall polyhedra; do
        val=$(awk -v p="$p" -v w="$w" '$1==p && $3==w {print $4}' "$work/results" | sort -n | sed -n "$((reps/2+1))p")
        printf ' %10s' "$val"
    done
    printf '\n'
done
printf 'HOSTED64-AMD64-TUNING-BENCHMARK PASS\n'
