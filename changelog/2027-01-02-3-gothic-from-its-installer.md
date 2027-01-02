---
title: Gothic 1 Remake from its offline installer
---
The demo of Gothic 1 Remake is built from GOG's offline installer now: the `.exe` and its three `.bin` files, as you download them (`pisco build recipes/gothic-nyras-prologue --input
installer=<the .exe>`, 13 minutes on a new laptop). Before, it asked for the installed folder, and the one GOG Galaxy makes lacks Microsoft's C++ runtime. The recipe had also stopped building
on 2026-12-30, when OpenGL became a library that a 64-bit app has to name.
