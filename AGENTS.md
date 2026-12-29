# Hosted 64-bit port
- Keep the original application/resource tree. Import only relevant upstream
  inferno64 runtime/toolchain changes and attribute them.
- Use a new staging directory via ./build-hosted64.sh; never run 32-bit Dis
  objects on the LP64 runtime or commit locally rebuilt Dis binaries.
- Run tests/hosted64/smoke.sh on every hosted target after rebuilding, and
  write new regressions before changing compiler, GC, scheduler or ABI code.
- Darwin ARM64 defaults to the verified hybrid JIT; -c0 selects interpreted
  Dis except for explicitly required native modules. The JIT uses native
  scalar blocks with Dis-PC branch terminators. Keep ordinary heap pages non-executable. Publish code
  through the dedicated MAP_JIT arena, and keep complex operations and Dis PCs
  in the interpreter until their native lowering is qualified on hardware.
- Linux ARM64 uses the same hybrid JIT, opt-in with -c1. Keep the
  dedicated Linux arena page-aligned (including 16/64 KiB pages) and W^X;
  never use the legacy full-module ARM64 translator on hosted targets.
  Require native execution evidence in the Linux ARM64 smoke tests.
- ARM64 guarded native operations must be standalone. All guarded native
  instructions must leave their destination untouched on fallback. Floating-
  point operations must preserve precise Dis exception PCs. Require native execution evidence in macOS smoke tests.
- Do not claim legacy targets or GUI paths pass unless they have been tested.
- Release archives must be built and smoke-tested in fresh isolated trees,
  then relocated and benchmarked; report architecture-specific results only.
- Windows amd64 uses LLP64, not LP64: C long and DWORD are 32-bit;
  pointers and Dis WORD/INT are 64-bit. Use uintptr/intptr for host
  addresses, WORD/UWORD for Dis word slots, explicit fixed-width types
  for wire fields, and offsetof for structure offsets. Never silence
  pointer-width warnings with a narrowing cast. The Nt/amd64 build treats
  pointer/integer width warnings as errors. Share callback prototypes
  across callers and implementations, and audit address parsing/formatting
  including debugger, memory profiler, allocator tags and Tk event tokens.
- Preserve the original 32-bit memory-device record format; use memstate64,
  memsum64, memevent64, and memprof64 for full-width host addresses.
- Windows x64 selects the hybrid AMD64 JIT at startup in the candidate.
  Preserve -c0 and EMU overrides, command-line precedence, automatic
  arena-failure fallback and explicit positive -c failure.
  The native Windows benchmark selected LinkFast defaults: CACHE,
  FRAMEINLINE, MFRAMEINLINE, DIRECT, LINK, RETLINK, MULTILINK,
  TRANSFERLINK, LINKFAST=1; MOVP, FRAME, MFRAME, CALL, MCALL, RET=3;
  CHAIN=0. Individual explicit zero/mode overrides remain supported;
  absence restores the default. AMD64_HYBRID_TEST uses the same configuration.
  Native Windows smoke and GUI tests passed at f576817 (maintainer report);
  do not declare the distribution qualified until the relocated Windows
  archive and manual desktop checks pass. Use --win on native Windows
  and keep both console and GDI binaries in the GUI archive. Other hosted
  targets are unchanged.
  The native
  Microsoft ABI leaf blocks must not call C, touch the host stack or use
  nonvolatile registers. Standalone MOVP helper entries may tail-jump to
  the ABI-compatible runtime helper using the caller's existing return
  address and shadow space; no generated host stack frame. Experimental
  fused MOVP entries (modes 2 and 3) may terminate a block after ordinary scalar
  or guarded instructions, but must bind their helper address independently
  of R8 and cannot resume in generated code. Resolve and guard both slots
  before entering the helper and publish the exact post-instruction PC. Use the interpreter's shared
  retain/mark/store/release operation. Configure the helper via
  INFERNO_WIN_JIT_MOVP=1 (standalone), 2 (fused terminal), or 3 (fused-only,
  independent MOVP entries interpreted, default).
  MFRAME may use a standalone or fused terminal helper (INFERNO_WIN_JIT_MFRAME
  modes 1/2/3, default 3). Resolve all operand slots and publish R.PC before
  allocation; preserve the exact signed immediate/aliased index semantics.
  Reconstruct R.s/d/m and invoke the shared frame allocator; never infer or
  allocate a frame as a managed heap reference. An MFRAME terminal may change SP/TS/EX
  through extend(), but must not transfer FP/MP/M/PC.
  INFERNO_WIN_JIT_MFRAMEINLINE=1 (requires MFRAME mode 1/2/3, default on)
  resolves the descriptor from the live module and the interpreter's
  signed int conversion of W(m). Only the counted nonnegative link table
  is inlined; negative ext indices and unsupported descriptors use the
  helper. Resolve all operand addresses before publishing canonical
  decoder slots, read exactly np map bytes (up to eight), and guard header
  bits, last root, size, stack carry and strict TS limit before SP/frame
  writes. Never cache a foreign descriptor or transfer FP/MP/M/PC, debit
  jitprefix, or enter as a linked successor. Preserve the helper ABI and
  distinguish actual inline and helper execution. MCALL uses
  INFERNO_WIN_JIT_MCALL=1/2/3 (standalone/fused/fused-only, default 3).
  Use the same slot/checkpoint protocol and shared interpreter call
  implementation. R9 addresses REG; the per-dispatch jitprefix is set
  from the actual suffix length. Debit that count only after all MCALL
  operand guards succeed and before the helper can block, raise or
  change IC. No debit on guard failure or compact scalar singleton.
  The transferred exit owns FP/MP/M/PC and IC; dispatch profiles caller
  text and leaves only the ordinary one-instruction loop decrement.
  Never read stale jitprefix after a helper or scheduler handoff.
  RET uses the same standalone/fused/fused-only modes under
  INFERNO_WIN_JIT_RET=1/2/3 (default 3). Canonical operand-free RET
  guards the root frame's nil caller before debiting its prefix. Keep
  root process exit and final profile flush interpreted. Use the shared
  return routine for freeptrs/unextend and module release: the last
  reference may free the source text and JIT metadata while in C.
  Snapshot source opcodes before executing RET, report native evidence
  in the helper before cleanup, and never dereference the departing
  module or its entry table on a successful RET exit. Keep the
  Linux guard-page dispatcher regression and real repeated-last-reference
  return probe passing.
  Local FRAME uses INFERNO_WIN_JIT_FRAME=1/2/3 (default 3).
  Resolve the full-width type-index slot and raw destination before entering
  the ABI tail helper. Reconstruct the canonical AXNON decoder state and
  reuse frame() including initmem and extend. FRAME is not a transfer:
  never debit jitprefix or change FP/MP/M/PC. INFERNO_WIN_JIT_FRAMEINLINE=1
  independently enables the immediate-type native FRAME terminal when FRAME
  is enabled. Specialize only immutable module-owned descriptors with a
  bounded pointer map. Resolve the destination and check SP+size for carry
  and strict TS limit before committing; use the shared tail helper on
  stack extension. Initialize exactly the pointer map to H and set t/mr,
  preserve caller links and scalar slots, and publish canonical decoder
  state. Never run this terminal as a linked successor or debit jitprefix.
  Keep separate fast-path and helper execution evidence. Local CALL uses
  INFERNO_WIN_JIT_CALL=1/2/3 (default 3). Accept canonical
  AXNON and relocated immediate targets within the current Dis text only.
  Guard the raw source slot and frame value, then debit the exact suffix
  prefix and tail-jump to shared call(); preserve its FP/PC transfer and
  caller link. CALL does not switch modules or reclaim source text.
  Test short quanta, independent suffixes, guard fallback, local recursion,
  exception unwinding and combined use with FRAME and RET.
  Combined native dispatch is independently opt-in via INFERNO_WIN_JIT_CHAIN=1.
  Chain at most HostJitChainMax entries under the VM lock; count each
  linked native successor toward that cap. Charge each completed block once,
  leave xec's final decrement, and stop at quantum, guard or unsupported
  entry. Reacquire the live R.M and validate R.PC after each block: never
  retain source module/entry pointers across RET or helper handoff.
  Preserve each block's opcode snapshot, precise PC and profiling semantics.
  Require profile equivalence and guard-page retirement/resume tests.
  Direct local transfers default to INFERNO_WIN_JIT_DIRECT=1 and
  respect existing CALL/RET mode selection. Direct CALL must preserve
  canonical operand slots and caller link; direct RET is limited to
  ordinary non-root local frames with non-nil t, zero np and nil mr.
  Other returns branch to the shared helper before debit/side effects.
  Distinguish direct-transfer exits from helper exits so only the latter
  may have revoked source metadata. Keep precise PC, suffix, quantum,
  guard, profile, cleanup and guard-page retirement tests passing.
  Static successor linking defaults to INFERNO_WIN_JIT_LINK=1. Resolve
  same-module rel32 links before RX publication; never link across a helper,
  module change. Restrict successors to complete
  nontrapping leaf suffixes with no guard/helper, validate remaining quantum
  and live frame/module bounds, reload cached suffix values normally and
  allow at most one jump per C dispatch with MULTILINK disabled. Account both original blocks and
  the final PC separately, never inspect link scratch after helper retirement.
  Dynamic RET linking defaults to INFERNO_WIN_JIT_RETLINK=1
  with LINK and DIRECT enabled. Only simple local RET success may enter
  the immutable per-module return lookup stub. Validate full-width LR
  range/alignment, the complete eligible suffix, remaining quantum and
  caller bounds before an indirect jump. Preserve the committed direct
  transfer on failure, never read the lookup table after any shared RET
  helper, and keep exact block accounting and chain cap.
  INFERNO_WIN_JIT_MULTILINK=1 (default) permits longer native sequences
  with LINK enabled. Limit every jump by remaining instruction budget and
  remaining outer block cap; record the ordered successor indices including
  repeated entries. Without TRANSFERLINK only complete nontrapping leaf suffixes may follow
  the first entry. Never inspect a trace after a helper transfer.
  Preserve opcode/block profile equality, final PC and quantum, and test
  guard-page retirement with multi-linking enabled.
  INFERNO_WIN_JIT_TRANSFERLINK=1 (default) admits direct CALL and simple
  RET successors with clean nontrapping prefixes. Require MULTILINK,
  LINK and DIRECT; RET targets additionally require RETLINK. Only direct
  CALL source slots are eligible. Before entering any RET suffix, defer
  cleanup/root/module/extended frames to ordinary dispatch without running
  any prefix. The linked RET slow path must never enter a C helper.
  Preserve exact suffix-specific jitprefix for every transfer. On a
  linked guard failure count only its completed prefix, and exclude zero
  length attempts from the profile and chain cap. Use R.PC for a final
  successful transfer, and subtract only quantum not already debited.
  INFERNO_WIN_JIT_LINKFAST=1 is the default. The successful unprofiled
  linked-return accounting path must preserve the complete ordered trace,
  final PC and exact prefix debit. All partial/deferred exits and
  diagnostic/profiling modes use the original accounting path. Use the
  combined benchmark-tune.sh matrix, rather than a single workload, when
  qualifying default changes on native Windows.
  Reserve separate pages using VirtualAlloc, publish RW to RX and flush the
  instruction cache. Use SSE2 with the current
  MXCSR and preserve it across Dis scheduling. Direct SSE2 blocks must
  publish the exact post-instruction Dis PC before each FP operation;
  guarded AMD64 instructions may share blocks only when they preserve R9
  and publish their exact post-instruction PC. Return the completed prefix
  on guard failure, with no replay or scheduling-quanta loss. Resolve guarded
  indirect destinations before FP side effects. Cached registers must be
  reconstructed at independently callable suffix entries. The
  cache optimizer defaults to INFERNO_WIN_JIT_CACHE=1. Elide a store
  only for a proven nontrapping direct integer overwrite with no aliasing
  read; keep every FP store visible before the next possible fault.
  Compact short-quantum entries must validate their own bounds and commit
  exactly one instruction. Profile application probes before adding opcodes;
  never execute output of the unqualified in-Dis Limbo compiler on hosted64.
  For indirect addressing, never infer a heap header from an
  interior pointer. ILEA stores a raw address, not a managed reference.
  Indirect scalar branches must publish the exact PC before reading any
  pointer slot and terminate their block; guard failure is distinct from
  taken/not-taken. Keep other managed pointer operations and unsupported
  operations in Dis; other module transfers require a separate scheduler/PC
  design. Require native execution evidence on Windows and use the Linux
  Microsoft-ABI encoder regression for local verification. Test physical
  toolbar/menu input in both modes after building, in addition to the
  automated win-qualify.sh regression in explicit -c0/-c1 and implicit
  startup modes. INFERNO_WIN_JIT=0 or 1 selects an explicit test mode.
  Git Bash/MSYS rewrites Inferno absolute path arguments unless path
  conversion is disabled; do not treat that as a GUI runtime failure.
