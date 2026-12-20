#!/bin/sh
# Exercise the real recursive mk recipe without needing an Apple SDK or X11.
# Run with the bootstrapped Inferno mk and ndate on PATH.
set -eu
# This fixture uses POSIX absolute paths inside a synthetic macOS mkconfig.
# A native Windows mk cannot resolve MSYS /tmp paths in that config, and
# the Windows graphical emulator uses GDI rather than XQuartz.
case "$(uname -s)" in
MINGW*_NT-*|MSYS_NT-*)
    echo 'HOSTED64 X11 MKFLAGS SKIP (Windows uses native GDI)'
    exit 0
    ;;
esac
src=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
ROOT=$(mktemp -d /tmp/inferno-x11-mk.XXXXXXXX)
trap 'rm -rf "$ROOT"' EXIT HUP INT TERM
export ROOT
mkdir -p "$ROOT/emu/MacOSX" "$ROOT/emu/port" "$ROOT/mkfiles" "$ROOT/libinterp"
cp "$src/emu/MacOSX/mkfile" "$src/emu/MacOSX/mkfile-arm64" \
    "$src/emu/MacOSX/emu-x11" "$src/emu/MacOSX/emu-headless" "$ROOT/emu/MacOSX/"
cp "$src/emu/port/portmkfile" "$src/emu/port/mkdevlist" "$ROOT/emu/port/"
cp "$src/mkfiles/mkfile-MacOSX-arm64" "$ROOT/mkfiles/"
cat >"$ROOT/mkconfig" <<CONFIG
ROOT=$ROOT
SYSHOST=MacOSX
SYSTARG=MacOSX
OBJTYPE=arm64
OBJDIR=MacOSX/arm64
SHELLTYPE=sh
SHELLNAME=/bin/sh
NDATE=ndate
AWK=awk
CONFIG
cat >"$ROOT/libinterp/mkfile" <<'MK'
install:V:
	echo RECURSIVE-MK-PASS
MK
cat >>"$ROOT/emu/MacOSX/mkfile-arm64" <<'MK'

print-flags:V:
	echo "CFLAGS: $CFLAGS"
	echo "SYSLIBS: $SYSLIBS"
MK
cd "$ROOT/emu/MacOSX"
check_x11()
{
    prefix=$1
    shift
    out=$(mk CONF=emu-x11 "$@" sh-libinterp.a print-flags)
    printf '%s\n' "$out" | grep -Fx RECURSIVE-MK-PASS >/dev/null
    printf '%s\n' "$out" | grep -F -- "-I$prefix/include" >/dev/null
    printf '%s\n' "$out" | grep -Fx "SYSLIBS: -L$prefix/lib -lX11 -lXext -lm -lpthread" >/dev/null
}
check_x11 /opt/X11
check_x11 /custom/XQuartz X11_PREFIX=/custom/XQuartz
out=$(mk CONF=emu-headless sh-libinterp.a print-flags)
printf '%s\n' "$out" | grep -Fx RECURSIVE-MK-PASS >/dev/null
printf '%s\n' "$out" | grep -Fx 'SYSLIBS: -lm -lpthread' >/dev/null
if printf '%s\n' "$out" | grep -F -- '-I/opt/X11/include' >/dev/null; then
    echo "unexpected X11 include flags in console build" >&2
    exit 1
fi
echo 'HOSTED64 X11 MKFLAGS PASS'
