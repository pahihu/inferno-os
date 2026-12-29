#!/bin/sh
# Repeatable steady-state Dis benchmark, with independently computed checksums.
set -eu
cd "$(dirname "$0")/../.."
ROOT=$PWD
case "$(uname -s)/$(uname -m)" in
Linux/x86_64) platform=Linux/amd64;;
Linux/aarch64) platform=Linux/arm64;;
Darwin/arm64) platform=MacOSX/arm64;;
MINGW*_NT-*/x86_64|MSYS_NT-*/x86_64) platform=Nt/amd64;;
*) echo "benchmark supports hosted Linux AMD64/ARM64, Windows AMD64 and Apple Silicon" >&2; exit 1;;
esac
reps=${1:-5}
batches=${2:-1}
case "$reps" in 3|5|7|9) ;; *) echo "usage: $0 [3|5|7|9] [1|5|10|20]" >&2; exit 1;; esac
case "$batches" in 1|5|10|20) ;; *) echo "usage: $0 [3|5|7|9] [1|5|10|20]" >&2; exit 1;; esac
exe=
if [ "$platform" = Nt/amd64 ]; then
    ROOT=$(cygpath -m "$ROOT")
    exe=.exe
    export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'
fi
bin="$ROOT/$platform/bin"
emu="$bin/emu$exe"
if [ -x "$bin/emu-headless$exe" ]; then emu="$bin/emu-headless$exe"; fi
unset EMU
mkdir -p tmp
# Repeating the same workload preserves its known checksum while increasing
# timing resolution on Windows' coarse millisecond clock.
sed "s/^Repeats: con 1;$/Repeats: con $batches;/" tests/hosted64/jit-bench.b > tmp/hosted64-jit-bench-source.b
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-bench.dis" tmp/hosted64-jit-bench-source.b
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
printf 'Inferno hosted64 benchmark: %s\n' "$platform"
if [ "$platform" = Nt/amd64 ] || [ "${INFERNO_TEST_WIN_AMD64_JIT:-0}" = 1 ]; then
    printf 'AMD64 cache: %s\n' "${INFERNO_WIN_JIT_CACHE-1}"
    printf '%s\n' 'Unspecified AMD64 tuning switches use the compiled-in LinkFast defaults.'
    env | grep '^INFERNO_WIN_JIT_' | sort || :
fi
uname -a
if [ "$platform" = MacOSX/arm64 ]; then
    sw_vers
    sysctl -n hw.model machdep.cpu.brand_string
else
    if [ "$platform" = Linux/arm64 ]; then
        grep -m1 '^Model' /proc/cpuinfo || :
        if [ -r /proc/device-tree/model ]; then
            tr -d '\000' </proc/device-tree/model; printf '\n'
        fi
        printf 'Page size: '; getconf PAGESIZE
    elif [ "$platform" = Nt/amd64 ]; then
        printf '%s\n' "${PROCESSOR_IDENTIFIER:-Windows AMD64}"
    else
        grep -m1 'model name' /proc/cpuinfo || :
    fi
fi
printf '%s iterations per workload (%s batches of 2000000), %s runs/mode; warmup before timing.\n' "$((2000000*batches))" "$batches" "$reps"
printf 'Elapsed in-Dis milliseconds (includes scheduler, excludes startup/compilation).\n'
printf 'mode run workload ms checksum\n'
# Alternate modes to reduce systematic thermal/load bias.
i=1
while [ "$i" -le "$reps" ]; do
    if [ $((i % 2)) -eq 1 ]; then modes='0 1'; else modes='1 0'; fi
    for mode in $modes; do
        out=$("$emu" -c"$mode" -r "$ROOT" -d /tmp/hosted64-jit-bench.dis </dev/null)
        # Reject failures and invalid/zero timing, even if emu exits successfully.
        if ! printf '%s\n' "$out" | awk '
            NF != 4 || $1 != "BENCH" || $3 !~ /^[0-9]+$/ || $3 <= 0 {bad=1}
            $2 == "scalar" && $4 == 46638 {a++}
            $2 == "real" && $4 == 4091 {b++}
            $2 == "mixed" && $4 == 152384 {c++}
            END {exit !(NR == 3 && a == 1 && b == 1 && c == 1 && !bad)}
        '; then
            printf 'Invalid benchmark (mode %s):\n%s\n' "$mode" "$out" >&2
            exit 1
        fi
        printf '%s\n' "$out" | awk -v mode="$mode" -v run="$i" '{print mode,run,$2,$3,$4}' >> "$work/results"
    done
    i=$((i+1))
done
cat "$work/results"
printf '\n%-12s %12s %12s %10s\n' workload interp_ms jit_ms speedup
for workload in scalar real mixed; do
    for mode in 0 1; do
        awk -v m="$mode" -v w="$workload" '$1==m && $3==w {print $4}' "$work/results" | sort -n > "$work/$mode"
    done
    mid=$((reps/2+1))
    a=$(sed -n "${mid}p" "$work/0")
    b=$(sed -n "${mid}p" "$work/1")
    awk -v w="$workload" -v a="$a" -v b="$b" 'BEGIN {printf "%-12s %12d %12d %9.2fx\n",w,a,b,a/b}'
done
printf 'HOSTED64-BENCHMARK PASS\n'
