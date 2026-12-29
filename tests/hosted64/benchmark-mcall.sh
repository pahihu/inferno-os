#!/bin/sh
# Measure MCALL modes with scalar JIT and fixed MOVP/MFRAME modes.
set -eu
export INFERNO_JIT_BENCH_HELPER=MCALL
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
