---
title: Geometry shaders that make triangles
---

WebGPU has no geometry shaders. PISCO drew two kinds of Direct3D's without them: one that makes a strip of each point, and one
that passes a triangle on. It now draws any that makes triangle strips of points, lines or triangles, with calculations,
loops, cuts and instances of its own. The vertex and the geometry shader become one vertex shader, which reads the app's
vertices and indices itself and is called for each corner of each triangle.

Gothic 1 Remake: Nyras Prologue has two such shaders. One copies a rectangle to the six faces of a cube, the other cuts
the scene's meshes into the slices of its fog. Their draws, 226 and 948 in a minute, were left out.

- Lists and strips, indexed, instanced and indirect draws work. An indexed strip of more than 1,024 indices, or drawn
  indirectly, is left out, and the log says so.
- A number that a geometry shader gives a primitive (`SV_PrimitiveID`) reaches the pixel shader. Without a geometry shader it
  still reads 0 there. An image built before has to be built again for it.
- Geometry shaders that make points or lines, or that take a primitive's neighbours, are still left out.
