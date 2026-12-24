---
title: Direct3D 12's draws share their bind groups
---
A Direct3D 12 pipeline with DXBC shaders now gets a layout of the page's own, as Direct3D 11's do: its constant buffers are
in one bind group, and a draw whose constants are at a new place sets offsets instead of making a group. The place may
come from a table, a root view or root constants. Shadow of the Tomb Raider made about 2,300 groups a frame in the village
of its benchmark, for 2,180 draws.
