---
title: vkQuake's doors are there
---
vkQuake drew none of its doors, lifts and moving walls: one looked straight through them. A shader read the number of a
moved part 20 bytes too early, where the fog's colour is. 10 of vkQuake's 77 shaders had such a place in their
constants, and each now reads the right bytes.

- Found by playing the same recorded demos in pisco and in the real vkQuake on Windows, and comparing 60 pictures of each.
- Any Vulkan program whose shaders leave out constants they do not use can have had this.
