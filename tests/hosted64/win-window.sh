#!/bin/sh
# Run in a graphical Nt/amd64 staged build, from a Windows desktop.
set -eu
cd "$(dirname "$0")/../.."
case "$(uname -s)/$(uname -m)" in
MINGW*_NT-*/x86_64|MSYS_NT-*/x86_64) ;;
*) echo "requires native Windows x64 with Git Bash/MSYS" >&2; exit 1;;
esac
root=$(cygpath -m "$PWD")
emu="$root/Nt/amd64/bin/emu-win.exe"
test -f "$emu"
mkdir -p tmp
gcc -std=gnu11 tests/hosted64/win-window-probe.c -o "$root/tmp/hosted64-win-window-probe.exe" -luser32
"$root/tmp/hosted64-win-window-probe.exe" "$emu" "$root"
