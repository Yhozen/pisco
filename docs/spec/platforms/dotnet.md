# .NET Framework apps (`dotnet`)

**Experimental. This page may change without a new schema.** A builder must say, when it builds an app of this base,
that the base is experimental.

`base/dotnet:1` runs a Windows program written for .NET Framework 4 whose code is all IL: no machine code of its own,
in the program or in the libraries beside it. Nothing is lifted. The module is the base's runtime, the same for every
app of the base: Mono's interpreter as Microsoft builds it for WASI, and what .NET's libraries and the app call by
P/Invoke (`rt/dotnet`). The framework's libraries are .NET 8's, in the base's layer.
[docs/dotnet.md](../../dotnet.md) says how it works and what it does not do yet.

## The recipe

The app is a folder on `C:`, as for a [Windows app](windows.md). `[run]` has `exe` and `args`:

| Key | Is |
|---|---|
| `exe` | the program, an assembly: a PE file with a CLI header whose flags say it holds IL only. A builder must refuse another file. A mixed assembly (C++/CLI) and a program that a packer hid in a native one are not of this base |
| `args` | its arguments, without the program's name |

There is no `display`: the window is as large as the program makes it. `[dll]`, `[registry]`, `[cpu]`, `[quirks]` and
`[code]` have nothing to act on.

A swap interval (`SDL_GL_SetSwapInterval`) waits for that many of the display's blanks, 60 a second, once the frame is sent:
the host's refreshes or its clock, by the rule of [windows.md](windows.md#a-present-and-the-display).

```toml
[[extract]]
kind = "zip"
input = "game"
app = 'C:\Game'

[run]
exe = 'C:\Game\Game.exe'
```

## The image

`architecture` is `wasm` and `os` is `dotnet`. `guest` is null, `imports` is empty, `cpu.features` is empty. The base's
layer holds `C:\dotnet`: the framework's assemblies, with their licence and notices, and `C:\dotnet\standin`. The
module is `app.wasm`, as for every base; a host runs it with the app's folder the folder of `run.exe`, and gives it
`run.exe` as `SW_EXE`.

## Running

- **Paths.** The program sees a Unix-like system: its own folder is `/app` and its current folder at the start, the
  framework's is `/dotnet`. A `\` in a path it asks for is read as a `/`.
- **Assemblies** are looked for by name in `C:\dotnet`, then the app's folder (`.dll`, then `.exe`), then
  `C:\dotnet\standin`, whose assemblies stand in for ones an app refers to and does not bring.
- **One thread.** A program that starts a `Thread` gets .NET's exception for a platform without them. The thread pool
  (`ThreadPool`, `Task.Run`, `Parallel`, `Timer`) is not built: the first call it would run ends the app with a message. A delegate's
  `BeginInvoke` runs it to its end before it returns; its callback is not called, and `EndInvoke` has no result to give.
- **P/Invoke** finds the runtime's functions, by the library's name without `.dll` or `.so` and in any case; a library
  or a function it has not gives .NET's own exceptions (`DllNotFoundException`, `EntryPointNotFoundException`).
- **Kept.** The program may write in its own folder; what it writes is kept as a Windows app's files are,
  also a file still open when it ends. A path finds a file whatever its case. A file the app made is listed in lower
  case, and .NET compares names with a pattern (`GetFiles("*.SAV")`) by case: such a pattern does not find it.
- `SW_MONO_LOG` is the level of Mono's own log.

## Not in the specification

Which libraries, and which of their functions, the runtime answers: that is the runtime's, and grows
([docs/dotnet.md](../../dotnet.md#what-it-has)).
