---
title: A Direct3D 12 fence waits for what is read back, not the page
---
A list that copied something to a read back heap held the page until the GPU had finished, and the page prepared nothing
of the next frame meanwhile. Shadow of the Tomb Raider does so once a frame: the page was idle 53 % of the time in the
village of its benchmark, at 15 frames a second. The page reads on now, and the fence after the list waits for the bytes.

With this and the bind groups the game's benchmark went from 16 to 24 frames a second on average (Direct3D 11: 23, with the
same build).
