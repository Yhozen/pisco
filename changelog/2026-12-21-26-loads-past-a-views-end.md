---
title: "Direct3D 11 shaders that read past a buffer's end"
---
A load past the end of a raw or structured buffer, and of a texture with atomics, now gives 0, as in Direct3D. Chrome
gave the view's last word. Each load has one test against the view's size, which a shader reads once.
