---
title: A shader's array of constants is a table of the module
---

Some shaders fill an array with constants before they read it, such as the weights of a blur. PISCO's translation filled
the array again for every pixel. It is now a constant of the shader, as the bytecode's own table of constants already was.

Gothic 1 Remake: Nyras Prologue has such a blur, with 198 values, drawn five times a frame over 1024x1024 texels. On an
M1 each pass took 165 to 360 ms and takes 0.7 to 2.4 ms now. A frame in the game's world took 1,011 ms of the graphics
card's time and takes 236 ms or less.

- An array that also takes other values, or is written inside a branch or after it is read, stays a variable.
- The random shaders of `tests/dxbcdiff.sh` now have arrays of both kinds; every value is compared with a reference.
