---
title: "Direct3D 11's typed buffers are read and written by their view's format"
---
A Direct3D 11 shader reads a typed buffer (`Buffer<float>`, `RWBuffer<uint4>`) through a view, and the view says what
an element is. The page read four words an element, and wrote one, whatever the view said. Rise of the Tomb Raider
writes the lights of each tile through a view of `R10G10B10A2_UINT`, three light numbers and how many there are. Only
the first number was kept, so its menu's room had no lamp.

- **A view's format, first element and count** reach the shader as an override of its pipeline
  ([docs/spec/shaders.md](https://github.com/Yhozen/pisco/blob/main/docs/spec/shaders.md#typed-buffers)). 43 formats are read. Those of 4 bytes an element
  and more are written. Reading or writing past the view's end does what Direct3D says.
- **Not done**: stores to elements of 1 and 2 bytes. The log says so once for a shader and a format.
- **`tests/run.sh d3d11typed d3d11typedgfx`**: a program of our own reads 35 formats and writes 23 through views that
  begin at the third element, and compares each with what it works out by itself.
