#!/bin/sh
# A/B inline MFRAME versus its shared allocation helper.
set -eu
export INFERNO_JIT_BENCH_HELPER=MFRAMEINLINE
export INFERNO_WIN_JIT_MFRAME=${INFERNO_WIN_JIT_MFRAME:-2}
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
