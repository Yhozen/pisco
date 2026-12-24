---
title: Draws whose pixel shader reads more than it is given
---
A pixel shader can read an input that its vertex shader does not give. Direct3D 11 draws it, and we left the draw out, as
WebGPU refuses the pair. Now the input reads as zeros. Seen in the depth pass of a game.
