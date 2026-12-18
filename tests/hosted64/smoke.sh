#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
ROOT=$PWD
case "$(uname -s)/$(uname -m)" in
Linux/x86_64) platform=Linux/amd64;;
Linux/aarch64) platform=Linux/arm64;;
Darwin/arm64) platform=MacOSX/arm64;;
*) echo "unsupported host" >&2; exit 1;;
esac
bin="$ROOT/$platform/bin"
mkdir -p tmp
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-probe.dis" tests/hosted64/probe.b
out=$("$bin/emu" -r "$ROOT" -d /tmp/hosted64-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64 PASS"
out=$("$bin/emu" -r "$ROOT" /dis/sh.dis -c 'echo HOSTED64-SHELL | cat' </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-SHELL"
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-wmsh-probe.dis" tests/hosted64/wmsh-probe.b
out=$("$bin/emu" -r "$ROOT" -d /tmp/hosted64-wmsh-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-WMSHELL PASS"
if [ "$platform" = Linux/amd64 ]; then
    out=$("$bin/emu" -r "$ROOT" -c1 /dis/echo.dis HOSTED64-JIT </dev/null)
    printf '%s\n' "$out"
    test "$out" = "HOSTED64-JIT"
fi
