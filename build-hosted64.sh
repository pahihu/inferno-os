#!/bin/sh
# Build the hosted 64-bit port in a separate, new directory.
set -eu
src=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
case "$(uname -s)/$(uname -m)" in
Linux/x86_64) host=Linux; objtype=amd64;;
Linux/aarch64) host=Linux; objtype=arm64;;
Darwin/arm64) host=MacOSX; objtype=arm64;;
MINGW64_NT-*/x86_64|MSYS_NT-*/x86_64) host=Nt; objtype=amd64;;
*) echo "unsupported host; run on Linux x86_64/aarch64, native Apple Silicon, or MSYS2/MinGW64 x86_64" >&2; exit 1;;
esac
mode=console
case "${1:-}" in
--x11) mode=x11; shift;;
--win) mode=win; shift;;
esac
if [ "$host" = Nt ] && [ "$mode" = x11 ]; then mode=win; fi
if [ "$host" != Nt ] && [ "$mode" = win ]; then
    echo "--win requires native Windows AMD64" >&2; exit 1
fi
if [ "$#" -ne 1 ]; then
    echo "usage: $0 [--x11|--win] NEW_BUILD_DIRECTORY" >&2
    exit 1
fi
# Do not overwrite any existing source or installed tree.
case "$1" in /*) dest=$1;; *) dest=$PWD/$1;; esac
case "$dest" in *[[:space:]]*) echo 'build path must contain no whitespace' >&2; exit 1;; esac
if [ -e "$dest" ] || [ -L "$dest" ]; then echo "build directory already exists: $dest" >&2; exit 1; fi
mkdir "$dest"
# Export a committed revision only; never use the legacy/dis binaries in it.
revision=$(git -C "$src" rev-parse HEAD)
git -C "$src" archive "$revision" | tar -xf - -C "$dest"
cd "$dest"
ROOT=$PWD
# Keep a POSIX path for the shell PATH even when ROOT is a drive path.
shellroot=$PWD
if [ "$host" = Nt ]; then
    ROOT=$(cygpath -m "$ROOT" 2>/dev/null || pwd -W 2>/dev/null || printf '%s' "$ROOT")
    MKSH=$(command -v sh | xargs -r cygpath -m 2>/dev/null || command -v sh)
    export MKSH
fi
export ROOT objtype
# 64-bit Limbo changes the Dis frame/descriptor ABI, not just the host binary.
find . -type f \( -name '*.dis' -o -name '*.sbl' \) -delete
# Retain the directory hierarchy (including empty mountpoints).
awk -v root="$ROOT" -v host="$host" -v cpu="$objtype" '
    /^ROOT=/ { print "ROOT="root; next }
    /^SYSHOST=/ { print "SYSHOST="host; next }
    /^OBJTYPE=/ { print "OBJTYPE="cpu; next }
    { print }
' mkconfig >mkconfig.new
mv mkconfig.new mkconfig
bin="$ROOT/$host/$objtype/bin"
shellbin="$shellroot/$host/$objtype/bin"
PATH="$shellbin:$PATH"
export PATH
mkdir -p "$bin" "$ROOT/$host/$objtype/lib"
sh makemk.sh
if [ "$host" = Nt ]; then
    mkexe=mk.exe
else
    mkexe=mk
fi
if [ ! -x "$shellbin/$mkexe" ] || ! command -v mk >/dev/null 2>&1; then
    echo "bootstrap mk not executable or not in PATH: $shellbin/$mkexe" >&2
    exit 1
fi
# Original mkfile has platform-specific native targets; select just hosted libraries.
for d in lib9 libbio libmp libsec libmath utils/liballoc utils/iyacc limbo libinterp libkeyring libdraw libtk libmemdraw libmemlayer utils/ndate
do
    echo "Building $d"
    (cd "$d"; mk install)
done
tests/hosted64/x11-mkflags.sh
mk mkdirs
if [ "$host" = Nt ]; then
    (cd "emu/$host"; mk -f mkfile-amd64 CONF=emu-headless X11LIBS= install)
    cp "$bin/emu-headless.exe" "$bin/emu.exe"
else
    (cd "emu/$host"; mk CONF=emu-headless X11LIBS= install)
    cp "$bin/emu-headless" "$bin/emu"
fi
if [ "$mode" != console ]; then
    if [ "$host" = MacOSX ]; then
        x11=${X11_PREFIX:-/opt/X11}
        case "$x11" in *[[:space:]]*) echo 'X11_PREFIX must contain no whitespace' >&2; exit 1;; esac
        (cd "emu/$host"; mk CONF=emu-x11 "X11_PREFIX=$x11" install)
        cp "$bin/emu-x11" "$bin/emu"
    elif [ "$host" = Nt ]; then
        (cd "emu/$host"; mk -f mkfile-amd64 CONF=emu-win X11LIBS= install)
        cp "$bin/emu-win.exe" "$bin/emu.exe"
    else
        (cd "emu/$host"; mk CONF=emu install)
    fi
fi
# Rebuild the standard libraries and command tree from Limbo source.
for d in appl/lib appl/cmd appl/tiny appl/math
do
    echo "Building $d"
    (cd "$d"; mk install)
done
if [ "$mode" != console ]; then
    for d in appl/wm appl/acme
    do
        (cd "$d"; mk install)
    done
fi
tests/hosted64/smoke.sh
if [ "$mode" != console ]; then
    INFERNO_SMOKE_EMU=emu-headless tests/hosted64/smoke.sh
fi
tree=$(git -C "$src" rev-parse "$revision^{tree}")
printf 'revision=%s\ntree=%s\nplatform=%s/%s\nmode=%s\n' "$revision" "$tree" "$host" "$objtype" "$mode" > HOSTED64-BUILD
printf '\nStart Inferno: %s/emu -r %s\n' "$bin" "$ROOT"
