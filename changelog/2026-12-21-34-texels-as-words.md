---
title: "Compute shaders add to texels and store integers into any 4-byte texture"
---
Two things a Direct3D 11 compute shader does with a texture have no counterpart in the browser's shaders. It adds to a
texel atomically (`InterlockedAdd` on a `RWTexture2D`), and it stores 32-bit integers through an `R32_UINT` view of a
texture of another format, `R16G16_TYPELESS` for one. The first made no dispatch, the second a wrong or refused one. Rise
of the Tomb Raider does both, for the marks left in its snow.

- **The texels are now a buffer of words** for such a shader. The page copies the texture there before the dispatch, when
  it was written since, and back after it
  ([docs/spec/shaders.md](https://github.com/Yhozen/pisco/blob/main/docs/spec/shaders.md#storage-textures)). The page's log
  counts the copies and their bytes a frame.
- **What a shader writes into a texture is counted as a write**, so a copy of that texture in another format is made again.
- **Not done**: textures of more or fewer than 4 bytes a texel, and draws. The log's count of what was skipped names them.
- **`tests/run.sh d3d11views d3d11viewsgfx`** compares every texel, for four formats, a level and a slice of an array.
