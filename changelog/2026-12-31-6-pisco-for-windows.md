---
title: a kit for Windows, to play
---
The next release has `pisco` for Windows on x86-64. It plays apps and builds none. In PowerShell:
`irm https://github.com/Yhozen/pisco/releases/latest/download/install.ps1 | iex`. PISCO Play is then in the Start menu,
and `pisco upgrade` works there too.

- **What it can get by itself** is what we build and publish: of the games, Doom.
- **A game built from your own copy** is built by `pisco` on Linux, in WSL or on a Mac, and then installed on Windows from its
  folder. PISCO Play lists those apart and says what to run.
- The programs are not signed, so Windows may ask before it starts them.
