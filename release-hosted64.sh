#!/bin/sh
# Build, test, benchmark and package a relocatable hosted release candidate.
# The build and package roots are private, fresh directories.
set -eu
src=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mode=console
case "${1:-}" in
--x11) mode=x11; shift;;
--win) mode=win; shift;;
esac
if [ "$#" -ne 1 ]; then
    echo "usage: $0 [--x11|--win] OUTPUT_DIRECTORY" >&2
    exit 1
fi
mkdir -p "$1"
out=$(CDPATH= cd -- "$1" && pwd)
case "$(uname -s)/$(uname -m)" in
Darwin/arm64) platform=MacOSX/arm64; target=macos-arm64;;
Linux/x86_64) platform=Linux/amd64; target=linux-amd64;;
Linux/aarch64) platform=Linux/arm64; target=linux-arm64;;
MINGW64_NT-*/x86_64|MSYS_NT-*/x86_64) platform=Nt/amd64; target=windows-amd64;;
*) echo "release packaging requires Linux AMD64/ARM64, native Apple Silicon or Windows AMD64/MSYS" >&2; exit 1;;
esac
exe=
if [ "$platform" = Nt/amd64 ]; then
    exe=.exe
    # Retain --x11 as a compatibility alias for the native GDI build.
    if [ "$mode" = x11 ]; then mode=win; fi
elif [ "$mode" = win ]; then
    echo "--win requires a native Windows desktop" >&2; exit 1
fi
version=$(git -C "$src" show HEAD:HOSTED64-VERSION)
# Avoid AppleDouble sidecars in the portable tarball.
export COPYFILE_DISABLE=1
case "$version" in ''|*[!0-9A-Za-z.-]*) echo "invalid release version" >&2; exit 1;; esac
name="inferno-hosted64-$version-$target-$mode"
archive="$out/$name.tar.gz"
for f in "$archive" "$archive.sha256" "$out/$name-benchmark.txt" "$out/$name-smoke.txt"; do
    if [ -e "$f" ] || [ -L "$f" ]; then echo "refusing to overwrite $f" >&2; exit 1; fi
done
if [ "$platform" = Nt/amd64 ]; then
    # The native mk bootstrap does not support spaces in the build root.
    # Do not use a potentially space-containing Windows TEMP directory.
    case "$src" in *[[:space:]]*) echo 'source path must contain no whitespace' >&2; exit 1;; esac
    work=$(mktemp -d "$(dirname "$src")/hosted64-release.XXXXXX")
else
    work=$(mktemp -d)
fi
cleanup()
{
    # Inferno mountpoint directories are intentionally read-only in the
    # archive. Only make them writable in our private temporary trees.
    find "$work" -type d -exec chmod u+w {} +
    rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
stage="$work/build"
if [ "$mode" != console ]; then
    "$src/build-hosted64.sh" "--$mode" "$stage"
else
    "$src/build-hosted64.sh" "$stage"
fi
pkg="$work/$name"
mkdir -p "$pkg/$platform/bin" "$pkg/libinterp" "$pkg/tmp"
# Copy only runtime resources and rebuilt Dis programs, no old host executables.
# Preserve source trees used by the manual/Acme, but strip duplicate Dis output.
for d in dis acme appl doc fonts icons include keydb lib locale mail man mnt module n opt services src usr tests; do
    cp -R "$stage/$d" "$pkg/"
done
find "$pkg/appl" -type f \( -name '*.dis' -o -name '*.sbl' \) -delete
cp -R "$stage/$platform/include" "$pkg/$platform/"
# Retain the native emitter sources used by the relocated ABI smoke tests.
cp "$stage/libinterp/jit-arm64-emit.h" "$stage/libinterp/jit-amd64-emit.h" "$stage/libinterp/NOTICE" "$pkg/libinterp/"
if [ "$platform" = Linux/amd64 ]; then
    cp "$stage/libinterp/comp-amd64.c" "$stage/libinterp/das-amd64.c" "$stage/libinterp/jit-hosted.c" "$pkg/libinterp/"
fi
if [ "$platform" = Nt/amd64 ]; then
    cp "$stage/libinterp/jit-winmem.c" "$stage/libinterp/jit-winmem.h" "$pkg/libinterp/"
fi
for f in emu emu-headless limbo mk iyacc ndate; do
    # mkone-sh installs some native Windows tools without a suffix.
    from="$stage/$platform/bin/$f$exe"
    if [ ! -f "$from" ] && [ -n "$exe" ]; then from="$stage/$platform/bin/$f"; fi
    cp "$from" "$pkg/$platform/bin/$f$exe"
done
case "$platform/$mode" in
MacOSX/arm64/x11) cp "$stage/$platform/bin/emu-x11" "$pkg/$platform/bin/";;
Nt/amd64/win) cp "$stage/$platform/bin/emu-win.exe" "$pkg/$platform/bin/";;
esac
cp "$stage/README.md" "$stage/HOSTED64-VERSION" "$stage/HOSTED64-BUILD" "$stage/NOTICE" "$stage/RELEASE-NOTES.md" "$pkg/"
# Retain copyright and licence notices from relevant original components.
for d in lib9 libbio libdraw libdynld libinterp libkeyring libmath libmemdraw libmemlayer libmp libsec libtk limbo utils; do
    if [ -d "$stage/$d" ]; then
        find "$stage/$d" -type f \( -name NOTICE -o -iname 'licence*' -o -iname 'license*' \) | while IFS= read -r p; do
            rel=${p#"$stage/"}
            mkdir -p "$pkg/licenses/$(dirname "$rel")"
            cp "$p" "$pkg/licenses/$rel"
        done
    fi
done
if [ "$platform" = Nt/amd64 ]; then
    # Native cmd.exe launchers do not require MSYS or a compiler.
    printf '%s\r\n' '@echo off' '"%~dp0Nt\amd64\bin\emu-headless.exe" -r "%~dp0." %*' > "$pkg/run-inferno.cmd"
    printf '%s\r\n' '@echo off' '"%~dp0Nt\amd64\bin\limbo.exe" -I "%~dp0module" %*' > "$pkg/run-limbo.cmd"
    if [ "$mode" = win ]; then
        printf '%s\r\n' '@echo off' '"%~dp0Nt\amd64\bin\emu-win.exe" -r "%~dp0." %* /dis/wm/wm.dis wm/logon -u inferno' > "$pkg/run-inferno-wm.cmd"
    fi
    # Bash launchers preserve Inferno's /dis and /tmp arguments.
    winroot='root=$(cygpath -m "$root")
export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL="*"'
else
    winroot=
fi
cat > "$pkg/run-inferno" <<LAUNCH
#!/bin/sh
root=\$(CDPATH= cd -- "\$(dirname -- "\$0")" && pwd)
$winroot
exec "\$root/$platform/bin/emu-headless$exe" -r "\$root" "\$@"
LAUNCH
cat > "$pkg/run-limbo" <<LAUNCH
#!/bin/sh
root=\$(CDPATH= cd -- "\$(dirname -- "\$0")" && pwd)
$winroot
exec "\$root/$platform/bin/limbo$exe" -I "\$root/module" "\$@"
LAUNCH
chmod +x "$pkg/run-inferno" "$pkg/run-limbo"
if [ "$mode" != console ]; then
    login=
    if [ "$mode" = win ]; then login=" wm/logon -u inferno"; fi
    cat > "$pkg/run-inferno-wm" <<LAUNCH
#!/bin/sh
root=\$(CDPATH= cd -- "\$(dirname -- "\$0")" && pwd)
$winroot
exec "\$root/$platform/bin/emu$exe" -r "\$root" "\$@" /dis/wm/wm.dis$login
LAUNCH
    chmod +x "$pkg/run-inferno-wm"
fi
# Re-test from the relocated package directory, not the compiled-in ROOT.
(
    cd "$pkg"
    unset EMU
    test "$(./run-inferno /dis/sh.dis -c 'echo HOSTED64-RELOCATED' </dev/null)" = "HOSTED64-RELOCATED"
    printf 'HOSTED64-RELOCATED PASS\n'
    cat HOSTED64-BUILD
    for f in emu emu-headless limbo; do
        file "$platform/bin/$f$exe"
    done
    if [ "$platform" = MacOSX/arm64 ]; then
        otool -L "$platform/bin/emu" "$platform/bin/emu-headless"
    fi
    INFERNO_SMOKE_EMU=emu-headless tests/hosted64/smoke.sh
    if [ "$mode" != console ]; then tests/hosted64/smoke.sh; fi
    if [ "$mode" = win ]; then sh tests/hosted64/win-qualify.sh; fi
    if [ "$platform" = Nt/amd64 ]; then
        # Fail on accidental 32-bit or MSYS-linked executables, and on
        # non-system DLLs that would otherwise be found on the build PATH.
        inspector=$(command -v objdump || command -v llvm-objdump)
        sysdir=$(cygpath -u "${SystemRoot:-${SYSTEMROOT:-C:/Windows}}")/System32
        for f in "$platform/bin/"*.exe; do
            info=$(file "$f")
            printf '%s\n' "$info"
            printf '%s\n' "$info" | grep -Eq 'PE32\+.*x86-64'
            "$inspector" -p "$f" > tmp/hosted64-pe-imports
            dlls=$(awk '/DLL Name:/ {print tolower($NF)}' tmp/hosted64-pe-imports | tr -d '\r')
            test -n "$dlls"
            for dll in $dlls; do
                printf 'import %s: %s\n' "$f" "$dll"
                case "$dll" in
                    api-ms-win-*|ext-ms-win-*) ;;
                    *) test -f "$sysdir/$dll" || {
                        echo "Non-system DLL required: $dll ($f)" >&2; exit 1; };;
                esac
            done
        done
        printf '%s\n' 'HOSTED64-WIN-PE-IMPORTS PASS'
    fi
) > "$pkg/SMOKE.txt" 2>&1 || { cat "$pkg/SMOKE.txt"; exit 1; }
cat "$pkg/SMOKE.txt"
if ! (cd "$pkg"
    if [ "$platform" = Nt/amd64 ]; then
        tests/hosted64/benchmark-tune.sh 5 5 "interp default linkfast"
    else
        tests/hosted64/benchmark.sh 5
    fi
) > "$pkg/BENCHMARK.txt" 2>&1; then
    cat "$pkg/BENCHMARK.txt"
    exit 1
fi
cat "$pkg/BENCHMARK.txt"
# Remove temporary regression products from the distribution.
find "$pkg/tmp" -type f -delete
tar -czf "$work/$name.tar.gz" -C "$work" "$name"
# Verify archive can be extracted and the launcher works in a third location.
verify="$work/verify"
if [ "$platform" = Nt/amd64 ]; then verify="$work/verify with spaces"; fi
mkdir "$verify"
tar -xzf "$work/$name.tar.gz" -C "$verify"
test "$(EMU= "$verify/$name/run-inferno" /dis/sh.dis -c 'echo HOSTED64-ARCHIVE' </dev/null)" = "HOSTED64-ARCHIVE"
if [ "$platform" = Nt/amd64 ]; then
    (
        cd "$verify/$name"
        unset EMU
        export MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'
        out=$(cmd.exe /d /c run-inferno.cmd /dis/echo.dis HOSTED64-CMD </dev/null | tr -d '\r')
        test "$out" = HOSTED64-CMD
        out=$(cmd.exe /d /c run-inferno.cmd -c0 /dis/echo.dis HOSTED64-CMD </dev/null | tr -d '\r')
        test "$out" = HOSTED64-CMD
        cmd.exe /d /c run-limbo.cmd -o tmp/archive-probe.dis tests/hosted64/probe.b
        test "$(./run-inferno -d /tmp/archive-probe.dis </dev/null)" = "HOSTED64 PASS"
        printf '%s\n' 'HOSTED64-WIN-ARCHIVE-LAUNCHERS PASS'
    ) >> "$pkg/SMOKE.txt" 2>&1 || { cat "$pkg/SMOKE.txt"; exit 1; }
    tail -n 1 "$pkg/SMOKE.txt"
fi
mv "$work/$name.tar.gz" "$archive"
(cd "$out"
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$name.tar.gz" > "$name.tar.gz.sha256"
    else
        shasum -a 256 "$name.tar.gz" > "$name.tar.gz.sha256"
    fi
)
cp "$pkg/BENCHMARK.txt" "$out/$name-benchmark.txt"
cp "$pkg/SMOKE.txt" "$out/$name-smoke.txt"
printf 'Release candidate: %s\n' "$archive"
