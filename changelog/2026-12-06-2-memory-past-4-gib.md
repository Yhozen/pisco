---
title: Memory past 4 GiB, in Node
---
A 64-bit Windows app can now be built as wasm64 and use more than 4 GiB of guest memory. A test program of ours
allocates 3.9 to 12 GiB, writes and checks it across every 4 GiB line, with SSE, atomics and four threads, and
prints in Node what it prints under Wine, in about 300 MiB of memory.

- `WIDTH=wasm64 tools/build-app.sh`: a C library for wasm64 built from wasi-libc and compiler-rt
  (`tools/setup-toolchain.sh wasm64`), as wasi-sdk ships none
- Node gives such a module a 64-bit shared memory of up to 16 GiB
- big `VirtualAlloc` regions cost no memory until they are touched
- `lock cmpxchg16b` is lifted for desktop apps, and atomic across threads
