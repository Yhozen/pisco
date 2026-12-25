# No Man's Sky, and Vulkan on the Windows x64 runtime (2026-12-12)

No Man's Sky (Hello Games, 2016; Steam app 275850) is the first Vulkan title aimed at: its Windows build draws
with Vulkan only, so the Windows x64 runtime needs a `vulkan-1.dll` before the game can draw anything. This page is
the census of what was on the machine, the plan, and the Vulkan runtime's progress. The game's files stay where Steam
put them: this page holds names and counts only (rule 4).

## The files

The Mac this started on had the game installed by Steam, but as its macOS build, not the Windows one:

| | |
|---|---|
| Installed | depot 275852 (macOS), build 27085133, 33,071,972,580 bytes; the Windows depot (275851, `Binaries/NMS.exe`) is not on the machine |
| `No Man's Sky.app` | a universal Mach-O (x86-64 and arm64), version 4.70, signed by Hello Games and notarized; no encryption (`LC_ENCRYPTION_INFO`) and no wrapper section; symbols not stripped (297,000 defined in the x86-64 slice) |
| `__text` | x86-64 55.4 MB, arm64 52.4 MB |
| `GAMEDATA/MACOSBANKS/` | 99 `NMSARC.*.pak` files (`HGPAK`, version 2, chunks that read as LZ4), 30 GB; shaders are compiled Metal libraries (`MTLB`) in `Shaders.pak` |

### What the macOS build imports

939 imports in the x86-64 slice: libSystem 284, PlayFab Party 150, libc++ 101, CoreFoundation 57, IOKit 41, libobjc 35,
the other PlayFab frameworks 67, AppKit 30, CoreGraphics 29, Foundation 18, Metal 17, libcurl 17, AudioToolbox 15,
libsteam_api 11, and 18 more frameworks with fewer. It draws through The Forge's renderer (Metal back end, about 220
Metal selectors, among them argument buffers, heaps, indirect command buffers and tessellation) and MetalFX.

Steam: `SteamAPI_Init` is called unconditionally at start; when it fails the game shows "SteamAPI_Init failed. Either
Steam isn't running or you don't have a suitable license." and exits. Answering Steam's API as "Steam is not
running" therefore stops this build at start, and very likely the Windows build, which shares the source (not
checked: it is not installed).

### Which build to port

The macOS build would need everything PISCO has no part of: a Mach-O loader, libSystem, libc++ as a dylib, an
Objective-C runtime, Foundation and AppKit, Metal on WebGPU, and Metal's shader libraries (AIR, Apple's LLVM bitcode)
to WGSL. The Windows build needs one part the Windows x64 runtime lacks, `vulkan-1.dll`; its shaders are SPIR-V,
which naga already turns into WGSL in `tools/shader-prep.mjs`'s DXIL route. The plan is the Windows build.

## The plan

| # | Milestone | Passes when |
|---|---|---|
| NMS0 | The census of what is installed (above) | done for the macOS build; the Windows build's census (imports, Vulkan commands and extensions, shader format, memory) waits for depot 275851 |
| VK0 | Vulkan fixtures of our own (`fixtures/vulkan`) and their oracle: the same C built natively and run on MoltenVK and on SwiftShader | the two implementations print the same lines (`tests/run.sh vulkan`, its oracle part) |
| VK1 | The runtime's core: instance, device, memory, buffers, images, command buffers, copies, clears, fences, semaphores | `vkcopy` prints in Node what the oracle prints |
| VK2 | SPIR-V to WGSL in `tools/shader-prep.mjs`; pipelines, descriptor sets, push constants, render passes, draws and dispatches | `vktriangle`, `vkcompute` and `vktextures` in Chrome match the oracle |
| VK3 | The swapchain: `VK_KHR_win32_surface`, `VK_KHR_swapchain`, present on the page | a fixture presents 60 frames in Chrome, its shots within 2 levels of the oracle |
| VKQ | vkQuake 1.37 (a public Vulkan game, [vkquake.md](vkquake.md)) as the stand-in: its recipe, the Win32 its SDL3 start needs | the image `pisco build recipes/vkquake` makes plays the three demos in Node, strict (no stub called) |
| VKQ2 | vkQuake's picture: the SPIR-V naga refused (input attachments, texel buffers, arrays of images, specialization constants in types, struct offsets); full screen (Windows' window messages) | Chrome shows the first demo's world; full screen presents in Node, strict |
| NMS1 | The Windows build's census and recipe | needs depot 275851 and the space for it |
| NMS2 | The game starts | needs `SteamAPI_Init` answered without faking ownership: `pisco` can ask the local Steam client now ([research/steam.md](research/steam.md#a-game-that-asks-steam)), and `base/windows-x64` has the library with the interfaces World of Goo uses; which ones this game uses was not looked at |

## Progress

- **NMS0** (2026-12-12): the census of the macOS build above.
- **VK0** (2026-12-12): `fixtures/vulkan` (`vkcopy`, `vktriangle`, `vkcompute`, `vktextures`) and their oracle. The
  same C built for macOS prints the same 35 lines on MoltenVK (Apple M1) and on Chrome's SwiftShader, checksums
  included, and saves the same pictures byte for byte (`VULKAN_PARTS=oracle tests/run.sh vulkan`). The Windows builds
  import 76 different Vulkan commands between them: the runtime's first checklist.
- **VK1** (2026-12-12): `vulkan-1.dll`'s core (#278): instance, device, memory, buffers, images, command buffers,
  copies, clears, fences, semaphores, events. `vkcopy` prints in Node what MoltenVK prints.
- **VK2** (2026-12-12): SPIR-V to WGSL in `tools/shader-prep.mjs` (#277); shader modules, samplers, descriptor set
  layouts, pools and sets, pipeline layouts as root signatures, graphics and compute pipelines (the SPIR-V trailer:
  entry points, specialization constants), render passes and subpasses, framebuffers, draws (indexed, indirect),
  dispatches, push constants, dynamic offsets, blits (`GPU_L_BLIT`), resolves, occlusion and timestamp queries. The
  back end copies between buffers and textures whose rows are not 256 bytes. `vktriangle`, `vkcompute` and
  `vktextures` print the oracle's lines in Chrome, checksums included; vkQuake 1.37's 80 Vulkan imports all exist.
- **VK3** (2026-12-12): `VK_KHR_surface`, `VK_KHR_win32_surface`, `VK_KHR_get_surface_capabilities2`,
  `VK_KHR_swapchain` (`rt/windows-x64/vulkan_wsi.c`) and a cheap `VK_EXT_debug_utils`; `vkQueuePresentKHR` is DXGI's
  present (`rt_desktop_present`: the ring's present, input, the session's frame, the pacing). `vktriangle`'s and
  `vktextures`' shots in Chrome are the oracle's pictures (no pixel more than 2 levels apart):
  `tests/run.sh vulkan` passes all 16 of its checks (oracle on MoltenVK and SwiftShader, Node, Chrome).
- **VKQ** (2026-12-12): vkQuake's recipe; window properties, cursor clipping, the screen's DC, raw input through
  SDL3's thread, keyboard layout and state, imm32 and setupapi as a machine with no IME and no listed devices, fscanf on
  files, 64-bit setjmp and longjmp (#283). The image the recipe makes plays demo1, demo2 and demo3 in Node with
  `SW_STRICT=1` (9000 frames). In Chrome the demos run and the canvas is black: 37 of its SPIR-V modules have no
  translation yet ([vkquake.md](vkquake.md#the-shaders)).
- **VKQ2** (2026-12-12): 67 of vkQuake's 77 SPIR-V modules translate (39 before); Chrome shows the first demo's world
  at about 110 frames a second on the Mac's GPU, 12 to 20 on SwiftShader. Without `-window` the game is full screen at
  1920x1080 and presents in Node, strict, through its three demos.
- **VK64** (2026-12-13): the game needs 8 GB, so its build will be wasm64. The Vulkan runtime and the back end work
  there: the fixtures built as wasm64 with the high heap pass in Node and Chrome (`tests/run.sh vulkanw64`), and
  vkQuake built so plays in Chrome with the same pictures and frame rate as its wasm32 build
  ([memory.md](memory.md)).
- **VK1.1** (2026-12-13): every command of Vulkan 1.0 and 1.1, the version the runtime reports (vk.xml, header
  version 363): descriptor update templates, which large engines use to write their sets; `vkQueueBindSparse` (the
  queue has no sparse binding: its waits and signals); and for what the device does not have, one device in its group,
  no external handles and no Y'CbCr conversion, the commands that say so. `vkcompute` writes its set through a
  template.
- **VKCAP** (2026-12-13): the game's SPIR-V is in its packed archives, where `shader-prep.mjs` cannot find it.
  A recipe's `[warmup]` run now logs each module `vkCreateShaderModule` gets (`SW_SPIRV_CAPTURE=1`), and
  `tools/hlsl-prep.mjs` translates them with the HLSL. vkQuake, 60 frames in Node: 52 modules, each translated to the
  same WGSL and JSON as the copy `shader-prep.mjs` finds in its exe. `pisco build` of vkQuake's recipe with
  `[warmup] frames = 60` added: "52 sources compiled and translated", a `shaders` layer of 376,320 bytes (71 s in
  all).
- **VKRP2** (2026-12-13): `VK_KHR_create_renderpass2`, whose four commands Vulkan 1.2 made core. Of 1.2's 17
  commands, 5 are still missing: the draws whose count is in a buffer (WebGPU has none; a compute pass that writes
  zeros past the count would do, but neither oracle device, MoltenVK or SwiftShader, has `drawIndirectCount`), and the
  buffer device addresses (WGSL has no pointers into a buffer).
- **VKDEPTH** (2026-12-13): a fifth fixture, `vkdepth`, for what a game's frame has that the first four did not: a
  depth attachment (cleared, tested LESS, written, then read back), an index buffer, two instances, a vertex offset,
  an indexed indirect draw and a blended pipeline that tests the depth without writing it. Its edges are on pixel
  boundaries and its blends are means of even levels, so its picture is exact; MoltenVK and SwiftShader print the same
  lines, depths included, and Chrome prints them too, its shot the oracle's picture, in wasm32 and wasm64. It passed the
  first time: the runtime needed nothing.
- **VKPUSH** (2026-12-13): `vkpush`, 4800 draws in one command buffer, each with its own push constants. The back end
  kept 1024 sets of them a segment, and nothing checked: past them WebGPU refused the command buffer and the picture
  was empty. Now it keeps as many as a segment has (#327); the fixture's 4800 cells are the oracle's.
