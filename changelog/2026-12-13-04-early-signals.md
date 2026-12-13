---
title: "WebGPU: a fence is signalled once the page has handled the work before it"
---
- `web/gpu/backend.js` GPU_R_SIGNAL: a fence or semaphore value is written once the records before it are handled,
  not after `onSubmittedWorkDone`. What the app can see of the work is in guest memory by then (read backs, memory
  operations and copies to guest memory finish inside execute; the GPU reads no guest memory later; a destroyed
  resource waits for the GPU anyway). The app's thread records its next frame while the page handles this one:
  vkQuake's render thread was in `vkWaitForFences` 83 % of the time and the page's main thread idle 23 %; after, the
  page's main thread is idle 7 %.
- At most 8 such signals wait for their work on the GPU; past that a signal waits for the GPU, so an app pacing
  itself by fences cannot queue more. All writes stay in the ring's order: once one waits, those after it wait
  behind it. (A first version kept the order per fence only; a review found that vkDeviceWaitIdle could then return
  before an earlier fence read as signalled, and a fence freed after it get its write late. A model of the logic in
  Node, 500 random runs of signals and GPU progress: 41 out of order with that version, none with this one.)
- vkQuake, `GPU=host` on an M1, frames 600 to 4,200, interleaved at load 4: 493.5, 481.5, 479.4 frames a second
  before, 597.9, 596.2, 602.6 after; about 2,770 signals of a run early. Read backs and WebGPU errors 0. Its 40 shots
  of one a second differ from main's by at most 3 pixels of 2 levels, as two runs of one build do;
  `tests/gfx/vulkan.sh` (oracle, Node, Chrome) passes. Direct3D 12's fences go through the same record; its fixtures
  were not run here.
