---
title: A heap block keeps its size when another thread grows one
---
Windows tells a program how large a heap block is (`HeapSize`), so the runtime notes the size each was asked for. When
`HeapReAlloc` moved a block, it gave the old place back first and forgot its note after. Another thread could be given
that place in between, and then it was that thread's note that was lost: `HeapSize` answered a size rounded up. Every
Windows app with more than one thread could meet it, in 32 and 64 bits.

The notes are now locked while a block is moved. `tests/run.sh win32api` has one thread grow blocks while two others
take some of the same size: several hundred wrong sizes in every run before, none after.
