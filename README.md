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

## Hosted 64-bit port (0.1.0-rc1)

The hosted LP64 runtime is integrated from [inferno64](https://github.com/caerwynj/inferno64)
at `fa75e9c6` (plus the image-width fix `41d30413` and modern C compiler
fixes), rather than merging its unrelated application and repository changes.
The original native kernels, 32-bit binaries, resource tree and applications
remain in the repository. This hosted branch changes shared runtime
structures: **legacy 32-bit and native builds have not been qualified on it**.
Use the original master branch for those builds.

### Build a fresh console installation

On Linux AMD64/ARM64 or native Apple Silicon (Xcode command line tools required):

```sh
./build-hosted64.sh ../inferno-hosted64
```

The script exports the committed source revision to a **new** directory,
bootstraps native mk, iyacc and Limbo, builds the hosted emulator, and rebuilds
the standard command, library and math Dis modules (including the
Polyhedra and Polyfill modules used by the window manager). It does not modify the source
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
On Ubuntu, these are `libx11-dev` and `libxext-dev`. A virtual display
(`xvfb` and `xauth`) can be used for automated X11 regression tests.
The Linux smoke suite prints `HOSTED64-HOST-ALLOCATOR PASS` after
checking that native shared libraries use the system allocator rather
than Inferno's private string allocation routine.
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
The `HOSTED64-POLYHEDRA PASS` and `HOSTED64-POLYHEDRA-JIT PASS` checks
load both installed math modules, parse the bundled polyhedra data and
exercise Z-buffer operations without needing a window manager.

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

### Hosted ARM64 hybrid JIT (default on Apple Silicon)

On Apple Silicon, the hybrid JIT is selected automatically. Use `-c0`
for interpreted Dis, `-c1` to explicitly enable JIT, or `-c2` for native
execution diagnostics:

```sh
MacOSX/arm64/bin/emu -c1 -r "$PWD" /dis/wm/wm.dis
```

On Linux ARM64, automatic compilation remains off by default. Enable the
same hybrid JIT explicitly with `Linux/arm64/bin/emu -c1 -r "$PWD"`.

For a console build omit the last argument. Use `-c2` to print a diagnostic
when a module first actually executes a native block. The smoke suite checks
the arithmetic result and this execution diagnostic on Apple Silicon and
then reruns the runtime, Shell and exception probes in JIT mode.

The Darwin implementation uses a single bounded 64 MiB MAP_JIT arena with
recycled module allocations. Code is generated in ordinary writable memory,
copied with per-thread JIT write permission, restored to executable, non-writable access, and instruction caches are invalidated before publication.
Linux uses a dedicated 64 MiB reservation with page-aligned module slots
and per-module RW-to-RX protection transitions (including 16 and 64 KiB
kernel pages). Ordinary heap memory is non-executable on both ARM64 hosts.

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
are preserved. The original native-PC translator is not enabled on either hosted ARM64 target.
The Linux AMD64 path is unchanged.

`MUSTCOMPILE` (`limbo -c`) requires native code for the module even with
automatic JIT selection disabled; failure to obtain native blocks is an
error. `DONTCOMPILE` (`limbo -C`) suppresses automatic JIT selection.
Explicit `Loader.compile(mp, 1)` can enable the hybrid compiler for a
module, overriding the automatic hint. Unlike the native-PC translator,
the hybrid compiler retains the original Dis instructions for inspection.

The smoke suite checks the encoder on every host and the emitted machine
code itself on both hosted ARM64 targets. It also requires actual native execution
diagnostics for branches, shifts, division and real arithmetic, tests
compiler hints and explicit loading, and runs existing Shell, exception,
and Tk probes in both modes.

If MAP_JIT is unavailable (for example due to signing policy), automatic
selection warns and falls back to the interpreter. Explicit `-c1` fails
with a diagnostic in that case; use `-c0` with modules that do not explicitly
require compilation. The standard command-line build does not enable
hardened runtime or additional signing entitlements. The expanded hybrid
JIT, default selection and relocated release packaging passed the native
release suite on a physical Apple M2 Pro.

### Build and package a release candidate

On the target native host (Linux AMD64, Linux ARM64, Apple Silicon or Windows AMD64),
from the committed source checkout:

```sh
./release-hosted64.sh ../release-out             # console only
./release-hosted64.sh --x11 ../release-out       # console + X11 (Unix)
./release-hosted64.sh --win ../release-out       # console + native GDI (Windows)
```

The script performs a fresh build, verifies the relocated installation,
runs the benchmark, extracts the archive into a third directory and
checks startup again. It writes versioned tar.gz archives, SHA-256
file checksums, and smoke/benchmark logs. Build and packaging are also
available through the Hosted 64-bit GitHub Actions workflow. The X11
variant requires XQuartz on macOS; the console variant does not.
On Raspberry Pi 5 running 64-bit Debian the archive names include
`linux-arm64-console` or `linux-arm64-x11`. Interpretation is still
the default; use `./run-inferno -c1` or `./run-inferno-wm -c1` to
enable the hybrid JIT.

After extraction, use `./run-inferno`, `./run-inferno -c0`, or (X11 variant)
`./run-inferno-wm`. The latter accepts emulator options such as `-c0`.
Use `./run-limbo` to compile programs against the packaged modules.
No rebuild is required for normal use; Xcode command line tools are
needed to rerun the native encoder smoke checks.

#### Windows AMD64 release qualification

The native Windows smoke and interactive desktop tests passed at revision
`f576817` (maintainer report, 2026-12-29). The startup-default LinkFast
configuration is ready for release qualification, not yet a qualified
distribution archive. From Git Bash/MSYS on a native Windows desktop,
with a whitespace-free checkout path, the same native 64-bit GCC/LLVM-MinGW
toolchain used for the tests, Git, tar, file and objdump (or llvm-objdump):

```sh
./release-hosted64.sh --win ../release-out
```

This builds the console and native GDI versions (no X11 dependency),
reruns both smoke suites and the three-mode Windows GUI regression from
the relocated package, checks the PE32+ architecture and system DLL imports,
and benchmarks interpreter, compiled-in defaults and explicit LinkFast
across six workloads. It extracts the versioned tar.gz into a separate
path containing spaces and tests the shell and cmd.exe launchers there.
The external smoke log also records the final archive-launcher check.
A console-only Windows archive can be built without `--win`.
The historical `--x11` build/release option remains an alias for native
GDI on Windows. The package check requires an interactive desktop for
the GDI target; the compiler is needed for qualification, not normal use.

Extract the `windows-amd64-win` archive into a writable directory.
From cmd.exe (or from Explorer for the window manager):

```bat
run-inferno.cmd
run-inferno.cmd -c0
run-inferno-wm.cmd
run-inferno-wm.cmd -c0
run-limbo.cmd -o example.dis example.b
```

The equivalent extensionless launchers work under Git Bash. For Limbo,
use relative or native Windows paths. Verify the SHA-256 checksum and
manually exercise the toolbar, Shell, Manual, Files, Polyhedra, menu
interaction and clean exit with both startup modes in the extracted archive.
Record Windows version, CPU, HOSTED64-BUILD, smoke and benchmark logs, and
any failures before publishing. No installer or signing is implied.

To repeat timings in a built or extracted tree:

```sh
tests/hosted64/benchmark.sh 5
# Longer timings, useful for the coarse Windows clock:
tests/hosted64/benchmark.sh 5 10
```

Three deterministic workloads (scalar, real, array/scalar) run two
million iterations each in both modes. Raw samples, checksums, medians
and speedups are emitted. See [RELEASE-NOTES.md](RELEASE-NOTES.md)
for release details and both platform comparisons. On Apple M2 Pro
(macOS 26.7.3), the native 0.1.0-rc1 archive measured the following
five-run medians:

| Workload | Interpreter | ARM64 JIT | Speedup |
| --- | ---: | ---: | ---: |
| Scalar integer/branch | 124 ms | 41 ms | 3.02x |
| Real arithmetic | 84 ms | 101 ms | 0.83x |
| Mixed array/scalar | 134 ms | 107 ms | 1.25x |

Checksums matched for every run. Real arithmetic is slower with the
current hybrid JIT; use `-c0` if appropriate. See the
[native qualification log](tests/hosted64/results/macos-arm64-m2-pro-rc1.txt)
for the raw measurements and tested revision.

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
  Shell, Manual and Files have been verified with XQuartz.
* Darwin ARM64: native hybrid JIT enabled by default. The native
  0.1.0-rc1 release build passed the smoke suite, selection and
  override checks, relocation, and benchmark on physical Apple M2 Pro.
* Linux ARM64 uses the shared hybrid JIT with explicit `-c1`; startup
  has been confirmed on Raspberry Pi 5 (Debian Trixie). Native release
  benchmark and GUI qualification are pending.
* Windows x64: the native AMD64 hybrid JIT is selected automatically
  in this startup-default candidate. Use `-c0` for interpretation or
  `-c1` to explicitly request JIT; `EMU=-c0` also overrides automatic
  selection, and a command-line `-c` takes precedence. If the executable
  arena cannot be reserved, automatic selection warns and falls back;
  an explicit positive `-c` request instead fails with a diagnostic.
  With JIT enabled, unset tuning switches select the native-Windows benchmark winner, LinkFast:
  CACHE, FRAMEINLINE, MFRAMEINLINE, DIRECT, LINK, RETLINK, MULTILINK,
  TRANSFERLINK and LINKFAST = 1; MOVP, FRAME, MFRAME, CALL, MCALL, RET = 3;
  CHAIN = 0 (each name has the `INFERNO_WIN_JIT_` prefix). Explicit
  `0` disables the individual option; helper modes 1 and 2 remain available.
  Use `unset` to restore the default (do not rely on an empty environment
  value on Windows). The Microsoft-ABI Linux verification build uses the
  same defaults; ordinary Linux and ARM64 builds are unaffected.
  This is a Microsoft-x64-ABI leaf-block
  backend, not the Linux full-module translator. It retains Dis PCs,
  executes integer/byte/big arithmetic, branches, shifts, guarded division,
  SSE2 real arithmetic/comparisons/conversions, guarded array indexing and
  indirect scalar accesses, raw address calculations (LEA), and guarded
  indirect byte/word/big/real conditional branches with static targets.
  Guarded operations share native blocks with
  precise partial fallback. Real-to-integer conversions use SSE2 for finite
  magnitudes below 2^62; other values remain interpreted. Managed pointer
  assignment (MOVP) uses standalone native entries that resolve direct or
  guarded indirect slots (including immediate Dis nil) and tail-jump to
  the shared interpreter retain/mark/store/release helper. These entries
  preserve the Microsoft ABI shadow space and precise Dis PC without
  creating a generated stack frame. Enable the experimental standalone
  path with `INFERNO_WIN_JIT_MOVP=1`, or fused terminal helpers with
  `INFERNO_WIN_JIT_MOVP=2` (scalar/guarded prefix and one MOVP in the
  same native dispatch; independent suffix entries bind the helper).
  Mode `INFERNO_WIN_JIT_MOVP=3` runs MOVP natively only when a completed
  prefix shares its dispatch; standalone and independently entered
  terminal instructions remain interpreted. Mode 3 is the tuned default.
  Module frame allocation (MFRAME) uses the same modes under
  `INFERNO_WIN_JIT_MFRAME=1/2/3` (default 3). Its helper resolves the three
  operands and invokes the interpreter's existing frame allocation and stack
  extension, including pointer-map initialization.
  `INFERNO_WIN_JIT_MFRAMEINLINE=1` is the default (requires MFRAME enabled).
  The native terminal resolves nonnegative bounded link indices from
  the live module, checks the dynamic descriptor and stack space, and
  initializes maps of up to eight bytes with no C call. Negative export
  indices, larger maps, stack extension and error cases remain on the
  shared helper path. No foreign descriptor is cached, and MFRAME modes
  1/2/3, transfer and quantum semantics are unchanged. Compare
  `native inline mframe executed` with `native mframe helper executed`;
  benchmark with `tests/hosted64/benchmark-mframe-inline.sh 5 5`.
  Module calls (MCALL)
  use the same modes under `INFERNO_WIN_JIT_MCALL=1/2/3`
  (default 3). Its helper shares the interpreter module-call implementation,
  including builtin calls and scheduler handoff. The distinct transferred
  exit preserves the callee PC, frame and module state, or restored caller
  state after a builtin. Fused entries debit their actual completed prefix
  only after all operand guards succeed, before the helper can change the
  scheduler quantum. The ordinary VM loop charges the call itself.
  Independent suffixes use their own prefix length; short quanta and guard
  fallback do not precharge. Native RET
  uses `INFERNO_WIN_JIT_RET=1/2/3` (default 3), using
  the same prefix debit and transferring exit. The shared interpreter
  return routine cleans managed references, reclaims stack extensions
  and restores the caller's module/frame/PC. Root frame returns stay
  interpreted for process termination. The source module may be destroyed
  by RET: its opcode snapshot and pre-return diagnostic reporting avoid
  accessing freed text or JIT metadata. Local FRAME uses
  `INFERNO_WIN_JIT_FRAME=1/2/3` (default 3): resolve the type-index
  and raw destination slots, then tail-jump to the shared interpreter
  allocator, preserving pointer-map initialization and stack extension.
  FRAME does not transfer control or precharge the scheduler quantum.
  With FRAME enabled, inline allocation uses
  `INFERNO_WIN_JIT_FRAMEINLINE=1` (default on). Immediate type indices
  with small pointer maps generate a native terminal that checks the
  stack limit, advances SP, initializes the header and managed pointer
  slots, and writes the raw frame pointer. Large/dynamic descriptors
  retain the helper; stack extension uses the same tail helper. FRAME
  modes 1/2/3 are unchanged, and the terminal is not a native linked
  successor. The `native inline frame executed` and
  `native frame helper executed` diagnostics distinguish the two paths. Compare them with
  `tests/hosted64/benchmark-frame-inline.sh 5 5`.
  Local CALL uses
  `INFERNO_WIN_JIT_CALL=1/2/3` (default 3). Its helper links the caller
  and switches FP/PC using the shared interpreter call routine. Only
  loader-relocated immediate targets within the same module are eligible;
  the frame operand is guarded before the transferring prefix debit.
  Combined native dispatch is opt-in via `INFERNO_WIN_JIT_CHAIN=1`
  (default off). It runs up to 16 eligible native entries in C under the
  VM lock, including FRAME, argument setup, CALL/MCALL and RET successors,
  without re-entering the general Dis dispatcher between them. Each entry
  still has independent bounds, precise exception PC and quantum checks.
  The chain stops on exhausted quantum, guard fallback, an unavailable
  native entry or a compiled domain. It reacquires the live module and
  PC after every helper, including a RET that reclaimed its source.
  The C chain does not itself generate native-to-native jumps or host stack frames.
  Direct local transfers use `INFERNO_WIN_JIT_DIRECT=1`
  (default on), and respect the existing CALL and RET modes. CALL links
  the new frame and updates FP/PC without entering C. RET restores FP/SP/PC
  directly only for a non-root, ordinary local frame with an empty pointer
  map. Extended frames, managed references and module returns take the
  same shared RET helper, without replay or double debit. With `-c2` or
  `-c3`, distinct direct CALL/RET execution evidence distinguishes the
  fast path from the cleanup helper. The direct transfer flag alone does not link generated
  blocks; it works with or without the C dispatcher chain.
  Static native successor linking uses
  `INFERNO_WIN_JIT_LINK=1` (default on). Branches, ordinary fallthroughs
  and direct local CALL can jump to a complete, nontrapping same-module
  successor. The link checks its quantum and live frame/module bounds;
  cache suffix stubs remain independent. With MULTILINK disabled, one native jump per dispatch is
  allowed. Guarded, FP-trapping and helper-ending successors stay in the
  existing dispatcher. Rel32 links are resolved
  before RX publication and cannot outlive or cross their module.
  Dynamic local RET linking defaults to
  `INFERNO_WIN_JIT_RETLINK=1` (requires LINK=1, DIRECT=1 and an enabled
  RET mode). Simple RET success can resolve its actual caller PC through
  a compact, read-only per-module lookup table published with native code.
  Validate the full-width PC range/alignment, the caller's live frame,
  module data bound and remaining quantum before the jump. Unsupported
  targets, root/process returns, extended frames and cleanup/module
  returns retain the existing paths. The RETLINK row counts actual dynamic
  return jumps (a subset of LINK).
  Bounded native multi-linking uses
  `INFERNO_WIN_JIT_MULTILINK=1` (requires LINK=1, default on). Up to
  15 consecutive native successor jumps share one native invocation,
  limited also by the remaining quantum and the outer 16-block chain cap.
  A direct CALL or simple local RET may start the sequence; without TRANSFERLINK,
  subsequent entries must be complete nontrapping leaf suffixes. Every successful
  jump records its entry for exact per-block profiling and final PC
  reconstruction; helpers and potentially retiring successors remain
  dispatcher boundaries. The `-c3` MULTILINK row reports runs with two
  or more jumps and the maximum number of jumps in such a run.
  Default `INFERNO_WIN_JIT_TRANSFERLINK=1` (requires LINK, MULTILINK and
  DIRECT) allows direct CALL and simple RET as intermediate successors.
  CALL must have a direct frame/module slot and any fused prefix must be
  nontrapping. RET successors additionally require RETLINK=1; their
  linked-only entry checks the ordinary frame, nil module reference,
  non-root caller and empty pointer map before any prefix executes.
  Cleanup/extended/module/root returns defer to the ordinary dispatcher.
  No linked path may tail-call a runtime helper. A failed linked CALL
  counts only its completed prefix. Each successful direct transfer
  debits its own exact prefix; the dispatcher accounts the remainder.
  The TRANSFERLINK profiling row counts completed linked CALL/RET
  successors, excluding deferred entries and partial prefixes.
  Default `INFERNO_WIN_JIT_LINKFAST=1` uses reduced accounting for
  successful native links in unprofiled `-c1` execution. Ordered exit
  traces, final PC and quantum remain identical; failed guards, deferred
  returns and `-c2`/`-c3` use the original accounting path.
  The `-c3` LINK row counts completed native successor blocks; both original block
  profiles and exact final Dis PC/quantum are preserved.
  Array slicing and other complex operations remain interpreted.
  Code pages transition from RW to RX using VirtualAlloc
  and VirtualProtect, separate from ordinary heap data. Native Windows
  qualification is required; `-c2` prints native execution evidence.
  `-c3` additionally prints cumulative per-opcode dispatch histograms to
  stderr every million instructions and at top-level Dis returns/exits.
  Each opcode row contains interpreted dispatches then completed native
  instructions. The separate BLOCKS row counts completed native block
  dispatches and fused MOVP terminals; the MFRAME row counts fused MFRAME
  terminals; the MCALL, RET, FRAME and CALL rows count their fused terminals. The CHAIN row counts multi-block runs, successful links to successor
  entries and links after FRAME/MFRAME/CALL/MCALL/RET, without changing
  the per-opcode dispatch histogram. Profiling is not suitable for timing runs.
  Register reuse defaults to `INFERNO_WIN_JIT_CACHE=1`; set 0 for
  the original fused backend. Direct full-width scalar
  and SSE2 chains reuse their preceding result;
  suffix entry stubs reload it from memory. Only adjacent nontrapping
  integer overwrites may remove redundant stores; FP stores remain
  visible for precise exceptions. Compact single-instruction entries
  cover otherwise short scheduler quanta. Run
  `tests/hosted64/profile.sh` (headless AMD64 hybrid) for application
  dependency profiles (LinkFast defaults unless overridden), including Polyhedra, Tk and
  in-Dis Limbo compilation. Compare all four MOVP modes with
  `tests/hosted64/benchmark-movp.sh 5 5`: warmed Polyhedra scans, native
  scalar JIT enabled throughout, measured inside Dis without profiling. Run
  `tests/hosted64/benchmark-mframe.sh 5 5` for the same comparison of MFRAME
  modes with MOVP fixed (default mode 3), and
  `tests/hosted64/benchmark-mcall.sh 5 5` for MCALL with MOVP and MFRAME
  fixed (default mode 3 each), and
  `tests/hosted64/benchmark-ret.sh 5 5` for RET with MOVP, MFRAME and
  MCALL fixed (default mode 3 each), and
  `tests/hosted64/benchmark-frame.sh 5 5` for FRAME with all four other
  helpers fixed (default mode 3 each), and
  `tests/hosted64/benchmark-call.sh 5 5` for CALL with the five other
  helpers fixed (default mode 3 each). Compare chaining off/on with
  `tests/hosted64/benchmark-chain.sh 5 5` (all helpers default to mode 3).
  Compare the direct local transfers with the shared helpers using
  `tests/hosted64/benchmark-direct.sh 5 5` (all helpers default to mode 3,
  chaining defaults to off). Compare static native linking off/on with
  `tests/hosted64/benchmark-link.sh 5 5` (all helpers default to mode 3,
  direct transfers on and chaining off). Compare dynamic RET links with
  `tests/hosted64/benchmark-ret-link.sh 5 5` (static links and direct transfers
  on, all helpers default to mode 3, chaining off). Compare one native
  jump with bounded multi-linking using `tests/hosted64/benchmark-multilink.sh 5 5`
  (LINK, DIRECT and RETLINK on, helpers mode 3, chaining off).
  Compare leaf-only and intermediate direct transfer linking with
  `tests/hosted64/benchmark-transferlink.sh 5 5`
  (MULTILINK, LINK, DIRECT and RETLINK on, helpers mode 3, chaining off).
  For combined tuning run `tests/hosted64/benchmark-tune.sh 5 5`
  from Git Bash/MSYS after building. It resets all experimental switches
  for each profile, rotates the order, validates arithmetic and call
  checksums plus the real Polyhedra probe, and reports raw timings and
  six workload medians. Local calls use ten times the batch count to
  reduce Windows clock quantization; correctly computed zero-duration
  samples are retried up to twice, and valid rows are printed immediately.
  An optional third argument selects profiles,
  e.g. `"interp reference inline multi transfer linkfast"`.
  Linux requires the Microsoft-ABI verification build. The optional
  `default` profile unsets all tuning variables; compare it with explicit
  LinkFast using `tests/hosted64/benchmark-tune.sh 5 5 "interp default linkfast"`.
  Native Windows sweep (AMD Family 25 Model 80, five runs, 2026-12-28):
  LinkFast medians versus interpreter were 125/1375 ms (scalar), 328/906
  (real), 234/1297 (mixed), 219/1469 (local calls), 172/234 (module calls)
  and 1750/1859 (Polyhedra). All 360 samples passed checksums. LinkFast
  had the best equal-weight geometric mean speedup (3.43x); fused3 was
  faster on Polyhedra (1547 ms). Native Windows smoke and interactive GUI
  tests subsequently passed at the startup-default revision (maintainer
  report); final relocated archive qualification is still required. In a native Windows desktop graphical build, run
  `sh tests/hosted64/win-qualify.sh` (it clears tuning overrides and tests
  visible window startup, direct pointer delivery and window-manager
  pointer delivery in explicit interpreter, explicit JIT and implicit
  startup modes). The expected marker is `HOSTED64-WIN-GUI-MODES PASS`.
  Also launch `Nt/amd64/bin/emu-win.exe -r "$(cygpath -m "$PWD")" /dis/wm/wm.dis wm/logon -u inferno`
  from Git Bash with MSYS path conversion disabled
  (`MSYS_NO_PATHCONV=1 MSYS2_ARG_CONV_EXCL='*'`).
  Manually check the toolbar, Shell, Manual, Files, Polyhedra, menu
  interaction and exit; repeat with `-c0` if a problem occurs.
  No native GUI result is implied by implementing automatic selection.
  Do not execute Dis objects produced by the unqualified
  in-Dis compiler on hosted64.
* The original FreeType builtin is not enabled by this hosted configuration;
  native kernels, full graphics, optional applications, networking and crypto
  need further regression coverage. This is a port candidate, not a production
  release.

### Hosted memory diagnostics

The hosted memory device supports full-width records via
`#%/memstate64`, `#%/memsum64`, `#%/memevent64` and `#%/memprof64`.
Each field is an unsigned 64-bit big-endian integer. State and summary
records contain two fields (address/count, size/flags); event records
contain four fields (pool, caller PC, base address, size); profile records
contain four fields (pool, caller PC, allocation count, total size).
State header/summary records and size flag bits 30–31 retain their
original meanings. Read complete records at aligned offsets.
The original file names retain their 32-bit big-endian low-word projection
for compatibility; use the 64-bit variants for host addresses.
