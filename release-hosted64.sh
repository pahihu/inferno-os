#!/bin/sh
# Build, test, benchmark and package a relocatable hosted release candidate.
# The build and package roots are private, fresh directories.
set -eu
src=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mode=console
if [ "${1:-}" = --x11 ]; then mode=x11; shift; fi
if [ "$#" -ne 1 ]; then
    echo "usage: $0 [--x11] OUTPUT_DIRECTORY" >&2
    exit 1
fi
mkdir -p "$1"
out=$(CDPATH= cd -- "$1" && pwd)
case "$(uname -s)/$(uname -m)" in
Darwin/arm64) platform=MacOSX/arm64; target=macos-arm64;;
Linux/x86_64) platform=Linux/amd64; target=linux-amd64;;
Linux/aarch64) platform=Linux/arm64; target=linux-arm64;;
*) echo "release packaging requires Linux AMD64/ARM64 or native Apple Silicon" >&2; exit 1;;
esac
version=$(git -C "$src" show HEAD:HOSTED64-VERSION)
# Avoid AppleDouble sidecars in the portable tarball.
export COPYFILE_DISABLE=1
case "$version" in ''|*[!0-9A-Za-z.-]*) echo "invalid release version" >&2; exit 1;; esac
name="inferno-hosted64-$version-$target-$mode"
archive="$out/$name.tar.gz"
for f in "$archive" "$archive.sha256" "$out/$name-benchmark.txt" "$out/$name-smoke.txt"; do
    if [ -e "$f" ] || [ -L "$f" ]; then echo "refusing to overwrite $f" >&2; exit 1; fi
done
work=$(mktemp -d)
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
if [ "$mode" = x11 ]; then
    "$src/build-hosted64.sh" --x11 "$stage"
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
cp "$stage/libinterp/jit-arm64-emit.h" "$stage/libinterp/NOTICE" "$pkg/libinterp/"
if [ "$platform" = Linux/amd64 ]; then
    cp "$stage/libinterp/comp-amd64.c" "$pkg/libinterp/"
fi
for f in emu emu-headless limbo mk iyacc ndate; do
    cp "$stage/$platform/bin/$f" "$pkg/$platform/bin/"
done
case "$platform/$mode" in
MacOSX/arm64/x11) cp "$stage/$platform/bin/emu-x11" "$pkg/$platform/bin/";;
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
cat > "$pkg/run-inferno" <<LAUNCH
#!/bin/sh
root=\$(CDPATH= cd -- "\$(dirname -- "\$0")" && pwd)
exec "\$root/$platform/bin/emu-headless" -r "\$root" "\$@"
LAUNCH
cat > "$pkg/run-limbo" <<LAUNCH
#!/bin/sh
root=\$(CDPATH= cd -- "\$(dirname -- "\$0")" && pwd)
exec "\$root/$platform/bin/limbo" -I "\$root/module" "\$@"
LAUNCH
chmod +x "$pkg/run-inferno" "$pkg/run-limbo"
if [ "$mode" = x11 ]; then
    cat > "$pkg/run-inferno-wm" <<LAUNCH
#!/bin/sh
root=\$(CDPATH= cd -- "\$(dirname -- "\$0")" && pwd)
exec "\$root/$platform/bin/emu" -r "\$root" "\$@" /dis/wm/wm.dis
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
        file "$platform/bin/$f"
    done
    if [ "$platform" = MacOSX/arm64 ]; then
        otool -L "$platform/bin/emu" "$platform/bin/emu-headless"
    fi
    INFERNO_SMOKE_EMU=emu-headless tests/hosted64/smoke.sh
    if [ "$mode" = x11 ]; then tests/hosted64/smoke.sh; fi
) > "$pkg/SMOKE.txt" 2>&1 || { cat "$pkg/SMOKE.txt"; exit 1; }
cat "$pkg/SMOKE.txt"
if ! (cd "$pkg"; tests/hosted64/benchmark.sh 5) > "$pkg/BENCHMARK.txt" 2>&1; then
    cat "$pkg/BENCHMARK.txt"
    exit 1
fi
cat "$pkg/BENCHMARK.txt"
# Remove temporary regression products from the distribution.
find "$pkg/tmp" -type f -delete
tar -czf "$work/$name.tar.gz" -C "$work" "$name"
# Verify archive can be extracted and the launcher works in a third location.
mkdir "$work/verify"
tar -xzf "$work/$name.tar.gz" -C "$work/verify"
test "$(EMU= "$work/verify/$name/run-inferno" /dis/sh.dis -c 'echo HOSTED64-ARCHIVE' </dev/null)" = "HOSTED64-ARCHIVE"
mv "$work/$name.tar.gz" "$archive"
(cd "$out"; shasum -a 256 "$name.tar.gz" > "$name.tar.gz.sha256")
cp "$pkg/BENCHMARK.txt" "$out/$name-benchmark.txt"
cp "$pkg/SMOKE.txt" "$out/$name-smoke.txt"
printf 'Release candidate: %s\n' "$archive"
