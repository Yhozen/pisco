---
title: "Direct3D 11: draws of patches are left out, and counted"
---
A draw of a list of patches is for a hull and a domain shader, which WebGPU does not have. It went to WebGPU as a list
of triangles, with a vertex shader that was never meant to stand before the pixel shader: most such pipelines were
refused, and one that was not would have drawn the control points. It is now left out. The log names its vertex shader
and the call, and the statistics count such draws by themselves (`patches: WebGPU has no tessellation`).
