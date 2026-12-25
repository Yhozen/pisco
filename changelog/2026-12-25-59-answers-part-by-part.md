---
title: An answer asked early in a long frame comes when its part has run
---

Direct3D 11's occlusion counts, and the bytes of buffers a game copies to and reads back, are written to the game's
memory while the page reads on. The page sends a long list of commands to the graphics card in parts. But the game was
told of an answer only when the whole list had run, so a count asked in a frame's first part came with the frame's last.
And a list that had copied to a buffer the game reads was sent in one piece from there on.

Now the word of the ring that says how far the answers are written (`GPU_H_SETTLED`) may stand inside the list being
read, after each part. The runtime asks for a query by the place of its `End` in the list, and for a `Map` that only reads
by the place of the last copy into the buffer. A list is sent in parts after such a copy too. A page from before keeps the
word at the ends of lists, and a module from before asks only for those: both answer as before.

Gothic 1 Remake: Nyras Prologue waits for last frame's 880 counts before it draws the next frame, and the graphics card
stood idle for a third of each frame. At 1280x720 and medium settings on an M1, at its first camp: 16.0 frames a second
before and 19.7 after; with the view turned, 15.7 and 18.5.
