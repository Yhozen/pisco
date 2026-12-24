---
title: Fewer things left out of a frame
---
Some games hand a shader whole numbers where it expects fractions, or the other way round, and Windows passes the bits
on. The browser refused those draws. They are now drawn. So are draws into many pictures at once, and compressed textures
with depth (fog and smoke use them) can be loaded where the graphics card allows it.
