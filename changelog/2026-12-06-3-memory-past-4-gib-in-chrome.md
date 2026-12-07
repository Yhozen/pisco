---
title: Memory past 4 GiB, in Chrome
---
A 64-bit Windows app built as wasm64 now runs in the browser too, with more than 4 GiB of memory. Our test program
prints in headless Chrome at 4.1 and 8 GiB what it prints in Node and under Wine, and checks itself at 12 GiB.

- the page gives a wasm64 app a 64-bit shared memory, of the app's maximum or less if the browser refuses it
- its threads take 64-bit pointers
- `tests/run.sh memory64` runs the Chrome part when Chrome is there
