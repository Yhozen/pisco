---
title: Direct3D 11's compute shaders
---
Compute shaders run in the browser now, for Direct3D 11 and Direct3D 12 alike: the back end runs each dispatch in a
compute pass of its own. Structured buffers and unordered access views are bound from descriptor tables, not only
as root views. Our compute fixture prints the same 64 numbers in headless Chrome as under Wine.

- `rt/windows-x64/d3d11.c`: `Dispatch`, `DispatchIndirect`, buffer views with their element size
- `web/gpu/backend.js`: `L_DISPATCH`; buffer views in tables
- `tests/run.sh d3d11`: the compute fixture in Node and in Chrome
