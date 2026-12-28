#!/bin/sh
# Run in a graphical Nt/amd64 staged build, from a Windows desktop.
# No switch (or INFERNO_WIN_JIT=default) exercises actual startup selection.
# INFERNO_WIN_JIT=0 or 1 explicitly selects interpreter or JIT.
set -eu
cd "$(dirname "$0")/../.."
case "$(uname -s)/$(uname -m)" in
MINGW*_NT-*/x86_64|MSYS_NT-*/x86_64) ;;
*) echo "requires native Windows x64 with Git Bash/MSYS" >&2; exit 1;;
esac
unset EMU
root=$(cygpath -m "$PWD")
emu="$root/Nt/amd64/bin/emu-win.exe"
test -f "$emu"
mkdir -p tmp
if [ "$#" -gt 0 ]; then
    test "$#" -eq 1
    case "$1" in
    --pointer) probe=win-pointer-probe ;;
    --wm-pointer) probe=win-wm-pointer-probe ;;
    *) echo "usage: $0 [--pointer|--wm-pointer]" >&2; exit 2 ;;
    esac
    "$root/Nt/amd64/bin/limbo" -I "$root/module" -o "$root/tmp/hosted64-$probe.dis" "tests/hosted64/$probe.b"
    rm -f tmp/hosted64-win-pointer-pass tmp/hosted64-win-wm-pointer-ready
    trap 'rm -f tmp/hosted64-win-pointer-pass tmp/hosted64-win-wm-pointer-ready' EXIT
fi
gcc -std=gnu11 tests/hosted64/win-window-probe.c -o "$root/tmp/hosted64-win-window-probe.exe" -luser32
"$root/tmp/hosted64-win-window-probe.exe" "$emu" "$root" "$@"
