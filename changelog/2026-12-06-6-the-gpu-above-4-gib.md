---
title: Direct3D above 4 GiB
---
An app built for a 64-bit memory can now draw with its buffers, textures and fences above 4 GiB, where ezEngine's
development build puts all of them. The GPU ring carried three of its addresses in 32 bits, and the back ends read
memory with 32-bit offsets; in Chrome such an app drew nothing. The six Direct3D 11 fixtures and a Direct3D 12 one,
built that way, now print and draw in Node and Chrome what they do under Wine, as their 32-bit builds do.

- `tests/run.sh d3d11w64` checks it: every buffer of the fixtures is above 4 GiB
- 32-bit builds read the ring as before
