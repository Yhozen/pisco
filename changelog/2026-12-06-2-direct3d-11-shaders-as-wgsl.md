---
title: Direct3D 11's shaders as WGSL
---
Direct3D 11 games ship their shaders compiled, as DXBC bytecode (shader models 4.0 to 5.0). A translator of our own
now turns it into WGSL for WebGPU, ahead of time, beside the one for shader model 6. Of the 234 shaders in ezEngine's
release (185 different ones), 183 translate, are valid in naga and become pipelines in Chrome; the other two are
geometry shaders, a stage WebGPU does not have.

- `tools/shader-prep.mjs` reads DXBC containers as well as DXIL ones (`tools/dxbc-wgsl/dxbc2wgsl.mjs`)
- a compute shader of ours, 67 results of arithmetic, conversions, atomics and texture reads, gives in Chrome what
  Direct3D 11 gives under Wine, word for word
- vkd3d-shader to SPIR-V, then naga, was measured first: naga refused 173 of 240 of its modules, for nine reasons
- `tests/run.sh dxbc`, when the release's zip is on the machine
