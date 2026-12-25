---
title: Shaders that choose a slice to draw into
---
A Direct3D 11 vertex shader can now choose which slice of a volume, an array or a cube it draws into. Unreal Engine 5 fills its
volumes of light and its colour table that way. WebGPU cannot do it, so such a draw is made once for each slice, and
draws that follow each other share the passes. Geometry
shaders that only pass a triangle on are drawn too. A target's view made without a description now has every slice, and
a view asked for its description names its slices. Tested with a program of our own, not yet with a game.
