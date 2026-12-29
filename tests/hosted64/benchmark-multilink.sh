#!/bin/sh
# Compare single and bounded multiple native successor jumps.
set -eu
export INFERNO_JIT_BENCH_HELPER=MULTILINK
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
