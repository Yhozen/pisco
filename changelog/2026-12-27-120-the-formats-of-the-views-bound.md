---
title: The formats of the views bound, not worked out at each draw
---

A pipeline is made for the formats of the typed buffers its shaders read, so the page asks for them at every draw. It
searched the root signature and copied each descriptor out of guest memory each time. Now it remembers where a binding is
and what it said last, reads the descriptor's words where they are, and works out only what differs.

A test compares 40,000 draws with answers worked out from nothing: between the draws views, tables and root signatures
change, and resources are destroyed and made again with an id that was used. Another draws 480 times from a buffer
made just before, in four formats. A third draws with a shader that has no uniform buffer left, so that where a view
begins and ends is part of the pipeline too. The tests also count what is worked out. The page says that count at the
end of a run: `gpu view formats:`.

It is a small saving. In Gothic 1 Remake's demo a question took 1.2 to 1.3 us and takes 0.5, about 0.4 ms of an ordinary
frame (an M1). A walk there is no smoother: twelve by turns show no difference.
