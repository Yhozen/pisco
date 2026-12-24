---
title: An sRGB view of a typeless block-compressed texture decodes its colours
---
A Direct3D texture made as BC1, BC2, BC3 or BC7 TYPELESS can be read through a UNORM view and through a UNORM_SRGB one. The
sRGB view read the stored values as they are, and the picture came out too light. Now both views read as Direct3D reads
them. No game we know of is changed by it.
