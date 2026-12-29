#!/bin/sh
# Measure dynamic RET successor linking with static links and direct transfers fixed.
set -eu
export INFERNO_JIT_BENCH_HELPER=RETLINK
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
