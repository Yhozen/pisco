---
title: A cleared buffer keeps its clear when a part of it is written next
---
A Direct3D 11 program that cleared a buffer with `ClearUnorderedAccessView` and then wrote a part of it with
`UpdateSubresource`, before the clear had run, lost the clear: the other bytes were the ones from before. Now the write
waits for the clear. No game is known to do it; a program of our own does (`tests/run.sh d3d11cbsgfx`).
