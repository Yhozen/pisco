---
title: A recipe's options for LLVM
---
With `main`'s lifter ezEngine's build took 8 times longer. Nine tenths of clang's time was one pass, GVN, looking for
the store each load depends on. A recipe's `[hints.pisco] opt` now takes LLVM's own options after clang's level
(`-mllvm -<name>=<value>`, nothing else), and the three ezEngine recipes turn that search off: one of their files
compiles in 37 s for 386 s. It is not the default: Stockfish so built is ready in 459 s for 1,320 s and runs its
`bench` 5.3 % slower.
