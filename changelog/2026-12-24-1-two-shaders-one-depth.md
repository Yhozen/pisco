---
title: Two shaders place a vertex at the same depth
---
Some games lay the depth of a scene down first and then draw only where the depth is equal, with another vertex shader.
Direct3D gives both shaders the same bits. On a Mac, WebGPU did not always: in Shadow of the Tomb Raider, not playable
yet, black triangles stood on every figure's clothes. The products a position is worked out from are now rounded as
Direct3D rounds them. In a test program of our own, 915 of 65,536 pixels were missing before for a pair of shaders, and
none are now.
