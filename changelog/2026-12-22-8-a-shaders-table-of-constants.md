---
title: Rise of the Tomb Raider's ice pillar runs at 37 frames a second, not 13
---
A Direct3D 11 shader can carry a table of constants. The page wrote it as memory of each pixel, and the GPU filled it
again for every one: a table of 256 rows took 33 ms for 4 full screens on an M1. It is now one constant of the shader.
In Rise of the Tomb Raider one draw of the light took 42 of a frame's 77 ms where the climb reaches the ice pillar; it
takes under 1 ms, the frame 27. The picture is the same to the bit. A row past a table's end now reads zeros, as in
Direct3D, and a table may have all of its 4,096 rows.
