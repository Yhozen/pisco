---
title: Three small Windows calls that were missing
---
`CharLowerW`, `VerifyVersionInfoA` and `_mbspbrk` answered 0 whatever they were asked. They now do what Microsoft documents,
in 32-bit and 64-bit programs. The first brought `CharUpperW` and the two forms for a buffer with it.
`CharLowerW` and `CharUpperW` change the letters of ASCII and Latin-1 only: Greek, Cyrillic and Polish ones stay as they
are.
`VerifyVersionInfoA` is one comparison with `VerifyVersionInfoW`, so the two cannot disagree. Shadow of the Tomb Raider
calls all three at its start. It ran without them, and nothing in its play changes.
