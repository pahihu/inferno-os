#!/bin/sh
# Compare leaf-only multi-linking with direct local CALL/RET successors.
set -eu
export INFERNO_JIT_BENCH_HELPER=TRANSFERLINK
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
