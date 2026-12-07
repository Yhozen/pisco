---
title: Direct3D 11 on the Windows x64 runtime
---
`d3d11.dll` is ours now: the device, the immediate context, buffers, textures, views, states, shaders and draws.
It writes the same GPU records as Direct3D 12, so the browser's back end draws both the same way. A swap chain
can be made on a Direct3D 11 device, as ezEngine makes it. Three of our Direct3D 11 fixtures draw in headless
Chrome within two levels of Wine's pictures, but for a few edge pixels where the two rasterizers round
differently. Compute shaders are not run yet.

- `rt/windows-x64/d3d11.c`, its vtables from mingw-w64's headers (`tools/gen-d3d11-layout.py`)
- `web/gpu/backend.js`: the vertex and the pixel shader may bind different resources to the same register
- `tests/run.sh d3d11`: the fixtures lifted, run strict in Node, and played in Chrome against Wine's pictures
