---
title: "A frame captured and drawn again"
---
Some frames of an app can now be captured and drawn again without the app, to measure what they cost the GPU back
ends and to look at them.

- **The capture.** `SW_GPU_CAPTURE=<folder under out/>` writes what the GPU ring carried for those frames
  (`SW_GPU_CAPTURE_FROM`, `SW_GPU_CAPTURE_FRAMES`), with the bytes of the app's memory each record read. Before the
  frames it keeps only what makes and fills objects. Node's host and the page both write one.
- **The replay.** `node tools/gpu-replay.mjs <capture>` hands the records to the null back end in Node; with `--chrome`
  to the page's, on a software GPU or (`GPU=host`) the machine's. For each frame it says the time, the bytes sent to
  the GPU, the pipelines made and the draws, and the page saves the last frame.
- **Checked on programs of our own**: three frames of each, replayed in Chrome, give the live run's picture byte for
  byte, on a software GPU and an Apple M1's; in Node the replayed frames' trace is the live run's, line for line.
- **A capture holds the app's data.** It is written only under `out/` and is never committed or shared.
