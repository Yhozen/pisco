---
title: Shaders translated at run time
---
A Direct3D 11 app that compiles a shader while it runs (`D3DCompile`) gets DXBC that no image has WGSL for. The GPU
back end now translates it itself, from the bytes the pipeline state already carries, in the page and in Node. A
fixture drawn with three of ezEngine's shaders gives the same frame, byte for byte, as with their WGSL made ahead of
time; in Chrome the three took 3.3, 0.3 and 0.4 ms.

- the DXBC translator is `web/gpu/dxbc2wgsl.js`, plain JavaScript; `tools/shader-prep.mjs` writes the same bytes as before
- the back end says `gpu: shader <digest> translated at run time (<ms> ms)` once a shader
- `tests/run.sh rtshaders`, when ezEngine's release zip is on the machine; no Wine needed
