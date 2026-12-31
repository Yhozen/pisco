---
title: a debug run says how busy the GPU and the threads were
---
For development: `node tools/debug.mjs run --level gpu <image>` keeps, in every sample of the run, how long the GPU and the native
host's threads were busy. `tools/debug-run.mjs` says it for a frame of the part asked for, and how much of the time the GPU
worked: for an app that draws as fast as it can, near all of it means the GPU is what a frame waits for, and far below means
the threads are.

- **Levels** name how much a run records: `run` (the default) and `gpu` are there; `trace` and `capture` are named and not made yet.
- **The meter is the native host's own** (`SW_GPU_LOAD`): the GPU's time from its timestamps at each submission. With
  `SW_GPU_LOAD=2` the run's end names the pipelines the GPU spent most of its time on.
- **On an Apple GPU it has the threads' times only**: Metal gives no timestamps between a submission's commands. A run on a GPU
  that gives them was not made yet.
- **A sample is of the time since the one before**, and the first of the time since the app opened its GPU: its `from` is that
  moment, no longer 0, and its `page` and `cpu` no longer have the app's loading.
- **A step of a kit takes it too**: `"level": "gpu"`.
