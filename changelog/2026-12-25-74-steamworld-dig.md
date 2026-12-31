---
title: SteamWorld Dig, from your own Steam copy
video: steamworld-dig-video-2026-12-31
---

SteamWorld Dig (Image & Form, 2013), the Windows version from Steam, starts and plays its first mine: the menu, the
intro, the first dialogues, over the platforms to the pickaxe, and digging. It has a recipe, `steamworld-dig`, that
takes your own installed copy. It runs as on a PC without Steam: nobody is signed in.

It draws with OpenGL 2.1. The 32-bit Windows runtime also has regions, `GetClassInfoA`,
`PostThreadMessageA` and an answer to `CreateNamedPipeA`: no pipe is made.

One line of the first dialogue was compared with the game under Wine, at 1280x720: 95.2 % of the values are within 2 of
255, and what differs more is what moves. The menu's music is the game's file, second by second. Without a graphics
card the page draws 5 to 6 frames a second; on an RTX 5080 Laptop 240, its display's rate. By keys sent step by
step it went on into the big mine and up to the town, where the game saves; that game was there after a restart. No
person has played it yet, and it was not tried with a gamepad.
