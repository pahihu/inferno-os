#!/bin/sh
# Measure FRAME modes with all preceding helper modes fixed.
set -eu
export INFERNO_JIT_BENCH_HELPER=FRAME
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
