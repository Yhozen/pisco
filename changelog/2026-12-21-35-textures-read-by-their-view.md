---
title: "Textures are read in the format of their view"
---
Direct3D 11 lets a program write a texture in one format and read the same bits in another. The browser has no such views,
and the page read the texture in its own format without a word: 16-bit floats where the program meant fractions, and a
wrong picture. Rise of the Tomb Raider reads the marks in its snow so, as `R16G16_UNORM`; now they appear.

- **A view of another format of the same size** is read through a copy with the same bits, made again when the texture was
  written since ([docs/spec/shaders.md](https://github.com/Yhozen/pisco/blob/main/docs/spec/shaders.md#storage-textures)).
- **A filter on 16-bit normalized formats**, and **a depth buffer's stencil**, are read through copies as well.
- **A pair of formats without a copy** is named once in the log. The page's log counts the copies and their bytes a frame.
- **`tests/run.sh d3d11views d3d11viewsgfx`** reads nine views of four textures by loads and by a filter, and compares each
  texel.
