#!/bin/sh
# On Linux, reproduce the Windows wchar_t width with real libdraw code.
set -eu
cd "$(dirname "$0")/../.."
case "$(uname -m)" in
x86_64) arch=amd64;;
aarch64) arch=arm64;;
*) echo "unsupported architecture" >&2; exit 1;;
esac
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT HUP INT TERM
${CC:-cc} -g -O0 -fshort-wchar -fsanitize=address -fno-omit-frame-pointer -no-pie \
    -I "Linux/$arch/include" -I include libdraw/font.c libdraw/string.c \
    tests/hosted64/font-rune-probe.c -o "$out/probe"
ASAN_OPTIONS=detect_leaks=0 "$out/probe"
