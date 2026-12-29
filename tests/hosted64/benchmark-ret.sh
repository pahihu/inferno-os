#!/bin/sh
# Measure RET modes with scalar JIT and fixed MOVP/MFRAME/MCALL modes.
set -eu
export INFERNO_JIT_BENCH_HELPER=RET
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
