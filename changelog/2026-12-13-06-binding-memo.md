---
title: "WebGPU: a draw's binding is taken again when its descriptor words are the same"
---
- `web/gpu/backend.js` bindGroups: where each binding's root argument sits in a root signature is worked out once a
  pipeline and root signature (`locate`; `resolve` scanned the parameters for each binding of each draw). A binding's
  resource (a buffer range, a texture view, a sampler) is taken again from the pipeline's draw before when it came
  from the same root signature, the same root view or the same 8 descriptor words (read from guest memory at the
  table, wherever the table is: a set with dynamic offsets is copied at each bind), and no resource was made,
  destroyed or renamed since (`resEpoch`; `explicit.js` says its renames). What working it out did that a draw must
  do again (the uploads and read backs it asks for, a title's texture brought up to date) is recorded and done
  again. Root constants and bindings that copy a depth texture or a buffer from guest memory are worked out each
  time. The gpu stats line counts them (`bindings`: again, worked).
- vkQuake, `GPU=host` on an M1, frames 600 to 4,200: 2.36 million of 3.24 million bindings taken again. Interleaved
  at load 4: 655.2, 648.5, 647.0 frames a second before, 664.9, 666.5, 691.1 after. Its 40 shots of one a second
  differ from main's by at most 2 pixels of 2 levels, as two runs of one build do; `tests/gfx/vulkan.sh` (oracle,
  Node, Chrome) passes. A review from three sides (what decides a resource, the side effects, the epoch) found
  nothing.
