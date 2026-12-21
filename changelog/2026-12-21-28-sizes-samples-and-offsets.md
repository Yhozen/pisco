---
title: "Direct3D 11 shaders: the size of a view that is written, sample positions, wide gather offsets"
---
Found with Rise of the Tomb Raider's shaders. `GetDimensions` of an unordered access view was translated as if it asked
the shader resource of the same number: 3 of the exe's compute shaders were refused, and 24 read another texture's
size. `GetSamplePosition`, and `Gather` with an offset that is not a constant from -8 to 7, were refused.
`GetDimensions`' sample count was also given for the components that are zero. A vertex shader without a position (one
that feeds a geometry or hull shader) was translated to WGSL that WebGPU refuses; it now draws nothing.
A draw with a geometry shader is still not drawn; its line in the log now names the shader and the call.
