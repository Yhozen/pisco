---
title: Inputs interpolated as the pixel shader says
---

In Direct3D only the pixel shader says how its inputs are interpolated. WebGPU wants the vertex shader to say the same,
and refused the pipeline where a pixel shader had an input that is not in perspective, or read at the centroid. About 25
of Unreal Engine 5's pipelines in Gothic 1 Remake: Nyras Prologue went missing this way, and their draws with them. The
vertex shader is now made again with the pixel shader's ways.

A vertex shader with more outputs than WebGPU passes on is drawn with too: the outputs that the pixel shader does not
read are left out, and the device is asked for as many as the adapter has.
