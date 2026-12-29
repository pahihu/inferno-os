#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
ROOT=$PWD
case "$(uname -s)/$(uname -m)" in
Linux/x86_64) platform=Linux/amd64;;
Linux/aarch64) platform=Linux/arm64;;
Darwin/arm64) platform=MacOSX/arm64;;
MINGW64_NT-*/x86_64|MSYS_NT-*/x86_64) platform=Nt/amd64;;
*) echo "unsupported host" >&2; exit 1;;
esac
bin="$ROOT/$platform/bin"
exe=""
cc=cc
if [ "$platform" = Nt/amd64 ]; then
    exe=".exe"
    cc=gcc
    ROOT=$(cygpath -m "$ROOT" 2>/dev/null || pwd -W 2>/dev/null || printf '%s' "$ROOT")
    # Prevent MSYS/Git Bash from rewriting Inferno paths such as /tmp/... or /dis/...
    MSYS_NO_PATHCONV=1
    MSYS2_ARG_CONV_EXCL='*'
    export MSYS_NO_PATHCONV MSYS2_ARG_CONV_EXCL
fi
case "${INFERNO_SMOKE_EMU:-emu}" in
    emu|emu-headless) emu="$bin/${INFERNO_SMOKE_EMU:-emu}$exe";;
    *) echo "invalid INFERNO_SMOKE_EMU" >&2; exit 1;;
esac
unset EMU
# Keep the qualification independent of the calling environment. In
# particular, unset means the production LinkFast configuration.
clearwinjit()
{
    unset INFERNO_WIN_JIT_CACHE INFERNO_WIN_JIT_MOVP INFERNO_WIN_JIT_FRAME INFERNO_WIN_JIT_MFRAME INFERNO_WIN_JIT_CALL INFERNO_WIN_JIT_MCALL INFERNO_WIN_JIT_RET
    unset INFERNO_WIN_JIT_FRAMEINLINE INFERNO_WIN_JIT_MFRAMEINLINE INFERNO_WIN_JIT_CHAIN INFERNO_WIN_JIT_DIRECT INFERNO_WIN_JIT_LINK INFERNO_WIN_JIT_RETLINK INFERNO_WIN_JIT_MULTILINK INFERNO_WIN_JIT_TRANSFERLINK INFERNO_WIN_JIT_LINKFAST
}
clearwinjit
mkdir -p tmp
if [ "$(uname -s)" = Linux ] && [ -f emu/port/devpointer.c ]; then
    cc -std=gnu11 -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I "$ROOT/$platform/include" -I "$ROOT/include" -I "$ROOT/emu/port" \
        tests/hosted64/pointer-queue.c -o "$ROOT/tmp/hosted64-pointer-queue"
    "$ROOT/tmp/hosted64-pointer-queue"
fi
if [ "$platform" = Linux/amd64 ]; then
    cc -std=gnu11 -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I "$ROOT/$platform/include" -I "$ROOT/include" \
        tests/hosted64/das-amd64-immediate.c -o "$ROOT/tmp/hosted64-das-amd64"
    "$ROOT/tmp/hosted64-das-amd64"
    printf "%s\n" "HOSTED64-DAS-AMD64 PASS"
    cc -std=gnu11 -I "$ROOT/$platform/include" -I "$ROOT/include" -I "$ROOT/libinterp" \
        tests/hosted64/jit-ret-lifetime.c -o "$ROOT/tmp/hosted64-jit-ret-lifetime"
    "$ROOT/tmp/hosted64-jit-ret-lifetime" --config
    INFERNO_WIN_JIT_LINKFAST=0 INFERNO_WIN_JIT_DIRECT=0 "$ROOT/tmp/hosted64-jit-ret-lifetime"
    INFERNO_WIN_JIT_LINKFAST=0 INFERNO_WIN_JIT_DIRECT=1 "$ROOT/tmp/hosted64-jit-ret-lifetime"
    INFERNO_WIN_JIT_LINKFAST=1 INFERNO_WIN_JIT_DIRECT=1 "$ROOT/tmp/hosted64-jit-ret-lifetime"
fi
$cc -std=gnu11 -I "$ROOT/$platform/include" -I "$ROOT/include" -I "$ROOT/libinterp" \
    tests/hosted64/jit-emit.c -o "$ROOT/tmp/hosted64-jit-emit$exe"
"$ROOT/tmp/hosted64-jit-emit$exe"
if [ "$platform" = Linux/amd64 ] || [ "$platform" = Nt/amd64 ]; then
    winmem=
    if [ "$platform" = Nt/amd64 ]; then winmem=libinterp/jit-winmem.c; fi
    $cc -std=gnu11 -I "$ROOT/$platform/include" -I "$ROOT/include" -I "$ROOT/libinterp" \
        tests/hosted64/jit-win-amd64-native.c $winmem -o "$ROOT/tmp/hosted64-jit-win-amd64-native$exe"
    "$ROOT/tmp/hosted64-jit-win-amd64-native$exe"
fi
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-probe.dis" tests/hosted64/probe.b
# An ELF shared library must not bind strdup to Inferno's private allocator.
# Test this without X11 headers, a display server, or particular NSS modules.
if [ "$(uname -s)" = Linux ]; then
    cc -std=gnu11 -shared -fPIC tests/hosted64/host-allocator.c -o "$ROOT/tmp/hosted64-host-allocator.so"
    out=$(LD_PRELOAD="$ROOT/tmp/hosted64-host-allocator.so" "$emu" -r "$ROOT" -c0 -d /tmp/hosted64-probe.dis </dev/null)
    test "$out" = "HOSTED64 PASS"
    printf '%s\n' "HOSTED64-HOST-ALLOCATOR PASS"
fi
out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64 PASS"
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-word-probe.dis" tests/hosted64/word-probe.b
out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-word-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-WORD PASS"
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-pointer-abi-probe.dis" tests/hosted64/pointer-abi-probe.b
out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-pointer-abi-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-POINTER-ABI PASS"
out=$("$emu" -r "$ROOT" -c0 /dis/sh.dis -c 'echo HOSTED64-SHELL | cat' </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-SHELL"
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-wmsh-probe.dis" tests/hosted64/wmsh-probe.b
out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-wmsh-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-WMSHELL PASS"
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-exception-probe.dis" tests/hosted64/exception-probe.b
out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-exception-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-EXCEPTION PASS"
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-probe.dis" tests/hosted64/jit-probe.b
out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-probe.dis </dev/null)
test "$out" = "HOSTED64-ARM64-JIT PASS"
printf '%s\n' "HOSTED64-ARM64-JIT-REFERENCE PASS"
if [ "$platform" = MacOSX/arm64 ]; then
    # Verify the default and both environment/argument overrides.
    out=$("$emu" -v -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
    printf '%s\n' "$out" | grep -E ' main .* compile$'
    printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
    out=$(EMU=-c0 "$emu" -v -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
    printf '%s\n' "$out" | grep -E ' main .* interp$'
    printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
    out=$(EMU=-c1 "$emu" -v -c0 -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
    printf '%s\n' "$out" | grep -E ' main .* interp$'
    printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
    printf '%s\n' "HOSTED64-ARM64-DEFAULT-JIT PASS"
fi
if [ "$platform" = MacOSX/arm64 ] || [ "$platform" = Linux/arm64 ]; then
    cc -std=gnu11 -I "$ROOT/$platform/include" -I "$ROOT/include" -I "$ROOT/libinterp" \
        tests/hosted64/jit-native.c -o "$ROOT/tmp/hosted64-jit-native"
    "$ROOT/tmp/hosted64-jit-native"
    if [ "$platform" = Linux/arm64 ]; then
        out=$("$emu" -v -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
        printf '%s\n' "$out" | grep -E ' main .* interp$'
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
    fi
    if [ "$platform" = Linux/arm64 ]; then
        # The old translator broke Emuinit and could leave emu hanging.
        # Match the shell's result, not the echoed input command.
        out=$(printf 'echo HOSTED64-ARM64-STARTUP\nexit\n' | timeout 30 "$emu" -r "$ROOT" -c1)
        printf '%s\n' "$out" | grep -E '(^|; )HOSTED64-ARM64-STARTUP$'
        printf '%s\n' "HOSTED64-ARM64-STARTUP PASS"
    fi
fi
jitarch=
features=
case "$platform" in
    MacOSX/arm64|Linux/arm64) jitarch=ARM64; features="branch shift division real";;
    Nt/amd64) jitarch=AMD64; features="branch shift division real";;
    Linux/amd64)
        # Verification build: Microsoft x64 ABI with the POSIX code arena.
        if [ "${INFERNO_TEST_WIN_AMD64_JIT:-0}" = 1 ]; then
            jitarch=AMD64; features="branch shift division real"
        fi;;
esac
if [ -n "$jitarch" ]; then
    if [ "$jitarch" = AMD64 ]; then
        # Keep the existing individual-option matrix on its original
        # explicit reference settings; defaults are tested separately below.
        export INFERNO_WIN_JIT_FRAME=0 INFERNO_WIN_JIT_CALL=0 INFERNO_WIN_JIT_MCALL=0 INFERNO_WIN_JIT_RET=0
        export INFERNO_WIN_JIT_CACHE=1 INFERNO_WIN_JIT_MOVP=2 INFERNO_WIN_JIT_MFRAME=2
        export INFERNO_WIN_JIT_FRAMEINLINE=0 INFERNO_WIN_JIT_MFRAMEINLINE=0
        export INFERNO_WIN_JIT_CHAIN=0 INFERNO_WIN_JIT_DIRECT=0 INFERNO_WIN_JIT_LINK=0 INFERNO_WIN_JIT_RETLINK=0 INFERNO_WIN_JIT_MULTILINK=0 INFERNO_WIN_JIT_TRANSFERLINK=0 INFERNO_WIN_JIT_LINKFAST=0
        ref=$(INFERNO_WIN_JIT_CACHE=0 "$emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-probe.dis </dev/null)
        printf '%s\n' "$ref" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
        if printf '%s\n' "$ref" | grep -q 'native register reuse executed'; then
            echo 'experimental cache unexpectedly active in reference mode' >&2
            exit 1
        fi
        printf '%s\n' 'HOSTED64-AMD64-JIT-CACHE-OPT-OUT PASS'
        # Test startup selection with the real production configuration,
        # including EMU and the higher-priority explicit command line.
        (
            clearwinjit
            out=$("$emu" -v -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
            printf '%s\n' "$out" | grep -E ' main .* compile$'
            printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
            out=$(EMU=-c0 "$emu" -v -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
            printf '%s\n' "$out" | grep -E ' main .* interp$'
            printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
            out=$(EMU=-c1 "$emu" -v -c0 -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
            printf '%s\n' "$out" | grep -E ' main .* interp$'
            printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
            out=$(EMU=-c0 "$emu" -v -c1 -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null)
            printf '%s\n' "$out" | grep -E ' main .* compile$'
            printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
            out=$("$emu" -r "$ROOT" /dis/sh.dis -c 'echo HOSTED64-WIN-AMD64-DEFAULT-STARTUP' </dev/null)
            test "$out" = "HOSTED64-WIN-AMD64-DEFAULT-STARTUP"
            printf '%s\n' "$out"
            printf '%s\n' 'HOSTED64-AMD64-DEFAULT-JIT PASS'
            if [ "$platform" = Linux/amd64 ]; then
                # Deny only the POSIX verification backend's executable
                # arena reservation, not ordinary VM allocations.
                cc -std=gnu11 -shared -fPIC tests/hosted64/jit-arena-failure.c -o "$ROOT/tmp/hosted64-jit-arena-failure.so"
                lib="$ROOT/tmp/hosted64-jit-arena-failure.so"
                out=$(LD_PRELOAD="$lib" "$emu" -v -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null 2>&1)
                printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: executable arena unavailable; using interpreter'
                printf '%s\n' "$out" | grep -E ' main .* interp$'
                printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
                if out=$(LD_PRELOAD="$lib" "$emu" -c1 -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null 2>&1); then
                    echo 'explicit JIT unexpectedly succeeded with arena unavailable' >&2
                    exit 1
                fi
                printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: executable arena unavailable; run with -c0'
                out=$(LD_PRELOAD="$lib" "$emu" -c0 -r "$ROOT" -d /tmp/hosted64-jit-probe.dis </dev/null 2>&1)
                test "$out" = "HOSTED64-ARM64-JIT PASS"
                printf '%s\n' 'HOSTED64-AMD64-JIT-ARENA-FALLBACK PASS'
            fi
        )
        out=$("$emu" -r "$ROOT" -c1 /dis/sh.dis -c 'echo HOSTED64-WIN-AMD64-STARTUP' </dev/null)
        test "$out" = "HOSTED64-WIN-AMD64-STARTUP"
        printf '%s\n' 'HOSTED64-WIN-AMD64-STARTUP PASS'
    fi
    # Require evidence that the actual probe (not merely emuinit) executed
    # machine code on the selected hybrid backend.
    out=$("$emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-probe.dis </dev/null)
    printf '%s\n' "$out" | grep -Fx "$jitarch JIT: Arm64JitProbe native block executed"
    for kind in $features; do
        printf '%s\n' "$out" | grep -Fx "$jitarch JIT: Arm64JitProbe native $kind executed"
    done
    printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
    if [ "$jitarch" = AMD64 ]; then
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: Arm64JitProbe native register reuse executed'
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: Arm64JitProbe native memory operands executed'
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-array-probe.dis" tests/hosted64/jit-array-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-array-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-ARRAY PASS"
        out=$("$emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-array-probe.dis </dev/null)
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitArrayProbe native array index executed'
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitArrayProbe native indirect executed'
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitArrayProbe native array block fused'
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitArrayProbe native partial block fallback'
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-ARRAY PASS'
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-address-probe.dis" tests/hosted64/jit-address-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-address-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-ADDRESS PASS"
        for cache in 0 1; do
            out=$(INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-address-probe.dis </dev/null)
            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitAddressProbe native address calculation executed'
            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitAddressProbe native indirect branch executed'
            printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-ADDRESS PASS'
        done
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-movp-probe.dis" tests/hosted64/jit-movp-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-movp-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-MOVP PASS"
        for mode in 1 2 3; do
            for cache in 0 1; do
                out=$(INFERNO_WIN_JIT_MOVP=$mode INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-movp-probe.dis </dev/null 2>&1)
                printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMovpProbe native movp helper executed'
                printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE movp [0-9]+ [1-9][0-9]*$'
                printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-MOVP PASS'
                if [ "$mode" != 1 ]; then
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMovpProbe native movp block fused'
                    printf '%s\n' "$out" | grep -E '^AMD64 JIT BLOCKS total [0-9]+ movp-fused [1-9][0-9]*$'
                    if [ "$mode" = 3 ]; then
                        # Every completed native MOVP must have shared a
                        # dispatch; standalone/suffix MOVPs stay in Dis.
                        printf '%s\n' "$out" | awk '
                            /^AMD64 JIT PROFILE movp / { n=$6 }
                            /^AMD64 JIT BLOCKS total / { f=$7 }
                            END { exit !(n>0 && n==f) }'
                        printf '%s\n' 'HOSTED64-AMD64-JIT-MOVP-FUSED-ONLY PASS'
                    fi
                else
                    printf '%s\n' "$out" | grep -E '^AMD64 JIT BLOCKS total [0-9]+ movp-fused 0$'
                    if printf '%s\n' "$out" | grep -q 'native movp block fused'; then
                        echo 'MOVP fusion unexpectedly active in standalone mode' >&2
                        exit 1
                    fi
                fi
            done
        done
        out=$(INFERNO_WIN_JIT_MOVP=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-movp-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-MOVP PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE movp [1-9][0-9]* 0$'
        if printf '%s\n' "$out" | grep -q 'native movp helper executed'; then
            echo 'MOVP helper unexpectedly active with opt-out' >&2
            exit 1
        fi
        printf '%s\n' 'HOSTED64-AMD64-JIT-MOVP-OPT-OUT PASS'
        "$bin/limbo" -I "$ROOT/module" -I "$ROOT/tests/hosted64" -o "$ROOT/tmp/hosted64-jit-mframe-target.dis" tests/hosted64/jit-mframe-target.b
        "$bin/limbo" -I "$ROOT/module" -I "$ROOT/tests/hosted64" -o "$ROOT/tmp/hosted64-jit-mframe-probe.dis" tests/hosted64/jit-mframe-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-mframe-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-MFRAME PASS"
        for mode in 1 2 3; do
            for cache in 0 1; do
                out=$(INFERNO_WIN_JIT_MFRAME=$mode INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-mframe-probe.dis </dev/null 2>&1)
                printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native mframe helper executed'
                printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native mframe stack extension'
                printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE mframe [0-9]+ [1-9][0-9]*$'
                printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-MFRAME PASS'
                if [ "$mode" != 1 ]; then
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native mframe block fused'
                    printf '%s\n' "$out" | grep -E '^AMD64 JIT MFRAME fused [1-9][0-9]*$'
                    if [ "$mode" = 3 ]; then
                        printf '%s\n' "$out" | awk '
                            /^AMD64 JIT PROFILE mframe / { n=$6 }
                            /^AMD64 JIT MFRAME fused / { f=$5 }
                            END { exit !(n>0 && n==f) }'
                        printf '%s\n' 'HOSTED64-AMD64-JIT-MFRAME-FUSED-ONLY PASS'
                    fi
                else
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT MFRAME fused 0'
                fi
            done
        done
        out=$(INFERNO_WIN_JIT_MFRAME=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-mframe-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-MFRAME PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE mframe [1-9][0-9]* 0$'
        printf '%s\n' 'HOSTED64-AMD64-JIT-MFRAME-OPT-OUT PASS'
        for mode in 1 2 3; do
            for cache in 0 1; do
                for inline in 0 1; do
                    out=$(INFERNO_WIN_JIT_MFRAMEINLINE=$inline INFERNO_WIN_JIT_MFRAME=$mode INFERNO_WIN_JIT_MCALL=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-mframe-probe.dis </dev/null 2>&1)
                    printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-MFRAME PASS'
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native mframe stack extension'
                    profile=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE total / {delete count} /^AMD64 JIT PROFILE / && NF == 6 {count[$4]=$5+$6} END {for(op in count) print op, count[op]}' | sort)
                    if [ "$inline" = 0 ]; then
                        reference=$profile
                        if printf '%s\n' "$out" | grep -q 'native inline mframe executed'; then exit 1; fi
                    else
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native inline mframe executed'
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native mframe helper executed'
                        test "$profile" = "$reference"
                    fi
                done
            done
        done
        printf '%s\n' 'HOSTED64-AMD64-JIT-MFRAME-INLINE PASS'
        "$bin/limbo" -I "$ROOT/module" -I "$ROOT/tests/hosted64" -o "$ROOT/tmp/hosted64-jit-mcall-probe.dis" tests/hosted64/jit-mcall-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-mcall-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-MCALL PASS"
        for mode in 1 2 3; do
            for mframe in 0 2; do
                for cache in 0 1; do
                    out=$(INFERNO_WIN_JIT_MCALL=$mode INFERNO_WIN_JIT_MFRAME=$mframe INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-mcall-probe.dis </dev/null 2>&1)
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMcallProbe native mcall helper executed'
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native mcall helper executed'
                    printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE mcall [0-9]+ [1-9][0-9]*$'
                    printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-MCALL PASS'
                    if [ "$mode" = 1 ]; then
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT MCALL fused 0'
                    else
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitMframeTarget native mcall block fused'
                        printf '%s\n' "$out" | grep -E '^AMD64 JIT MCALL fused [1-9][0-9]*$'
                        if [ "$mode" = 3 ]; then
                            printf '%s\n' "$out" | awk '
                                /^AMD64 JIT PROFILE mcall / { n=$6 }
                                /^AMD64 JIT MCALL fused / { f=$5 }
                                END { exit !(n>0 && n==f) }'
                            printf '%s\n' 'HOSTED64-AMD64-JIT-MCALL-FUSED-ONLY PASS'
                        fi
                    fi
                done
            done
        done
        out=$(INFERNO_WIN_JIT_MCALL=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-mcall-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-MCALL PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE mcall [1-9][0-9]* 0$'
        printf '%s\n' 'HOSTED64-AMD64-JIT-MCALL-OPT-OUT PASS'
        "$bin/limbo" -I "$ROOT/module" -I "$ROOT/tests/hosted64" -o "$ROOT/tmp/hosted64-jit-ret-target.dis" tests/hosted64/jit-ret-target.b
        "$bin/limbo" -I "$ROOT/module" -I "$ROOT/tests/hosted64" -o "$ROOT/tmp/hosted64-jit-ret-probe.dis" tests/hosted64/jit-ret-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-ret-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-RET PASS"
        for mode in 1 2 3; do
            for mcall in 0 2; do
                for cache in 0 1; do
                    out=$(INFERNO_WIN_JIT_RET=$mode INFERNO_WIN_JIT_MCALL=$mcall INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-probe.dis </dev/null 2>&1)
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitRetTarget native ret helper executed'
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitRetTarget native ret stack extension'
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitRetTarget native ret module transfer'
                    # Multiple last-reference reports from fresh JIT modules
                    # prove repeated reclamation/reload, not just a local RET.
                    retired=$(printf '%s\n' "$out" | grep -Fxc 'AMD64 JIT: JitRetTarget native ret last module reference')
                    test "$retired" -gt 1
                    printf 'HOSTED64-JIT-RET LAST-REFERENCE %s\n' "$retired"
                    printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE ret [1-9][0-9]* [1-9][0-9]*$'
                    printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-RET PASS'
                    if [ "$mode" = 1 ]; then
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT RET fused 0'
                    else
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitRetTarget native ret block fused'
                        printf '%s\n' "$out" | grep -E '^AMD64 JIT RET fused [1-9][0-9]*$'
                        if [ "$mode" = 3 ]; then
                            printf '%s\n' "$out" | awk '
                                /^AMD64 JIT PROFILE ret / { n=$6 }
                                /^AMD64 JIT RET fused / { f=$5 }
                                END { exit !(n>0 && n==f) }'
                            printf '%s\n' 'HOSTED64-AMD64-JIT-RET-FUSED-ONLY PASS'
                        fi
                    fi
                done
            done
        done
        out=$(INFERNO_WIN_JIT_RET=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-RET PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE ret [1-9][0-9]* 0$'
        printf '%s\n' 'HOSTED64-AMD64-JIT-RET-OPT-OUT PASS'
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-frame-probe.dis" tests/hosted64/jit-frame-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-frame-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-FRAME PASS"
        for mode in 1 2 3; do
            for ret in 0 2; do
                for cache in 0 1; do
                    out=$(INFERNO_WIN_JIT_FRAME=$mode INFERNO_WIN_JIT_RET=$ret INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-frame-probe.dis </dev/null 2>&1)
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitFrameProbe native frame helper executed'
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitFrameProbe native frame stack extension'
                    printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE frame [0-9]+ [1-9][0-9]*$'
                    printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-FRAME PASS'
                    if [ "$mode" = 1 ]; then
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT FRAME fused 0'
                    else
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitFrameProbe native frame block fused'
                        printf '%s\n' "$out" | grep -E '^AMD64 JIT FRAME fused [1-9][0-9]*$'
                        if [ "$mode" = 3 ]; then
                            printf '%s\n' "$out" | awk '
                                /^AMD64 JIT PROFILE frame / { n=$6 }
                                /^AMD64 JIT FRAME fused / { f=$5 }
                                END { exit !(n>0 && n==f) }'
                            printf '%s\n' 'HOSTED64-AMD64-JIT-FRAME-FUSED-ONLY PASS'
                        fi
                    fi
                done
            done
        done
        out=$(INFERNO_WIN_JIT_FRAME=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-frame-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-FRAME PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE frame [1-9][0-9]* 0$'
        printf '%s\n' 'HOSTED64-AMD64-JIT-FRAME-OPT-OUT PASS'
        # Inline allocation must execute both its native fast path and the
        # shared extension path, with identical total Dis opcode counts.
        for mode in 1 2 3; do
            for cache in 0 1; do
                for inline in 0 1; do
                    out=$(INFERNO_WIN_JIT_FRAMEINLINE=$inline INFERNO_WIN_JIT_FRAME=$mode INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-frame-probe.dis </dev/null 2>&1)
                    printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-FRAME PASS'
                    printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitFrameProbe native frame stack extension'
                    profile=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE total / {delete count} /^AMD64 JIT PROFILE / && NF == 6 {count[$4]=$5+$6} END {for(op in count) print op, count[op]}' | sort)
                    if [ "$inline" = 0 ]; then
                        reference=$profile
                        if printf '%s\n' "$out" | grep -q 'native inline frame executed'; then exit 1; fi
                    else
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitFrameProbe native inline frame executed'
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitFrameProbe native frame helper executed'
                        test "$profile" = "$reference"
                    fi
                done
            done
        done
        printf '%s\n' 'HOSTED64-AMD64-JIT-FRAME-INLINE PASS'
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-call-probe.dis" tests/hosted64/jit-call-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-call-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-CALL PASS"
        for mode in 1 2 3; do
            for frame in 0 2; do
                for ret in 0 2; do
                    for cache in 0 1; do
                        out=$(INFERNO_WIN_JIT_CALL=$mode INFERNO_WIN_JIT_FRAME=$frame INFERNO_WIN_JIT_RET=$ret INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-call-probe.dis </dev/null 2>&1)
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitCallProbe native call helper executed'
                        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE call [0-9]+ [1-9][0-9]*$'
                        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-CALL PASS'
                        if [ "$mode" = 1 ]; then
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT CALL fused 0'
                        else
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitCallProbe native call block fused'
                            printf '%s\n' "$out" | grep -E '^AMD64 JIT CALL fused [1-9][0-9]*$'
                            if [ "$mode" = 3 ]; then
                                printf '%s\n' "$out" | awk '
                                    /^AMD64 JIT PROFILE call / { n=$6 }
                                    /^AMD64 JIT CALL fused / { f=$5 }
                                    END { exit !(n>0 && n==f) }'
                                printf '%s\n' 'HOSTED64-AMD64-JIT-CALL-FUSED-ONLY PASS'
                            fi
                        fi
                    done
                done
            done
        done
        out=$(INFERNO_WIN_JIT_CALL=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-call-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-CALL PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE call [1-9][0-9]* 0$'
        printf '%s\n' 'HOSTED64-AMD64-JIT-CALL-OPT-OUT PASS'
        # Chaining must leave individual helper switches independent. Compare
        # the same deterministic local probe with and without the chain;
        # also exercise concurrent calls and repeated last-reference RET.
        for mode in 1 2 3; do
            for cache in 0 1; do
                for chain in 0 1; do
                    out=$(INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_MOVP=$mode INFERNO_WIN_JIT_FRAME=$mode INFERNO_WIN_JIT_CALL=$mode INFERNO_WIN_JIT_MFRAME=$mode INFERNO_WIN_JIT_MCALL=$mode INFERNO_WIN_JIT_RET=$mode INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-frame-probe.dis </dev/null 2>&1)
                    printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-FRAME PASS'
                    printf '%s\n' "$out" | grep -E '^AMD64 JIT CHAIN runs '
                    counts=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE [a-z]/ && NF==6 {print}' | sort)
                    if [ "$chain" = 0 ]; then
                        reference=$counts
                        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT CHAIN runs 0 links 0 frame 0 mframe 0 call 0 mcall 0 ret 0'
                    else
                        test "$counts" = "$reference"
                        printf '%s\n' "$out" | awk '
                            /^AMD64 JIT CHAIN / { runs=$5; links=$7; calls=$13; rets=$17 }
                            END { exit !(runs>0 && links>=runs && calls>0 && rets>0) }'
                        printf '%s\n' 'HOSTED64-AMD64-JIT-CHAIN-PROFILE-EQUIVALENCE PASS'
                    fi
                    for probe in call mcall ret; do
                        out=$(INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_MOVP=$mode INFERNO_WIN_JIT_FRAME=$mode INFERNO_WIN_JIT_CALL=$mode INFERNO_WIN_JIT_MFRAME=$mode INFERNO_WIN_JIT_MCALL=$mode INFERNO_WIN_JIT_RET=$mode INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d "/tmp/hosted64-jit-$probe-probe.dis" </dev/null 2>&1)
                        printf '%s\n' "$out" | grep -Fx "HOSTED64-JIT-$(printf '%s' "$probe" | tr '[:lower:]' '[:upper:]') PASS"
                        if [ "$chain" = 1 ]; then
                            printf '%s\n' "$out" | grep -E '^AMD64 JIT CHAIN runs [1-9][0-9]* links [1-9][0-9]* '
                            if [ "$probe" = ret ]; then
                                retired=$(printf '%s\n' "$out" | grep -Fxc 'AMD64 JIT: JitRetTarget native ret last module reference')
                                test "$retired" -gt 1
                            fi
                        fi
                    done
                done
            done
        done
        # Unset/invalid modes retain the ordinary dispatcher.
        out=$(INFERNO_WIN_JIT_CHAIN=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-frame-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT CHAIN runs 0 links 0 frame 0 mframe 0 call 0 mcall 0 ret 0'
        printf '%s\n' 'HOSTED64-AMD64-JIT-CHAIN-DEFAULT-OFF PASS'
        # Direct local transfers must match the helper-only reference, even
        # across extending returns, and coexist with bounded chaining.
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-direct-probe.dis" tests/hosted64/jit-direct-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-direct-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-DIRECT PASS"
        for mode in 1 2 3; do
            for cache in 0 1; do
                for chain in 0 1; do
                    for direct in 0 1; do
                        out=$(INFERNO_WIN_JIT_DIRECT=$direct INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_FRAME=$mode INFERNO_WIN_JIT_CALL=$mode INFERNO_WIN_JIT_RET=$mode INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-direct-probe.dis </dev/null 2>&1)
                        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-DIRECT PASS'
                        counts=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE [a-z]/ && NF==6 {print}' | sort)
                        if [ "$direct" = 0 ]; then
                            reference=$counts
                            if printf '%s\n' "$out" | grep -q 'native direct .* executed'; then
                                echo 'direct transfers unexpectedly active' >&2; exit 1
                            fi
                        else
                            test "$counts" = "$reference"
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitDirectProbe native direct call executed'
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitDirectProbe native direct ret executed'
                            if [ "$mode" != 3 ]; then
                                printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitDirectProbe native ret stack extension'
                            fi
                            printf '%s\n' 'HOSTED64-AMD64-JIT-DIRECT-PROFILE-EQUIVALENCE PASS'
                        fi
                    done
                done
            done
        done
        # Managed, exception, cross-module and retirement paths must still
        # execute through shared helpers when the direct path is enabled.
        for probe in call ret; do
            out=$(INFERNO_WIN_JIT_DIRECT=1 INFERNO_WIN_JIT_CHAIN=1 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_MCALL=2 "$emu" -r "$ROOT" -c3 -d "/tmp/hosted64-jit-$probe-probe.dis" </dev/null 2>&1)
            printf '%s\n' "$out" | grep -Fx "HOSTED64-JIT-$(printf '%s' "$probe" | tr '[:lower:]' '[:upper:]') PASS"
            if [ "$probe" = ret ]; then
                retired=$(printf '%s\n' "$out" | grep -Fxc 'AMD64 JIT: JitRetTarget native ret last module reference')
                test "$retired" -gt 1
            else
                printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitCallProbe native ret helper executed'
            fi
        done
        printf '%s\n' 'HOSTED64-AMD64-JIT-DIRECT-FALLBACK PASS'
        # Pure native successors must retain per-block profile counts and
        # exact control flow, both independently and inside the C chain.
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-link-probe.dis" tests/hosted64/jit-link-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-link-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-LINK PASS"
        for cache in 0 1; do
            for chain in 0 1; do
                for direct in 0 1; do
                    for link in 0 1; do
                        out=$(INFERNO_WIN_JIT_LINK=$link INFERNO_WIN_JIT_DIRECT=$direct INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-link-probe.dis </dev/null 2>&1)
                        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-LINK PASS'
                        counts=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE [a-z]/ && NF==6 || /^AMD64 JIT BLOCKS / {print}' | sort)
                        if [ "$link" = 0 ]; then
                            reference=$counts
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT LINK successors 0'
                        else
                            test "$counts" = "$reference"
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitLinkProbe native successor linked'
                            printf '%s\n' "$out" | grep -E '^AMD64 JIT LINK successors [1-9][0-9]*$'
                            printf '%s\n' 'HOSTED64-AMD64-JIT-LINK-PROFILE-EQUIVALENCE PASS'
                        fi
                    done
                done
            done
        done
        out=$(INFERNO_WIN_JIT_LINK=1 INFERNO_WIN_JIT_DIRECT=1 INFERNO_WIN_JIT_CHAIN=1 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_MCALL=2 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-RET PASS'
        retired=$(printf '%s\n' "$out" | grep -Fxc 'AMD64 JIT: JitRetTarget native ret last module reference')
        test "$retired" -gt 1
        printf '%s\n' 'HOSTED64-AMD64-JIT-LINK-RETIRE PASS'
        # Dynamic return targets have a distinct switch and evidence.
        # Compare both opcode and block counts with static-only linking.
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-ret-link-probe.dis" tests/hosted64/jit-ret-link-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-ret-link-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-RET-LINK PASS"
        for mode in 1 2 3; do
            for cache in 0 1; do
                for chain in 0 1; do
                    for retlink in 0 1; do
                        out=$(INFERNO_WIN_JIT_RETLINK=$retlink INFERNO_WIN_JIT_LINK=1 INFERNO_WIN_JIT_DIRECT=1 INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_FRAME=$mode INFERNO_WIN_JIT_CALL=$mode INFERNO_WIN_JIT_RET=$mode INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-link-probe.dis </dev/null 2>&1)
                        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-RET-LINK PASS'
                        counts=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE [a-z]/ && NF==6 || /^AMD64 JIT BLOCKS / {print}' | sort)
                        if [ "$retlink" = 0 ]; then
                            reference=$counts
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT RETLINK successors 0'
                        else
                            test "$counts" = "$reference"
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: JitRetLinkProbe native ret successor linked'
                            printf '%s\n' "$out" | grep -E '^AMD64 JIT RETLINK successors [1-9][0-9]*$'
                            printf '%s\n' 'HOSTED64-AMD64-JIT-RET-LINK-PROFILE-EQUIVALENCE PASS'
                        fi
                    done
                done
            done
        done
        # Both prerequisite switches must remain independent.
        for mode in link direct; do
            if [ "$mode" = link ]; then link=0; direct=1; else link=1; direct=0; fi
            out=$(INFERNO_WIN_JIT_RETLINK=1 INFERNO_WIN_JIT_LINK=$link INFERNO_WIN_JIT_DIRECT=$direct INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_RET=2 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-link-probe.dis </dev/null 2>&1)
            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT RETLINK successors 0'
        done
        out=$(INFERNO_WIN_JIT_RETLINK=1 INFERNO_WIN_JIT_LINK=1 INFERNO_WIN_JIT_DIRECT=1 INFERNO_WIN_JIT_CHAIN=1 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_MCALL=2 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-RET PASS'
        retired=$(printf '%s\n' "$out" | grep -Fxc 'AMD64 JIT: JitRetTarget native ret last module reference')
        test "$retired" -gt 1
        printf '%s\n' 'HOSTED64-AMD64-JIT-RET-LINK-RETIRE PASS'
        # Longer native sequences must preserve the same block partition.
        for probe in link ret-link; do
            for cache in 0 1; do
                for chain in 0 1; do
                    for multi in 0 1; do
                        out=$(INFERNO_WIN_JIT_MULTILINK=$multi INFERNO_WIN_JIT_RETLINK=1 INFERNO_WIN_JIT_LINK=1 INFERNO_WIN_JIT_DIRECT=1 INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-$probe-probe.dis </dev/null 2>&1)
                        printf '%s\n' "$out" | grep -Fx "HOSTED64-JIT-$(printf '%s' "$probe" | tr '[:lower:]' '[:upper:]') PASS"
                        counts=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE [a-z]/ && NF==6 || /^AMD64 JIT BLOCKS / {print}' | sort)
                        if [ "$multi" = 0 ]; then
                            reference=$counts
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT MULTILINK runs 0 max 0'
                        else
                            test "$counts" = "$reference"
                            if [ "$probe" = link ]; then
                                printf '%s\n' "$out" | grep -E '^AMD64 JIT MULTILINK runs [1-9][0-9]* max (1[0-5]|[2-9])$'
                            fi
                            printf '%s\n' 'HOSTED64-AMD64-JIT-MULTILINK-PROFILE-EQUIVALENCE PASS'
                        fi
                    done
                done
            done
        done
        out=$(INFERNO_WIN_JIT_MULTILINK=1 INFERNO_WIN_JIT_LINK=0 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-link-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT MULTILINK runs 0 max 0'
        export INFERNO_WIN_JIT_MULTILINK=1
        export INFERNO_WIN_JIT_RETLINK=1
        export INFERNO_WIN_JIT_LINK=1
        export INFERNO_WIN_JIT_DIRECT=1
        export INFERNO_WIN_JIT_CHAIN=1
        out=$(INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_MCALL=2 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-RET PASS'
        retired=$(printf '%s\n' "$out" | grep -Fxc 'AMD64 JIT: JitRetTarget native ret last module reference')
        test "$retired" -gt 1
        printf '%s\n' 'HOSTED64-AMD64-JIT-MULTILINK-RETIRE PASS'
        # Direct CALL/RET successors: compare the full opcode and block
        # profiles with leaf-only multi-linking at each mode and cache setting.
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-transferlink-probe.dis" tests/hosted64/jit-transferlink-probe.b
        out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-transferlink-probe.dis </dev/null)
        test "$out" = "HOSTED64-JIT-TRANSFERLINK PASS"
        for mode in 1 2 3; do
            for cache in 0 1; do
                for chain in 0 1; do
                    for transfers in 0 1; do
                        out=$(INFERNO_WIN_JIT_TRANSFERLINK=$transfers INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_FRAME=$mode INFERNO_WIN_JIT_CALL=$mode INFERNO_WIN_JIT_RET=$mode INFERNO_WIN_JIT_CACHE=$cache "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-transferlink-probe.dis </dev/null 2>&1)
                        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-TRANSFERLINK PASS'
                        counts=$(printf '%s\n' "$out" | awk '/^AMD64 JIT PROFILE [a-z]/ && NF==6 || /^AMD64 JIT BLOCKS / {print}' | sort)
                        if [ "$transfers" = 0 ]; then
                            reference=$counts
                            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT TRANSFERLINK successors 0'
                        else
                            test "$counts" = "$reference"
                            printf '%s\n' "$out" | grep -E '^AMD64 JIT TRANSFERLINK successors [1-9][0-9]*$'
                            printf '%s\n' 'HOSTED64-AMD64-JIT-TRANSFERLINK-PROFILE-EQUIVALENCE PASS'
                        fi
                    done
                done
            done
        done
        for switch in LINK MULTILINK DIRECT; do
            out=$(env "INFERNO_WIN_JIT_$switch=0" INFERNO_WIN_JIT_TRANSFERLINK=1 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_RET=2 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-transferlink-probe.dis </dev/null 2>&1)
            printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-TRANSFERLINK PASS'
            printf '%s\n' "$out" | grep -Fx 'AMD64 JIT TRANSFERLINK successors 0'
        done
        export INFERNO_WIN_JIT_TRANSFERLINK=1
        out=$(INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_MCALL=2 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-ret-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-RET PASS'
        retired=$(printf '%s\n' "$out" | grep -Fxc 'AMD64 JIT: JitRetTarget native ret last module reference')
        test "$retired" -gt 1
        printf '%s\n' 'HOSTED64-AMD64-JIT-TRANSFERLINK-RETIRE PASS'
        out=$(INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_RET=2 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-call-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-CALL PASS'
        # Exercise the unprofiled successful-link path and exceptional exits.
        for chain in 0 1; do
            for transfers in 0 1; do
                out=$(INFERNO_WIN_JIT_LINKFAST=1 INFERNO_WIN_JIT_CHAIN=$chain INFERNO_WIN_JIT_TRANSFERLINK=$transfers INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_RET=2 "$emu" -r "$ROOT" -c1 -d /tmp/hosted64-jit-transferlink-probe.dis </dev/null)
                test "$out" = 'HOSTED64-JIT-TRANSFERLINK PASS'
            done
        done
        out=$(INFERNO_WIN_JIT_LINKFAST=1 INFERNO_WIN_JIT_CALL=2 INFERNO_WIN_JIT_FRAME=2 INFERNO_WIN_JIT_RET=2 INFERNO_WIN_JIT_MCALL=2 "$emu" -r "$ROOT" -c1 -d /tmp/hosted64-jit-ret-probe.dis </dev/null)
        test "$out" = 'HOSTED64-JIT-RET PASS'
        printf '%s\n' 'HOSTED64-AMD64-JIT-LINKFAST PASS'
        # Explicitly qualify the combined mode-2 configuration.
        export INFERNO_WIN_JIT_MCALL=2
        export INFERNO_WIN_JIT_RET=2
        export INFERNO_WIN_JIT_FRAME=2
        export INFERNO_WIN_JIT_CALL=2
        out=$("$emu" -r "$ROOT" -c1 /dis/sh.dis -c 'echo HOSTED64-WIN-AMD64-MCALL-STARTUP' </dev/null)
        test "$out" = "HOSTED64-WIN-AMD64-MCALL-STARTUP"
        printf '%s\n' "$out"
        # Profiling must count actual native and interpreted dispatches.
        out=$("$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-array-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-ARRAY PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE ind(x|w|b|f|l) [0-9]+ [1-9][0-9]*$'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE (mcall|ret) [1-9][0-9]* [0-9]+$'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE cvtfw [0-9]+ [1-9][0-9]*$'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT PROFILE cvtfl [0-9]+ [1-9][0-9]*$'
        printf '%s\n' 'HOSTED64-AMD64-JIT-PROFILE PASS'
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-cache-probe.dis" tests/hosted64/jit-bench.b
        out=$("$emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-cache-probe.dis </dev/null)
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: Bench native redundant store removed'
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT: Bench native short quantum executed'
        printf '%s\n' "$out" | grep -E '^BENCH scalar [0-9]+ 46638$'
        printf '%s\n' "$out" | grep -E '^BENCH real [0-9]+ 4091$'
        printf '%s\n' "$out" | grep -E '^BENCH mixed [0-9]+ 152384$'
        printf '%s\n' 'HOSTED64-AMD64-JIT-CACHE PASS'
        # Validate the production default, not just a collection of
        # explicit options. Compare the deterministic transfer-link
        # profile with the exact native-Windows benchmark winner.
        clearwinjit
        out=$("$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-transferlink-probe.dis </dev/null 2>&1)
        printf '%s\n' "$out" | grep -Fx 'HOSTED64-JIT-TRANSFERLINK PASS'
        printf '%s\n' "$out" | grep -E '^AMD64 JIT TRANSFERLINK successors [1-9][0-9]*$'
        printf '%s\n' "$out" | grep -Fx 'AMD64 JIT CHAIN runs 0 links 0 frame 0 mframe 0 call 0 mcall 0 ret 0'
        reference=$(printf '%s\n' "$out" | grep -E '^AMD64 JIT (PROFILE|BLOCKS|LINK|RETLINK|MULTILINK|TRANSFERLINK|CHAIN) ' | sort)
        out=$(INFERNO_WIN_JIT_CACHE=1 INFERNO_WIN_JIT_MOVP=3 INFERNO_WIN_JIT_FRAME=3 INFERNO_WIN_JIT_MFRAME=3 INFERNO_WIN_JIT_CALL=3 INFERNO_WIN_JIT_MCALL=3 INFERNO_WIN_JIT_RET=3 INFERNO_WIN_JIT_FRAMEINLINE=1 INFERNO_WIN_JIT_MFRAMEINLINE=1 INFERNO_WIN_JIT_CHAIN=0 INFERNO_WIN_JIT_DIRECT=1 INFERNO_WIN_JIT_LINK=1 INFERNO_WIN_JIT_RETLINK=1 INFERNO_WIN_JIT_MULTILINK=1 INFERNO_WIN_JIT_TRANSFERLINK=1 INFERNO_WIN_JIT_LINKFAST=1 "$emu" -r "$ROOT" -c3 -d /tmp/hosted64-jit-transferlink-probe.dis </dev/null 2>&1)
        test "$reference" = "$(printf '%s\n' "$out" | grep -E '^AMD64 JIT (PROFILE|BLOCKS|LINK|RETLINK|MULTILINK|TRANSFERLINK|CHAIN) ' | sort)"
        printf '%s\n' 'HOSTED64-AMD64-JIT-DEFAULT-PROFILE-EQUIVALENCE PASS'
        for probe in movp frame mframe call mcall ret direct link ret-link transferlink array address; do
            ref=$("$emu" -r "$ROOT" -c0 -d "/tmp/hosted64-jit-$probe-probe.dis" </dev/null)
            out=$("$emu" -r "$ROOT" -c1 -d "/tmp/hosted64-jit-$probe-probe.dis" </dev/null)
            test "$out" = "$ref"
            out=$("$emu" -r "$ROOT" -d "/tmp/hosted64-jit-$probe-probe.dis" </dev/null)
            test "$out" = "$ref"
            printf '%s\n' "$out" | grep -E '^HOSTED64-JIT-.* PASS$'
        done
        printf '%s\n' 'HOSTED64-AMD64-JIT-DEFAULT-RUNTIME PASS'
        # Leave flags unset for the remaining runtime, loading, FP and
        # application/Tk regressions.
    fi
    if [ "$platform" = Nt/amd64 ]; then
        "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-win-fp-env.dis" tests/hosted64/jit-win-fp-env.b
        for mode in 0 1; do
            out=$("$emu" -r "$ROOT" -c"$mode" -d /tmp/hosted64-jit-win-fp-env.dis </dev/null)
            test "$out" = "HOSTED64-WIN-FP-ENV PASS"
            printf '%s\n' "$out (-c$mode)"
        done
    fi
    "$bin/limbo" -I "$ROOT/module" -c -o "$ROOT/tmp/hosted64-jit-required.dis" tests/hosted64/jit-probe.b
    out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-jit-required.dis </dev/null)
    test "$out" = "HOSTED64-ARM64-JIT PASS"
    printf '%s\n' "HOSTED64-${jitarch}-MUSTCOMPILE PASS"
    "$bin/limbo" -I "$ROOT/module" -C -o "$ROOT/tmp/hosted64-jit-nocompile.dis" tests/hosted64/jit-probe.b
    out=$("$emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-nocompile.dis </dev/null)
    printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-JIT PASS'
    if printf '%s\n' "$out" | grep -q "$jitarch JIT: Arm64JitProbe native"; then
        echo 'DONTCOMPILE ignored' >&2
        exit 1
    fi
    printf '%s\n' "HOSTED64-${jitarch}-DONTCOMPILE PASS"
    "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-jit-loader-probe.dis" tests/hosted64/jit-loader-probe.b
    out=$("$emu" -r "$ROOT" -c2 -d /tmp/hosted64-jit-loader-probe.dis </dev/null)
    printf '%s\n' "$out" | grep -Fx "$jitarch JIT: Arm64JitProbe native block executed"
    printf '%s\n' "$out" | grep -Fx 'HOSTED64-ARM64-LOADER PASS'
    out=$("$emu" -r "$ROOT" -c1 -d /tmp/hosted64-probe.dis </dev/null)
    test "$out" = "HOSTED64 PASS"
    out=$("$emu" -r "$ROOT" -c1 /dis/sh.dis -c 'echo HOSTED64-SHELL | cat' </dev/null)
    test "$out" = "HOSTED64-SHELL"
    out=$("$emu" -r "$ROOT" -c1 -d /tmp/hosted64-wmsh-probe.dis </dev/null)
    test "$out" = "HOSTED64-WMSHELL PASS"
    out=$("$emu" -r "$ROOT" -c1 -d /tmp/hosted64-exception-probe.dis </dev/null)
    test "$out" = "HOSTED64-EXCEPTION PASS"
    out=$("$emu" -r "$ROOT" -c1 -d /tmp/hosted64-word-probe.dis </dev/null)
    test "$out" = "HOSTED64-WORD PASS"
    printf '%s\n' "HOSTED64-${jitarch}-JIT-RUNTIME PASS"
fi
if [ "$platform" = Linux/amd64 ] && [ -z "$jitarch" ]; then
    cc -std=gnu11 -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -I "$ROOT/$platform/include" -I "$ROOT/include" -I "$ROOT/libinterp" \
        tests/hosted64/jit-amd64-abi.c -o "$ROOT/tmp/hosted64-jit-amd64-abi"
    "$ROOT/tmp/hosted64-jit-amd64-abi"
    out=$("$emu" -r "$ROOT" -c1 /dis/echo.dis HOSTED64-JIT </dev/null)
    printf '%s\n' "$out"
    test "$out" = "HOSTED64-JIT"
    out=$("$emu" -r "$ROOT" -c1 -d /tmp/hosted64-exception-probe.dis </dev/null)
    test "$out" = "HOSTED64-EXCEPTION PASS"
    printf '%s\n' "HOSTED64-JIT-EXCEPTION PASS"
fi
# These math modules are runtime dependencies of wm/polyhedra and wm/collide.
# Check the installed Dis modules and data even in the console distribution.
"$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-polyhedra-probe.dis" tests/hosted64/polyhedra-probe.b
out=$("$emu" -r "$ROOT" -c0 -d /tmp/hosted64-polyhedra-probe.dis </dev/null)
printf '%s\n' "$out"
test "$out" = "HOSTED64-POLYHEDRA PASS"
out=$("$emu" -r "$ROOT" -c1 -d /tmp/hosted64-polyhedra-probe.dis </dev/null)
test "$out" = "HOSTED64-POLYHEDRA PASS"
printf '%s\n' "HOSTED64-POLYHEDRA-JIT PASS"
# The console emulator can provide a private memory display for Tk tests.
# For an X11 build, opt in with INFERNO_TEST_TK=1 and a working DISPLAY.
if { [ -x "$bin/emu-headless$exe" ] && cmp -s "$emu" "$bin/emu-headless$exe"; } ||
   [ "${INFERNO_TEST_TK:-0}" = 1 ]; then
    "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-tk-canvas-probe.dis" tests/hosted64/tk-canvas-probe.b
    out=$(INFERNO_HEADLESS_DRAW=1 "$emu" -r "$ROOT" -c0 -d /tmp/hosted64-tk-canvas-probe.dis </dev/null)
    printf '%s\n' "$out"
    test "$out" = "HOSTED64-TK-CANVAS PASS"
    "$bin/limbo" -I "$ROOT/module" -o "$ROOT/tmp/hosted64-tk-startup-probe.dis" tests/hosted64/tk-startup-probe.b
    out=$(INFERNO_HEADLESS_DRAW=1 "$emu" -r "$ROOT" -c0 -d /tmp/hosted64-tk-startup-probe.dis </dev/null)
    printf '%s\n' "$out"
    test "$out" = "HOSTED64-TK-STARTUP PASS"
    if [ -n "$jitarch" ] || [ "$platform" = Linux/amd64 ]; then
        out=$(INFERNO_HEADLESS_DRAW=1 "$emu" -r "$ROOT" -c1 -d /tmp/hosted64-tk-canvas-probe.dis </dev/null)
        test "$out" = "HOSTED64-TK-CANVAS PASS"
        out=$(INFERNO_HEADLESS_DRAW=1 "$emu" -r "$ROOT" -c1 -d /tmp/hosted64-tk-startup-probe.dis </dev/null)
        test "$out" = "HOSTED64-TK-STARTUP PASS"
        printf '%s\n' "HOSTED64-TK-STARTUP-JIT PASS"
        printf '%s\n' "HOSTED64-TK-CANVAS-JIT PASS"
    fi
fi
