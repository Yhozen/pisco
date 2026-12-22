---
title: Faces move in Rise of the Tomb Raider
---
Nobody's mouth moved there. The game's compute shader adds up a face's shapes each frame, and the vertex shader reads
the sum by the vertex's number. In Direct3D that number leaves out where in the vertex buffer a draw starts; in WebGPU
it counts it, and PISCO passed WebGPU's on. So every vertex read the wrong place, mostly one that holds zeros: in two
frames, none of the 75,048 vertices looked at read its own. A Direct3D draw whose vertex shader reads its vertex's or
instance's number now starts at 0, with its vertex buffers bound from where the draw starts.
