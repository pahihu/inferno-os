# Inferno hosted64 0.1.0-rc1

First hosted 64-bit release candidate based on pahihu/inferno-os and the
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
- Windows AMD64 startup-default candidate selects the tuned LinkFast hybrid
  JIT automatically; `-c0` and `EMU=-c0` select interpretation. Native
  performance measurements passed on AMD Family 25 Model 80; the candidate
  passed native Windows smoke and GUI tests at revision `f576817`
  (maintainer report, 2026-12-29). Distribution archive qualification
  remains pending.
- Linux ARM64 selects the shared hybrid JIT with explicit `-c1`, using
  a page-aligned W^X executable arena; interpretation remains the default.
  Startup was confirmed on Raspberry Pi 5 (Debian Trixie); native release
  benchmark and GUI qualification remain pending.
- Post-RC1 Linux allocator fix: namespace lib9's `strdup` on hosted
  AMD64/ARM64 so X11 and other ELF shared libraries use libc's matching
  allocation/free pair. The smoke suite now tests this with a preloaded
  native shared library, without needing an X server.
- Linux ARM64 release packaging and benchmark support, with console and
  X11 archive variants.
- Build the math module tree for every host; smoke-test the Polyhedra and
  Polyfill dependencies and bundled geometry data in both execution modes.
- Fix AMD64 JIT 64-bit multiplication, signed division and remainder
  (including big remainder), exposed by Polyhedra scan conversion.
- All packaged Dis modules are rebuilt from sources, including Acme
  applications when building X11. No old 32-bit Dis modules are packaged.

## Install / run

Extract the native archive into a writable directory. Run `./run-inferno`
for the headless console, `./run-inferno -c0` to disable automatic JIT,
or `./run-inferno-wm` for the X11 graphical environment (X11 archive only).
Start XQuartz first on macOS. XQuartz is external, not bundled.
Use `./run-limbo -o example.dis example.b` to compile Limbo sources.

Windows AMD64 uses LLP64, and the native GDI package needs no X11.
Use `run-inferno.cmd`, `run-inferno-wm.cmd`, and `run-limbo.cmd` from
cmd.exe (or the equivalent Git Bash launchers). `-c0` disables the automatic
JIT. Build the Windows GUI release with `./release-hosted64.sh --win
../release-out` on a native Windows desktop.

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

### Apple Silicon benchmark (physical Mac Mini)

Native release script run on Apple M2 Pro (Mac14,12), macOS 26.7.3
(25G342), at revision `f810aa77471b95a21e0b6dbe644edecab7f25d67`:

| Workload | Dis (ms) | ARM64 hybrid JIT (ms) | Speedup |
| --- | ---: | ---: | ---: |
| Scalar integer/branch | 124 | 41 | 3.02x |
| Real arithmetic | 84 | 101 | 0.83x |
| Mixed array/scalar | 134 | 107 | 1.25x |

All independent checksums matched in both modes. Integer and mixed
workloads benefited from JIT; the real workload took about 20.2% longer.
The ARM64 hybrid JIT isolates floating-point instructions to preserve
precise exception PCs, so per-block dispatch overhead is a plausible
contributor. This is a performance limitation, not a correctness failure.
Use `-c0` for workloads that run faster interpreted. No performance claim
is made for other machines or applications. See the [native test record](tests/hosted64/results/macos-arm64-m2-pro-rc1.txt)
for raw samples and provenance.

## Qualification

The tester's native X11 release build passed on physical Apple Silicon.
Default JIT selection, interpreter overrides, native encoder, native
branch/shift/division/real operations, compilation hints, Loader.compile,
exception handling, windowed shell transport, headless Tk regressions,
relocated startup, and all benchmark checksums were verified. The release
script completed and produced the versioned macOS ARM64 X11 archive.
The console executable links only libSystem, while the X11 executable
requires external XQuartz libraries. The test record describes the
exact tested revision; the local Mac archive and checksum have not been
independently inspected by the repository maintainer's automation.
Shell, Manual and Files were confirmed on the previous native GUI
revision; a manual check of those applications in the extracted X11
release archive is still recommended. See SMOKE.txt for automatic results.

Windows AMD64 release packaging requires the relocated smoke suites,
three-mode GDI qualification, PE32+ and DLL-import audit, six-workload
benchmark and archive-launcher checks. The final extracted archive must
also pass manual desktop exercises in both modes before publication.

This hosted release does not qualify legacy 32-bit or native kernels,
full Linux ARM64 GUI/release qualification, all optional applications or
network and crypto paths.
Indirect operations, GC, channel operations and other complex instructions
continue to use Dis interpretation. Report failures with the source
revision in HOSTED64-BUILD and the full test output.
