---
title: ezEngine's first frame
---
MeshRenderSample, ezEngine's first sample, draws in headless Chrome: its checkered torus and blue sphere, turning,
as under Wine. It is a 64-bit memory image of 106.7 MB of wasm, built in about 25 minutes. The sample's own two
shaders are not in the release's cache, so Microsoft's `d3dcompiler_47.dll` is lifted with it, with the CryptoAPI
hashes and a few kernel32 functions it imports; the page translates what it compiles. Two bugs it found: a
Direct3D 11 fence ended on an empty batch never completed, and an sRGB back buffer was shown too dark.
