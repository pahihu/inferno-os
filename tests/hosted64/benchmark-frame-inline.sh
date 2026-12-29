#!/bin/sh
# A/B inline FRAME versus the shared FRAME tail helper.
set -eu
export INFERNO_JIT_BENCH_HELPER=FRAMEINLINE
export INFERNO_WIN_JIT_FRAME=${INFERNO_WIN_JIT_FRAME:-2}
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
