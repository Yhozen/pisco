---
title: "A clear of the stencil alone leaves the depth as it is"
---
Direct3D 11 and 12 clear a depth-stencil texture's depth, its stencil or both. The back end holds a clear for the
next pass that draws into the texture. When something else has to run first (a copy, a dispatch), it ran the clear as
a pass of its own, and that pass cleared both halves: the depth to 1 when only the stencil was asked for, the stencil
to 0 when only the depth was. The half that is not asked for is now loaded, as in a pass with draws. In the first
level of Rise of the Tomb Raider the ambient light's pass read such a depth: all of it was 1, and the light on the
snow followed the 16-pixel tiles of the light lists.
