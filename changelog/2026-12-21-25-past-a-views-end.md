---
title: "Direct3D 11 shaders that write past a buffer's end"
---
Direct3D drops a store past the end of a view. WebGPU's language lets a browser take another
word of the view, and Chrome takes the last one: a store there overwrote real data. A structured buffer's index of
2^31 or more could even come round to the first structures.

- **Stores and atomics** on raw and structured buffers, and on textures with atomics, are now tested against the
  view's size and dropped past it. A load there still gives the last word.
- **An empty slot stays empty.** What a shader stored with no view bound was seen by shaders that read an empty slot.
- **A texture with atomics**, read back, gives its texel in the first component only; it was in all four.
- BioShock Remastered's 18,460 shaders keep the same bytes: none has such a buffer.
