#!/bin/sh
# Measure native successor linking with other JIT modes held fixed.
set -eu
export INFERNO_JIT_BENCH_HELPER=LINK
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
