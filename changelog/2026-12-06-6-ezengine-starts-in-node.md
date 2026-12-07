---
title: ezEngine's MeshRenderSample starts in Node
---
MeshRenderSample, 4.7 million instructions lifted from its exe and 17 DLLs, runs in Node in strict mode through
Tracy's start and ezFoundation's first lines. It stops where a Dev build reserves all the address space below
4 GiB, so that everything it allocates afterwards lies above it: a wasm32 build has nothing there. The next build
is wasm64.

- the 64-bit runtime gets a desktop: one monitor, the system's metrics, the cursor, the user's name and folders,
  and the features this machine lacks answered as Windows answers when they are not there
- winsock, winmm and the locale's functions are shared by the 32- and 64-bit runtimes (`rt/windows/`), at each
  one's widths
- a Windows app from an image knows its exe's path (`SW_EXE`), so ezEngine finds its data from it
- the virtual CPU reports an invariant time stamp counter, which Tracy requires
- a build stopped halfway (clang killed when memory ran out) keeps what it compiled: the next one compiles the rest,
  not all 40 minutes again
