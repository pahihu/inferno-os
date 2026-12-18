# Hosted 64-bit port
- Keep the original application/resource tree. Import only relevant upstream
  inferno64 runtime/toolchain changes and attribute them.
- Use a new staging directory via ./build-hosted64.sh; never run 32-bit Dis
  objects on the LP64 runtime or commit locally rebuilt Dis binaries.
- Run tests/hosted64/smoke.sh on every hosted target after rebuilding, and
  write new regressions before changing compiler, GC, scheduler or ABI code.
- Darwin ARM64 initially runs interpreted Dis. Do not enable the JIT by
  making ordinary heap pages executable. Use a dedicated macOS JIT allocation
  design, then verify on native hardware.
- Do not claim legacy targets or GUI paths pass unless they have been tested.
