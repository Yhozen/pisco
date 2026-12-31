---
title: SteamWorld Dig, from your own Steam copy
---

SteamWorld Dig (Image & Form, 2013), the Windows version from Steam, starts and plays its first mine: the menu, the
intro, the first dialogues, over the platforms to the pickaxe, and digging. It has a recipe, `steamworld-dig`, that
takes your own installed copy. It runs as on a PC without Steam: nobody is signed in.

It is the first game here that draws with OpenGL 2.1. The 32-bit Windows runtime also has regions, `GetClassInfoA`,
`PostThreadMessageA` and an answer to `CreateNamedPipeA`: no pipe is made.

One line of the first dialogue was compared with the game under Wine, at 1280x720: 95.2 % of the values are within 2 of
255, and what differs more is what moves. The menu's music is the game's file, second by second. Without a graphics
card the page draws 5 to 6 frames a second; on an RTX 5080 Laptop 240, its display's rate. Nobody has played it by
hand. The game's saves were not tried: it writes none in its first mine. It was not tried with a gamepad.
