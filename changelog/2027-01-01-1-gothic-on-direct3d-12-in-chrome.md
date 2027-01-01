---
title: Gothic 1 Remake on Direct3D 12, in Chrome
---
The demo of Gothic 1 Remake can now be played in Chrome the way the game itself prefers: on Direct3D 12, with Unreal Engine's Nanite, Lumen and virtual shadow
maps. Direct3D 11 stays how it starts; PISCO Play has a second button, "Play with Direct3D 12".

- **The picture** in the first camp is 3 to 11 % a cell from the real game's in all views that lined up but one, which was 10 % too bright; two recordings of the real game were 10 % apart.
- **The speed** on an RTX 5080 laptop at 2560x1600: 20 to 21 frames a second at "Gothic", 24 at "High", 9 at "Alkimia Overdose", in Chrome 161. We wanted half
  of the real game's 45, and are 2 short. On the native host it is 28.
- **What it needs:** a recent Chrome. Where the graphics card lacks a 64-bit atomic, the engine draws without Nanite, at 28 frames a second here.
- **For other apps:** the page translates Direct3D 12 shaders by itself; a recipe can name more than one way to start (`run.starts`); and a page with many compute
  shaders holds less memory.
- **Not tried:** the finished package, which needs the shop's installer, and anything after the first quest.
