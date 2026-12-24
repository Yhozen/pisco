---
title: Geometry shaders that make a strip of each point
---
WebGPU has no geometry shaders, and PISCO left out every Direct3D 11 draw that used one. Rise of the Tomb Raider draws
its grass so: the game sends points, and a shader makes a blade of 4 to 18 vertices of each. Such a geometry shader is
now one shader with the vertex shader before it, and WebGPU calls that for each vertex a blade may have. All 66 geometry
shaders of the game's program are of this kind and translate; a test program draws with such shaders as Direct3D does.
The game itself has not been run with them yet. Other kinds are still left out, and the log names them.
