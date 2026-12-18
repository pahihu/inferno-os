# Inferno hosted64 0.1.0-rc1

First hosted LP64 release candidate based on pahihu/inferno-os and the
caerwynj/inferno64 Linux AMD64 port. The upstream Fourth Edition version
string is retained; HOSTED64-VERSION identifies this distribution.

## Highlights

- Native macOS Apple Silicon emulator, native Limbo and mk.
- Optional XQuartz graphical environment; Shell, Manual and Files verified
  by the Apple Silicon tester, along with the expanded hybrid ARM64 JIT.
- JIT enabled automatically on macOS ARM64. `-c0` selects Dis interpretation
  (modules explicitly requiring native compilation are an exception).
- Dedicated MAP_JIT executable arena; ordinary heap remains non-executable.
- Linux AMD64 hosted runtime retains its previous default.
- All packaged Dis modules are rebuilt from sources, including Acme
  applications when building X11. No old 32-bit Dis modules are packaged.

## Install / run

Extract the native archive into a writable directory. Run `./run-inferno`
for the headless console, `./run-inferno -c0` to disable automatic JIT,
or `./run-inferno-wm` for the X11 graphical environment (X11 archive only).
Start XQuartz first on macOS. XQuartz is external, not bundled.
Use `./run-limbo -o example.dis example.b` to compile Limbo sources.

These are command-line/GUI tarballs, not signed or notarized macOS
application bundles or installers. No developer certificate is assumed.
The release archive includes source-revision metadata, license notices,
the regression log, raw benchmark samples, and median results.

## Benchmarks

Run `tests/hosted64/benchmark.sh 5` in the extracted installation.
The suite alternates `-c0` and `-c1` for five runs each, measures two million
iterations per workload after warmup and verifies independent checksums.
It excludes startup/compilation cost and includes VM scheduling overhead.

Initial Linux AMD64 container comparison (AMD EPYC 9V74, five-run medians):

| Workload | Dis (ms) | AMD64 JIT (ms) | Speedup |
| --- | ---: | ---: | ---: |
| Scalar integer/branch | 186 | 11 | 16.91x |
| Real arithmetic | 139 | 49 | 2.84x |
| Mixed array/scalar | 234 | 9 | 26.00x |

These timings are **not Apple Silicon measurements**. Each native archive
includes its own BENCHMARK.txt. The ARM64 hybrid JIT uses different
lowering and dispatch from the full AMD64 JIT; its speedups may differ
substantially or be negative. No Mac performance result is assumed.

## Qualification

The previous revision was confirmed working on physical Apple Silicon.
The new default-mode behavior and packaged distribution are release
candidate changes and must pass the native smoke suite on the actual
release host. The X11 package additionally needs a manual Shell, Manual
and Files check with XQuartz running. See SMOKE.txt for automatic results.

This hosted release does not qualify legacy 32-bit or native kernels,
Linux ARM64 JIT, all optional applications or networking and crypto paths.
Indirect operations, GC, channel operations and other complex instructions
continue to use Dis interpretation. Report failures with the source
revision in HOSTED64-BUILD and the full test output.
