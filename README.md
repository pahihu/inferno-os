Inferno
=======

It compiles on Rocky Linux 8 and Ubuntu 24.
Extract the sources in /usr/local/inferno.
Then do

    . inferno-env.sh
    ./doinst.sh

The `runemu.sh` script runs the emu and logins as inferno in the graphical shell.

**Good Luck!**


README
======

Inferno® is a distributed operating system, originally developed at Bell Labs, but now developed and maintained by Vita Nuova® as Free Software.  Applications written in Inferno's concurrent programming language, Limbo, are compiled to its portable virtual machine code (Dis), to run anywhere on a network in the portable environment that Inferno provides.  Unusually, that environment looks and acts like a complete operating system.

Inferno represents services and resources in a file-like name hierarchy.  Programs access them using only the file operations open, read/write, and close.  `Files' are not just stored data, but represent devices, network and protocol interfaces, dynamic data sources, and services.  The approach unifies and provides basic naming, structuring, and access control mechanisms for all system resources.  A single file-service protocol (the same as Plan 9's 9P) makes all those resources available for import or export throughout the network in a uniform way, independent of location. An application simply attaches the resources it needs to its own per-process name hierarchy ('name space').

Inferno can run 'native' on various ARM, PowerPC, SPARC and x86 platforms but also 'hosted', under an existing operating system (including AIX, FreeBSD, IRIX, Linux, MacOS X, Plan 9, and Solaris), again on various processor types.

This repository includes source code for the basic applications, Inferno itself (hosted and native), all supporting software, including the native compiler suite, essential executables and supporting files.

## Hosted 64-bit port (development branch)

The hosted LP64 runtime is integrated from [inferno64](https://github.com/caerwynj/inferno64)
at `fa75e9c6` (plus the image-width fix `41d30413` and modern C compiler
fixes), rather than merging its unrelated application and repository changes.
The original native kernels, 32-bit binaries, resource tree and applications
remain in the repository. This development branch changes shared runtime
structures: **legacy 32-bit and native builds have not been qualified on it**.
Use the original master branch for those builds.

### Build a fresh console installation

On Linux AMD64 or native Apple Silicon (Xcode command line tools required):

```sh
./build-hosted64.sh ../inferno-hosted64
```

The script exports the committed source revision to a **new** directory,
bootstraps native mk, iyacc and Limbo, builds the hosted emulator, and rebuilds
the standard command and library Dis modules. It does not modify the source
checkout. It also executes tests/hosted64/smoke.sh. Run the exact executable
printed by the script, or e.g. on Apple Silicon:

```sh
cd ../inferno-hosted64
MacOSX/arm64/bin/emu -r "$PWD"
```

A separate runtime directory is **mandatory**: inferno64 uses eight-byte Dis
words, register slots, and pointer maps. Its files reuse the traditional Dis
magic number, so old 32-bit Dis modules cannot be detected reliably by
the loader. Do not copy prebuilt Dis files from an old installation. The
staged build removes old Dis modules before building the new ones.

### Optional GUI

On Linux, install the X11 and Xext development headers and libraries.
On macOS, install XQuartz (headers and libraries under /opt/X11), and start it.
Build a separate GUI candidate with:

```sh
./build-hosted64.sh --x11 ../inferno-hosted64-x11
```

The X11 configuration uses the existing portable Inferno drawing backend,
not the obsolete Carbon/QuickTime implementation. On Apple Silicon the
XQuartz build, window manager startup, Shell and Manual have been confirmed.
The startup exception dispatch fix has also been confirmed on native macOS.
The console build does not require either X11 or XQuartz.

Always start the emulator from the staging directory (the directory passed to
the build script), not the source checkout:

```sh
cd ../inferno-hosted64-x11
MacOSX/arm64/bin/emu -r "$PWD" /dis/wm/wm.dis
```

For Shell failures, run `tests/hosted64/smoke.sh` from that directory first.
The `HOSTED64-WMSHELL PASS` test exercises a private `/dev/cons` served
through `file2chan`, without requiring the window manager. The
`HOSTED64-EXCEPTION PASS` test checks exception propagation, handler
matching, wildcards, typed exceptions and locals cleanup. An illegal
interpreter instruction now prints its module path and instruction number
(or a PC outside the module text) before reporting the normal Dis exception.
Include that diagnostic and the smoke-test output when reporting a failure.

The Files application (wm/ftree) exposed a shared Tk canvas use-after-free
when removing a tag from its own items. The console smoke suite now tests
the failing command and related canvas tag operations using an opt-in
memory-backed display (no X server required). To run the same regression
against the X11 emulator, with XQuartz/X11 running:

```sh
INFERNO_TEST_TK=1 tests/hosted64/smoke.sh
```

Look for `HOSTED64-TK-CANVAS PASS` and, on JIT-enabled hosted targets,
`HOSTED64-TK-CANVAS-JIT PASS`. Native macOS Files verification passed.

### Apple Silicon JIT (opt-in)

On a fresh native Apple Silicon build, enable native scalar blocks with
`-c1` (the default remains interpreted Dis, `-c0`):

```sh
MacOSX/arm64/bin/emu -c1 -r "$PWD" /dis/wm/wm.dis
```

For a console build omit the last argument. Use `-c2` to print a diagnostic
when a module first actually executes a native block. The smoke suite checks
the arithmetic result and this execution diagnostic on Apple Silicon and
then reruns the runtime, Shell and exception probes in JIT mode.

The Darwin implementation uses a single bounded 64 MiB MAP_JIT arena with
recycled module allocations. Code is generated in ordinary writable memory,
copied with per-thread JIT write permission, restored to executable, non-writable access, and instruction caches are invalidated before publication.
Normal heap memory is never executable on Darwin.

This is a **hybrid block JIT**, not the original full-module ARM64
translator. Native blocks cover direct integer/byte/big moves, arithmetic
(including guarded division/remainder and shifts), bitwise operations,
scalar conversions, double-precision arithmetic/negation, and direct
integer, byte, big and real comparisons and jumps. Branches return a
validated Dis PC to the dispatcher. Guard failure reexecutes only the
untouched instruction in the interpreter, never prior side effects.
Floating-point arithmetic is isolated at a precise Dis exception PC.

Calls, channels, memory allocation, pointer/GC operations, indirect operands,
strings, complex cases, and conversions with exception-sensitive rounding
continue to use the existing interpreter. Dis PCs and debugger/GC semantics
are preserved. The original native-PC translator is not enabled on Darwin.
The Linux AMD64 and original Linux ARM64 paths are unchanged.

`MUSTCOMPILE` (`limbo -c`) requires native code for the module even with
automatic JIT selection disabled; failure to obtain native blocks is an
error. `DONTCOMPILE` (`limbo -C`) suppresses automatic JIT selection.
Explicit `Loader.compile(mp, 1)` can enable the hybrid compiler for a
module, overriding the automatic hint. Unlike the native-PC translator,
the hybrid compiler retains the original Dis instructions for inspection.

The smoke suite checks the encoder on every host and the emitted machine
code itself on Apple Silicon. It also requires actual native execution
diagnostics for branches, shifts, division and real arithmetic, tests
compiler hints and explicit loading, and runs existing Shell, exception,
and Tk probes in both modes.

If MAP_JIT is unavailable (for example due to signing policy), use `-c0`
with modules that do not explicitly require compilation.
The standard development command-line build does not enable hardened
runtime or additional signing entitlements. Native JIT qualification is
pending until the Apple Silicon smoke tests pass.

### Status and boundaries

* Linux AMD64: native toolchain, emulator, freshly compiled Limbo command,
  records, channels, arrays, 64-bit big arithmetic, host file I/O, shell
  pipeline, private file2chan Shell console, exception dispatch and a simple
  JIT command are covered by the smoke suite. Exception dispatch is also
  verified with the AMD64 JIT enabled.
* macOS ARM64: native Mach-O build configuration, Darwin thread waiting
  (counted condition variable rather than unsupported unnamed POSIX
  semaphores), acquire/release locking, floating-point environment and
  cache synchronisation, and POSIX console host are implemented. The native
  console build and execution have been confirmed by the Apple Silicon tester;
  full runtime and graphical regression verification remains pending.
* The Darwin ARM64 hybrid JIT is implemented for opt-in testing with
  `-c1`. Its encoder and interpreted reference results pass on Linux AMD64;
  the initial scalar JIT and Files fix have been verified by the Apple Silicon
  tester. Expanded native lowering still requires the new smoke suite on Apple Silicon.
* Linux ARM64 uses the inferno64 ARM64 JIT sources but is not yet verified.
* The original FreeType builtin is not enabled by this hosted configuration;
  native kernels, full graphics, optional applications, networking and crypto
  need further regression coverage. This is a port candidate, not a production
  release.
