# .NET Framework apps (2026-12-25)

A game of the early 2010s may be a .NET program: its `.exe` holds IL, .NET's own instructions, and no x86 code at all.
There is nothing in it for the lifter. `base/dotnet:1` runs such a program's own files on Mono's interpreter, with
.NET 8's libraries for the framework's and the native libraries it calls written for PISCO.

**Status: experimental.** The first app is [Hammerwatch](hammerwatch.md). The platform's contract is
[spec/platforms/dotnet.md](spec/platforms/dotnet.md).

## Why not the Windows runtime

`base/windows-x86` could in principle run Microsoft's .NET Framework: its `clr.dll` and `clrjit.dll` are x86 programs.
But the JIT writes x86 code while the program runs, and PISCO translates code before it runs. A Mono built for WebAssembly
has an interpreter that needs neither.

## How it works

`pisco build` checks that `run.exe` is an assembly of IL alone, compiles `rt/dotnet` once, links it with Mono, and writes
the image: the base's layer (the framework's assemblies in `C:\dotnet`, about 20 MB), the app's files, the module (1.8 MB,
the same for every app).

- **Mono 8.0.34**, as Microsoft publishes it for WASI (a NuGet package, pinned in `packaging/toolchain.lock`, which
  `pisco` fetches at the first build): the interpreter with SIMD, the garbage collector and the tables of internal
  calls, as static libraries. Nothing of it is compiled here. Its objects are for wasm32-wasip1, a C library with one thread, so
  this module is linked without threads; its memory is still shared, for the rings the hosts read.
- **`rt/dotnet/start.c`** starts Mono, finds assemblies, and answers its P/Invokes. An interpreter cannot call a C
  function whose arguments it does not know at compile time: there is one thunk for each shape of arguments
  (`natives.gen.h`, written by `tools/gen-dotnet-natives.mjs` from the `NATIVE(...)` lines of the sources).
- **`BeginInvoke`.** .NET Framework programs use it to run a delegate on a thread pool. .NET has not had it since .NET Core.
  Here it runs the delegate to its end at once and gives back a finished `IAsyncResult`. Not done: the callback
  `BeginInvoke` may be given is not called, and `EndInvoke` gives back neither the delegate's result nor its exception
  (an exception is logged; for a delegate that returns a number or another value, `EndInvoke` throws). The two functions Mono has for it are replaced in its table, by their addresses.
- **`sysnative.c`** is `libSystem.Native`, what .NET's libraries ask of a Unix: files on `rt/vfs.c`, the clock,
  memory. A file opened to read and write, .NET's default, is only made a writable copy at the first write.
- **`sdl2.c`** is SDL2: one window, the keyboard and mouse, events, the first gamepad.
- **`gl.c`** and **`glsl.c`** are OpenGL: a 2D game's part of 2.0's compatibility profile on the GPU ring, GLSL 1.10
  translated to WGSL. What the translator does not read is a compile error: `tests/dotnet-glsl.c` has cases of both
  kinds, and Chrome compiles the WGSL.
- **`fmod5.c`** is FMOD 5's low-level API on the runtime's mixer. With no thread of its own, the mixer runs when the app
  calls the runtime (`mixer_pump`).

### Hashing
<a name="hashing"></a>

.NET's build for WASI has no hashing: `MD5.Create()` throws. The base ships the same release's
`System.Security.Cryptography.dll` for Linux instead, which calls OpenSSL through a small C library, and
`rt/dotnet/crypt.c` answers for that library: MD5, SHA-1, SHA-256, their HMACs, random bytes. The core of the three hashes
is the Windows runtimes' (`rt/hash.h`, moved out of `rt/windows/crypt.c`).

### Steam
<a name="steam"></a>

An app may refer to an assembly it does not bring, and a type that uses it then does not load. For `Steamworks.NET`,
`C:\dotnet\standin` has a stand-in of ours: the names the app
refers to, and `SteamAPI.Init()` that says no, as Valve's does when Steam is not running. An app then takes its own way
for that. Everything else in it throws. It does not say that anything is owned, and an app that insists on Steam ends as
it would without Steam. An assembly the app does bring is used first: Hammerwatch, taken from
Steam's folder, brings its own `Steamworks.NET`, whose native library (`CSteamworks`) is not found here, and plays on without Steam. (`pisco` can ask the
user's own Steam for a Windows game; this base does not have that yet, so its answer is always no.)

The stand-in is compiled by `tools/build-dotnet-standins.sh` and kept in the repository (6.5 KB, in `guard.toml`), so
that building an app needs no C# compiler.

## What it has

| Library | Functions | Not there |
|---|---|---|
| `libSystem.Native` | 73: files, folders, times, the clock, memory | processes, sockets, threads |
| `SDL2` | 52: a window, its events, keyboard, mouse, gamepad, the display's mode | several windows, SDL's own drawing and sound |
| `opengl32` | 61: client arrays, matrices, textures, blending, framebuffer objects, GLSL 1.10 | depth, lighting, immediate mode, display lists |
| `fmod` | 30: sounds from memory (WAV, Ogg Vorbis, MP3), channels, streams, the master group | effects, 3D sound |
| OpenSSL, as .NET calls it | 26: MD5, SHA-1, SHA-256, HMAC, random | SHA-384 and later, ciphers, keys, certificates |

There is no network (`WebRequest`, sockets), no thread and no thread pool (tasks and timers), no Windows Forms, WPF, XNA or registry, and every culture is the
invariant one. Finalizers do not run: a file the app opens and never closes stays open to the end, and nobody can open it
again when it was opened for itself alone (`File.Open`, which on Windows a collection would undo).

## Speed

Mono interprets the program's IL. Measured on Hammerwatch, in Node on 4 cores without a GPU: about 20 s from the start to
its first screen, 21 ms a frame in play. With the SIMD build of the interpreter it is 3 to 4 % faster than without. In Chrome
on a software GPU the frame rate was the GPU's, not the interpreter's.

**The next step for speed is Mono's ahead-of-time compiler**, which turns IL into WebAssembly when an app is built.
Microsoft publishes one that makes code for WASI only for .NET 9 and 10; whether .NET 8's for browsers can be used is not
tried.

## Checks

```sh
tools/setup-toolchain.sh dotnet     # the C# compiler, for the test only (Linux x86-64)
tests/run.sh dotnet                 # fixtures/dotnet-hello, compiled for .NET Framework 4: in Node and Chrome
```

CI runs this step in every full gate and in a fast one whose files it covers ([merging.md](merging.md)), and on `main`
after a merge; it installs the SDK for it. The SDK and Mono are checked by the sha256 in `packaging/toolchain.lock`,
.NET Framework 4's reference assemblies (NuGet) by `fixtures/dotnet-hello/packages.lock.json`. Hammerwatch's own step needs
the game, so it runs on a developer's machine only.

`tests/dotnet-glsl.c` runs the shader translator alone. `fixtures/dotnet-hello` checks files, XML, hashes (the RFCs' vectors), numbers and delegates, then draws 30
frames. The picture was checked by eye against what the program asks for, and its hash is what the test compares from then on.
There is no oracle yet: nothing was compared with Windows' own .NET Framework or with Wine.
