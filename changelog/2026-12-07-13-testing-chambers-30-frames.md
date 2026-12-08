---
title: Testing Chambers at 30 frames a second
---
ezEngine's Testing Chambers went from 17 to 30 frames a second in Chrome on an Apple M1, after three fixes found
with Chrome traces. `Present` no longer waits a whole period after a frame that came late. A Direct3D 11 buffer the
app cannot read is no longer read back from the GPU after each batch of draws. And a call from one lifted DLL into
another now names its function, where it searched every lifted function by address (ezEngine is 41 DLLs: 123,244
such calls). `tools/run-chrome.mjs` records a trace with `TRACE=<file>`, and `tools/trace-top.mjs` sums it by
thread and function.
