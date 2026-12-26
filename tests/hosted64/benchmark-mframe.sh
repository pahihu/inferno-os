#!/bin/sh
# Measure MFRAME modes with scalar JIT and a fixed MOVP mode.
set -eu
export INFERNO_JIT_BENCH_HELPER=MFRAME
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
