---
title: a debug run says how busy the GPU and the threads were
---
For development: `node tools/debug.mjs run --level gpu <image>` keeps, in every sample of the run, how long the GPU and the native
host's threads were busy. `tools/debug-run.mjs` says it for a frame, and how much of the time the GPU worked: near all of it, the
GPU is what a frame waits for; far below, the threads are.

- **Levels** name how much a run records: `run` (the default) and `gpu` are there; `trace` and `capture` are named and not made yet.
- **The meter is the native host's own** (`SW_GPU_LOAD`): the GPU's time from its timestamps at each submission. With
  `SW_GPU_LOAD=2` the run's end names the pipelines the GPU spent most of its time on.
- **On a Mac it has the threads' times only**: an Apple GPU gives no timestamps between a submission's commands through Metal.
- **A step of a kit takes it too**: `"level": "gpu"`.
