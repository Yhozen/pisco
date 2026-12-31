---
title: GOG's own Galaxy DLL runs
---
Metro Exodus can now run with the `Galaxy64.dll` it ships, lifted as it is, where PISCO answered for it before. GOG's code looks
for the Galaxy client, finds none, and says that nobody is signed in.

- **It was tried for the menu's language**, which is Ukrainian where English was chosen. It is Ukrainian with GOG's DLL too, so our
  answers for Galaxy are not the cause. The recipe keeps ours, which makes a smaller app.
- **What the DLL needed is there for every Windows app:** connections between a program's own sockets, calls queued to a thread,
  and C++ exceptions of a DLL with its runtime linked in. The first two are compared with Windows 11.
