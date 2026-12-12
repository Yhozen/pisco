---
title: The speed gate runs when what the games are built from changes
---
`proofs.yml` ran on a pull request only when `rt/cpu.h`, `rt/avx.h`, the lifter or the proof and speed tools
changed. #278 changed `rt/process.c` and `rt/kernel32.c`, which the two games compile, and Tag's recorded trace moved
on `main` with no job to see it; the next pull requests that did start the workflow failed `speed (tag)` on their
base side. The list now also names the runtime's core (`rt/*.c`, `rt/*.h`), `rt/windows/`, `rt/windows-x86/`,
`bases/windows-x86/`, `crates/pisco/`, the two games' recipes, `fixtures/perf32/`, `fixtures/bench/` and
`packaging/toolchain.lock`. Another platform's runtime (`rt/windows-x64/`, the Vulkan work) does not start it.

- **Cost**: on such a pull request, the four prove legs (1 to 8 minutes each when their store is warm), Narbacular
  Drop's speed job (about 5 minutes) and Tag's (about 32).
