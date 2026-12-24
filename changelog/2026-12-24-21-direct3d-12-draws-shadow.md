---
title: Direct3D 12 draws Shadow of the Tomb Raider
---
The game's second renderer, on Direct3D 12, shows its picture in Chrome: the logos, the menu and the whole of the game's
benchmark. Its first runs there skipped 1.17 million draws in 100 s, and 15,936 WebGPU errors took whole command lists with
them. Now nine minutes with the benchmark have 21.4 million draws, none skipped, and no error. What was missing is Direct3D
12's rules for views:

- A structured or raw buffer's view may start at any element. WebGPU binds a buffer from a multiple of 256 bytes, so the
  page draws these pipelines with a form of the shader that is told where its view starts. What is written past a view's
  end does not reach the data beside it.
- A view of no resource reads as zeros and drops what is written, a texture to be written included.
- A dispatch may write one buffer through two views side by side.
- A draw may read the levels of a texture above the one it draws into.
- A clear with rectangles clears those parts. It cleared nothing.

The page now says which binding a skipped draw lacked, and why, once for a shader and register.
