# vkQuake on the Windows x64 runtime (2026-12-12)

vkQuake 1.37.0 (Novum, GPL-2.0; Quake's engine on Vulkan, through SDL3) is the Vulkan game that stands in for a
commercial one ([no-mans-sky.md](no-mans-sky.md): No Man's Sky's Windows build was not at hand). Everything about it
is public: the release is on GitHub, and the game data is LibreQuake, so every check can run in CI. This page is the
census, the oracle, and how far it got on the Vulkan runtime as it was on 2026-12-12. The game's files stay outside
the repository (rule 4): this page holds names and counts only. The recipe is
[recipes/vkquake/recipe.toml](../recipes/vkquake/recipe.toml).

## The release

| | |
|---|---|
| Zip | `vkQuake-1.37.0_windows_x64.zip`, 5,762,231 bytes, sha256 `c2f9a6c591c119681ada626aed029719871790bd8208bbae08b58185b62a7d83` (GitHub's asset; the download matched it); 14 files, no top folder |
| `vkQuake.exe` | 2,635,776 bytes, MSVC (`Built with Microsoft C 195136260`), the Universal C runtime and `vcruntime140.dll` (not in the zip), image base `0x140000000` with relocations; `vkQuake.pdb` (7.9 MB) beside it gives every function's name and line |
| `SDL3.dll` | 2,840,576 bytes, SDL 3.4.12, image base `0x180000000`; it carries 19 DXIL shaders (its Direct3D 12 back ends, never used here) |
| Codecs | `libFLAC-8`, `libmad-0`, `libmikmod-3`, `libmpg123-0`, `libogg-0`, `libopus-0`, `libopusfile-0`, `libvorbis-0`, `libvorbisfile-3`, `libxmp`: MinGW builds, 25 KB to 420 KB each |
| Licences | `LICENSE.txt` (GPL-2.0); the DLLs under their own |

The engine loads `vulkan-1.dll` at run time (`SDL_Vulkan_LoadLibrary`), takes every Vulkan function through
`vkGetInstanceProcAddr` and `vkGetDeviceProcAddr`, and compiles no shader at run time: its 90 SPIR-V modules are
in the exe.

## The data

LibreQuake v0.09-beta (BSD-3-Clause), its "lite" set: `lite.zip`, 55,987,573 bytes, sha256
`428e736b2f01d953e09a08c60bee975bdc4a0ac2219e97fa095c8af41754da83`, from
`https://github.com/lavenderdotpet/LibreQuake/releases/download/v0.09-beta/lite.zip`. The engine needs only its
`lite/id1/pak0.pak` and `pak1.pak`; it looks for `id1` below its current folder, which is the exe's.

A recipe (schema 1, [spec/recipe.md](spec/recipe.md)) unpacks one archive and fetches only file inputs, so the data is
a folder input: `pisco build recipes/vkquake --input data=<lite/id1>` (or `DATA=<folder>`), checked by its tree
digest over the two files, `sha256:8c2d72e03ce8fdd5fe56552388a22611c0aa1f475658fb40e7abf6745afc8448`. The release is
fetched by its url. `pisco build recipes/vkquake --input release=<zip> --input data=<folder> --files-only --lock`
found both inputs with the recipe's sha256 and gave 15 files, tree `sha256:26a0097d…` (recipe.lock).

## The census

The lifter as of #275 (an import table that is not 8-aligned in `libxmp.dll`), ten images:

| | |
|---|---|
| Lifted | 13,010 functions (15,486 entries from the exception tables), 1,012,202 instructions, 1,338 imports (233 between the images) |
| Switches | 391 jump tables recovered; 126 `jmp reg` left as indirect calls |
| Not lifted | 24 instructions: 11 `vpmullq` (EVEX), 6 `rcr`, 2 `fsin`, 2 `fcos`, 2 `outsb`, 1 `in`; none ran |
| Built | 15.6 MB of wasm in 16 C files, 48 s |

What the images import from the system (698 names), against the windows-x64 base on 2026-12-12: 542 implemented,
156 not. By DLL (implemented / imported):

| DLL | | DLL | |
|---|---|---|---|
| kernel32 | 165 / 182 | vulkan-1 | 80 / 80 |
| user32 | 79 / 144 | msvcrt | 75 / 81 |
| gdi32 | 7 / 24 | the UCRT's API sets | 96 / 98 |
| shell32 | 3 / 12 | vcruntime140 | 10 / 12 |
| imm32 | 3 / 11 | ole32 | 10 / 11 |
| setupapi | 3 / 8 | advapi32 | 5 / 6 |
| version | 0 / 3 | dbghelp, winmm | 4 / 4, 2 / 2 |
| ws2_32 | by ordinal (19) | oleaut32 | 0 / 1 (`#6`, SysFreeString) |

The census does not map `ws2_32.dll`'s ordinals to names (the runtime does: `IPv4 UDP Initialized` printed, no stub
was called). Most of what is not implemented is SDL3's: menus, dialogs, the clipboard, icons, GDI drawing and
OpenGL's pixel formats, the console, hooks, version resources. None of it is called on the way to the demos.

## What the runtime gained

Each was called on the way to the first frames (found with `SW_STRICT=1`, as Wine does them):

- **SDL3's video start**: window properties (`SetPropW`, `GetPropW`, `RemovePropW`); `CallWindowProcW`;
  `RegisterWindowMessageA/W` and `RegisterClipboardFormatW` (one table, numbers from `0xC400`); `SetClassLongPtrA`;
  `GetMenu`; `DestroyCursor`; `ClipCursor` keeps its rectangle, with `GetClipCursor` and `PtInRect`; the screen's
  device context (`GetDC`, `ReleaseDC`, `CreateDCW`, `DeleteDC`, `GetDeviceCaps`: 1920x1080, 32 bits, 96 dpi, 60 Hz),
  `CreateCompatibleBitmap`, `GetDIBits` (the format query SDL makes: 32 bits, `BI_BITFIELDS`), `DeleteObject`;
  `GetICMProfileW` (none); `EnumResourceNamesW` (from the image's `.rsrc`); `VerSetConditionMask` and
  `VerifyVersionInfoW` (Windows 10.0.19045); `SetErrorMode`, `SetThreadExecutionState`; `RegisterDragDrop`,
  `RevokeDragDrop`, `OleInitialize`; `SHGetFolderPathW` (with `CSIDL_FLAG_CREATE`).
- **Raw input** (SDL's thread "SDLRawInput"): a record goes to the thread that registered for it, as `WM_INPUT` in
  the queue when that thread reads it, otherwise kept for `GetRawInputBuffer`; `GetQueueStatus`,
  `MsgWaitForMultipleObjects` (`QS_RAWINPUT` and the other queue bits); `GetRawInputDeviceList` and
  `GetRawInputDeviceInfoA` (one mouse, one keyboard).
- **The keyboard**: `GetKeyboardLayout` (en-US), `GetKeyboardState`, `MapVirtualKeyW`, `ToUnicode`.
- **IME** (`imm32.dll`, rt/windows/imm32.c): a system without one; `ImmGetContext` gives none.
- **Device notifications** (`setupapi.dll`, rt/windows/setupapi.c): `SetupDiGetClassDevsA` gives an empty set,
  `SetupDiEnumDeviceInfo` answers `ERROR_NO_MORE_ITEMS`.
- **The C runtime**: `GetCurrentDirectoryA` (the engine's base folder); `__stdio_common_vfscanf` (`fscanf`, the
  demo files' header); `_putenv`, `_putenv_s`; MinGW's `_lock`, `_unlock`, `__dllonexit` for 64-bit DLLs;
  `GetModuleHandleExA`, `CheckRemoteDebuggerPresent`, `RtlAddFunctionTable`.
- **setjmp and longjmp for 64-bit code** (rt/msvcrt.c, rt/ucrt.c): below.

### setjmp and longjmp

Quake leaves a game with `longjmp`: `Host_EndGame` (host.c:208) jumps back to `_Host_Frame`'s `setjmp`
(`__intrinsic_setjmp` from `vcruntime140.dll`) at the end of each demo. The 64-bit runtime had a setjmp that returned
once and a longjmp that stopped the program, so the first demo's end stopped it.

It is now as for 32-bit code: setjmp fills MSVC's `_JUMP_BUFFER` (rbx, rsp, rbp, rsi, rdi, r12 to r15, the return
address, MXCSR, xmm6 to xmm15) and keeps, in its `Frame` field, the entry stack pointer of the lifted function's
landing (rt/cpu.h `LANDING`); longjmp finds that landing, restores the registers and resumes at the return address
as an exception resumes at a pad. No `__finally` block or destructor between the two runs (Windows' longjmp unwinds
through them; Quake has none there).

The lifter makes the return address of each 64-bit call to a setjmp import a landing pad, as it does for 32-bit
`_setjmp3` (#283: calls through an import thunk and `call [rip+slot]`). In vkQuake the two calls (`_Host_Frame` and
`SCR_DrawGUI`) become pads and the demos loop. Code lifted without those pads must be lifted again: at the setjmp the
innermost landing is then an outer function's, and the longjmp resumes there at an address that is not one of its
pads ("indirect call or jump to 0x1009182e, which is no lifted function").

## The oracle

`-condebug` writes the console to `qconsole.log` in SDL's preference folder
(`C:\Users\player\AppData\Roaming\vkQuake\`), which the runtime does not keep; the same lines go to stdout and to
`OutputDebugStringA`, which is what was compared. No Windows or Wine run was at hand (Wine would need MoltenVK for
Vulkan), so the oracle is the engine's own lines and what the source says each means.

The lines that describe the machine, not the game:

| Line | Here | Where it comes from |
|---|---|---|
| `Detected 1 CPUs.` | 1 | SDL's count of the CPUs (`GetSystemInfo`) |
| `Steam library not found.` | | no `steam_api64.dll` (Steam's library is optional) |
| `Using Vulkan 1.1` | 1.1 | `vkEnumerateInstanceVersion` |
| `Instance extensions:` | `VK_KHR_surface`, `VK_KHR_win32_surface`, `VK_KHR_get_surface_capabilities2`, `VK_KHR_get_physical_device_properties2` | the runtime's list |
| `Vendor: Unknown (0x0)`, `Device: PISCO on WebGPU` | | `VkPhysicalDeviceProperties` |
| `Device extensions:` | `VK_KHR_swapchain`, `VK_KHR_get_memory_requirements2`, `VK_KHR_dedicated_allocation` | the runtime's list |
| `Using D24_S8 depth buffer format` | | the depth formats the device reports usable |
| `Entity SSAO requires subgroup operations` | | no subgroup operations reported |
| `Using FIFO present mode` | | the present modes offered |
| `SDL audio driver: wasapi - Speakers (PISCO), 32768 bytes buffer` | 44,100 Hz, 2 channels | the runtime's WASAPI device |
| `Exe: 03:10:38 Oct 12 2026` | | the exe's build time (the same on every machine) |

The rest are the game's and must match on any machine: `Initializing vkQuake 1.37.0`, `Playing registered version.`
(pak1.pak found), `3 demo(s) in loop`, the three demos' `VERSION 1.09 SERVER (22264 CRC)`, their map titles
(`Baseless Base Banter`, `Cruel Cave Conundrum`, `Mountainous Mining Menace`), `Using protocol 15`, and the sizes in
the `Allocating …` lines (16 KB, 264 KB, 91 draws, 107 KB for the first demo). `Couldn't load
sound/player/slimbrn2.wav` and `Couldn't load 'localization/loc_english.txt'` are LibreQuake's lite set, which lacks
them.

## Progress (2026-12-12)

The runtime of this tree (with the Vulkan files as other work left them that day), the lifter with the setjmp change,
Node 26, `SW_CLOCK=16667`, the recipe's arguments (`-window -width 1280 -height 720`), 55 of the shaders translated
(`tools/shader-prep.mjs`):

- **Node, strict** (`SW_STRICT=1`): no stub called. 600 frames presented, exit 0; the swap chain is 1280x720, FIFO,
  2 images. With `SW_EXIT_FRAMES=12000` the three demos play and the loop starts again at demo1 (three longjmps),
  exit 0.
- **Node, not strict**: the same, no stub logged. `+timedemo demo1`: `4527 frames 75.5 seconds 60.0 fps` (the
  virtual clock), 1.75 s of the machine's time; the null GPU back end draws nothing.
- **Chrome** (`tools/run-chrome.mjs`): with the Vulkan files as they were at 11:30, `GPU=host`, the console reached
  the first demo's `Allocating visibility buffers` and stopped there. With VK2 and VK3 as they were committed (#282),
  SwiftShader, the three demos loop (7 demo starts in 120 s), no WebGPU error, but the canvas is black: of 484
  presents' work, 21,328 draws and 946 dispatches ran, and 54,032 draws and 471 dispatches were skipped because their
  shaders have no translation (below). The skipped compute (about one a frame) is `update_lightmap_8bit.comp`, not
  the one that writes the picture: that is `postprocess.frag`, a draw into the swap chain image.
- **Chrome, with 67 of the shaders translated** (below; `tools/shader-prep.mjs` wrote them next to the exe), a session
  of a shot each second for 20 s: the first demo's picture, walls, monsters and items, from the first shot (frame 61)
  to the last (frame 1201). 1,162 presents, 161,466 draws, no WebGPU error, nothing skipped. Frames a second between
  shots (the virtual clock does not pace frames, and the machine was never idle: other builds ran, a load average near
  20, so they vary from run to run): SwiftShader 18 to 21 in one run, 13.4 to 20.6 in another, 11.7 over frames 601 to
  1201 in a third; `GPU=host` (Apple Metal) 108 to 120 in one, 98.7 to 120.6 in another. The first second, while the
  pipelines are made, is slower (6.3 and 11.3). `postprocess.frag` reads the scene's target (rgba8unorm) as an input
  attachment and draws into the swap chain image (bgra8unorm) as a render pass's attachment, and that reaches the
  canvas.

Without `-window` (vkQuake's default, full screen at the desktop's size), Node, strict: 4,000 frames presented to
`SW_EXIT_FRAMES`, demo1 then demo2 (which starts between frames 3,500 and 4,000); with 12,000 the three demos play and
demo1 starts again; exit 0, no stub called. Both swap chains (the second after `quake.rc`) are 1920x1080. In Chrome
600 frames, the same swap chains. Before, only 8 frames were presented: `GL_CreateSwapChain` (gl_vidsdl.c:2553)
returned false every frame after `quake.rc`, because the surface's `currentExtent` (the window's client area) was not
`vid.width` by `vid.height`, which come from SDL's idea of the window's size, and SDL learns a size it asked for only
from `WM_WINDOWPOSCHANGED`. The window (rt/gdk/window.c) now sends what Windows sends, in Wine's order:
`SetWindowPos`, `MoveWindow` and `ShowWindow` send `WM_WINDOWPOSCHANGING` and `WM_WINDOWPOSCHANGED` (and
`WM_SHOWWINDOW` first when the visibility changes), `DefWindowProc` answers the second with `WM_MOVE` and `WM_SIZE`,
and `SetWindowLong` of a style sends `WM_STYLECHANGING` and `WM_STYLECHANGED`. What vkQuake's window received
(`SW_TRACE`), created hidden at 1280x720: three `SetWindowPos` that change nothing but its frame (one
`WM_WINDOWPOSCHANGED`), the move to 320,180 (`WM_WINDOWPOSCHANGED`, `WM_MOVE`); `WS_POPUP` added to its style
(`WM_STYLECHANGING`, `WM_STYLECHANGED`); `ShowWindow`'s `WM_SHOWWINDOW`, in whose handling SDL makes it full screen:
the style without its frame (`WM_STYLECHANGING`, `WM_STYLECHANGED`), then `SetWindowPos` to the monitor's rectangle
(`WM_WINDOWPOSCHANGING`, `WM_WINDOWPOSCHANGED`, `WM_MOVE` 0,0, `WM_SIZE` 1920x1080); then `ShowWindow`'s own
`SetWindowPos` with `SWP_SHOWWINDOW` (`WM_WINDOWPOSCHANGING`, `WM_WINDOWPOSCHANGED`). The display is one monitor of
1920x1080 (rt/windows-x64/desktop.c), not the page's canvas: the canvas takes the swap chain's size. Its one mode is
what `EnumDisplaySettings` lists; `ChangeDisplaySettingsEx` answers success for any mode and changes nothing, as
before (Windows would answer `DISP_CHANGE_BADMODE`).

### Ray traced shadows

On the native host ([native-host.md](native-host.md)) the device has ray queries, vkQuake says `Using ray queries`, and
`r_rtshadows` (default 2) works: the light of rockets, explosions and flashes stops at walls, doors and models. A level
has about 60 structures; about 10 are updated a frame. 72 of its 77 shaders translate now, the two with ray queries among
them. The device there also has 10-bit lightmaps (`Using A2B10G10R10 color buffer format`): with 8 bits a light near a wall
stopped at half its brightness. The page has them where the browser has `texture-formats-tier1`.

Its image is for that host too (`[run] native`): PISCO Play opens it in a window of its own, and so does `pisco run
vkquake --window`, full screen with `r_rtshadows 3`. The image has the 72 shaders. Without an image, full screen at the screen's own size, its settings and saves kept (`game`: the exe's folder, `id1` in it, and
`shaders` from `tools/shader-prep.mjs game/vkQuake.exe game/SDL3.dll --out game/shaders`):

```sh
SW_GPU=native SW_WINDOW=full SW_SAVES=<folder> node web/run-node.mjs out/vkquake/app.wasm game/vkQuake.exe -fullscreen +vid_desktopfullscreen 1 +r_rtshadows 3
```

### The shaders

`tools/shader-prep.mjs` on the exe and SDL3.dll: 90 SPIR-V modules (53 fragment, 15 vertex, 22 compute). vkQuake's
are 77 (44 fragment, 11 vertex, 22 compute): 39 translated at first, 67 now.

What a frame skipped in Chrome before (SwiftShader, 428 presents): `world.frag` 46,736 draws (about 109 a frame),
`postprocess.frag` and `wboit_resolve.frag` one a frame, `update_lightmap_8bit.comp` 415 dispatches.
`screen_effects_8bit.comp` was never dispatched: vkQuake uses it only with its screen effects on.

What `web/gpu/spirv-prep.js` now changes before naga (the JSON's notes count the modules):

| Modules | The change |
|---|---|
| 19 | An input attachment (`Dim SubpassData`) is a 2D image fetched at the pixel's own coordinates (FragCoord). The runtime writes it as an SRV already. |
| 35 | A struct whose first member is past offset 0 gets members in front that fill the gap. vkQuake's fragment push constants are `{ vec3 fog_color @64; float fog_density @76 }`; naga started them at 0, and every alias model was flat red. The indices into such a struct move at every level (one inside another struct). `tests/run.sh spirv` checks the bytes, `vulkan` draws with such a block (`vkpush`). |
| 10 | The same for a hole between two members, and at the end of an array's element when the stride is more than its size. The world's vertex shader has `{ mat4 mvp @0; uint instance_base @84 }`, and naga put the second at 64, where the fog's red is (0.3 on a map without fog). Each door, lift and moving wall was drawn with a transform that is not there, and was gone. An array of numbers with such a stride, outside a uniform block, naga still closes, without a word (`tests/spirv-known.txt`). |
| 2 | A uniform texel buffer (`Dim Buffer`) is a read-only storage buffer of words, read by a function that decodes the format the view has (the override `<name>_format`, a DXGI format the back end sets). |
| 2 | An array of images or samplers is one binding an element, at `@binding(901)` and up for the elements past the first. A dynamic index picks among them with `select`. |
| 9 | An `OpSpecConstantOp` of 32-bit scalars stays a specialisation constant: a WGSL override initialised from the others (`world.frag` and its 4 OIT variants, `fte_particles.frag`, `ssao_evaluate.comp` and a variant of each). In `world.frag` it is `override_type: f32 = select(2f, 8f, ...)` of the constant `@id(4)`. |
| 1 | A table of constants is a constant of the module, not a local array filled at each read ([spec](spec/shaders.md#a-table-of-constants)). It is the 3 corners of a vertex shader that covers the screen, so vkQuake is no faster for it. 8 more modules have local arrays, of 1 to 8 elements, all filled with computed values: they stay. |
| 2 | Chrome refuses `workgroupBarrier` in control flow that depends on workgroup memory (`update_lightmap`). A load of a workgroup atomic whose value decides whether a barrier runs (followed through naga's lets and variables to an if's condition) becomes `workgroupUniformLoad`; other loads stay. A first version changed every load before the last barrier, and Chrome then refused a reduction that reads the sum in thread 0 only. |

A storage buffer the shader never writes (`NonWritable`) is marked `readonly` in the JSON, and the back end does not
read it back after the work. Before, the visibility buffer that `indirect.comp` reads was read back after each
frame's compute, over the visibility the CPU had already written for a later frame. The world's indirect draws then
had 15 or 0 indices instead of 621 or 189, and the world was black until something stalled the ring (the first
shot). The same change halved the readbacks (1,157 instead of 2,314 for 1,162 presents).

The 10 that do not translate are for features PISCO does not report, and vkQuake made no pipeline with any of them
in Node or Chrome:

| Modules | Why | Needs |
|---|---|---|
| `skinning.comp`, `skinning_8.comp`, `mesh_interpolate.comp` | `SPV_KHR_physical_storage_buffer` | buffer device address |
| `update_lightmap_8bit_rt.comp`, `update_lightmap_10bit_rt.comp` | an acceleration structure | ray queries |
| `ssao_mip*.comp` (4) | image atomics (storage class Image) | subgroups (vkQuake: "Entity SSAO requires subgroup operations") |
| `ssao_composite_msaa.frag` | an initializer that does not match its type | MSAA and subgroups |

`tools/dxbc-wgsl/webgpu-check.mjs` on the 67 (Chrome, SwiftShader): 50 make pipelines. Of the 17 refused, 8 are the
check's own targets (an OIT shader's one-component output against its rgba32float target; in the game they draw),
`md5_8.vert` has 13 vertex buffers (WebGPU: 8), 2 need `f16`, and 6 write storage formats SwiftShader lacks (r8unorm,
rg16float, rgb10a2unorm: SSAO and the 10-bit variants).

What is still wrong in the picture:
- No status bar and no view model. LibreQuake's `demo1` is one of its menu camera demos (its progs.dat has
  `LQ_PlayCameras` and `lq_camera`), so the status bar may not be expected. Not compared with a native run.
- The first demo's camera does not move in 20 s, so moving views, water, particles and dynamic lights were not
  looked at.

SDL3's 19 DXIL shaders need `target/dxil2spv`, which was not built. They belong to its Direct3D 12 renderer and are
never used.

### The frame rate: what compute writes stays on the GPU

A trace of the page with `GPU=host` (frames 600 to 4,200 of demo1, `-window -width 1280 -height 720`, about 120 a
second): the app's thread was 96 % in `vkWaitForFences`, and the page's main thread 49 % idle. Each frame's first
submit runs `indirect.comp`, which writes the world's index buffers and indirect draw arguments (110,268 and 1,820
bytes) into device-local memory. The back end read them back into guest memory after that submit and waited for the
GPU before it decoded the next one: one read back a frame, 3.4 ms a frame of waiting. The page, the GPU and the app
took turns.

Memory the app cannot map (memory type 0) is now `GPU_RESOURCE_WRITE_ONLY` (rt/windows-x64/vulkan.c bind_buffer):
what the GPU writes there is held on the GPU and not read back, as Direct3D 11's buffers without CPU read access are.
Uploads went from 7.7 to 4.8 MB a frame, as the held bytes are no longer sent again. The copies that take such a
buffer's bytes through guest memory have them read back first (`GPU_L_BUFFER_HOME` with keep, vulkan_cmd.c home()):
an unaligned `vkCmdCopyBuffer` (its source, and its destination's part words), and a copy between it and an image
whose rows the back end cannot copy on the GPU. `vkcompute` checks each of them against the oracle. Fills and
updates need nothing: the back end homes a `GPU_L_MEM_` operation's whole words. A buffer that aliases another's
memory would still see that buffer's old guest bytes; vkQuake does not do that.

Frames a second between the shots at frames 600 and 4,200 (`GPU=host`), or 300 and 900 (SwiftShader), each value
one run, before and after taken in turn, with other agents' builds and browsers running (load average 9 to 19 on
the 8 cores):

| | Before | After |
|---|---|---|
| `GPU=host` (Apple M1) | 126.1, 104.0, 119.8, 100.3, 101.9, 113.7, 119.4, 120.5, 117.2, 121.7, 104.2 (median 117) | 234.3, 185.0, 208.2, 157.3, 156.6, 160.7, 183.0, 198.0, 202.8, 197.2, 192.1, 184.3 (median 188) |
| SwiftShader | 12.7, 11.7, 10.0, 14.1, 13.5, 13.1, 10.1, 9.7, 10.5 (median 11.7) | 16.8, 11.7, 10.1, 15.2, 14.4, 10.2, 10.2, 10.9, 12.8 (median 11.7) |

Read backs a run: 2,347 for 2,352 presents before, none after. After, the frame is the page's main thread's time
(89 % busy in a trace: `writeBuffer` and bind groups), so it falls more with the machine's load. SwiftShader runs
its shaders on 8 threads of its own, and with the other agents' load its numbers are noise (after was ahead in 7 of
the 9 pairs). On a quieter machine (load 4 to 9) the change to bind_buffer alone measured 124.1, 124.5, 119.2
before and 238.8, 242.9, 233.3 after with `GPU=host`, and 19.9, 20.5, 20.7 against 22.4, 21.8, 22.7 on
SwiftShader. Shots with one a second: the same frames differ by 1 or 2 pixels of 1 or 2 levels in a few shots, as
two runs of the same build do.

Then the page's main thread: two more changes, in the same pull request.

- **Vertex and index bytes a draw reads.** `vkCmdBindIndexBuffer` and `vkCmdBindVertexBuffers` only store the
  binding; each direct draw sends `GPU_L_IB` and `GPU_L_VB` sized from its own arguments (`firstIndex + count`
  indices; `firstVertex + count` vertices, or `firstInstance + instanceCount` for a slot that steps per instance; an
  indexed draw's vertex range from the largest index it reads, in a host-visible index buffer the GPU does not
  write). Before, each bind sent everything from the bound offset to the buffer's end: 4.7 MB a frame went to 3.3.
- **Bind groups kept across segments and frames** (web/gpu/backend.js, [hosts.md](hosts.md)): about 8 made a frame
  where 170 were.

All three together against main, interleaved, load average 19 (`GPU=host`, frames 600 to 4,200): 93.7 and 108.4
frames a second before, 224.4 and 245.1 after. The 40 shots of one a second: 2 of them differ by 1 pixel of 1 level,
as two runs of the same build do.

### Next

1. The picture against the oracle's: a native run of the same demo frames, the status bar, demo2 and demo3. A
   native build is quick: vkQuake 1.37.0's source, meson and ninja (in a Python virtualenv), Homebrew's SDL3,
   Vulkan loader, MoltenVK, glslang and spirv-opt, the four optional codecs off (`-Duse_codec_mp3=disabled`, and
   flac, vorbis, opus), with a few lines in `gl_vidsdl.c` that run `screenshot` every N presents. Run from a
   terminal with `+host_framerate 0.0166667` and LibreQuake's `id1`, its window presented about 20 frames in 5
   minutes (11 % of a CPU; macOS throttles a window it does not show), and that one shot is of `lq_e0m1` with the
   gun and crosshair, while PISCO's first second is another demo's camera. So the run needs its window in front,
   and the demo the game starts with must be the same in both.
2. The frame rate in Chrome (`GPU=host`, the M1, frames 600 to 4,200 of one session, runs interleaved). Each
   change, frames a second before and after:

   | change | before | after |
   |---|---|---|
   | device-local buffers sent once (web/gpu/backend.js `sent`; load 15 to 20) | 256.5-262.2 | 279.5-280.9 |
   | large mapped ranges compared with a copy of what was sent, 4 KiB at a time, only the pages that differ sent (load 7 to 10) | 319.4-342.2 | 374.5-392.0 |
   | the compare a wasm module with SIMD (web/gpu/shadow.js), the copy kept equal to the GPU's bytes | 398.8-403.0 | 470.0-483.0 |
   | a draw sets only the pass state that differs (2.8 calls a draw, was 9.3) | 475.6-479.3 | 489.9-493.1 |
   | a fence signalled once the page has handled the work before it (at most 8 ahead of the GPU) | 479.4-493.5 | 596.2-602.6 |
   | a draw reuses its last bind groups, pipeline and pass when their inputs are the same objects | 600.8-604.3 | 645.8-668.1 |
   | a binding taken again when its descriptor words are the same (73 % of them) | 647.0-655.2 | 664.9-691.1 |
   | three frames in flight, not two (rt/gpu_ring.c), and up to 24 fences signalled ahead of the GPU, not 8 | 617.0-696.0 | 729.5-755.6 |
   | a draw does not await when its shaders and pipeline were made before (it returns no promise) | 758.6-761.2 | 784.1-807.0 |
   | root constants in one array, and less made a draw ([hosts.md](hosts.md)) | 783.4-818.8 | 836.0-853.8 |
   | bind groups by a tree of maps; a mapped buffer's changed pages found in one call; tables, blend factors and stencil references read without a view; a mapped buffer compared once a submission (`GPU_R_SUBMIT`); a compared buffer's ranges less than a page apart merged (six runs each, main after each) | 810.0-855.8 | 847.2-896.8 |

   Four frames in flight with 32 fences ahead measured 773.1-777.2 against three's 737.3-752.0, but would keep a frame
   more of the player's input queued than DXGI's default (33 ms more at 30 frames a second), so three were kept.

   Those rows' frames in flight were more than they said. The back end wrote the page's present count when the GPU
   had run a frame, not that frame's: by then the page was about 6 presents ahead (the sum over a run, 23,965 for
   3,959 presents), so `rt_gpu_present`'s three frames were about 7 against the GPU, and in a game the GPU holds back
   only the 24 early fences would have limited them. Written as the frame's own count (2026-12-13), the page is about
   2.5 ahead when the GPU is done, and vkQuake runs 804.6-837.9 frames a second against 879.0-898.6: the cost of the
   three frames chosen above.

   With the three frames held, a frame's trip is the limit: from the present's submit to its `onSubmittedWorkDone`,
   2.73 ms on average (3,633 frames: 1,049 under 2 ms, 1,775 from 2 to 3, 809 longer), about 1,100 frames a second
   for three in flight against the 829 measured. Measured the same after the fix: the empty clear passes carried
   into the next list (806.2-831.6 against 801.3-841.5), and an execute's last command buffer held and submitted
   with the present's (one submit for both in every frame: 792.2-801.3 against 786.9-815.7).

   The last row's changes were measured one at a time too, in rounds of three runs: 0.5 % to 5 % each, more in sum
   than the row. Two of them had measured nothing before (below: one compare a submit, the records without a view).
   With three runs a side and rounds that differ by 5 %, only the row's six runs a side say much: about 4 %.

   Where the time goes after the last row (2026-12-13):
   - The page's main thread waits for the next record 48 % of the time (1,452 ms of 3 s, 1,052 waits, about 1.4 ms
     each, by `performance.now` around the ring's `waitAsync`), and handles records the rest. Its own profile:
     the compare 10.4 %, `bindGroups` 7.5 %, `execute` 4.9 %.
   - The app's main thread (a worker's CPU profile): busy 99.7 %, of which waiting in `rt_gpu_present` 31.8 % and in
     `vkWaitForFences` 29.6 %. The same app with Node's null back end runs frames 600 to 4,200 in 0.95 s (3,800 a
     second), so its own work is not the limit.
   - The GPU process's main thread: 1,298 ms of 1,943 in tasks, 12,234 WebGPU flushes (about 7 a frame) of 0.092 ms.
   - Frames in flight (`rt_gpu_present`) 4 or 6 instead of 3: 819.9-889.5 and 826.5-852.0 against 867.2-887.8.
   So the page, the app and the GPU process each wait for another part of the time: what is left is the trip of a
   frame through all three.

   The last row matters more where the page is the limit: a Vulkan program of 4,000 small draws a frame, each with its
   own push constants (now `fixtures/vulkan/vkdraws.c`), 162.1-164.6 frames a second against 125.4-128.1, the same picture. Its
   trace before: the page's main thread busy 1,923 ms of 1,975, about 2 µs a draw, of which `draw` 259 ms and
   `texelFormats` 97 (both awaited each draw), `bindGroups` 267 and the loop over the records 460.

   Later the same day, by vkdraws' page profile (interleaved runs; the absolute numbers move by up to 20 % between
   batches, with the machine's state):
   - A draw's viewport and scissor worked out only when the records gave new ones (#343): 430.5-433.7 against
     401.1-405.7. A root constants record's words copied by a loop, not `copyWithin` (#344): 448.4-450.9 against
     436.6-448.1. A list read through a view of the ring, not a copy (#345): 373.0-376.4 against 355.4-365.8.
     vkQuake measured the same with each.
   - Measured nothing or worse, and dropped:
     - vkQuake's two empty clear passes a frame (the clear recorded at the end of one command list, drawn into in
       the next) carried into the next list's pass: 825-885 against 845-909; carried across the present too:
       862-889 against 866-893.
     - `bindGroups`' arrays and memo objects used again instead of made each draw: vksets 252-269 against 273-281,
       vkdraws 415-440 against 457-464. Only the memo objects: 254-274 against 276-278.
     - vkdraws without its root constants' upload (pictures wrong): 522-527 against 437-439, so the 1 MB a frame
       (4,000 blocks of 256 bytes, 16 bytes used in each) is worth 19 %. Sent packed, 4 words a block, and spread
       into the blocks by a compute pass: 424-513 against 452-465, no clear gain. Sent through a pool of mapped
       buffers and `copyBufferToBuffer`: in two batches 504-510 against 431-439, in two others 385-448 against
       449-467, and vkQuake 5 % slower unless only large uploads take that path. The binding's 256-byte step
       is WebGPU's `minUniformBufferOffsetAlignment`. A dynamic offset would let one bind group serve every block,
       but the pipelines' layouts are `'auto'`, which has none.
   - vkQuake at 640 x 360: 1,015.6-1,029.2 against 882.4-900.5 at 1280 x 720 (14 %).

   Before the last row, the page's main thread looked like the limit: in a trace, its tasks take 90 % of the time
   (2,652 ms of 2,952), the compare (`js-to-wasm`) is 11 % of its samples (0.156 ms a frame by `performance.now`,
   about 2.8 MB),
   `bindGroups` 9.6 %, `execute` 9.4 %. The GPU process's main thread is busy 60 %. Five changes that took work off
   the page's main thread measured the same as before (4 interleaved runs each, means):
   - A batch compare, one wasm call for a whole range writing a flag a page, instead of one call a page: 671 and
     674 (medians).
   - The compare loop unrolled to 128, 256 or 512 bytes a turn: the same speed in Node (36 GB/s each input).
   - A range compared once a submit, not once for each of the two command buffers that bind it (a third of the
     bytes; the second compare read cached bytes): 692 before, 683 after.
   - The commonest records (tables, 386 of 839 a frame) decoded without a view of their words, and the blend
     constant and stencil reference set only when they change: 695 before, 699 after.
   - The compare on a worker of its own, started as an execute begins (its page flags served 9,662 of about 9,700
     compares): 672.6 before, 676.8 after. The page's tasks then take 2,489 ms of 2,955 and the GPU process's
     1,918 (was 1,767).
   Also measured: the memory type the app maps offered not coherent too, so the app would say what it wrote
   (`vkFlushMappedMemoryRanges`): vkQuake prefers it, then flushes all 5 MB of its mapped memory every frame, and ran
   at 555 against about 670. Chrome with its baseline wasm compiler off (`--js-flags=--no-liftoff`): 669 and 656.
   With quarter the pixels: 7 % more. Frames in flight (rt/gpu_ring.c `rt_gpu_present`, 2 then), with 8 fences ahead: with 3, 589.2, 558.1, 572.1 against 701.8, 656.5, 698.5; with 1, 692.5, 646.1, 630.1 against 661.1, 659.1, 697.6. vkQuake built as wasm64 with the heap above
   4 GiB: the same (705.2, 687.3 against 707.4, 690.0).
   A draw without an await when its shaders and pipeline are there (the three helpers it awaited return what they
   have): 683 before, 685 after (8 runs each, interleaved, both orders). In a trace of 2,950 ms (about 1,950 frames),
   the page flushed WebGPU's commands 17,236 times, about 9 a frame (its tasks, three of them the fences' callbacks),
   and the GPU process spent 1,554 ms on those flushes, 0.089 ms each: nearly all of its time. Its 174 presents there
   are Chrome's compositor at 60 Hz, not the app's frames.
   0.15 ms of busy work added to the page each frame (a tenth of a frame) measured the same (661.6 before, 657.4
   after, 3 runs each): the page has time to spare. The app waits on its fences and on the present cap
   (`rt_gpu_present`), and the back end raises the present count when `onSubmittedWorkDone` says the GPU has run the
   frame, so the frame's time is the trip through the GPU process and back.
   So the limit is no longer one thread's work of ours but the page and the GPU process together.
   After the last row (three frames, 24 fences ahead), the GPU's own time: every pass given timestamps
   (`timestamp-query`) sums to 1.68 ms a frame at about 660 frames a second (passes overlap, so the GPU is busy
   nearly all the time). By where the pass began: 2 of the app's colour passes 0.49 ms, its depth pass 0.21 ms, the
   present's copy to the canvas 0.19 ms, 3.4 compute passes 0.11 ms, and 1.57 blits 0.69 ms: vkQuake's mip chain of
   a 512 x 512 texture (4 levels, in 39 % of frames). Without the blits (pictures wrong) 769 against 712 frames a
   second; the blit's uniforms and bind group made once instead of each time, 734.7 against 734.7; the four levels
   made by compute passes (a 2 x 2 average, the same pictures), 746 against 769. Also measured the same: the blend
   constant and stencil reference set only when they change (749.9, 748.3), one `onSubmittedWorkDone` shared by
   every caller until the queue's next work (742, 750). Chrome with Dawn's validation off
   (`--enable-dawn-features=skip_validation`): 765 against 739. Inside the GPU process, Dawn's `Queue::Submit`
   (encoding the commands for Metal) is 459 ms of the 1,024 its commands take. What is left is the GPU's work:
   fewer passes (the blits; the present's copy, which a canvas the app draws into directly would not need).
3. A fixture for the window messages of `SetWindowPos`, `ShowWindow` and style changes, its expected lines from Wine.
