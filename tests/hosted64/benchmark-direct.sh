#!/bin/sh
# Measure direct local CALL/RET against shared helpers at fixed helper modes.
set -eu
export INFERNO_JIT_BENCH_HELPER=DIRECT
exec sh "$(dirname "$0")/benchmark-movp.sh" "$@"
