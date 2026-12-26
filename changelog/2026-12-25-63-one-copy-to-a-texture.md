---
title: Large buffers read through a texture are copied once, not twice
---

A browser on a Mac lets a shader read ten buffers. A shader that reads more gets some of them through a texture, which the
page fills with a copy of the buffer each time its bytes changed. That copy was made twice: into a buffer with zeros after
the end, then into the texture. Gothic 1 Remake: Nyras Prologue makes about twelve of them a frame, some of 11 MB.

Whole rows of the texture, 65,536 bytes each, now go there straight from the game's buffer. Only the part of a row at the
end takes the way through the other buffer. A part of a buffer that does not begin at a multiple of 16 bytes is still copied
twice, as WebGPU takes no other place to begin.

Measured with a program of our own that changes a buffer of 11 MB twelve times a frame and reads it each time, on an M1 with
Chrome: 3.5 to 4.9 ms a frame on the GPU instead of 7.9 to 8.1 (three runs each). `tests/gfx/d3d11-draws.sh` reads five
such views after the program and the GPU wrote them, and counts the bytes that go straight.
