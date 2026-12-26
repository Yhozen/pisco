---
title: A depth pass whose vertex shader reads buffers no longer stops the page
---

A game may draw depth with no pixel shader while a colour target is bound. When the vertex shader of such a draw read a
buffer or a texture, the page stopped with an exception at the first one, and the game stood still. The back end's
stand-in for the missing pixel shader had no list of what it reads, and since depth textures are read without a copy
every stage of a pipeline is asked for that list.

Gothic 1 Remake: Nyras Prologue drew such a mesh once in about thirty runs through its first camp. A game that keeps the
bones of its characters in buffers and draws their depth first does it every frame.

The stand-in has an empty list now. `tests/gfx/d3d11-draws.sh` draws the case: without the fix its page stops at the
draw, with it the 44 lines are what Direct3D 11 draws.
