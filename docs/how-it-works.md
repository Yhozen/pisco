# How it works

The short version is in the [README](../README.md#how-it-works); [plan.md](plan.md) has the structure and the rules a
change follows, and [journey.md](journey.md) how each part came to be.

```
app (PE or ELF) ── lifter (native, once per build) ──► C, one function per guest function ──► clang ──► app.wasm
                                                                                                   │ imports
runtime (rt/, C on wasi-libc, linked into the same module) ◄───────────────────────────────────────┘
 what imitates no system, every app:
  core.c      the log, guest memory, the virtual CPU (CPUID, the time stamp counter), the search of the lifted
              functions, random numbers, the end of the process
  clock.c     the app's clock, real or virtual (SW_CLOCK)
  builtins.c  the compiler-rt helpers lifted code needs
 the Windows core, every Windows and console app (the other rt/*.c):
  process.c   image loading, import binding, guest calls, handles and waits, threads, TEB / TLS
  kernel32.c  threads, sync objects (events, semaphores, mutexes, critical sections, SRW, condition variables),
              memory, time, modules, code pages, standard handles
  msvcrt.c    C runtime: startup / exit, stdio, printf (each guest width's arguments), strings, maths, locale "C"
  ucrt.c      the UCRT (api-ms-win-crt-*), falling back to msvcrt.c where the semantics match
  oleaut32.c  BSTRs and VARIANTs
  seh.c       x64 exception handling over the images' .pdata / .xdata: RaiseException, RtlUnwindEx, vectored handlers
              (a 32-bit app's: windows-x86/seh32.c)
  vfs.c       the app's file system: console drives, the app's folder read-only, an in-memory overlay;
              an image's file layers make C:, and what a desktop app writes in its folder is kept by the host
  files.c     kernel32 / ntdll file functions over vfs.c
  input.c     keys and the mouse for desktop apps, and the player of scripted sessions
  mixer.c     the one sound output, shared by XAudio2, FMOD and the PS5's AudioOut (mixed to the virtual clock when
              there is one)
  gpu_ring.c  the ring of records a GPU back end reads (web/gpu/): what D3D12, Direct3D 9 and the PS5's VideoOut
              write to
 one folder per runtime (each base lists its own; `pisco sources <base>` prints them):
  gdk/        what the Xbox Series and Windows x64 runtimes share: D3D12 (d3d12.c), DXGI and MFPlat, D3DCompile
              from precompiled shaders, XAudio2 + audio_codec.c (XMA2 / Opus via FFmpeg), XGameRuntime (task
              queues, XAsync, XUser, saves, PLS, package), GameInput, the title's window (user32 / DWM)
  xbox-series/ the console's own: kernelx, XMem (with the GPU-visible region), D3D12.X's frame clock and list
              methods, XG, DirectStorage
  windows-x64/ DXGI's factory and swap chains, the PC GDK's QueryApiImpl objects
  windows-x86/ user32, gdi32 (text drawn: font.c, stb_truetype, Liberation Sans), the registry, DirectInput 8,
              FMOD 3 (fmod3.c, audio_decode.c), Direct3D 9 (d3d9*.c: the device; d3d9_ffp.c: its
              fixed-function pipeline as WGSL; d3d9_gpu.c: its draws), and 32-bit exception handling (seh32.c:
              the chain at fs:[0], RaiseException, RtlUnwind, and msvcrt.dll's own handlers for __try and C++)
  linux-x64/  Linux at its system calls (syscall.c): the start of a process, memory, files and a generated /proc,
              fork / exec / pipes with a worker per process. It links none of the Windows core
  ps5/        the PS5's system libraries a homebrew app calls: libkernel, the C library, VideoOut, Pad, AudioOut.
              It links none of the Windows core either
host (web/)   WASI calls, one worker per guest thread over one shared memory; image.mjs reads an app image
pisco (crates/pisco) builds a recipe and the user's own copy of an app into an app image (OCI layout), and runs it
```

Imports of a Windows or console app that nothing implements become stubs that log their first call and return 0
(E_NOTIMPL for the console's HRESULT APIs), as in XCL; a Linux system call nothing answers returns `-ENOSYS`.
`SW_STRICT=1` stops at them instead.

- **Images**: a Windows exe and every DLL it imports that sits beside it are lifted together, each rebased below
  4 GiB; imports between them are bound at lift time. The runtime reads their bytes from the app's folder. A Linux
  app is one statically linked ELF; a PS5 app is one native executable (an ELF of type 0xFE10), its imports
  named by NID.
- **Lifter** (`crates/lifter`): functions from the exception table (a PE's `.pdata`, an ELF's `.eh_frame`), symbols
  where there are some, call targets, code pointers in data, jump tables, and landing pads from the
  language-specific exception data (GCC/LLVM LSDA, C scope tables, MSVC's FH3 and FH4). It reports what it could
  not lift. A `switch`'s `jmp reg` becomes a C `switch` on its table's targets, the table bounded by the compare
  before it. MSVC's tables hold offsets from the image base, sometimes behind an index table of bytes or words
  (`movzx eax,byte [rax+r13+itab]; mov ecx,[r13+rax*4+tab]; add rcx,r13; jmp rcx`): the index table's largest entry
  bounds the second table. MSVC also splits a function into chunks with an exception-table entry each, chained to
  the function's: a function and its chained chunks are lifted as one function, so a jump between them, and a loop
  across them, is a `goto`; a chunk's start is an entry of its own only if something else names it. A table is
  read against the code of its own chunk; the chunk with the `jmp` may not hold the compare, so a table found under a
  bound is kept by its jump's address, and a jump left without one is tried again once the rest of its function is
  decoded, then with the code of all the chunks (a cold chunk entered by a `jmp` after the compare). A 64-bit table
  still without a bound may be bounded by a compare against a register the function keeps a constant in: a register
  a call keeps, set by `mov reg,imm` and holding the same constant on every path to the compare (a forward
  propagation over the function and its chunks; any other write leaves it unknown). Its entries must then all be
  code in the function's ranges; `LIFTER_DEBUG=1` names each such table. A table bounded only by what its index
  can hold (`and eax,0xf`, a byte) is read while its entries are code of the function, its chained chunks included
  (MSVC moves a switch's default into one). A lifted
  function's flags are a local; where a function's code may read them before it writes them (an entry jumped to
  after a compare it reads), they come from the Cpu (`c->jf`), and every jump there from another function stores them
  first. A `jmp reg` left
  unresolved (a tail call through a pointer, or a switch not recognised) is a call through the runtime, which stops
  if its target is no function; `LIFTER_LIST_JMP=1` lists each with the instructions before it. A function's body over 128 KB of C (`LIFTER_PART_BYTES`) is written as parts, each a function of its
  own that returns the label to go on at, run in turn by the function: clang's time on one function grows faster
  than its size (Narbacular Drop's largest took 150 s; [folded.md](folded.md#builder-x0)).
  Not for a Linux program's, a DOS program's or a machine's functions, nor for one with landing pads.
- **The virtual CPU**: CPUID reports up to SSE4.2 and POPCNT, so an app that asks picks its SSE paths. AVX, AVX2,
  FMA and BMI are lifted all the same (`avx.rs`, `rt/avx.h`; masked moves and gathers too), for apps built for a
  CPU that has them, as PS5 ones are; what `avx.rs` does not handle becomes a trap (AVX-512, FMA4, XOP).
- **Registers** live in a `Cpu` struct passed as `restrict`, so clang keeps them in wasm locals between calls.
- **What the lifted C tells the compiler about guest memory.** An access is a plain load or store from one object
  (`rt_gm_base`, `rt/cpu.h`) that the `Cpu` is not in. A `lock` instruction and an `xchg` with memory are atomic
  operations of C. So for a plain access clang may assume that no other thread writes that memory: between two calls
  the compiler cannot see into, atomic operations, and stores that may be to the same address, it may read a value
  once and keep it. x86 code counts on more: each `mov` reads memory again.
  - *Accesses other threads rely on the order of.* An x86 CPU's release store and acquire load are plain `mov`s. An ARM CPU
    and clang move plain accesses past each other. Visual C++'s x64 images list the instructions this matters for
    (volatile metadata; what an app gets: [the spec](spec/platforms/windows.md#order-between-threads)). The lifter writes
    those as `MA` and `MR` (`rt/cpu.h`), an atomic load and an atomic store, and a vector's or a float's between two fences. `fixtures/order`
    on an M1 (Node 24, 8,192,000 places a run, three runs each): a flag seen without its data 214, 105 and 585 times with plain
    accesses, 0 times with a list. Gothic 1 Remake's program lists 145,296 instructions.
  - *Loops that wait by reading.* `L: mov rax,[rcx]; cmp rax,rsi; je L` became one load and `loop br 0`, a wait for
    ever. The lifter finds the loops that read memory at the same addresses each round, write none and call nothing
    (`poll_loops`; a `pause` changes nothing), and puts `REREAD()` at their start: an empty `asm` that says memory may
    have changed. It makes no instruction of its own; the loop's loads stay in the loop.
  - *Which take it.* A loop where no register and no flag goes from one round into the next does the same each round,
    so only a change of the memory ends it: it is a wait, and takes `REREAD` at any length. A loop where something does
    may be a wait that counts its rounds, or arithmetic that reads its constants: it takes `REREAD` up to 16
    instructions (`POLL_MAX`). Loops found, by length:

    | program | each round the same: up to 16, up to 64, any | a register goes round: up to 16, up to 64, any | loops that only read, at a new address each round: none takes it |
    |---|---|---|---|
    | Rise of the Tomb Raider, 64-bit | 6, 6, 6 | 12, 14, 15 | 8,784 |
    | BioShock Remastered, 32-bit | 6, 6, 6 | 3, 9, 9 | 4,368 |
    | Tag, 32-bit | 0, 0, 0 | 0, 0, 0 | 426 |
    | Narbacular Drop, 32-bit | 0, 0, 0 | 3, 3, 3 | 479 |
    | vkQuake, 64-bit | 3, 4, 4 | 10, 22, 22 | 2,044 |

    The last column is where the hot loops are (a string's end, a checksum, a list walked). The longer
    loops whose rounds differ were read in the two games: all are arithmetic that ends by a count or a comparison of
    its own (FMOD's roots).
  - *What it does not cover.* A longer loop whose rounds differ, and a loop that also writes memory where clang can
    prove the written address is another one (two globals, two places of one stack frame): such a loop may still read
    once. How to see one: [hosts.md](hosts.md#a-thread-that-never-ends-its-wait). `fixtures/polls` runs three waits
    (`tests/run.sh polls`).
- **32-bit apps**: the same lifter in a 32-bit mode. Without an exception table, functions come from the
  entry point and call targets, then from code addresses in data and immediates (into an image that was moved, only
  those its relocations name: another word there is a number; exception tables and jump tables have checks of their
  own); `jmp [reg*4+table]` switches are recovered; x87 keeps its control word (rounding, 24-bit precision). The runtime is built for
  the guest's width (stdcall arguments on the stack, the TEB on `fs`). MMX has eight registers of its own,
  SSE's and SSSE3's instructions on them too, except `maskmovq`, `cvtpd2pi`, `cvttpd2pi` and `cvtpi2pd`; 3DNow is
  not lifted. The recipe gives an app its virtual CPU's features, so an old app can be kept on its x87 paths.
- **Guest memory** is linear memory: a guest address is a wasm address. Images are rebased below 4 GiB.
  wasm32 by default; see [memory.md](memory.md) for wasm64.
- **Threads**: a guest thread is a pthread of the runtime, i.e. a worker. In the browser they come from a
  pool the page starts ahead of time (a worker cannot start one while it blocks). A Windows thread, the first one
  and each `CreateThread`'s, starts as Windows starts one, at either width: x87 control word 0x27F (exceptions
  masked, 53-bit precision, round to nearest) and MXCSR 0x1F80 (`rt/process.c` `rt_thread_new`).
- **Processes** (Linux): a forked process is a worker with memory of its own, copied from its parent's
  ([neofetch.md](neofetch.md)).
- **Exceptions**: a lifted function with landing pads registers a `setjmp` landing; restoring a context
  longjmps to the frame's landing and jumps to the pad's label. A 64-bit exe with its C runtime inside has a `setjmp` of its own:
  the lifter knows it by the registers it stores through `rcx`, and makes each place it returns to a pad. Its `longjmp`
  is an unwind with STATUS_LONGJUMP, which takes the registers from the jump buffer. A chained unwind record is undone at the
  same address, the handler is the whole function's, and the frame is the first record's (`rt/seh.c`).
- **Exceptions in 32-bit code** (`rt/windows-x86/seh32.c`, `crates/lifter/src/eh32.rs`). A 32-bit image has no
  unwind table. A function that handles exceptions links a registration (next, handler) into the chain at `fs:[0]`,
  and that chain is all the system knows.
  - *The system's part* is done as ntdll does it. `RaiseException` puts the record and the context on the guest
    stack and calls each registration's handler until one answers "continue". `RtlUnwind` calls the handlers up to a
    target frame with the unwinding flag, unlinks them and returns to its caller. Each handler runs behind a
    registration of the dispatcher's own, which answers "nested exception" or "collided unwind": the C runtimes
    count on finding it at `fs:[0]`.
  - *The handlers* are the app's. With Microsoft's C runtime lifted beside the app (`msvcr110.dll`), they are its
    code: `_except_handler3` and `4`, `__CxxFrameHandler3`, `_CxxThrowException`, `_setjmp3`, `longjmp`. For an app
    on the runtime's own `msvcrt.dll`, `seh32.c` has them natively.
  - *Leaving the host's stack.* A handler that catches ends with a jump into the catching function, several guest
    frames up: to an `__except` block, to the address a catch block returned, to where a `setjmp` returned, or to a
    DWARF landing pad. The lifter finds these places in the image's tables: MSVC's FuncInfo (by its magic number;
    the continuation is the address a catch block loads into EAX before its `ret`), the scope tables of `__try`,
    the calls of a `setjmp`, and `.eh_frame`'s call-site tables in a MinGW image. A function that holds one
    registers a landing each time it is entered. The pad's own entry in the table of functions is a stub that calls
    `rt_land32` with an address inside the frame to resume in: ESP as the jumping code set it, or what the
    `__except` block is about to load into ESP. `rt_land32` takes the innermost landing entered at or above that
    address and longjmps to it; a function that does not hold the pad passes it to the next landing out.
  - *Cost.* Only functions with a pad change. Of Tag's 7,364 lifted functions 33 get a landing, the 33 entries that
    stood at the pads' addresses become stubs, and the other 7,298 are the same C as before. A landing costs under 1 ns a call in Node (20 million calls: 99 to 104 ms without, 105 to 110 with).
  - *MinGW.* A 32-bit llvm-mingw program unwinds by DWARF with its own libunwind, which runs as lifted code and
    ends with a jump to the landing pad. GCC's own unwinder returns to the pad with a `ret`, which a lifted function
    cannot follow; that is not done.

## Building and running

Needs Rust, Node 24, [wasi-sdk](https://github.com/WebAssembly/wasi-sdk) 34 in `~/tools`, and for the C++
tests [llvm-mingw](https://github.com/mstorsjo/llvm-mingw). `tools/setup-toolchain.sh` fetches them (and the
shader tools the Doom test needs, and musl for the Linux apps); `tests/run.sh` builds and runs every test app,
and skips in one line a step whose inputs are not on the machine.

An app without a recipe, straight from its executable:

```sh
cargo build --release -p pisco-lifter
(cd fixtures/hello && cargo build --release)                       # our own Windows-format test apps
cargo build --release -p pisco                                      # build-app.sh asks it for the base's files
tools/build-app.sh fixtures/hello/target/x86_64-pc-windows-msvc/release/hello.exe out/hello   # BASE=windows-x64 (64-bit default)
node web/run-node.mjs out/hello/title.wasm fixtures/hello/target/x86_64-pc-windows-msvc/release/hello.exe
node tools/run-chrome.mjs out/hello/app.wasm <the .exe>          # the same in headless Chrome
```

A Windows PC app is built from its recipe and your own installer into an app image (an OCI image layout:
[images.md](images.md)); the installer is checked by its sha256, extracted with innoextract
(`tools/setup-toolchain.sh innoextract`), and never copied into the repository:

```sh
cargo build --release -p pisco -p pisco-lifter
target/release/pisco build recipes/narbacular-drop --source ~/Downloads/narbacular_drop_setup.exe   # -> out/images/narbacular-drop
target/release/pisco run out/images/narbacular-drop --session recipes/narbacular-drop/sessions/menu-to-level.json
target/release/pisco run out/images/narbacular-drop --chrome          # headless Chrome; in a browser of your own:
node tools/serve.mjs 8000 web out/images/narbacular-drop           # then http://127.0.0.1:8000/browser/index.html?image=/files/0/
target/release/pisco build recipes/tag --source ~/Downloads/Tag_setup.exe                          # -> out/images/tag, the same way
target/release/pisco build recipes/desire --source ~/Downloads/DESI-Re-v0.1-Windows-x64.zip --input redist=<the x64 C++ runtime DLLs>   # -> out/images/desire
target/release/pisco inspect out/images/narbacular-drop               # its layers, config and registry
target/release/pisco census <an app's .exe>                          # what the base and its libraries answer for
```

The Linux apps are built from their sources ([fastfetch.md](fastfetch.md), [neofetch.md](neofetch.md),
[cowsay.md](cowsay.md)), the PS5 demo from its release ([ps5.md](ps5.md)).

`SW_TRACE=1` logs missing imports and exception dispatch; `SW_TRACE=2` every import call. `SW_CLOCK=16667` makes
time virtual (it moves by that many microseconds when a frame is presented). For Windows desktop apps,
`SW_SESSION=<session.json>` plays a scripted session of mouse and keyboard input (both hosts; in Chrome the frame
presented at each of its `shot` steps is saved as a PNG beside the wasm, in `shots/`), and `SW_D3D9_STATS=1` and
`SW_D3D9_FRAMES=1` print what the app asked Direct3D 9 for and the shaders made for it.

A session plays its steps by the clock from the start, and drifts where an app's own timing differs from run to
run. To find the way in an app that is open, `STEER=1 node tools/run-chrome.mjs ...` prints Chrome's DevTools port;
`node tools/steer.mjs <port> 'tap Enter ; wait 500 ; snap out/page'` sends it keys, mouse motion and buttons and
takes pictures, step by step, and `node tools/where.mjs <port>` samples its threads and prints where each is (an
app that stopped answering). `node tools/record.mjs <port> <out.mp4> <seconds> '<commands>'` films it meanwhile, with its
sound, at its own speed. The commands are at the head of each file.

## What the test apps check

What each runtime runs and what comes next is in [status.md](status.md); this is the list by app.

| App | What it checks | Node | Chrome |
|---|---|---|---|
| `fixtures/hello` (Rust, no_std) | recursion, switch, pointers, SSE loop, f64 | 7/7 | 7/7 |
| `fixtures/threads` (Rust, no_std) | 4 threads, `lock xadd`, critical sections, events, semaphores, TLS, ExitThread, timeouts | 9/9 | 9/9 |
| `fixtures/cxx` (C++, llvm-mingw, libc++ + libunwind) | throw through frames with destructors, `catch (...)`, `std::exception`, rethrow, throw in catch, in a thread | 7/7 | 7/7 |
| `fixtures/dll` (C++, llvm-mingw: an exe and the DLLs it ships) | static and dynamic imports, by name and by ordinal; an import slot the app changes before its first call and after 10,000, and changes back; DllMain on process and thread attach; `thread_local` in the DLL; a plugin loaded, freed and loaded again, with the DLL only it imports; a DLL linked with `--delayload`; a DLL's path while its DllMain runs; an exception crossing from the DLL | 21/21 (also as 32-bit programs, and `fixtures/cxx` too: `tests/run.sh win32`) | – |
| `fixtures/calls` (C++, llvm-mingw, 64-bit and 32-bit) | 3,000 functions called by address from four threads, each the right one; a wrong pointer (null, inside a function, to data, 4 GiB too high) ends the app with its address | 2/2 and each refused (`tests/run.sh calls`) | – |
| `fixtures/seh32` (C and C++, clang for `i686-pc-windows-msvc`, no C runtime of its own) | `seh.exe`: registrations at `fs:[0]` by hand, a raise inside a handler, `__try` with `__except` and `__finally`, `setjmp` and `longjmp`, 60,000 exceptions and jumps in a row. `eh.exe`: MSVC's C++ exceptions by value, by reference and by base class (a second base, a virtual base), `throw;`, destructors over several frames, a throw and a try block inside a catch block, an exception through `qsort`, `std::exception`, a thread, 20,000 throws. The ways to end: no handler, an uncaught C++ exception | 43 and 76 lines, the same on the runtime's `msvcrt.dll` (`tests/run.sh seh32`) and on Microsoft's `msvcr110.dll` lifted beside them, with `msvcp110.dll` (`seh32dll`), and what the exe files print on Windows | – |
| `fixtures/longjmp64` (C and assembly, no C runtime) | MSVC's `setjmp` and `longjmp` linked into a 64-bit exe, through frames in between, and a function whose unwind records are chained; `RtlVirtualUnwind` on five pairs of chained records written by hand, by which of them names a frame register. Expected output: what the exe prints on Windows 11 | 10 of 10 lines (`tests/run.sh longjmp64`) | – |
| `fixtures/switch` (C and assembly, llvm-mingw, no C runtime) | MSVC's x64 switches written as it emits them: an index table of bytes or of words, the image base as the address's index, a function in two chunks, a cold chunk chained to its function, a bound through a copy far above, a compare of another path above the index table, two switches with a `lea` of the image base each, a compare on a path decoded after the jump, the sum in the base register (the C runtime's `memset`); chunks that read their function's flags; a loop across three chunks, a million turns; and every table it lifts read again from the file (`tools/check-tables.py`) | 15/15 | – |
| `hello` again as a 32-bit program (i686), and `fixtures/x87` (C, llvm-mingw, no SSE) | the lifter's 32-bit mode and the runtime for a 32-bit guest: stdcall, the x87 with its control word (rounding, 24-bit precision), the direction flag, EFLAGS.ID, a jump table as Visual C++ writes them. Expected output: what the same programs print under Wine | 7/7; 28 of 28 lines | 7/7; 27 of 27, before the tag word's line |
| `fixtures/switch32` (C and assembly, no relocations) | the lifter's reading of 32-bit jump tables whose length only the code tells: a value that comes two ways, one of them from a call; no compare at all, with cases from 0, 2 and 4 on; a table right behind a call that does not return; an index table right before another function | 11/11 | not run |
| **Narbacular Drop** (2005; the user's own copy, built with `recipes/narbacular-drop/recipe.toml`) | a real 32-bit Windows game from its entry point into its first level: its C runtime, files, window, Direct3D 9 (fixed-function, drawn through shaders the runtime writes), D3DX, DirectInput, FMOD 3 (sound from its MP3, Ogg and WAV files), scripted sessions on a virtual clock, the keyboard and Pointer Lock mouse from the page, files it writes kept between runs | the same calls as under Wine up to `Direct3DCreate9` (81 steps, repeats folded); the session's 13 checkpoints over 6,256 frames, the same log on every run, each frame making the Direct3D calls it makes under Wine, text draws included (strict mode); its 539,750 draws reach the null GPU back end as consistent records; a second session places both portals and walks out of the cage, its sound the same on every run, its FMOD calls Wine's up to the game's first random choice of a sound; `system.opt`, written on Quit, read by the next run | the session drawn with WebGPU, a PNG at each checkpoint: the 8 still screens within one level in 255 of Wine's (with D3DX's plain code, as here), the menu and the level within what two runs of Wine differ by, the level's title and hint drawn by GDI where Wine draws them; 12 to 20 frames a second on SwiftShader (`tests/run.sh ndgfx`); the portal session's level views within 1 to 2 levels of Wine's on average, `system.opt` kept across a reload in OPFS (`tests/run.sh ndplay`); a recording with sound (`recipes/narbacular-drop/video.sh`); built from the installer as an image, the same results (`tests/run.sh images`). **Played by hand in Chrome on an M1 MacBook Pro**: 294 to 355 frames a second in lighter views, 103 to 174 in the heaviest, no WebGPU error over 4.4 M draws |
| **XCL's console test title** (`tests/testtitle` + its game DLL, Rust std, built for `x86_64-pc-windows-gnullvm`) | XCL's own checks of a console title: TLS, panics, kernelx, XMem, the console screen, GameInput, modules, game DLL, the VFS, XGameRuntime, XUser, saves, PLS; D3D12.X (UMA memory, the console device and list methods, DMA queue, derived pipelines, depth bias, queries, textures in title memory), DirectStorage, MFPlat, XAudio2 with XMA2 and Opus | 46/50 (the 4 checks that read pixels need WebGPU) | **50/50** (`tests/gfx/xcl.sh`) |
| **Stockfish 19, official Windows x64 build** (MinGW, 103 MB) | `bench`: 2.9 M instructions lifted, worker threads, NNUE (109 MB) in shared memory | **2,497,913 nodes = the published signature**, 105,700 nodes/s | **2,497,913 nodes**, 110,821 nodes/s, 22.5 s |
| **SimpleTriangleDesktop** (Microsoft's GDK sample, clang-cl and real MSVC builds, with the MSVC C++ runtime DLLs lifted beside it) | the PC GDK's XGameRuntime, DXGI swap chains, vertex buffers, sRGB targets, MSVC C++ exceptions (`fixtures/msvc`: 6/6 with the real vcruntime140) | runs, null back end | frame read back from WebGPU = the colours and area computed from the sample's vertices, both builds (`tests/gfx/st.sh`) |
| **SimplePBR** (Microsoft's GDK sample, clang-cl, all of DirectXTK12) | PBR with image-based lighting, HDR target and tone map, BC textures and cube maps, sprite fonts, the thread pool | runs, null back end | the sample's scene, stable frame to frame, no WebGPU error, ~2 fps on SwiftShader (`tests/gfx/pbr.sh`) |
| **Doom as a console app** (`fixtures/doom`: doomgeneric + Freedoom on D3D12.X, GameInput, XAudio2, XGameSave; llvm-mingw) | D3D12.X → WebGPU, `PresentX` and the frame clock, sound, keyboard / gamepad, saves that survive a reload | `-timedemo` frames equal native on every deterministic frame (null GPU back end) | frames **read back from WebGPU** equal native's; ~35 fps on SwiftShader; video: `fixtures/doom/video.sh` |
| **Tag: The Power of Paint** (2008; the user's own copy, `recipes/tag`) | Direct3D 9 shaders (shader model 2) as WGSL, Microsoft's own D3DX from its installer lifted beside it, FMOD Ex | its 16 effects compile at run time to the same 46 shaders as under Wine; FMOD Ex's calls as Wine's | its first level within 1.4 of 255 of Wine's screenshots on average; it plays into its second level ([tag.md](tag.md)) |
| **Desire** (DESI:Re v0.1, 2026; `recipes/desire`) | a Direct3D 12 game on its author's own engine, MSVC's FH4 C++ exceptions, HLSL compiled when the image is built | given the seeds a Wine run drew, it builds Wine's maze byte for byte | logo to ending; its still screens within 0.3 of 255 of Wine's ([desire.md](desire.md)) |
| **fastfetch 2.71.0** (built from source, static, musl) | the Linux runtime: system calls, files, a generated `/proc` | prints `recipes/fastfetch/traces/pipe.txt` in strict mode, from the wasm and from its image | its logo and colours in the page ([fastfetch.md](fastfetch.md)) |
| **neofetch 7.1.0** on bash and busybox | fork, exec, pipes: 83 processes, each in a worker with memory of its own | prints `recipes/neofetch/traces/pipe.txt` | the same ([neofetch.md](neofetch.md)) |
| **cowsay 3.8.4** on perl 5.44 | a large interpreter built with gcc 13 | six runs (cowsay and cowthink, several cows) print what native perl prints | the first run, the same ([cowsay.md](cowsay.md)) |
| **`fixtures/avx`** (C, musl, built for Zen 2) | AVX, AVX2, FMA and BMI as lifted | 166 results equal what the CPU printed (`tests/run.sh avx`) | – |
| **ps5-raymarch-techdemo v1.4** (PS5 homebrew, fetched by `tools/build-ps5-raymarch.sh`) | a native PS5 executable: imports by NID, ten threads, AVX2 and FMA, VideoOut, Pad, AudioOut | its smoke test: 180 frames, 3 scenes | the same; the three scenes, read back from WebGPU, match the project's own screenshots ([ps5.md](ps5.md)) |

Stockfish's `bench` is deterministic and its node count is recorded in the release commit (`Bench: 2497913`), so
matching it checks every lifted instruction it ran.
