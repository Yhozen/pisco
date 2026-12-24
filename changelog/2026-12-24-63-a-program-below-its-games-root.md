---
title: A program below its game's root folder
---
Unreal Engine's games start a program three folders down, `Game\Binaries\Win64`, which reads `..\..\..\Engine` and
`..\..\Content`. Run from a folder, without an image, a program saw only the folder it lies in, and `..` ended there.

- **`SW_ROOT=<folder>`** names the game's root, for Node (`web/run-node.mjs`) and for the page
  (`tools/run-chrome.mjs`). The root is a folder of `C:`, and the program's path and current directory are where it
  lies there, as Windows has them.
- **What it keeps** stays where it was: files beside the exe and in the user's folders.
- **Checked** with a program of our own (`tests/run.sh belowroot`): the same 23 lines in Node, in Chrome and from an
  image.
