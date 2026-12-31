# Bases

A base is a runtime that apps are built `FROM`: `base/<name>:<version>`. It imitates one system (its platform) and
promises its apps what that system gives them. A recipe names exactly one base; its image carries the base's layer
and records the base in its config.

`bases/<name>/<version>/base.toml` says what the base promises (the contract) and, in `[impl]`, how this
repository makes it (`pisco`'s). Another implementation of a base must keep the contract; its `[impl]` is its own.

```toml
name = "base/windows-x86"
version = 1
platform = "windows-x86"
stability = "stable"
architecture = "386"
os = "windows"
provides = ["advapi32.dll", "gdi32.dll", "kernel32.dll", "..."]

[cpu]
features = ["fpu", "tsc", "..."]

[registry]
'HKLM\Software\Microsoft\Windows NT\CurrentVersion' = { ProductName = "Microsoft Windows XP", CurrentVersion = "5.1" }

[files]
dirs = ['WINDOWS\Temp', 'WINDOWS\system32', 'Documents and Settings\player']

[libraries.d3d9]
description = "Direct3D 9 on WebGPU: the fixed-function pipeline and shader models 1.1 to 3.0"
provides = ["d3d9.dll"]

[impl]
sources = ["rt/*.c", "rt/windows/*.c", "rt/windows-x86/*.c"]
opt = "-O2"
[impl.libraries.d3d9]
sources = ["rt/windows-x86/d3d9*.c"]
```

## The keys

<!-- base-keys -->
| Key | Means |
|---|---|
| `name` | `base/<name>` |
| `version` | an integer: what `:<version>` names ([below](#versions)) |
| `platform` | the system it imitates ([platforms/](platforms/)) |
| `stability` | `stable` or `experimental` ([README.md](README.md#stability)) |
| `architecture` | OCI's name of its CPU: `386`, `amd64`, `arm64`, `riscv64`; `6502` for the Atari's (OCI has none) |
| `os` | `windows`, `linux`, `ps5`, `dos`, `atari2600`, `atari800xl` |
| `provides` | the system libraries (DLLs; the PS5's modules) it answers for without a library, as an import table names them; an app may import from them |
| `cpu.features` | the virtual CPU an app gets when its recipe does not say ([recipe.md](recipe.md#cpu-features)) |
| `registry` | the registry every app of the base sees; a recipe's values are added and win |
| `files.dir` | a folder of the base whose files are its drive's (its layer) |
| `files.dirs` | empty folders of its drive |
| `files.fonts` | fonts on its drive: their place, and the file that is put there |
| `files.system32` | the folder where a placeholder for each DLL it answers for goes |
| `libraries.<name>.description` | what the library is, for a person |
| `libraries.<name>.provides` | the DLLs the library answers for: an app that imports one must name the library |
| `impl` | the implementation's own: which sources make the runtime, and how they are compiled |
<!-- /base-keys -->

A builder must refuse a recipe that names a library its base does not have, and one whose app imports from a DLL of a
library the recipe does not name. `tests/run.sh layout` checks that each `provides` is what the sources answer for.

## The base's layer

What `[files]` names, and in `files.system32` a placeholder file for every DLL of `provides` (and one layer of the
same kind for each library the recipe names): an app that looks for a system DLL finds it, as on Wine. A placeholder
has no code; what it says is the builder's.

## Versions

`base/<name>:<version>` names one contract. It must get a new version when something an app can observe changes or
goes away: a DLL or a function no longer answered, a registry value or a file of the drive that changes, a default
CPU feature taken away, a behaviour an app depends on (a `[quirks]` becoming the default). Adding a DLL, a function, a
library, or answering a call that failed before, does not: an app built for the base still sees what it saw.

When a base gets a new version, the old one stays (its folder in `bases/`) until no recipe names it.

## The bases

| Base | Platform | Stability | Imitates |
|---|---|---|---|
| `base/windows-x86:1` | `windows-x86` | stable | 32-bit Windows XP SP3 desktop: Win32, GDI, Direct3D 9, OpenGL 1.1 with the extensions id Tech 3 and id Tech 4 draw with (ARB vertex and fragment programs among them), and 2.1 with GLSL and framebuffer objects for a recipe that asks (`[quirks] opengl`), DirectInput, DirectSound 8, XAudio2 2.7, winmm's wave output, FMOD; Direct3D 11 with DXGI as a library (`d3d11`: later than XP, for a 32-bit program of the 2010s) |
| `base/windows-x64:1` | `windows-x64` | stable | 64-bit Windows 10 desktop: DXGI, Direct3D 11 and 12, the PC GDK, the MSVC runtimes, WASAPI; OpenGL 2.1 with GLSL shaders as a library (`opengl32`) |
| `base/xbox-series:1` | `xbox-series` | stable | the GDK's console build: kernelx, XMem, D3D12.X, DirectStorage, XAudio2 |
| `base/linux-x64:1` | `linux-x64` | stable | Linux at its system calls, for statically linked x86-64 programs |
| `base/linux-a64:1` | `linux-a64` | experimental | Linux at its system calls, for statically linked AArch64 programs (lifted by the AArch64 front end) |
| `base/linux-rv64:1` | `linux-rv64` | experimental | Linux at its system calls, for statically linked RV64GC programs (lifted by the RV64 front end) |
| `base/ps5:1` | `ps5` | experimental | the PS5's system libraries, for homebrew |
| `base/dos:1` | `dos` | experimental | a DOS extender, DOS services and PC hardware for 32-bit protected-mode programs |
| `base/atari-2600:1` | `atari-2600` | experimental | an Atari 2600: a cartridge's 6507 code lifted, its banks, the RIOT and the TIA |
| `base/atari-800xl:1` | `atari-800xl` | experimental | an Atari 800XL: a 16 KB cartridge's 6502 code lifted, ANTIC, GTIA, POKEY, the PIA and what the OS does for it |
| `base/react-native:1` | `react-native` | experimental | React Native 0.88's native side for an app's JavaScript (Hermes bytecode): its views, texts and touches |
| `base/dotnet:1` | `dotnet` | experimental | .NET Framework 4 for a program of IL alone: Mono's interpreter on .NET 8's libraries, with SDL2, OpenGL 2 and FMOD 5 for its P/Invokes |

### The video memory a Windows program sees

WebGPU does not tell how much memory the GPU has, so each base answers a fixed figure. Programs size their texture
streaming by it.

| Base | `DedicatedVideoMemory` (`IDXGIAdapter::GetDesc` to `GetDesc3`) | budget (`IDXGIAdapter3::QueryVideoMemoryInfo`) |
|---|---|---|
| `base/windows-x86` | 1 GiB (positive where a program keeps it as a signed number) | 1 GiB |
| `base/windows-x64` | 4 GiB | 4 GiB |
| `base/xbox-series` | 0: the console's memory is shared | 4 GiB |

`SharedSystemMemory` is the console's 13.5 GiB on all three (a 32-bit program gets 4 GiB less one byte). On
`base/windows-x86` Windows Management (WMI) gives the same 1 GiB as `AdapterRAM` of the one `Win32_VideoController`, the
only class and property it has there. Direct3D 9's `GetAvailableTextureMem` is not part of this: it answers what the
Direct3D 9 oracle's machine answered (4 GiB less one byte), and DirectDraw's `GetAvailableVidMem` says a card of 256 MB.
