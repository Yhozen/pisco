---
title: Testing Chambers draws in Chrome
---
ezEngine's Testing Chambers runs its main loop in Node with nothing it imports left unanswered, and draws its first
room in Chrome on a Mac's GPU (an Apple M1, Metal): the sky, the shadows, the weapon and the text, at 17 frames a
second; its session's player walks down the corridor. Asteroids has 60 frames a second there. Two fixes to the GPU
back end got it there: a buffer the GPU wrote is read back once a segment, not once for each draw it was bound in,
and a compute shader's storage texture takes the format of the view bound to it (one channel of 8 bits, with
WebGPU's `texture-formats-tier1`). `tools/run-chrome.mjs` takes `GPU=host` for the machine's own GPU, and the
wasm64 sysroot builds on macOS.
