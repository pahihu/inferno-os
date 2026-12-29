#!/bin/sh
# Native Windows desktop qualification of real window startup and pointer
# transport under both explicit modes and the compiled-in startup default.
set -eu
cd "$(dirname "$0")/../.."
case "$(uname -s)/$(uname -m)" in
MINGW*_NT-*/x86_64|MSYS_NT-*/x86_64) ;;
*) echo "requires native Windows x64 with Git Bash/MSYS" >&2; exit 1;;
esac
unset EMU
unset INFERNO_WIN_JIT_CACHE INFERNO_WIN_JIT_MOVP INFERNO_WIN_JIT_FRAME INFERNO_WIN_JIT_MFRAME INFERNO_WIN_JIT_CALL INFERNO_WIN_JIT_MCALL INFERNO_WIN_JIT_RET
unset INFERNO_WIN_JIT_FRAMEINLINE INFERNO_WIN_JIT_MFRAMEINLINE INFERNO_WIN_JIT_CHAIN INFERNO_WIN_JIT_DIRECT INFERNO_WIN_JIT_LINK INFERNO_WIN_JIT_RETLINK INFERNO_WIN_JIT_MULTILINK INFERNO_WIN_JIT_TRANSFERLINK INFERNO_WIN_JIT_LINKFAST
for mode in 0 1 default; do
    printf 'Windows GUI qualification: %s\n' "$mode"
    INFERNO_WIN_JIT=$mode sh tests/hosted64/win-window.sh
    INFERNO_WIN_JIT=$mode sh tests/hosted64/win-window.sh --pointer
    INFERNO_WIN_JIT=$mode sh tests/hosted64/win-window.sh --wm-pointer
done
printf '%s\n' 'HOSTED64-WIN-GUI-MODES PASS'
