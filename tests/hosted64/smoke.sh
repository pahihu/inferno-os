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
cc -std=gnu11 -I "$ROOT/$platform/include" -I "$ROOT/include" -I "$ROOT/libinterp" \
    tests/hosted64/jit-emit.c -o "$ROOT/tmp/hosted64-jit-emit"
"$ROOT/tmp/hosted64-jit-emit"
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
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-exception-probe.dis" tests/hosted64/exception-probe.b
out=$("$bin/emu" -r "$ROOT" -d /tmp/hosted64-exception-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-EXCEPTION PASS"
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-probe.dis" tests/hosted64/jit-probe.b
out=$("$bin/emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-probe.dis </dev/null)
test "$out" = "HOSTED64-ARM64-JIT PASS"
printf '%s\n' "HOSTED64-ARM64-JIT-REFERENCE PASS"
if [ "$platform" = MacOSX/arm64 ]; then
    # Require evidence that the actual probe (not merely emuinit) executed
    # machine code on Apple Silicon.
    out=$("$bin/emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-probe.dis </dev/null)
    printf '%s\n' "$out" | grep -Fx 'ARM64 JIT: Arm64JitProbe native block executed'
    printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
    out=$("$bin/emu" -r "$ROOT" -c1 -d /tmp/hosted64-probe.dis </dev/null)
    test "$out" = "HOSTED64 PASS"
    out=$("$bin/emu" -r "$ROOT" -c1 /dis/sh.dis -c 'echo HOSTED64-SHELL | cat' </dev/null)
    test "$out" = "HOSTED64-SHELL"
    out=$("$bin/emu" -r "$ROOT" -c1 -d /tmp/hosted64-wmsh-probe.dis </dev/null)
    test "$out" = "HOSTED64-WMSHELL PASS"
    out=$("$bin/emu" -r "$ROOT" -c1 -d /tmp/hosted64-exception-probe.dis </dev/null)
    test "$out" = "HOSTED64-EXCEPTION PASS"
    printf '%s\n' "HOSTED64-ARM64-JIT-RUNTIME PASS"
fi
if [ "$platform" = Linux/amd64 ]; then
    out=$("$bin/emu" -r "$ROOT" -c1 /dis/echo.dis HOSTED64-JIT </dev/null)
    printf '%s\n' "$out"
    test "$out" = "HOSTED64-JIT"
    out=$("$bin/emu" -r "$ROOT" -c1 -d /tmp/hosted64-exception-probe.dis </dev/null)
    test "$out" = "HOSTED64-EXCEPTION PASS"
    printf '%s\n' "HOSTED64-JIT-EXCEPTION PASS"
fi
# The console emulator can provide a private memory display for Tk tests.
# For an X11 build, opt in with INFERNO_TEST_TK=1 and a working DISPLAY.
if { [ -x "$bin/emu-headless" ] && cmp -s "$bin/emu" "$bin/emu-headless"; } ||
   [ "${INFERNO_TEST_TK:-0}" = 1 ]; then
    "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-tk-canvas-probe.dis" tests/hosted64/tk-canvas-probe.b
    out=$(INFERNO_HEADLESS_DRAW=1 "$bin/emu" -r "$ROOT" -c0 -d /tmp/hosted64-tk-canvas-probe.dis </dev/null)
    printf '%s\n' "$out"
    test "$out" = "HOSTED64-TK-CANVAS PASS"
    if [ "$platform" = MacOSX/arm64 ] || [ "$platform" = Linux/amd64 ]; then
        out=$(INFERNO_HEADLESS_DRAW=1 "$bin/emu" -r "$ROOT" -c1 -d /tmp/hosted64-tk-canvas-probe.dis </dev/null)
        test "$out" = "HOSTED64-TK-CANVAS PASS"
        printf '%s\n' "HOSTED64-TK-CANVAS-JIT PASS"
    fi
fi
