---
title: The page's log names a draw that is left out because it has no render target
---
WebGPU draws only into a colour target or a depth buffer. A Direct3D draw with neither is left out. The log now names its
shaders once, and says whether its pixel shader writes buffers or textures and whether a query counts it: those two would
be missed.
