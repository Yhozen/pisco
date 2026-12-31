---
title: Backward x86 string copies preserve the order of overlapping writes
---
In the December 31 nightly, a 32-bit `rep movsd` copied two dwords backward with overlapping source and
destination. LLVM moved both loads ahead of the stores. The backward Wasm copy now runs in order, so the
second load sees the bytes already written by the first store. [Nightly issue](https://github.com/Yhozen/pisco/issues/706)
