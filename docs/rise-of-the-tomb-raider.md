# Rise of the Tomb Raider (2026-12-21)

A 64-bit Windows game of 2016 on Direct3D 11 or 12: Crystal Dynamics' engine (its paths say `cdc`), ported to the PC
by Nixxes, with FMOD Ex and Scaleform linked into the exe, Bink 2 movies, and GOG's stand-in for Steam's API over
GOG Galaxy. This page is its census (milestone RT0): what it is made of, what it asks of Windows, what PISCO lacked
for it, and a plan; then what was done: [its code builds](#the-first-lift-rt1-2026-12-21), [it
starts](#the-start-rt2-2026-12-21), [it runs in Node with no GPU](#the-first-frames-rt3), and [it is
played in Chrome](#played-in-chrome), from the first mountain to London. The game's files, Microsoft's DLLs, shader dumps and
disassembly stay outside the repository: this page holds names, counts, sizes and hashes only.

The census was read from the installed files in place, with llvm-mingw's `llvm-readobj` and `llvm-objdump`,
small Python scripts and `web/gpu/dxbc2wgsl.js`; nothing was run for it.

## The files

GOG's build 1.0.1.2 of the "20 Year Celebration" (`goggame-1926077727.info`: build id 59049891220887773, English).
Installed, it is 150 files and 27 GB:

- 81 `.tiger` archives, 27,155,864,837 bytes ([below](#the-archives)).
- 21 Bink 2 movies in `movies\pc`, 902 MB (16 `KB2i`, 4 `KB2j`, 1 older `BIKi`; 480x270 to 1920x1080).
- `pipe_cache.bin`, 193,297,928 bytes: Direct3D 12 pipeline descriptions ([below](#the-shaders)).
- 21 `.nfo` files beside the archives (they name Steam's app id, 391220), six `.json` files (the game's card and
  store tables, and `GalaxyConfig.json`), `lastauto.dat` (760,473 bytes, zlib from its first byte; its name is the
  game's autosave's, why it is in the install folder was not found out), `goggame-1926077727.hashdb`.
- `__redist` holds only the x86 Visual C++ 2015 redistributable and GOG's script interpreter. The 64-bit C++ runtime
  DLLs are beside the exe.

| File | Size | sha256 | What |
|---|---|---|---|
| `ROTTR.exe` | 27,553,792 | `6063900f2c41c5f7916eb44745a976467a86181f2a82f55a878f67d7a8814269` | PE32+, file version 1.0.1.0, linked 2025-09-03, image base `0x140000000` with relocations, high-entropy ASLR, large-address-aware, subsystem 6.0 (GUI); Visual C++ 2015 Update 3 with some objects of 2017, a PGO build; Control Flow Guard; not signed; plain sections, no wrapper |
| `steam_api64.dll` | 2,692,608 | `aac1218343070a3478745f0e13805df849c390ce94eb980af2e4514b26a74fdc` | GOG's GalaxySteamWrapper 1.2.20 ([below](#the-stores)) |
| `Galaxy64.dll` | 14,389,760 | `9a45c55d622585ec6b72bf33c5ac322f2ccc1de2ff785ac1fc1230bd90c847d0` | GOG Galaxy's SDK 1.152.10 |
| `EOSSDK-Win64-Shipping.dll` | 22,268,880 | `0f845f3c9ee0a67ef479baf68e4bf15adc82a0c00240790dac7a4c4d08a4076a` | Epic Online Services; no shipped program names it |
| `bink2w64.dll` | 399,872 | `c39ee45466625a5ff0fb26a52ba9e24f74fb862de8ae93c982d6ee259720115f` | Bink 2, version 1.999.5.0 |
| `stream_engine.dll` | 1,574,640 | `93bce74e1200b8812eaa77e2e7907edb9f7740c549d0e8713f049f2507d5ae58` | Tobii's eye tracker client 0.7.1 |
| `d3dcompiler_47.dll` | 4,173,928 | `e994847e01a6f1e4cbdc5a864616ac262f67ee4f14db194984661a8d927ab7f4` | Microsoft's, 6.3.9600.16384 |
| `GFSDK_SSAO_D3D11.win64.dll` | 1,064,448 | `65837e99df8258b850aeca42dc2580caaf4d6c48f1ec4e6edef68a95782e46fa` | NVIDIA HBAO+ 3.0 for Direct3D 11: 45 shaders of its own (43 `ps_5_0`, 1 `vs_5_0`, 1 `gs_5_0`) |
| `GFSDK_SSAO_D3D12.win64.dll` | 1,077,248 | `943afb17caca969f629dd6a5e20c4406ac70487c81cc5a09a6f73d9c362747b5` | the same for Direct3D 12 |
| `GFSDK_VXGI_x64.dll` | 1,477,120 | `c794aa5b078071862ad53ca654d91b7a95b540f22a6776a1229d042c634adebb` | NVIDIA VXGI (the game's string: "Only supported on Maxwell 2 or higher") |
| `nvngx_dlss.dll` | 14,463,688 | `f0a4084738b1302adca7a30184e8d91d0f02e2e11bc75308a354a63604ebef4a` | NVIDIA DLSS; 13.6 MB of it is data |
| `openvr_api.dll` | 314,656 | `71f9cce93034c886a6047d00b805dca5769132427fc46f7492531dd7f5d6e79e` | Valve's OpenVR; no shipped program names it |
| `msvcp140.dll` | 564,088 | `762c1beb041e72149d605f4051695a9634c56e62a517c46d45ff97590f61403c` | Microsoft's, 14.28.29910 |
| `vcruntime140.dll` | 96,144 | `3242739842db5f32021de2ba87b4e5c884fcf47cb97b65fe38a4f8ad28722d98` | the same |
| `vcruntime140_1.dll` | 36,728 | `721831b56cbc8531802b036044610f7442397d02a58ebe82aa82fc7f9d99b2d8` | the same |
| `crashpad_handler.exe` | 800,256 | `e1eb08309dd8fb388431304f351b5a41c8740d6542b6390807fdaf43d5edf941` | Crashpad, reporting to backtrace.io |
| `NvProfileFixer.exe` | 99,488 | `e1a4bea341145cc32c4979bca27c165f9a91ad9cdfc2e863b2c1427946375581` | started only for NVIDIA's stereo 3D |
| `pipe_cache.bin` | 193,297,928 | `0818012f1257b32356e8ea5b1a2f4631ddbf16776e34b30c639ccfbdfb9e33a0` | |

No program is packed or wrapped: every image has the usual sections and no `.bind`. `GalaxyConfig.json` holds the
game's Galaxy client id and secret and two switches, `init_always_true: true` and `stats_on_init: true`; the secret
does not belong in a public text.

## What the code imports

`ROTTR.exe` imports 784 functions from 35 DLLs, none of them as delay imports:

| DLL | Count | |
|---|---|---|
| `KERNEL32` | 167 | files read synchronously, threads, events, critical sections, `VirtualAlloc`, named pipes (for Crashpad), the console |
| `MSVCP140`, `VCRUNTIME140` | 124, 20 | the C++ runtime; `__CxxFrameHandler3`, `__C_specific_handler`, `_CxxThrowException`, `__intrinsic_setjmp`, `longjmp` |
| `api-ms-win-crt-*` | 183 | the Universal C runtime: math 39, string 37, stdio 37, runtime 30, convert 16, time 7, filesystem 6, utility 4, heap 4, locale 2, environment 1 |
| `USER32` | 96 | the window, raw input, dialogs and menus (the launcher), the cursor |
| `WINMM` | 31 | wave in and out, the mixer, `timeBeginPeriod` (FMOD's) |
| `WS2_32` | 29 | all by ordinal |
| `bink2w64` | 17 | `BinkOpen`, `BinkDoFrame(Async)`, `BinkOpenDirectSound`, `BinkSetSoundSystem`, ... |
| `ADVAPI32` | 17 | the registry, `CryptGenRandom`, security descriptors (Crashpad's pipe) |
| `GDI32` | 16 | a font, `BitBlt` and `StretchBlt` (the launcher), `ExtEscape` |
| `steam_api64` | 13 | `SteamAPI_Init`, `SteamAPI_IsSteamRunning`, `SteamAPI_RestartAppIfNecessary`, `SteamInternal_CreateInterface`, the callback functions |
| `HID` | 12 | `HidD_*` and `HidP_*`: pads read directly (Sony's DualShock) |
| `dbghelp` | 12 | `StackWalk64`, the `Sym*` functions, `MiniDumpWriteDump` |
| `stream_engine` | 9 | `tobii_*`: the eye tracker |
| `CRYPT32` | 7 | certificate chains (Crashpad's upload) |
| `SETUPAPI`, `ole32`, `MSACM32` | 6 each | finding HID devices; COM; ACM's stream conversion |
| `WININET`, `SHELL32` | 4 each | `InternetGetConnectedState`, `InternetOpenUrlA`; `SHGetFolderPathW`, `ShellExecuteW` |
| `UxTheme`, `SHLWAPI`, `IPHLPAPI`, `faultrep`, `COMDLG32` | 1 each | |

The other images:

- `steam_api64.dll` imports KERNEL32 140, `Galaxy64` 13, ADVAPI32 1.
- `msvcp140.dll` imports the Universal C runtime 93, KERNEL32 88, `vcruntime140` 17 and `vcruntime140_1` 1;
  `vcruntime140.dll` the C runtime 10 and KERNEL32 34; `vcruntime140_1.dll` the C runtime 7, KERNEL32 27 and
  `vcruntime140` 4.
- `bink2w64.dll` imports KERNEL32 86, WINMM 12, USER32 7, ole32 2, and 19 from `mss64.dll` as delay imports.
- `Galaxy64.dll` imports KERNEL32 212, WS2_32 41, ADVAPI32 25, bcrypt 21, CRYPT32 18 and more.

### DLLs loaded by name

The exe loads more than it imports. Each was found by its name's string and the `LoadLibrary` and `GetProcAddress`
calls beside it:

| DLL | Functions asked | Who |
|---|---|---|
| `d3d11.dll`, `dxgi.dll` | `D3D11CreateDevice`; `CreateDXGIFactory2`, then `1`, then the plain one | the renderer ([below](#direct3d-11-and-12)) |
| `d3d12.dll`, `D3DCompiler_47.dll` | `D3D12CreateDevice`, `D3D12SerializeRootSignature`; `D3DCompile` | the Direct3D 12 renderer |
| `xinput1_4.dll`, then `xinput9_1_0.dll` | `XInputGetState`, `XInputSetState`, `XInputGetCapabilities` | pads |
| `dsound.dll` | `DirectSoundCreate8` and more | FMOD's DirectSound output |
| `avrt.dll` | `AvSetMmThreadCharacteristicsA` | FMOD's WASAPI output |
| `wmvcore.dll` | `WMCreateSyncReader` | FMOD's ASF codec |
| `imm32.dll` | `ImmGetContext`, `ImmReleaseContext`, `ImmGetCompositionStringA` and `W`, `ImmIsUIMessageA` | Scaleform's text input |
| `version.dll`, `wintrust.dll` | `GetFileVersionInfo*`, `VerQueryValue*`; `WinVerifyTrust` | checking NVIDIA's `nvapi64.dll` |
| `nvapi64.dll`, `nvpowerapi.dll` | `nvapi_QueryInterface` | NVIDIA's driver |
| `atiadlxx.dll` or `atiadlxy.dll`, `atidxx64.dll` | `ADL_*` | AMD's driver |
| `GFSDK_SSAO_D3D11.win64.dll`, `..._D3D12` | `GFSDK_SSAO_CreateContext_D3D11`, `_D3D12` | HBAO+, one of the ambient occlusion choices |
| `GFSDK_VXGI_x64.dll` | `VFX_VXGI_*` | VXGI, NVIDIA only |
| DLSS (`nvngx`) | found through the driver's registry key `NGXCore`; the exe exports 37 `NVSDK_NGX_*` functions for it | NVIDIA only |
| `RzChromaSDK64.dll` | `Init`, `CreateEffect`, ... | Razer's keyboard lights (not shipped) |
| `gdi32.dll`, `user32.dll`, `kernel32.dll`, `ntdll.dll`, `dbghelp.dll` | `D3DKMTOpenAdapterFromHdc`, `D3DKMTEscape`; `EnumDisplayDevicesA`; ... | the GPU's identity, the crash handler |

No program names `openvr_api.dll` or `EOSSDK-Win64-Shipping.dll`: they are shipped and never loaded. `Galaxy64.dll` is
loaded only as `steam_api64.dll`'s import. `crashpad_handler.exe` is started by the exe (`CreateProcessW`), and
`NvProfileFixer.exe` only for NVIDIA's stereo 3D.

## What the base lacks

`base/windows-x64` answers the exe's imports by the rules of `find_import` (`rt/process.c`). Setting aside the 183
that go to images lifted with the game or answered on their own (`msvcp140`, `vcruntime140`, `bink2w64`,
`steam_api64`, `stream_engine`), 601 are left: **421 are answered, 180 are not.** Of the 180, the 32-bit runtime
(`rt/windows-x86/`) already has 43.

| DLL | Not answered | In the 32-bit runtime | Who calls them |
|---|---|---|---|
| `USER32` | 44 of 96 | 15 | the launcher's dialog (`DialogBoxParamW`, `CheckDlgButton`, `EndDialog`, ...), menus, `SendInput`, `GetRawInputDeviceInfoW`, `SetTimer`, the physical-cursor functions |
| Universal C runtime | 35 of 183 | 4 | `_wcsicmp`, `wcscmp`, `strtok`, `_beginthread`, `_waccess`, `_fullpath`, `_ftime64`, `set_terminate`, ... |
| `KERNEL32` | 34 of 167 | 10 | `GetVersionExW`, `GetPhysicallyInstalledSystemMemory`, `WaitForMultipleObjectsEx`, `LockFileEx`, named pipes (Crashpad), the console, `CreateWaitableTimerA`, `GetFileTime` |
| `HID` | 12 of 12 | 0 | pads |
| `GDI32` | 11 of 16 | 8 | the launcher's picture and text |
| `CRYPT32` | 7 of 7 | 0 | Crashpad |
| `ADVAPI32` | 6 of 17 | 0 | `CryptGenRandom`, `SystemFunction036`, `RegCreateKeyExA`, security descriptors |
| `WINMM` | 6 of 31 | 0 | the mixer, `timeGetDevCaps` |
| `MSACM32` | 6 of 6 | 6 | FMOD |
| `SETUPAPI` | 4 of 6 | 0 | finding HID devices |
| `WININET` | 4 of 4 | 0 | is there a connection |
| `SHELL32` | 3 of 4 | 0 | `ShellExecute(Ex)W`, `SHCreateDirectoryExW` (the save folder) |
| `WS2_32` | 2 of 29 | 0 | ordinals 103 and 108 (`WSAAsyncGetHostByName`, `WSACancelAsyncRequest`) |
| `dbghelp`, `faultrep`, `SHLWAPI`, `IPHLPAPI`, `UxTheme`, `COMDLG32` | 1 each | 0 | |

Every import of `msvcp140.dll`, `vcruntime140.dll` and `vcruntime140_1.dll` is answered. `bink2w64.dll` lacks 10
(USER32 6: `GetDesktopWindow`, `GetWindowLongPtrA`, ...; KERNEL32 4: `GetEnvironmentStrings`, `HeapSetInformation`,
...). `steam_api64.dll` lacks only its 13 from `Galaxy64.dll`.

Of the functions loaded by name, the base lacks `XInputGetCapabilities`, all of `xinput1_4.dll`,
`ImmGetCompositionStringA`, `ImmIsUIMessageA`, `version.dll`, `wintrust.dll`, `dsound.dll`, `D3DKMT*` and
`EnumDisplayDevicesA`. A `LoadLibrary` of a DLL no base provides answers error 126, as Windows does when it is not
installed; NVIDIA's, AMD's and Razer's DLLs should be missing, as on a PC without them.

Most of the 180 will never be called; `SW_STRICT=1` names those that are.

## The stores

There is no copy protection. The exe is a plain PE (no `.bind` section, entry point in `.text`, not packed). It was
built for Steam, and GOG ships it unchanged with its own `steam_api64.dll`.

**`steam_api64.dll`** is GOG's GalaxySteamWrapper 1.2.20 (namespace `gog::steam`, Visual C++ 2019 or 2022, linked
2025-10-07): 1,422 exports with Steam's names over Galaxy's SDK. It reads `.\GalaxyConfig.json`. It is the game's own
code, as BioShock's `common.dll` is. What it answers, read from its code:

- `SteamAPI_IsSteamRunning` returns 1 and `SteamAPI_RestartAppIfNecessary` 0, so the game does not ask to be started
  from Steam. Its strings "You do not own %s on Steam" and "cannot be started while Steam is not running" are then
  not reached.
- `SteamAPI_Init` calls `galaxy::api::Init` and asks for a sign-in. When the sign-in fails, it logs "Galaxy
  authentication failed" and goes on only if a flag of its configuration is set (a byte read at 0x180095270); the
  configuration's `init_always_true` is the likely flag, not traced to the byte.
- `ISteamApps::BIsSubscribed` and `BIsSubscribedApp` return 1 without asking anything. `BIsDlcInstalled` answers from
  a list of Steam app ids in its own code; `GetDLCCount` and `BGetDLCDataByIndex` from its own table.
- `ISteamRemoteStorage::FileWrite` calls Galaxy's `IStorage::FileWrite`; `IsCloudEnabledForAccount` and
  `IsCloudEnabledForApp` return 0.

So the answers about ownership come from GOG's code, not from Galaxy: a PC without the Galaxy client gets the same
ones. The runtime answers for Galaxy as it does for BioShock: nobody signed in (the library `galaxy` of
`base/windows-x64`, `rt/windows-x64/galaxy64.c`; `tests/run.sh win64libs` calls it as the wrapper does).

**Saves through the wrapper.** GOG's page on the wrapper says its storage works on the local file system with no
client and nobody signed in, so `IStorage`'s file methods keep files here; only the shared files' methods, which need
GOG's servers, are not answered. They are ordinary files in
`%LocalAppData%\GOG.com\Galaxy\Applications\<client id>\Storage\Shared\Files`, kept between runs with the rest of
the user's folders ([windows.md](spec/platforms/windows.md#what-is-kept)). The client id is the one the wrapper gives
`Init`; the secret beside it is not read. Nothing goes to GOG's cloud. What GOG's documents leave open, and what is
done here:
- Which error a missing file or a bad name gives: a runtime error, and an invalid argument. `FileExists` of a missing
  file is false with no error.
- What a buffer too short for a name gets: an empty name and an invalid argument.
- A name that is not a relative path of portable parts (`..`, an absolute path, a backslash, `nul.txt`) is refused.
- `GetFileNameByIndex` gives names in lower case: PISCO's file system keeps no other. A name finds its file in any case.

**`Galaxy64.dll`** is the SDK 1.152.10 (BioShock's was 1.131.1), 4.65 million instructions with its own networking
and cryptography (WS2_32, bcrypt, CRYPT32; AVX-512, AES-NI and SHA instructions). The wrapper asks for 13 of its
functions: `Init`, `Shutdown`, `ProcessData`, `GetError`, and the accessors `User`, `Friends`, `Matchmaking`, `Utils`,
`Storage`, `Stats`, `Apps`, `Logger`, `ListenerRegistrar`. `rt/windows-x86/galaxy.c` answers 8 of these for the
32-bit SDK.

**`EOSSDK-Win64-Shipping.dll`** (2022) is not named by any shipped program.

The exe also uses Steam's controller API (`SteamController`) and a `SteamCloudHelper` beside its `SaveFileHelper`.

## Direct3D 11 and 12

The choice is the registry's: `HKCU\Software\Crystal Dynamics\Rise of the Tomb Raider\Graphics`, value `EnableDX12`
(its default was not found in the code). The Direct3D 12 path (0x140caa8cc to 0x140caa928) loads `d3d12.dll` and
`D3DCompiler_47.dll`, calls `D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, ID3D12Device)`, and on failure logs
"Failed to initialize D3D12. Falling back to D3D11."

The Direct3D 11 path calls `D3D11CreateDevice` (at 0x1402f2360) with two feature levels, 11_0 and 10_0. A check at
0x140caac4d wants 11_0 for its modes 2 and 3 and 10_0 for mode 1. `rt/windows/d3d11.c` gives 11_0.

The interfaces the exe names by IID:

- Direct3D 11: `ID3D11Device` (no `Device1` or later), the six shader kinds including `ID3D11HullShader`,
  `ID3D11DomainShader` and `ID3D11GeometryShader`, `ID3D11Texture2D`, `ID3D11Texture3D`, `ID3DUserDefinedAnnotation`.
- DXGI: `IDXGIDevice`, `IDXGIDevice1`, `IDXGIFactory`, `IDXGIFactory1`, `IDXGIFactory2`, `IDXGIFactory5` (the check
  for tearing), `IDXGISwapChain3`.
- Direct3D 12: `ID3D12Device`, `CommandQueue`, `CommandAllocator`, `GraphicsCommandList`, `DescriptorHeap`,
  `RootSignature`, `PipelineState`, `Resource`, `Fence`, `QueryHeap`.

Its class names (RTTI) show deferred contexts and command lists on Direct3D 11 (`PCDX11` `DeferredContextPool`,
`CommandList`), unordered access views, and on Direct3D 12 a compute context (asynchronous compute) and multi-GPU
resources.

PISCO's Direct3D 11 front end has these interfaces, but it refuses to make hull and domain shaders (`E_NOTIMPL`)
and leaves out the draws of patches. It draws with the game's geometry shaders ([below](#the-shaders)). The DXGI front end answers `IDXGIFactory5`'s
`CheckFeatureSupport` (no tearing) and `IDXGISwapChain1` to `4`. What it lacks for this game is in the shaders.

The Direct3D 12 path is not the one to take first. PISCO's Direct3D 12 front end carries only vertex, pixel and
compute shaders in a pipeline state and has never run DXBC through a root signature. It has no Direct3D 12 game to
test, and the game would also need `D3DCompile` for real (the base's `d3dcompiler_47` only finds shaders compiled
before the run). It is the plan's last milestone, RT7.

## The shaders

All shaders are DXBC (shader model 4.0 to 5.0); there is no DXIL anywhere.

| Where | Containers | Distinct | By stage |
|---|---|---|---|
| the exe's `.shader` section | 898 | 894 | `cs_5_0` 195, `cs_4_0` 1, `gs_4_0` 66, `ps_4_0` 321, `ps_4_1` 22, `ps_5_0` 233, `vs_4_0` 39, `vs_5_0` 17 |
| the exe's `.rdata` | 6 | 6 | `ps_4_0` 5, `vs_4_0` 1 |
| the archives | 186,357 | 113,373 (1.37 GB) | `ps_5_0` 98,667, `vs_5_0` 14,472, `hs_5_0` 88, `ds_5_0` 146 |

`pipe_cache.bin` holds no DXBC: it is 82 % zero bytes in records of about 900 bytes, Direct3D 12 pipeline
descriptions (its string: "game pipeline cache"), used only on that path.

What the shaders ask:

- **Geometry shaders**: the exe's 66 all take points and emit one triangle strip of 4, 6, 8, 10 or 18 vertices, without
  a cut. 65 are grass (their constant buffers are named so), for more or fewer vertices, with and without wind and
  clipping; the last makes a square of a point. They read 1 to 7 constant buffers, and 32 of them a texture. HBAO+ has one
  more. They are drawn as one shader with their vertex shader
  ([spec/shaders.md](spec/shaders.md#a-geometry-shader-of-points)): all 66 translate, each with one of the exe's vertex
  shaders. The game has not been run with them yet.
- **Tessellation**: 88 hull and 146 domain shaders, and 4,643 vertex shaders in the archives (2 in the exe) without
  `SV_Position`, which feed control points to them. The game has a `Tessellation` setting.
- **Textures**: 26,922 pixel shaders bind more than 16 textures, up to 41; the highest register is `t59` in a pixel
  shader and `t120` in a vertex shader. Pixel shaders use up to 5 samplers and 8 constant buffers, vertex shaders up
  to 9. Six pixel shaders write unordered access views; 18 write `SV_Depth`.

`web/gpu/dxbc2wgsl.js` translates (2026-12-21):

- of the exe's 900: all 834 that are not geometry shaders. It was 827: `lod`, `sample_pos`, `gather4_po` with an offset
  that varies and the size of an unordered access view were missing. 32 more compute shaders that ask for such a
  size had been given another texture's.
- of the archives' 113,373: 113,139, all but the 88 hull and 146 domain shaders, in 30 s in Node on the M1. It was
  112,798, without the 341 pixel shaders with `lod`. The WGSL is 2.57 GB.
- naga 30.0.2 accepts every one of the exe's 44 that are new or changed, the 341, and 554 sampled of the archives'
  new or changed ones. It had refused the 4,643 vertex shaders without a position; these now draw nothing.

**Faces** (2026-12-22) are blend shapes added up on the GPU, and none moved. One compute shader runs once for each mesh
of a face a frame and writes three elements for each vertex into a typed buffer (`g_vGlobStreamOut`); the vertex
shaders read them at `SV_VertexID` and an offset (`g_vBShapeVertexDiffs`, `t49`). Those draws have base vertices from
73,176 to 168,139, which WebGPU's number counts and Direct3D's does not
([spec/shaders.md](spec/shaders.md#the-number-of-a-vertex-and-of-an-instance)). In a capture of two frames on the
mountain, 18 different draws have 75,048 vertices between them: 71,590 read elements that no dispatch had written, and
3,458 another mesh's. By Direct3D's rule each draw reads its own mesh's elements. Of the capture's 82 vertex shaders 16
read `SV_VertexID`, and 69 `SV_InstanceID`. In Chrome, in the scene in London (a run where the change was switched off
for two pictures of every six), mouth and brows move with it, and without it the face goes back to one expression.

The large gap is tessellation, which WebGPU does not have.

On WebGPU, 41 textures a stage is over the default of 16 but under the 48 that Chrome gives on the M1's GPU
([ezengine.md](ezengine.md#on-a-macs-gpu)); on an adapter of 16 the back end must fold them as it does for
Asteroids' 17.

## The CPU

The exe's `.text` is 13.7 MB. A linear sweep with `llvm-objdump` gives 3,672,956 lines; 385,832 of them are `int3`
padding, leaving about 3.29 million instructions (a sweep also decodes some data as code). It is SSE2 code with
little else:

| Class | Count |
|---|---|
| SSE4.1 (`pmulld` 18, `pmaxsd` 5, `pmovsxwd` 4, `pmovzxwd` 4) | 31 |
| `rdtsc` | 68 |
| `prefetchw` | 17 |
| `cpuid`, `crc32`, `cmpxchg16b`, `fisttp` | 4, 3, 3, 2 |
| AVX (one `vandnpd`), `xgetbv` | 1, 1 |
| x87 167, MMX 12, port I/O and `int` 917 | most likely data decoded as code |

The base's CPU reports up to SSE4.2, POPCNT, CMPXCHG16B and PCLMUL, which covers it.

- **TLS**: a template of 129 KB (`.tls`, 0x1F869 bytes) for every thread, and one TLS callback (0x140cd255c), the C
  runtime's initializer for dynamic thread-locals.
- **Exceptions**: 72,368 `.pdata` entries, 34,323 of them chained (the pieces a PGO build splits functions into).
  469 functions have C++ exception tables of the FH3 kind (371 through `__CxxFrameHandler3`, 98 through a local
  `__GSHandlerCheck_EH`); 21 use `__try` (19 `__C_specific_handler`, 2 `__GSHandlerCheck_SEH`); 920 more name
  `__GSHandlerCheck`. FH3 with Microsoft's own `vcruntime140.dll` lifted passes `fixtures/msvc`
  ([journey.md](journey.md)).
- **Threads**: 11 calls of `CreateThread` and 3 of `_beginthreadex`; a job system (`ZWorker::Run`), a file reader
  thread, `SetThreadAffinityMask` and `GetProcessAffinityMask`. No fibers.
- **No code made at run time**: no `VirtualProtect`, `FlushInstructionCache`, `CreateFileMapping` or I/O completion
  ports among the imports or the names loaded.

The DLLs to lift with it, counted the same way: `steam_api64` 898,000 instructions (its own C runtime with AVX and
FMA paths behind checks), `msvcp140` 100,000, `bink2w64` 70,000 (SSE3, SSSE3), `vcruntime140` 17,700,
`vcruntime140_1` 4,000. Not to lift: `d3dcompiler_47` 1.16 million, `Galaxy64` 4.65 million, `stream_engine` 286,000
(OpenSSL: AES-NI, SHA, BMI2, AVX2), HBAO+ 190,000 each (AVX, FMA and AVX2 behind checks), VXGI 152,000, `openvr_api`
61,000.

## Memory

- At start the engine reserves 3 GiB of address space at once (0x1403da07e: `VirtualAlloc(0, 0xC0000000,
  MEM_RESERVE, PAGE_READWRITE)`; on failure, "Unable to reserve %uMB of address space."). It commits from it as it goes.
- Of the 14 other `VirtualAlloc` calls, 10 reserve and commit at once (one from the top of the address space,
  `MEM_TOP_DOWN`) and 4 commit pages inside a reservation.
- `.data` is 31.7 MB in memory (1.3 MB in the file).
- The game asks for the physical memory twice: `GlobalMemoryStatusEx` and `GetPhysicallyInstalledSystemMemory`, one
  call each. It has a warning for settings that need more video memory than there is.

That 3 GiB reservation alone rules out wasm32: with the images and the heap it does not fit in 4 GiB. In wasm64 a
reservation costs nothing until written ([memory.md](memory.md#reserve-commit-decommit-mem2-2026-12-06)), and the
module may grow to 16 GiB. How much a level writes was not measured. For scale, BioShock (a game of 2007 remade)
used 2.3 GB of the module's memory in its first level, and Chrome then held 4.6 GB in the tab and 2.4 GB in its
GPU process. On a 16 GB M1 this is the tightest part.

## The archives

81 `.tiger` files, each under 2 GiB (the largest 2,147,479,880 bytes), in groups:

- the game (`bigfile`, 8 parts) and its English speech (`bigfile_ENGLISH`);
- three updates (`update1` to `update3`);
- four downloadable parts: Blood Ties, Cold Darkness, Endurance, Baba Yaga;
- each update and download with its language files: 65 files (3.2 GB, the English speech among them) hold one
  language each. The downloads come in 14 or 15 languages, not only English.

The index is TAFS version 4 for the platform `pcx64-w`; `bigfile.000.tiger` lists 15,239 entries across its 8 parts.
Data is in CDRM containers of zlib blocks of at most 256 KiB (block types 1, stored, and 2, zlib). Read through, the
archives other than the languages hold 332,693 containers: 21.26 GB of them inflate to 43.89 GB (210 s on one core).
The speech is FMOD FSB4 banks, 8,717 of them, MP3 inside, not compressed again.

The engine reads them on a thread of its own: it waits for a request, moves the file pointer with `SetFilePointer`
and a 32-bit offset, reads with a synchronous `ReadFile` (no `OVERLAPPED`), and signals an event (0x1401a7f05). That
32-bit offset is why each part stays under 2 GiB. Nothing is mapped. In the page these are reads of a folder's file
by ranges, which BioShock's 22 GB already does.

## Sound, movies, input, network, saves

- **Sound**: FMOD Ex is linked into the exe (`cdc\3rdparty\fmod_ex`) with its outputs WASAPI, DirectSound, WinMM,
  ASIO, no sound and a wave writer, and its codecs FSB, FSB5, FSB Vorbis, MPEG, WAV, ASF and tags. It picks
  WASAPI (`mmdevapi`, `fixtures/wasapi`): 48,000 Hz, 2 channels, 16 bits, seen in the runs of RT3. The exe
  also imports `MSACM32`, which the 32-bit runtime answers already.
- **Movies**: Bink 2 through `bink2w64.dll`, its sound through `BinkOpenDirectSound`. Its delay imports name
  `mss64.dll` (Miles, not shipped), which Windows' loader also leaves alone.
- **Input**: raw input for the keyboard and mouse (`RegisterRawInputDevices`, `GetRawInputData`; `fixtures/rawinput`),
  XInput by name, Sony's pads through HID and SETUPAPI (`Libpad`), Steam's controller API through the wrapper, and
  Tobii's eye tracker.
- **Network**: WS2_32, WININET's `InternetGetConnectedState` and `InternetOpenUrlA`, Crashpad's uploads (CRYPT32,
  through `crashpad_handler.exe` and named pipes). Nothing the game needs to run.
- **Saves**: `profile.dat`, `save%d.dat`, `lastauto.dat`, `lastbackup.dat`, `lastcamp.dat`, `replay.dat`,
  `croftmanor.dat`, `colddarkness.dat`, named by a `SaveFileHelper`. The exe has a call for the Documents folder
  (`SHGetFolderPathW(CSIDL_PERSONAL)`, 0x1408c3562), and this page first said that the saves go there. That was a guess
  from the code. Run in Node, the game saves through the wrapper and Galaxy's storage ([above](#the-stores)):
  `Inventory.json` (24 bytes) is written there at the first start, and a second start reads it before it writes
  anything. No file was made under Documents in 7,200 frames. No `.dat` save was made either: the run does not get as
  far as a game, so where those go is not seen yet. `CSIDL_APPDATA` is also asked (0x140c96680): Crashpad's settings.
- **Settings**: the registry key above, with the subkeys `Graphics`, `Input` and `Eyetracking`; among the values
  `Fullscreen`, `ExclusiveFullscreen`, `VSync`, `Tessellation`, `AmbientOcclusionQuality`, `DOFQuality`, `TressFX`,
  `EnableDX12`, `AsyncCompute`, `MaxMultiGPUCount` and `FirstRun`.
- **The launcher**: a settings window inside the exe (Nixxes' `NxApp`), shown at start unless `-nolauncher` is given
  (the switch clears a byte at 0x140c94f7d). Its dialog is most of the USER32 and GDI32 functions the base lacks.
  Other switches: `-benchmark`, `-nixxes`.

## The choices

**Decided on 2026-12-21:** the game is ported unmodified, and GOG's `steam_api64.dll` is lifted and run as
shipped. The runtime answers Galaxy truthfully, as on a PC without the Galaxy client: nobody is signed in. It
writes no answer about ownership of its own. What the wrapper answers the game about Steam (subscribed, the
downloads installed) is GOG's code, unchanged ([above](#the-stores)).

| DLL | Choice | Why |
|---|---|---|
| `ROTTR.exe` | lifted | |
| `msvcp140`, `vcruntime140`, `vcruntime140_1` | lifted | Microsoft's own, as for BioShock and Desire; every import answered |
| `bink2w64` | lifted | 70,000 instructions; 10 imports to add |
| `steam_api64` | lifted, run as shipped | GOG's code: it, not the runtime, answers what the game asks of Steam |
| `Galaxy64` | answered by the runtime: nobody signed in | as `rt/windows-x86/galaxy.c` does for BioShock, for the 64-bit SDK 1.152 and its 13 functions; 4.65 million instructions and a network stack are not lifted for one answer |
| `stream_engine` | answered: no eye tracker | 9 functions; `tobii_enumerate_local_device_urls` finds none (the library `tobii` of `base/windows-x64`, `rt/windows-x64/tobii.c`) |
| `d3d11`, `dxgi` | the base's | the path taken first: `EnableDX12 = 0` in the recipe's registry |
| `d3d12`, `d3dcompiler_47` | not used until RT7 | the base's; Direct3D 11 is the path taken first, not the only one ([the plan](#the-plan)) |
| HBAO+ for Direct3D 11 | not at first | it is one ambient occlusion choice of several, and has a geometry shader of its own; lifting it later costs 190,000 instructions |
| VXGI, DLSS, `nvapi64`, AMD's ADL, Razer's | absent | they belong to a vendor's driver or GPU; the game checks for them |
| `openvr_api`, `EOSSDK` | absent | never loaded |
| `crashpad_handler.exe`, `NvProfileFixer.exe` | not run | `CreateProcessW` fails; the game runs without a crash reporter |
| `dsound` | the base's library | Bink's sound (`BinkSetSoundSystem(BinkOpenDirectSound, 0)`, 0x1401f9508); FMOD plays through WASAPI. One source for 32 and 64 bits (`rt/windows/dsound.c`) |
| `MSACM32` | the 32-bit runtime's, moved to `rt/windows/` | all 6 functions are there |
| `HID`, `SETUPAPI` | answered: no devices | |
| `WININET`, `IPHLPAPI` | answered: no connection | |
| `xinput1_4` | the same answers as `xinput9_1_0` (no pad), and `XInputGetCapabilities` | |

The recipe's registry holds `EnableDX12 = 0`, `Tessellation = 0` and `FirstRun = 0`, and its arguments `-nolauncher`.
Without `FirstRun` the game takes the start for its first and writes its own choice over all of `Graphics`,
`Tessellation = 1` with it. Given the three it kept them and wrote the rest itself. What a player changes wins over
the recipe at the next start: tried with `Tessellation` 1, a size of 1280x720 and lower shadows in the kept registry,
which two further starts left as they were (in Node, 2026-12-21), and with anti-aliasing off, applied in the game's
menu 2 s before the tab was closed (in Chrome, 2026-12-22).

**The game draws its scene at 1280x720.** The recipe's `display = "1280x720"` lets DXGI offer the modes that fit in it,
and the game writes the largest of them as `FullscreenWidth` and `FullscreenHeight`; its RESOLUTION setting offers
nothing larger. Its window and its swap chain are 1920x1080, the base's screen, and its last pass scales the scene up to
them. Speeds and memory on this page are for 1280x720 unless they say otherwise. The memory given here
before 2026-12-22 was called that of 1920x1080, which was the swap chain's size, not the scene's.

Measured on 2026-12-22 in headless Chrome on an M1 with 16 GB, without tessellation, no build running, spans of 30 s
on the first mountain:

| Scene | Frames a second | Median frame | GPU busy | Tab / GPU process |
|---|---|---|---|---|
| 1280x720, on the ridge and climbing, 11 minutes | 27.5 to 32.7 | 31 to 33 ms | 82 to 84 % | 3.7 to 4.1 / 3.3 to 3.6 GiB |
| 1280x720, hanging on the ledge | 28.5 to 29.8 | 32 ms | 83 % | 3.9 / 3.5 GiB |
| 1920x1080, hanging on the ledge, 6 minutes | 22.4 to 22.6 | 43 ms | 92 % | 3.8 / 3.8 GiB |

- The memory is highest for about half a minute after a level is loaded: 4.6 / 3.8 GiB at 1280x720, 4.4 / 4.1 GiB at
  1920x1080. It did not grow over 11 minutes. A computer with less than 16 GB was not tried.
- 1920x1080 was measured with a module that differs in the display's two numbers only. With them and no size kept, the
  game takes 1920x1080 by itself.
- These are from before 2026-12-22's change to buffers read back
  ([ezengine.md](ezengine.md#a-buffer-read-back-while-the-page-reads-on)). With it the ledge at 1280x720 ran at 33.8
  frames a second where the same build without it ran at 30.2 to 30.5 (median frame 27 ms, not 31; the GPU 93 % busy).
  With small default buffers that no longer wait
  ([ezengine.md](ezengine.md#small-default-buffers-written-many-times-a-frame)) it is 35, and the GPU 96 % busy.
- With anti-aliasing off (FXAA is what the game chooses) the ridge ran at 33 to 34 frames a second, for a minute and a
  half.
- **The ice pillar** (the climb before the rope, 1280x720, anti-aliasing off) ran at 13 frames a second, and runs at 36.6.
  One full-screen draw of the light took 42 of the frame's 77 ms: its shader has a table of 256 constants, which the
  translation wrote as a private variable of each pixel
  ([spec/shaders.md](spec/shaders.md#a-table-of-constants)). Written as a constant the draw takes 0.6 ms; both texts
  gave the same bits in both targets in 3 frames. The rope's light shader has no table, and the rope was not slow.
  The film scene after the cave was the same draw, 51 to 68 ms of it: 10.3 to 12.5 frames a second before, 33.5 to 39
  after. Of a frame at the pillar, the two passes over the scene's 3.9 million triangles are now the most, 3 to 4 ms each.
- **Without waiting for the list** (a clear and a copy each frame,
  [ezengine.md](ezengine.md#a-clear-and-a-copy-that-do-not-wait-for-the-list)) the pillar runs at 41.5 frames a second (37
  before, two starts each) and the film scene at 38 to 52 (35 to 48 before at the same nine moments, one start each).
  At the rope the GPU was busy 95 to 96 % of the time already: 22.0 to 22.8 ms a frame, 22.9 to 23.5 before.

## The plan

| # | Milestone | What it needs | How it is tested |
|---|---|---|---|
| RT0 | the census: this page | | |
| RT1 | its code builds | the exe, `msvcp140`, `vcruntime140`, `vcruntime140_1`, `bink2w64` and `steam_api64` lifted together for wasm64 from the installed folder; the count of instructions not lifted and jump tables left | `tests/run.sh rottr`, skipped without the game, as `bioshock` is |
| RT2 | starts in Node, strict (done: [below](#the-start-rt2-2026-12-21)) | Galaxy for 64-bit; the imports the strict run names, one at a time; the recipe's registry; the archives opened; the file reader thread; HID, SETUPAPI, WININET and `stream_engine` answered as absent | `SW_STRICT=1 node web/run-node.mjs` reaches `D3D11CreateDevice` and the swap chain; the log's `galaxy: OnAuthFailure` |
| RT3 | the first frames, in Node and then Chrome | the logos and Scaleform's menu (no Bink movie: by their names the 21 are scenes, level loads and the end, and the first comes with a new game: RT5); the exe's 66 point-to-quad geometry shaders, or their draws left out; `lod`, `sample_pos`, `gather4_po` with a varying offset | frames counted in Node with the null GPU; in headless Chrome on the M1, pictures of the logos and the menu looked at by a person |
| RT4 | the menu | keyboard and mouse through raw input; FMOD's sound through WASAPI or DirectSound, listened to; the settings kept in the registry | a person moves through the menu in Chrome |
| RT5 | in the first level | the archives read by ranges in the page; tessellation off, or answered; pipelines made fast enough; the module's memory and Chrome's measured | the first level's opening in headless Chrome without a WebGPU error; the memory of the tab and of the GPU process written down |
| RT6 | played | saves kept and loaded; the frame rate on the M1 measured | a person plays the first level in their own Chrome |
| RT7 | the Direct3D 12 path (`EnableDX12 = 1`) | DXBC through root signatures in PISCO's Direct3D 12 front end (pipeline states with every stage the game uses), the 193 MB `pipe_cache.bin` read as the game reads it, `D3DCompile` for the shaders the game compiles itself, asynchronous compute | as RT3 to RT5: the logos and the menu, then the first level, in headless Chrome without a WebGPU error |

### The three hardest problems

1. **Tessellation and geometry shaders.** WebGPU has neither. The exe's 66 geometry shaders all turn a point into one
   strip of at most 18 vertices, so each becomes one vertex shader with its own, called for each vertex of the strip
   ([spec/shaders.md](spec/shaders.md#a-geometry-shader-of-points)): done. Tessellation is harder. The game has 88 hull and
   146 domain shaders and 4,643 vertex shaders that feed them, and only a compute pass that tessellates into a
   vertex buffer could draw them. The first try is the `Tessellation` setting off. **I would stop** if, with it off,
   the game still makes its hull and domain shaders and refuses to go on when `CreateHullShader` fails, or if the
   first level's ground is drawn through them, so that a tessellator in compute shaders (weeks) is the only way to
   see it.
2. **The number of shaders and pipelines.** 113,373 distinct shaders, 2.53 GB as WGSL: the image's translated layer
   that BioShock carries (173 MiB for 18,460) would be bigger than the module. Translation itself is cheap (28 s for
   all of them in Node, a quarter of a millisecond each), so it can run in the page as shaders are made. The cost is
   in WebGPU's pipelines, made at a draw. BioShock already lost frames of 0.2 s to that ([bioshock.md](bioshock.md)).
   **I would stop** if, after a first run's record of pipelines, the first level still stalls for more than a second
   again and again.
3. **Memory on a 16 GB M1.** The engine reserves 3 GiB at start. Its textures and buffers pass through the module's
   memory on their way to the GPU, and Chrome then holds about three times the module's memory across its processes
   (BioShock's measure). **I would stop** if the first level needs more than about 10 GB in Chrome's processes even
   with the lowest texture setting, since the Mac would then page and the frame rate would mean nothing.

Not among the three, and done since: Galaxy's storage. The game saves through `ISteamRemoteStorage` and so through
Galaxy's `IStorage`, which BioShock did not need; the 64-bit Galaxy answer keeps its files ([above](#the-stores)).

### What already covers parts

- **BioShock Remastered**: Direct3D 11 from a game, deferred contexts, FMOD Ex lifted, Bink 2 lifted, GOG's stand-in
  for Steam lifted and Galaxy answered, a 22 GB game read from a folder, the constant buffers' cost.
- **ezEngine's samples**: 64-bit Direct3D 11 in wasm64, more than 16 textures a stage.
- **Desire**, **SimplePBR**, `fixtures/msvc`: Microsoft's 64-bit C++ runtime lifted, C++ exceptions (FH3 and FH4),
  SEH over `.pdata`.
- Fixtures: `d3d11` (compute, MSAA, indirect draws, render to texture, a geometry shader made and its draws left out),
  `d3d11-many`, `d3d11-pipes`, `d3d11-queries`, `d3d11-formats`, `dxbc`, `memory64` (the reservation),
  `wasapi`, `rawinput`, `saves`, `user-folders`, `threads`, `waits`, `bigread`, `sse41`.

## The first lift (RT1, 2026-12-21)

`tests/run.sh rottr` builds the six images from the installed folder with the recipe's choices (wasm64, 32 C files,
`-O2`). It checks the images' hashes first and skips without the game (`ROTTR_DIR`). Measured on the M1 with four
jobs:

| | |
|---|---|
| functions | 67,095 in 6 images, 3,867,215 instructions |
| imports | 1,326, of which 196 are between the images |
| jump tables | 958 recovered; 109 `jmp reg` left as indirect calls |
| AVX instructions lifted as traps | none |
| not lifted | 77 instructions (0.002 %) |
| the lift | 10.4 s, 0.88 GB at most |
| the build | 124 s (435 CPU-seconds), its largest process 1.02 GB, no swapping |
| C | 230 MB in 32 files |
| `app.wasm` | 67 MB (17.3 bytes an instruction); Node compiles it in 120 ms |
| a build again, its C unchanged | 15 s |

The census had guessed 4.4 million instructions and 6 to 9 minutes. The real count is lower because the lifter
decodes only the code that can be reached. Clang took 0.11 ms an instruction, a third of what ezEngine's code took.

The 77 instructions not lifted, by kind:

| kind | count | where |
|---|---|---|
| `loop` | 38 | data decoded as code, mostly in two runs in the exe |
| `in` | 14 | data decoded as code (the exe, `bink2w64`) |
| `out` | 8 | the same |
| `rcr` | 6 | `steam_api64`'s static C runtime, its math: real code, two of them `rcr edx,1` |
| `sal` | 5 | data decoded as code |
| `pushfq`, `popfq` | 3 and 1 | Crashpad's `CaptureContext` (a crash's path), and data |
| `sti`, `xlatb` | 1 each | data |

Each of them is lifted as a trap that names its address. Only Crashpad's and `steam_api64`'s are real code. The
first runs in Node did not reach any of them.

212 of the 1,130 imports that go to the runtime have no answer:
- the census's 180;
- 10 more from `bink2w64` (its C runtime's start: `HeapSetInformation`, `SetHandleCount`, the environment);
- `galaxy64`'s 13 and `stream_engine`'s 9, which the recipe marks as the runtime's to answer.

By DLL: user32 50, kernel32 38, the C runtime 35, galaxy64 13, hid 12, gdi32 11, stream_engine 9, crypt32 7,
advapi32 6, winmm 6, msacm32 6, setupapi 4, wininet 4, shell32 3, ws2_32 2, and one each from dbghelp, faultrep,
shlwapi, iphlpapi, uxtheme and comdlg32. The functions the game loads by name are the census's: XInput 1.4,
`version.dll`, `wintrust.dll`, `dsound.dll`, two of IMM's, two of the kernel's display functions and
`EnumDisplayDevicesA`.

## The start (RT2, 2026-12-21)

This is how far it came at first; [the next section](#the-first-frames-rt3) is how far it comes now.
`tests/run.sh rottr` started the build in Node: `SW_STRICT=1`, `SW_CLOCK=16667`, and the recipe's
`-nolauncher`, which skips the settings window. The game's folder is read in place, and nothing is written to it.
On the M1, the run takes about a second from Node's start to the stop. In order:

- The C runtime's start, then Crashpad's. It asks `RtlGenRandom` for bytes and makes the server end of its named
  pipe. Then it fails at `OpenProcess` (error 5, access denied) and the game goes on without it.
- Tobii's client starts and finds no tracker. The game makes no device context.
- `steam_api64.dll` reads `GalaxyConfig.json` and calls Galaxy's `Init` and a sign-in. The sign-in fails at the
  next `ProcessData` (`GALAXY_SERVICE_NOT_AVAILABLE`). The wrapper logs "Authentication failed." and the game goes
  on.
- A DXGI factory, then a Direct3D 11 device at feature level 11_0. It looks for `nvngx_dlss.dll` (DLSS) and does
  not find it.
- 19 archive indexes (`.nfo`) are read; `PATCH1.000.tiger` is looked for and not found. 12 threads start, among them
  `NxInternalRenderThread`, `MessageThread`, `MSFileSource Read Helper` and `cdcMulticore` at three priorities.
- 62 settings are written under `HKCU\Software\Crystal Dynamics\Rise of the Tomb Raider`: the languages, then the
  `Graphics` key. `EnableDX12` is among them. Whether the game read the recipe's 0 or would choose Direct3D 11
  anyway was not traced.
- The window: a popup, 1920x1080 at 0,0. Raw input for the keyboard and the mouse. XInput 1.4 and 9.1.0 are not
  found, so there is no pad.
- The swap chain: 1920x1080, format 29 (`R8G8B8A8_UNORM_SRGB`), 1 buffer. Then a 1280x720 texture of format 26
  (`R11G11B10_FLOAT`), a render target that shaders read: the scene's own size.
- The stop: `hid.dll!HidD_GetHidGuid`, called from a thread of the exe that lists the HID devices.

Without `SW_STRICT`, the start goes past HID and SETUPAPI's device lists, `SetPriorityClass` and
`WaitForMultipleObjectsEx`. Then it makes Direct3D 11 pipelines and translates 8 shaders at run time. It ran until a
300-second timeout, its virtual clock idle at the end.

What the start needed, each a pull request of its own with its test:
- the version of Windows and `version.dll` (#414);
- random bytes from the base's repeatable generator (#416);
- a named pipe's server end and the security descriptors it is made with (#417);
- the system's other answers (#418);
- the window's and the devices' (#419);
- the 64-bit screen as DXGI's output, without which the engine made its device with no adapter and called a null
  pointer (#420);
- the C runtime's (#421);
- Galaxy (#422) and Tobii (#423).

## The first frames (RT3)

**In Node: done** (2026-12-21). The command, to be run after a change to the runtime as well:

```sh
ROTTR_DIR=<the installed game> ROTTR_FRAMES=18000 tests/run.sh rottr      # 900 frames when ROTTR_FRAMES is not given
```

It builds the game with its recipe and runs it strict, on the virtual clock, with the back end that has no GPU. The
first function nothing answers, code that is not lifted, or a GPU record that is not consistent fails it. The
longest run: 18,000 frames, five minutes of the game's time, in 277 s on the M1.

- 0 of the GPU's records inconsistent; 362 different pipelines drawn with; 755 vertex and 2,265 pixel shaders made.
- 3.5 MB a frame sent to the GPU, 177 MiB of GPU buffers at most.
- FMOD opened a WASAPI stream. DirectSound, which Bink's movies use, was not opened.
- 126 of the 1,326 imports have no answer, and the run called none of them.

**A new game, on the host's clock** (2026-12-21; keys sent by a session, three times Up and three times Enter from the
menu). The game then opens DirectSound and its first Bink movie, `LevelLoad_14Expedition.bik`. All 81 s of the movie's
sound are in the recording, at one offset, and equal to ffmpeg's decode of the same file (likeness 0.997 or more). On
the virtual clock Bink's sound is not whole ([spec/sessions.md](spec/sessions.md)). After the movie the game calls
`_itoa_s`, `strtok_s` and `GetDateFormatA`, which nothing answered then: a strict run stopped there.

The run gets no input, and Node draws nothing, so it does not say what was on the screen. The game saves through
Galaxy's storage ([above](#the-stores)), and what it writes to its registry is kept with its saves.

## Played in Chrome

On 2026-12-22 a person played it in their own Chrome on an M1 with 16 GB, on Direct3D 11 at 1280x720, from a new game
over the first mountain to London. Up to there the player found nothing wrong but the faces: no mouth moved in speech.
In London the picture had white blobs, hair was black in small squares, and the sound crackled until the page was loaded
again. What was found and changed for the picture and the faces:

- A texture that is cleared and then only read showed what it held before.
- A pixel shader that asks for the depth test before it runs did not get it, so pixels behind a wall still wrote.
- A vertex shader that reads its vertex's number got one counted from another place, and read another mesh's elements
  or zeros ([above](#the-shaders)).

After that a run in headless Chrome, from a save in London, showed no blob and no square, had no WebGPU error, and went on
into Syria. The sound was given two repairs the same day; that one of them was the crackle's cause was not shown. The build a person plays since is main at `b3607485`: headless, with anti-aliasing off, it had 36 to 38 frames a
second on the first ice wall and 44 on the rope. The tab and Chrome's GPU process took 7 to 8.5 GB together.

Not known: how a person finds the game after London; its pictures beside Windows'; the sound beside Windows';
a gamepad; Direct3D 12 (RT7).

## Not found out

- `EnableDX12`'s default.
- Whether `SteamAPI_Init` goes on because of `init_always_true` (likely, not traced to the byte).
- Where the numbered saves (`save%d.dat`) go: Galaxy's storage, as `Inventory.json` does, or Documents.
- Whether the game makes hull and domain shaders when `Tessellation` is off.
- What `lastauto.dat` in the install folder is for.
