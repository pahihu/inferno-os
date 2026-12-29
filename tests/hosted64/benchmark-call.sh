#!/bin/sh
# Measure CALL modes with all preceding helper modes fixed.
set -eu
export INFERNO_JIT_BENCH_HELPER=CALL
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
