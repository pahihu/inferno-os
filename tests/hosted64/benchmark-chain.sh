#!/bin/sh
# Measure combined native dispatch off/on, keeping helper modes fixed.
set -eu
export INFERNO_JIT_BENCH_HELPER=CHAIN
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
