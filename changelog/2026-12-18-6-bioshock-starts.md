---
title: "BioShock Remastered: its code builds, and starts as far as its Direct3D 11 device"
---
A 32-bit Windows game of 2016 (Unreal Engine 2.5, Direct3D 11), from GOG's build. It does not play: its start gets
its Direct3D 11 device and swap chain, and then fills the module's memory with 50,176 constant buffers, each of which
the runtime keeps up to 1 MiB for (`docs/bioshock.md`).

- **The census.** Ten images lifted together: the exe, its FMOD, Bink and AMD libraries, GOG's stand-in for Steam's
  API, Microsoft's C++ runtimes of 2012 and 2017 and its HLSL compiler. 4.7 million instructions, 161,166
  functions, 1,108 instructions not lifted (0.02 %), in 45 s; a module of 93 MB.
- **GOG Galaxy** is answered by the runtime as on a PC without the Galaxy client: the sign-in fails with "the
  service is not available", nobody is signed in, and the game goes on, as it is made to. Nothing says a user,
  a licence or an achievement exists.
- **The start**, in Node with every missing function a stop: the C++ runtimes and Galaxy start, the engine reads
  its settings, makes its 46 window classes, its log windows and its own window, starts FMOD and DirectInput, and
  makes its Direct3D 11 device and a swap chain of 1920x1200. Nine causes were fixed on the way; the page lists
  them.
- **For every 32-bit app:** a DLL starts after the DLLs it imports from; the Universal C runtime's start-up tables
  are read at the app's pointer size; the version of Windows an app is told is the registry's, so a recipe can say
  Windows 7 (read without a block of the app's heap: Tag's recorded trace moved until it was); an image placed high
  gets the memory it needs. About 130 Windows functions are new or were only placeholders (wide windows, class and
  window data, the system's colours, properties, atoms, the user's folders, XInput 1.3, DirectInput's Unicode
  interface), checked by a program of our own (`tests/run.sh win32api`).
- The recipe names GOG's installer and takes Microsoft's DLLs out of the redistributables it carries. `pisco build`
  has not made its 22 GB image yet: the game is built from an installed folder (`tests/run.sh bioshock`).
