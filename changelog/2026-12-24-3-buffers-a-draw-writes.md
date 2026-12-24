---
title: Buffers a draw writes and the next one reads
---
Some games let one draw write a list of numbers and the next draw use it. The browser refuses the two together, and with
them everything else of that part of the frame. They are now kept apart, and both are drawn.
