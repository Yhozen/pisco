---
title: "docs/vkquake.md: the frame rate's changes in a table, and what measured the same"
---
- The "Next" item on vkQuake's frame rate in Chrome lists each change with its frames a second before and after
  (256.5 at first, 664.9 to 691.1 now). It then lists what measured the same, so that nobody tries it again: a
  batch compare, an unrolled compare loop, one compare a submit, decoding without views, and the compare on a worker.
  Each took work off the page's main thread (the compare is 0.156 ms of about 1.4 a frame). Also a memory type that
  is not coherent (vkQuake then flushed all 5 MB of its mapped memory every frame: 555 against about 670), Chrome
  without its baseline wasm compiler, a wasm64 build, and one or three frames in flight instead of two (three:
  about 573 against 685).
- The limit now: the page's main thread runs tasks 90 % of the time and the GPU process's 60 %, and less work on the
  first did not raise the frame rate. Next to try: fewer WebGPU calls a frame.
