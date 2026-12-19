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
- Guarded native operations must be standalone and leave the destination
  untouched on fallback. Floating-point operations must preserve precise
  Dis exception PCs. Require native execution evidence in macOS smoke tests.
- Do not claim legacy targets or GUI paths pass unless they have been tested.
- Release archives must be built and smoke-tested in fresh isolated trees,
  then relocated and benchmarked; report architecture-specific results only.
