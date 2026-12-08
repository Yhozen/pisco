---
date: 2026-11-28
measured:
  pisco: f5ffd7c3  # main
  alpine: Docker Hub alpine:3.24.4, linux/amd64, pulled 2026-11-27
  chrome: 158.0.8127.88
  node: 24.22.2 (the test VM), 24.22.1 (the sandboxes)
  unkernel: https://github.com/pithings/unkernel bc6e5ba6a06f6fd729a240d8774ec84c8e8dca66 (source read); kernel from npm unkernel@0.2.0-261127-3b71fa5, Linux 7.3.4+, kw_emu.h ABI 4
  wasi-gfx: https://github.com/wasi-gfx/wasi-gfx 24615bbdf06f5a55ea6506db4596ed24072d3a6e (v0.2.0), wasi:webgpu https://github.com/WebAssembly/wasi-webgpu 6a776bada0b66d3dbf9da304a49ff2947ce4e1f8
  steamac: https://github.com/fxgl/steamac 38128287531471ad1f166dbb0487b3a43b3b4a7d (v1.9.15)
status: research; the experiments are folded, the rt_call cache landed, experiment 2 became tools/tabc-pisco
---

# The lifted Linux's speed: where the time goes, and the routes to native

The Microvm x64 runtime runs a real Linux, lifted, and its programs, lifted ([linux.md](../linux.md); the research
behind it is [folded](../folded.md#kernel-as-an-app)). This page asks whether that road can be fast enough, and how
PISCO keeps "run anything, anywhere" while using native speed when a host has it. The Short answer gives the results
of one measurement and two experiments ([folded](../folded.md#microvm-speed-experiments)); section 4 reads three
outside projects. Re-check the numbers on the versions in the front matter before relying on them.

## Short answer

- **The microvm is not a dead end, but its kernel is the slow part in the browser.** Lifted compute is 2 to 3
  times the same lifter's code on flat memory. Processes, cold start and memory are where the lifted kernel loses:
  a fork costs about 9 ms in Chrome, against 0.12 ms (in Node) for the same lifted program under a kernel compiled to wasm.
- **The machine's runtime is a small part of the cost.** About 75% of a busybox workload's time is in the lifted
  code of busybox and musl. One runtime change was worth keeping and landed: a cache in front of `rt_call` (awk 11%
  faster in Chrome; `rt/microvm-x64/run.c`).
- **What is left is the TLB check on every load and store**: 55 to 90% of the overhead over flat memory. Polls are
  27% of call-heavy code. Both are fixed in the lifter, not the runtime, and the fix applies under any software
  MMU.
- **A lifted x86-64 program runs as a task of unkernel's kernel, unchanged.** A 46-line patch of the kernel's wasm
  makes it ask PISCO first. That one change took forks from 9 ms to 0.12 ms, and lifted compute ran 1.5 to 5 times
  faster than unkernel's own aarch64 emulator on 4 of 5 workloads (1.2 times slower on fib).
- **Native speed comes from a different place for each kind of title.** On a host with hardware virtualisation, run
  the image's own x86-64 kernel and files (KVM, or an arm64 VM with FEX on Apple silicon: measured on an M1 in [folded](../folded.md#hosts-kvm-probe)). Windows and console
  titles get wasmtime with the GPU ring run by wgpu. The browser keeps lifted code, and the lifted wasm stays in
  every image as the reference that runs everywhere.
- **Keep the GPU ring as the one GPU contract**; wasi:webgpu does not fit PISCO's modules today.

## 1 to 3. The measurement and the two experiments

Folded: section 1 (Alpine on the lifted Linux in Chrome against native; its numbers are also in
[tabc-poc.md](tabc-poc.md)), experiment 1 (what the machine costs lifted user code) and experiment 2 (a lifted
x86-64 program as a task of unkernel's kernel, followed up in [tabc-pisco.md](tabc-pisco.md)). The `rt_call` cache
experiment 1 proposed landed (`rt/microvm-x64/run.c`). The record and the command for the full text:
[folded](../folded.md#microvm-speed-experiments).

## 4. Native paths

**The principle**: the wasm realisation is the reference and is always in the image. A native realisation is an
acceleration a host may choose, checked against the reference's outputs, not its traces.

**Linux images on a host with hardware virtualisation.** The microvm image already carries the originals: its
`vmlinux` and the distribution's x86-64 files. On x86-64 Linux with `/dev/kvm`, the same kernel and files can run
under a VMM (Firecracker, or QEMU with KVM), near native speed instead of 3 to 40 times slower (compiled code 3 to
30 times native, processes about 40; [tabc-poc.md](tabc-poc.md) has the table). On Apple silicon, an x86-64 kernel
cannot run under Hypervisor.framework: the route is an arm64 kernel with FEX for x86-64 user code.
PR #43 measured FEX in a libkrun guest 1.1 to 3 times faster than the lift. What it costs: a VMM per host OS, a
capability probe and a policy in `pisco run`, and determinism (a KVM run has no virtual clock). Rosetta is no
foundation: Apple's notice of 2026-09-01 makes macOS 27 its last release, except for older games.

**Windows and console titles.** Their originals need Windows, which PISCO imitates, so KVM gains them nothing. Their
native path is the wasm module compiled ahead of time by wasmtime, with the GPU ring executed by wgpu on the host's
own API ([hosts.md](../hosts.md)). A first step with no port: `web/gpu/backend.js` unchanged in Node on dawn.node,
for real-GPU frame times and headless pixel checks.

**wasi-gfx and wasi:webgpu.** WIT packages for the Component Model: a surface, a frame buffer, and wasi:webgpu
(Phase 2, one interface that mirrors WebGPU on WASI P3 async). A wasmtime runtime and a browser shim exist; no
browser implements it natively, and wasi-gfx has no licence file. **Not a fit today:**
- components only, with cooperative threads until shared-everything-threads lands, and the ring needs the title
  writing while another thread executes;
- copies per call (`write-buffer-with-copy`), on the upload paths that dominated Tag and Desire;
- WebGPU's feature ceiling (no binding arrays, 64-bit integers or mesh shaders), the gaps hosts.md gives for a
  native host.

Re-check when shared-everything-threads ships in wasmtime and Chrome.

**steamac**, which runs ARM64 SteamOS in a libkrun VM on Apple silicon, with DirectX through DXVK or vkd3d-proton,
Mesa's Venus and virglrenderer on MoltenVK or KosmicKrisp, confirms the ring's design. Its experimental `wmtr`
protocol is close to `rt/gpu_ring.h`:
- a request ring in shared memory, references as (blob, offset), handles the client assigns;
- a reply slot per thread for synchronous calls;
- an executor that spins before it sleeps.

Three things to borrow:
- **A higher-level stream gets closer to the native API.** Their Direct3D 11-level path beat their Vulkan-level one
  2.8 times on one title (their figure). PISCO's ring is at Direct3D 12's level, so a native executor can target the
  most direct API a host has.
- **Pick the back end at run time**, with an override, and log the choice.
- **Keep a validating layer** in a native executor (wgpu-core), since the stream is the title's.

## 5. What to do

1. **Browser, the kernel**: move Linux images to a kernel compiled to wasm with PISCO's lifted user code. The Chrome
   numbers came in [tabc-pisco.md](tabc-pisco.md); the direction is now [x86-paths.md](x86-paths.md), which replaces
   this item. Stop tuning the lifted kernel's own speed; it stays as the reference path and the oracle's twin.
2. **Lifter, first**: recover the jump tables, then fewer TLB checks for stack and same-base accesses. Both count
   under any kernel. busybox 1.36.1 built by gcc 13 stopped at `0x47cfc8`, one of 22 jump tables the lifter did not
   recover, and `tests/run.sh kernel` failed at the shell's first fork on a gcc 13 build
   ([folded](../folded.md#microvm-speed-experiments)). tabc-pisco's fixes recovered more of GCC's tables
   (the jump-table fix: [folded](../folded.md#tabc-pisco-what-it-took)), and that busybox was not re-checked since. Smaller
   options: keep registers in wasm locals (the slow path stores them; worth less than fewer TLB checks), and fewer
   polls (none at a leaf's entry, or one every n-th back edge). Each poll change moves the virtual clock, so the
   recorded traces must be checked again.
3. **Runtime**: done. The `rt_call` cache landed in `rt/microvm-x64/run.c`.
4. **Native hosts**: a KVM column in the benchmark (the image's own `vmlinux` under Firecracker or QEMU with KVM),
   then a host may run an image's kernel on hardware of its architecture, written in
   [spec/platforms/microvm-x64.md](../spec/platforms/microvm-x64.md).
5. **GPU**: keep the ring; dawn.node first, wgpu when a title needs it.
