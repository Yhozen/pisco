---
title: Shaders translated into the image
---
A recipe can now name the places in the app's files that hold compiled shaders. `pisco build` translates them to
WGSL and puts them in the image's `shaders` layer, beside the app's exe. ezEngine's MeshRenderSample is the first:
its 183 Direct3D 11 shaders are in its image.

- `[shaders] translate = [...]` in a recipe (docs/spec/recipe.md#shaders)
- the result is cached by the files' and the tools' digests; a place that matches no file is an error
