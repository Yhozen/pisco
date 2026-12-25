---
title: Draws without a target
---

Some games draw into no picture at all: the shader writes its results into buffers and textures, such as the cells of a
volume. The browser has no such draw, and PISCO left them out. They now run, in a pass with a small picture that nothing
is written to and that is not kept. Gothic 1 Remake: Nyras Prologue has 18 a frame.

- A draw that reads the picture it draws into made the browser refuse a whole part of the frame. It now reads zeros there,
  as with Direct3D 11. Another level or layer of the same texture reads what is in it.
- A texture that one draw's shader writes can be read by the next draw into the same picture, and draws that blend by hand
  in a texture come in order.
- A shader that writes a depth is drawn without a depth buffer too. A draw over more pixels than the browser has is left
  out alone, not with all that was sent beside it.
