---
title: A Vulkan shader's table of constants is one constant too
---
What was done for Direct3D 11's shaders is now done for Vulkan's. A shader that looks a value up in a table of
constants copied the whole table for each pixel and each read. It is now one constant of the shader. A test shader with
a table of 256 rows, read twice, took 424 ms for 4 full screens on an M1 and takes 0.07 ms. vkQuake has one such table,
of 3 rows in a vertex shader, so it runs as before; a game with larger tables would not have. A constant row past a
table's end no longer refuses the shader.
