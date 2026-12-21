---
title: "A pixel shader writes a texture in its view's format"
---
A pixel shader of Direct3D 11 can write a texture (`RWTexture2D<float4>`). The shader does not name the texture's format,
the view does, and WebGPU's shader must. The page put the view's format into compute shaders only. A pixel shader kept the
format its translation had guessed, WebGPU refused the draw's bindings, and every command of the same list was lost with
it. Rise of the Tomb Raider's hair does this twice a frame.

- **The view's format** is now put into a pixel shader too
  ([docs/spec/shaders.md](https://github.com/Yhozen/pisco/blob/main/docs/spec/shaders.md#storage-textures)).
- **A format the device cannot store into**: the draw is left out, and the log's count of skipped draws names both formats.
- **`tests/run.sh d3d11views d3d11viewsgfx`**: a program of our own writes five formats from a pixel shader and compares
  each texel. A second start makes the recorded pipelines ahead of their draws.
