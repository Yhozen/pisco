---
title: A bind group WebGPU refuses costs its own draws, no longer the frame, and the log names it
---
A group of bindings that WebGPU refuses made the whole list of commands invalid, each frame, and the message did not say
which draw was at fault. The log now names its shaders and what each slot held, once, and the draws that use it are left
out and counted. The first list with such a group is still lost: WebGPU answers only after it was sent.
