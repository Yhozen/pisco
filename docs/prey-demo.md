# Prey, the demo (2026-12-21)

The first app on id Tech 4: the demo of Human Head Studios' Prey (2K Games, 2006), a 32-bit Windows game on a
derivative of Doom 3's engine. It holds the game's first levels and two multiplayer maps. It runs on the Windows x86
runtime and asks of it what MOHAA did not: OpenGL past 1.1 (vertex buffer objects, cube maps, compressed textures,
stencil shadows, and ARB vertex and fragment programs on its best path), DirectInput 7, and game code in a DLL the
engine copies out of its pack. This page starts as the census and the oracle (milestone PY0 of the plan below),
measured before any runtime code was written for the app. The game's files, logs and screenshots stay outside the
repository (under `out/oracle/prey-demo/`): this page holds names and counts only.

## The files

| | |
|---|---|
| Download | `prey_demo.exe`, 470,827,978 bytes, sha256 `181dcdfe1f1061f81dd70ae9a8a15a5d70ed436197b2b6acc51cd56022d906a2` (archive.org's `PreyDemo` item; its sha1 `b45c7e60...a0902` is the one the item lists) |
| `prey_demo.exe` | an InstallShield 11 setup program ("Setup Player"): a 121 kB image, then its Disk1 folder, each file as four strings (name, path, version, size in decimal) and its bytes, stored: `data1.cab`, `data1.hdr`, `data2.cab` (467,977,557 bytes), `engine32.cab`, `layout.bin`, `setup.exe`, `setup.ibt`, `setup.ini`, `setup.inx`. Its last file ends where the program ends |
| The InstallShield setup | `data1.hdr` says version `0x1009500` (the layout of 6, as unshield reads it); 45 files in 34 file groups. The game is two groups: `DefaultComponent` (`prey.exe`) and `NewComponent1` (`demo00.pk4`, in `data2.cab`). Four languages' groups hold a `default.cfg` each, which the setup does not install |
| Installed | 2 files, 453 MB, in `C:\Program Files\Prey Demo` |

What is installed, by part:

| File | Size | What it is |
|---|---|---|
| `prey.exe` | 5,627,904 | the engine: renderer, sound, input, the session, the built-in editors (MFC). PE32, sha256 `b880e1dc...8fb64` |
| `base/demo00.pk4` | 468,942,491 | a zip of 11,273 files: maps, models, textures, sounds, the ARB programs (`glprogs/`), the configs, and the game's code, `gamex86.dll` |
| `gamex86.dll` (in the pack) | 3,784,704 | the game; the engine copies it to `base\gamex86.dll` at its start ("found DLL in pak file ... copy gamex86.dll to ...") and loads it. sha256 `b709f8c9...91ddd2` |

### What the engine imports

`pisco census` of the exe against `base/windows-x86:1` with `opengl32`, `dsound` and `dinput8`: 848 imports from 21
DLLs, 670 answered, 178 not. Most of the 178 are the editors': menus, dialogs, printing, GDI's drawing, the clipboard
(user32 79, gdi32 38, kernel32 28, comdlg32 4, shlwapi 4, advapi32 4, shell32 4, version 3, winspool 3, glu32 3,
oleacc 2, and one each of dinput, iphlpapi, ole32, oleaut32, winmm, ws2_32). The ones on the game's path:

- `dinput.dll!DirectInputCreateA`: DirectInput 7 (the base has DirectInput 8). The engine takes the mouse and the
  keyboard through it ("mouse: DirectInput initialized").
- `CreateWaitableTimerA`, `SetWaitableTimer`: id Tech 4's asynchronous tick, a thread woken 60 times a second.
- `GlobalMemoryStatusEx`, `GetDiskFreeSpaceExA`, `GetVolumeInformationA`: what the engine reports of the machine.

`gamex86.dll` imports 77 functions (kernel32 75, advapi32 2), all answered by the base.

OpenGL is imported (`OPENGL32.dll`, 352 functions) but the renderer loads `opengl32` again by name and takes its
functions and the extensions' with `GetProcAddress` and `wglGetProcAddress`. OpenAL is looked for by name
(`openal32.dll`); without it the engine uses DirectSound.

## The oracle

Wine 11.22 runs the demo on Mesa's llvmpipe in Xvfb, in its own prefix:

```
tools/oracle-wine/oracle.sh prefix prey-demo ~/games/prey_demo.exe   # the InstallShield wizard, clicked through
MESA_EXTENSION_MAX_YEAR=2006 tools/oracle-wine/oracle.sh start prey-demo 'C:\Program Files (x86)\Prey Demo\prey.exe' +set r_fullscreen 0 +set r_mode 3 +set logFile 2
```

- It reaches the demo's main menu (New Game, Load Game, MultiPrey, Options, Exit) in about 40 s, and asks for no key:
  "Running in restricted demo mode". The engine writes `base\preykey` itself.
- The engine writes its console to `base\qconsole.log` with `+set logFile 2`: the start-up checkpoints are compared
  by its lines.
- What the log says: OpenAL is not found (`LoadLibrary( 'openal32.dll' ): failed`) and the sound is DirectSound,
  stereo; DirectInput for the mouse and the keyboard; the game's SIMD code uses "MMX & SSE & SSE2 & SSE3"; the
  game's scripts compile in 2.7 s of wall time.
- **The renderer.** On Mesa it uses `GL_ARB_multitexture`, `_texture_env_combine`, `_texture_cube_map`,
  `_texture_env_dot3`, `_texture_env_add`, `_texture_non_power_of_two`, `_texture_compression` with
  `GL_EXT_texture_compression_s3tc`, `GL_EXT_texture_filter_anisotropic`, `GL_EXT_texture3D`,
  `GL_EXT_stencil_wrap`, `GL_EXT_stencil_two_side`, `GL_ARB_vertex_buffer_object`, `GL_ARB_vertex_program` and
  `GL_ARB_fragment_program`, and picks its `ARB2` path: 28 programs loaded from 18 files of `glprogs/`, as ARB assembly.
- **`+set r_renderer arb`** takes the `ARB` path instead: fixed function only (multitexture, the combiners, dot3, cube
  maps), no programs. It too reaches the menu. Ours takes the `ARB2` path, as Wine's does by default (the engine
  assumes buffer objects on either path, and the programs came with them); the `ARB` path is not tried yet.

## The image

`pisco build recipes/prey-demo --input installer=prey_demo.exe` reads the setup program and its InstallShield cabinets
(an `installshield-setup` extract step and an `installshield` one, `crates/pisco/src/installers.rs`), with no program
of the installer's run, and takes `gamex86.dll` out of the pack (a `cab` step, which reads a zip placed by an earlier
step as the `zip` step reads one). `--compare` against Wine's installed folder: all 3 files equal, `gamex86.dll` too
(the 4 others are those the engine wrote: `config.spec`, `preyconfig.cfg`, `preykey`, `qconsole.log`).

The lift: 33,899 functions of the exe and `gamex86.dll`, 1,936,388 instructions, 48 of them not lifted (bytes of
data read as code, and the C runtime's report of a broken stack cookie: none reached so far). Its C is 8 files of
13 to 16 MB; compiling them took 75 minutes on a machine of 4 cores and 8 GB (two at a time: more did not fit), and
`app.wasm` is 38 MB. Any change to the lifter compiles all 8 again: the lifter places functions in files by size,
so one function's change moves the others.

## The plan

| # | Milestone | Passes when |
|---|---|---|
| PY0 | Census, recipe, oracle: `pisco build` reads InstallShield 11 setup programs and takes a DLL out of a pack | the build's files equal Wine's install; Wine reaches the menu every time |
| PY1 | Lift and start in Node: DirectInput 7, the waitable timer, the missing Win32 functions on the game's path, `opengl32` with what the engine asks (the combiners, dot3, cube maps, VBOs, stencil, S3TC, ARB vertex and fragment programs as WGSL: the `ARB2` path) | strict, on the virtual clock, a `menu` session ends with exit code 0, every record consistent; the console log is Wine's but for what describes the machine |
| PY2 | The menu's pixels in Chrome | within Tag's threshold (3 of 255 on average) of Wine's screenshot on the same path |
| PY3 | The first level: stencil shadow volumes, the interaction programs on a level's lights | the level's first view against Wine's |
| PY4 | Sound (DirectSound), playable by hand on a real GPU; the docs | played from the menu into the level |

## Progress

- **PY0** (2026-12-21): the census and the oracle above; `extract = "installshield-setup"`, InstallShield 11's
  cabinets and zips in the `cab` step in `pisco build`; the recipe.
- **PY1** (2026-12-21): in Node, on the virtual clock and strict, the `menu` session
  (`recipes/prey-demo/sessions/menu.json`) ends with exit code 0: the engine starts, reads its pack, runs its
  configs, initialises its decls, the sound (DirectSound, stereo, as under Wine), the window and an OpenGL context,
  DirectInput 7 for the mouse and the keyboard, loads its 28 programs on the `ARB2` path ("using ARB2
  renderSystem", "using ARB_vertex_buffer_object memory"), reaches "--- Common Initialization Complete ---" and
  draws its menu, every record consistent, none left out (`tests/run.sh preydemo`, about 10 s once built:
  266,730 draws in 1,629 frames). Two runs are not the same yet: the engine's start takes a varying part of the
  session's 180 s on the virtual clock (the menu's checkpoint came at frame 1,232 to 1,786 in six runs, and with a
  wait of 75 s one run in six reached it before the menu; the retail game's at 123 to 847 in nine runs next to other
  work), so the session's wait is long and its frame count is not checked, only the draws of each frame. Why is not
  found; the engine's asynchronous thread, woken by a waitable timer, is the first place
  to look. Not compared yet: the console log against Wine's past the renderer's start. What it took, each checked
  by a test of its own:
  - `LocalReAlloc` and `GlobalReAlloc`: MFC grows its thread-local slots' table with them at its start (a stub's 0
    was its "out of memory", a C++ exception nobody caught). `tests/run.sh win32api`.
  - `pushaw` / `popaw` (`66 60`, `66 61`), around the engine's CPUID: 24 of the 72 instructions the lifter had left
    out. `tests/run.sh insn32` checks them against the CPU.
  - `GetFullPathName` of a drive-relative name: the C runtime's `_getcwd` asks for `C:.`, which was answered
    `C:.` (the engine's base path became `C:.`, and it found no pack). It is now the current directory, and `.`
    and `..` are taken out of every name, as Windows does.
  - Waitable timers (`CreateWaitableTimer`, `SetWaitableTimer`, `CancelWaitableTimer`): the engine's asynchronous
    thread waits on one of a 16 ms period. `tests/run.sh waits`, on the host's clock and the virtual one.
  - DirectInput 7 (`dinput.dll`'s `DirectInputCreateA`): the `dinput8` library's objects through
    `IDirectInput7A` and `IDirectInputDevice7A`. `tests/run.sh win32api`.
  - `GetAdaptersInfo` (no adapter, `ERROR_NO_DATA`), `GlobalMemoryStatusEx`, `SetProcessWorkingSetSize`,
    `RegisterClipboardFormatA`.

  - `opengl32` past OpenGL 1.1 (`rt/windows-x86/opengl32.c`, `gl_ffp.c`, `gl_arb.c`): the extensions the engine
    stops without (`GL_ARB_texture_env_combine`, `_texture_env_dot3`, `_texture_cube_map`) and the ones it draws
    with: `GL_ARB_vertex_buffer_object` (it assumes them: it called `glBindBufferARB` through a null pointer
    without), S3TC (3,745 of the pack's textures are `.dds`; they stay blocks on the GPU, BC1 to BC3, and are decoded
    where the device has no such formats),
    `GL_ARB_vertex_program` and `GL_ARB_fragment_program` (ARB assembly translated to WGSL: all 62 programs of
    `glprogs/` translate and pass naga), the stencil test with `GL_EXT_stencil_wrap` and
    `GL_EXT_stencil_two_side`, a stencil clear cut by the scissor, and `glCopyTexImage2D` /
    `glCopyTexSubImage2D` (the frame copied into a texture, 3 times a frame in the menu).
    `tests/run.sh glffp glarb opengl`: the last draws with each in a program of our own and reads back the pixels
    OpenGL's rules give, in headless Chrome, plain and at a render scale of 2.
  - `fnstenv`'s tag word: the engine checks at the end of every frame that the x87 stack is empty by reading it
    ("idCommon::Frame: the FPU stack is not empty at the end of the frame", a fatal error after its first frame).
    It is made from the stack's top. fixtures/x87 prints it with 0, 1 and 2 values on the stack: Wine's line.
  - A DLL's file name (`GetModuleFileName`) is the path `LoadLibrary` was given: the engine compares the two and
    frees a game DLL that came from somewhere else, and `C:\title` and the exe's folder are two names of one
    folder here. fixtures/dll (`tests/run.sh win32`): 21 checks, as under Wine.
  - `lstrcpyA` (a stub until now: the engine's error text was empty), `VirtualLock` and `VirtualUnlock`,
    `GetDiskFreeSpaceExA`, and `version.dll`'s ANSI functions, which read a file's version resource as the 64-bit
    base's do.
- **PY2** (under way, 2026-12-21): in headless Chrome (WebGPU on SwiftShader) the menu draws: the logo, the planet
  lit by its interaction programs, the menu's items, with no WebGPU error and no draw left out. Beside Wine's
  screenshot (`tools/oracle-wine/oracle.sh play prey-demo recipes/prey-demo/sessions/menu.json`) it is the same
  picture by eye; the planet turns, so the two are not the same frame, and no number is measured yet. On
  SwiftShader it is slow: 600 frames in the run's first 380 s, loading included (83 draws and 3 copies of the
  640x480 frame each); not measured on a real GPU.

  The menu takes input: a session's pointer moves over New Game, the click opens "Start a New Game", and a click
  on Normal loads the first level.
- **PY3** (started, 2026-12-21): New Game loads `game/roadhouse` ("9045 msec to load", "Map Loaded Successfully") and
  the level runs: in Node on the host's clock, 11,933 frames in the 180 s after the click (loading included), with
  the null back end, 60 pipelines, every record consistent. In headless Chrome its opening credits draw over black ("A Human Head Studios game",
  "Published by 2K Games") with no WebGPU error and no draw left out; SwiftShader gives half a frame a second
  there, so the level's first view was not reached. It was looked at in the retail game, which has the same level:
  one frame's GPU records replayed, beside Wine's screenshot ([prey.md](prey.md#progress)).

  Next: the menu against Wine's screenshot as a number (a frame at the same point of the planet's turn, or the
  parts that do not move); the virtual clock's share of the engine's start.

## Not done

- The engine's console window (the window classes `static`, `edit` and `button`).
- The frame's size in Chrome: a session's shots there are 1024x768 with `r_mode 3`, which is 640x480 under Wine and
  in Node.
- **Vertices kept on the GPU.** Every draw still sends its vertices and indices again, also from a buffer object that
  did not change: about 1,300 `writeBuffer` calls and 5 MB a frame in a level of the retail game. Keeping them there
  takes a GPU buffer and a changed range for each buffer object, and the app's own stride, offsets and formats in the
  pipeline's key; a `glBufferSubData` over bytes that a recorded draw reads needs new storage, not a write in order.