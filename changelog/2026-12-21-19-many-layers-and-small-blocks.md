---
title: "Direct3D 11 in the page: arrays of more than 256 layers, and copies of the smallest compressed levels"
---
Two limits of WebGPU that a Direct3D 11 game of 2016 meets as it draws its menu. Each left a texture or a frame's
commands invalid.

- **Array layers**: the page asks the device for as many layers as the adapter has (2,048 on an M1). WebGPU gives 256
  unless asked. Rise of the Tomb Raider keeps its reflections in an array of 1,020. An adapter with fewer layers than
  a game asks for still refuses the texture, and what is drawn with it is lost.
- **Copies of small levels**: a level of 2 x 2 or 1 x 1 of a block-compressed texture is copied as the whole block it
  is stored in, one level at a time or all at once.
- **`tests/run.sh d3d11formats d3d11formatsgfx`** read four layers of an array of 1,020, and the four levels of a
  copied texture of 8 x 8, each a colour of its own.
