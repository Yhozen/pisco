---
title: OpenGL for 64-bit programs
---
The 64-bit Windows runtime has an OpenGL of its own, 2.1 as a program with GLSL shaders uses it: shaders are translated to
WGSL when a program is linked, and textures with their mipmaps, framebuffer objects and buffer objects draw through WebGPU. An OpenGL
program of our own reads back every pixel OpenGL's rules give, in Chrome.

It was made for a game on SDL2, and what SDL2 asks of 64-bit Windows at its start is there too: a window has a device context of
its own with a pixel format, and WASAPI takes a stream at 44.1 kHz.
