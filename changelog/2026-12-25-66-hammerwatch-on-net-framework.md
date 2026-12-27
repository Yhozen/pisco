---
title: Hammerwatch, on a .NET Framework runtime
---

Hammerwatch (2013) starts, shows its menus, and its first floor plays, from the files of a user's own Steam copy. It is a
program of .NET's instructions, with no x86 code to lift. So there is a new experimental base for such programs,
`base/dotnet:1`: Mono's interpreter as Microsoft builds it for WebAssembly, .NET 8's libraries, and SDL2, OpenGL and
FMOD 5 written for PISCO.

- **Measured** in Node on 4 cores, without a GPU: about 20 s to the first screen, 8 to 11 s for a level, 21 ms a frame in play
- **Checked** by a scripted session of 1,046 frames that draws the same on every run, and by a .NET Framework program of
  our own, in Node and Chrome
- **Not there**: multiplayer (the runtime has no network), Steam's features
- **Not tried**: a real GPU, a gamepad, saving and loading a game, anything past the first floor
- **Next**: Mono's ahead-of-time compiler, for the load and the frame rate
