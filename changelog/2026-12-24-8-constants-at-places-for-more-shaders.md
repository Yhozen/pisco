---
title: Fewer objects for draws with many constant buffers
---
A draw that finds its constants at a new place needs no new object for them. That held for shaders with up to 10 constant
buffers on an M1. It now holds for up to 18, and for compute shaders. Shadow of the Tomb Raider made 224 bind groups a
frame instead of 906. Its frame rate hardly changed at that view (29.8 and 30.3 a second): the GPU is the limit there.
