---
title: What ezEngine's Asteroids and Testing Chambers import, and D3DReflect
---
Asteroids and Testing Chambers (ezEngine 26.9) import 27 functions the 64-bit runtime did not answer. Now it does,
before either image is built.

- `D3DReflect` reads a DXBC shader's constant buffers, resources and signatures. Each of the release's 234 cached
  shaders carries what ezEngine made of Microsoft's `D3DReflect`; ours gives the same bytes
- XInput reads the host's first gamepad, the one GameInput reads
- the registry is shared by the 32- and 64-bit runtimes, and lists a key's subkeys
- the C runtime opens files by descriptor (`_open`), reopens streams and makes temporary files; `system` and
  `_popen` fail as on a machine with no command processor
- `CLSIDFromString`, `SHCreateMemStream`, `WSAIoctl`, and four kernel32 functions
