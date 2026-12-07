# PS5 apps: the raymarching tech demo in a browser

`base/ps5` runs a native PS5 executable — homebrew built with the open ps5-payload-sdk and ps5-native-tool, an
ELF of type 0xFE10 ("SCE dynamic executable") — as a web app: lifted to C and WebAssembly like every PISCO app,
its calls into the PS5's system libraries answered by `rt/ps5/`. The first app is
[ps5-raymarch-techdemo](https://github.com/Alexius0815/ps5-raymarch-techdemo) v1.4: a CPU raymarcher (ten
threads, AVX2 and FMA code built for the PS5's Zen 2) with three scenes, a DualSense and synthesized music.
[AnyPS5](https://github.com/boykopovar/AnyPS5) (a PS5 compatibility layer for desktops) is the reference for the
executable's format and for what the system functions do.

## Run it

```sh
tools/setup-toolchain.sh wasi                  # wasi-sdk, once
cargo build --release                          # the lifter
tools/build-ps5-raymarch.sh                    # downloads the v1.4 release, checks its SHA-256, builds out/ps5-raymarch/app.wasm
node web/run-node.mjs out/ps5-raymarch/app.wasm out/ps5-raymarch/eboot.elf --smoke-test
#   [showcase-smoke] complete frames=180 scenes=3
SW_SHOT_EVERY=30 node tools/run-chrome.mjs out/ps5-raymarch/app.wasm out/ps5-raymarch/eboot.elf --smoke-test
#   headless Chrome (WebGPU on SwiftShader); every 30th frame saved as out/ps5-raymarch/shots/flip-<n>.png
```

As an image, from its recipe (`recipes/ps5-raymarch`: `pisco build` fetches the v1.4 zip from its release, after
asking, and checks its SHA-256):

```sh
target/release/pisco build recipes/ps5-raymarch          # -> out/images/ps5-raymarch
target/release/pisco run out/images/ps5-raymarch -- --smoke-test
target/release/pisco open out/images/ps5-raymarch        # in a browser
```

In a browser of your own (WebGPU; cross-origin isolation comes from the server):

```sh
node tools/serve.mjs 8000 web out/ps5-raymarch
# http://127.0.0.1:8000/browser/index.html?wasm=/files/0/app.wasm&exe=/files/0/eboot.elf
#   (&args=--observatory starts in the third scene; &args=--smoke-test runs 180 frames and exits)
```

Controls: a standard gamepad maps button for button onto the DualSense. On the keyboard: WASD the left stick,
arrows the right stick, Space R2, Enter Circle (next scene), C Cross, X Square, T Triangle, Q / E L1 / R1,
Z / V the d-pad left / right (music), H L3 (help), M Options, P the touchpad. Click or press a key once for sound.

Settings (as for every app): `SW_CLOCK=16667` a virtual clock (a frame per flip, deterministic), `SW_PACE=off`
flips without waiting for vertical blank, `SW_SHOT_EVERY=<n>` a PNG of every n-th flip (headless Chrome).

An offline render in Node (no browser; each flip dumped, then encoded): `SW_CLOCK=16667`, `SW_DUMP_RAW=<file>` (packed
RGBA, 1920x1080), `SW_AUDIO_WAV=<file>` (48 kHz stereo float), `SW_MAX_FRAMES=<n>`, and optionally `SW_KEYS=<json>`
(the same list as `tools/run-chrome.mjs`, times in milliseconds on the virtual clock). Then ffmpeg:

```
ffmpeg -f rawvideo -pix_fmt rgba -s 1920x1080 -r 60 -i frames.rgba -i audio.wav \
  -c:v libx264 -profile:v high -pix_fmt yuv420p -crf 17 -c:a aac -b:a 192k -movflags +faststart out.mp4
```

## How

- **The executable** (`crates/lifter/src/ps5.rs`): its PT_LOAD segments are the sections; the dynamic segment's
  RELA table gives the relative relocations (the file holds 0 in their slots, so the lifter keeps each one's value,
  `rt_reloc_values`, and `rt/ps5/start.c` writes them) and the GLOB_DAT / JUMP_SLOT imports. An import's symbol is
  `NID#lib#module`; the library letter is matched to the library's name through the dynamic tags, and the NID
  (an 11-character base64 of the first 8 bytes of SHA-1 of the function's name and a fixed suffix) to a name by
  `ps5_nids.txt`, which lists the names the runtime answers for and their NIDs, computed once. The functions to
  lift start from the entry point and every FDE of `.eh_frame_hdr`. The image goes to 0x10000000 as other 64-bit
  apps do.
- **VEX** (`crates/lifter/src/avx.rs`, `rt/avx.h`): AVX, AVX2, FMA3 and BMI1/2 — the demo has about 4,700 such
  instructions. A ymm register is its xmm register (the low half) and `c->yh[n]` (the high half); a VEX instruction
  that writes an xmm register clears the high half. In-lane operations run the 128-bit helper on each half.
  `tests/avx.sh` checks 166 results of a Zen 2 build (`fixtures/avx`) against what the CPU printed. A fused
  multiply-add is a multiply then an add by default (the last bit can differ); `OPT='-O2 -DPISCO_FMA_EXACT=1'`
  makes float ones exact but for rare double rounding, about a third slower in the demo. The virtual CPU's CPUID is
  unchanged (it reports no AVX, LZCNT or BMI1: lzcnt and tzcnt stay bsr and bsf); a PS5 app does not ask.
- **The runtime** (`rt/ps5/`, `bases/ps5/1/base.toml`): `_start` gets the process parameters (argc, argv) as the
  PS5's loader passes them. libkernel's direct memory is guest memory; `scePthreadCreate` makes a runtime thread
  with its own Cpu and stack; `sysctlbyname` describes the virtual machine (`hw.model` "PISCO WEBASSEMBLY - LIFTED
  X86-64"). libSceVideoOut: the registered frame buffers are linear RGBA8, and a flip sends the buffer to the GPU
  back end as a texture and presents it. `sceVideoOutWaitVblank` waits for the next vertical blank of a 60 Hz
  clock, as the console does: a frame that took 10 ms is shown at 60 a second, one that took 20 ms at 30.
  `scePthreadYield` is the host's shortest sleep, since neither Node nor a browser has a yield (see
  [Speed](#speed)). libScePad reads the page's input block (keys and the first gamepad).
  libSceAudioOut's ports are sources of the mixer, which the page plays through an AudioWorklet.
- **Headless Chrome**: `tools/run-chrome.mjs` now passes `--use-vulkan=swiftshader`. Without it, this machine's
  Chrome 156 could not create the canvas's swap chain texture at 1920x1080, and the WebGPU device was lost on the
  first present.

## Status

| | |
|---|---|
| Smoke test (180 frames, 3 scenes) | passes in Node and in headless Chrome |
| Pictures | the three scenes, read back from WebGPU, match the project's own screenshots |
| Input | the keyboard switches scenes and moves the camera (Chrome, `KEYS=`) |
| Sound | the music plays (a capture's audio is not silent: mean -14 dB) |
| Speed | about 53 frames a second in Node on two cores, at the resolution the demo picks to keep its 13 ms budget (see [Speed](#speed)); 60 on a PS5 |

Not done: only the system functions this demo calls (38 NIDs) are there, and an import without a name traps
when called; no GPU (AGC) app runs — this one draws on the CPU; `kern.proc.pathname` is not answered (the demo prints `path=-`).

## Speed

Measured in Node 24 on two cores of a 2.9 GHz Xeon (four logical CPUs), for the demo's ten rendering threads and
its music thread. "Before" is the commit before these three changes.

| | Before | Now |
|---|---|---|
| Metal Blobs, dynamic resolution (as a page starts it) | 12.6 fps at 160x90 | 53.2 fps at 185x104 |
| Neon Tunnel, dynamic resolution | 15.9 fps at 160x90 | 53.1 fps at 555x312 |
| Prism Observatory, dynamic resolution | 15.3 fps at 162x91 | 53.0 fps at 590x332 |
| The smoke test's 180 frames (fixed 480x270), whole run | 20–24 s | 6.6–7.0 s |
| Its three scenes, by the demo's counter | 10, 10, 11–13 fps | 15–18, 54–55, 55–58 fps |
| The smoke test in headless Chrome (SwiftShader drawing on the same two cores), one run each | 36 s | 15 s |

The demo's counter shows no less than 10 (it takes a frame for 0.1 s at most), so the first "before" figures of the
fixed-resolution rows flatter it: unpaced, Metal Blobs took 125 ms a frame there. 160x90 is the lowest resolution
the demo goes to.

What changed:

- **`sceVideoOutWaitVblank` waited a whole 16.7 ms after the frame's work**, whatever the work had taken: 10 ms of
  work made a 26.7 ms frame. It now waits for the next vertical blank of a 60 Hz clock, as the console does.
- **A yield did nothing.** WASI's `sched_yield` returns at once in Node and in a browser, and the demo's threads wait
  for each other in loops of yields: nine workers for the next job, the main thread for their last rows. With fewer
  free cores than threads, the waiting loops took the processors the working threads needed (a profile of the run
  before: over half of every worker's time in its waiting loop). `scePthreadYield` is now the host's shortest sleep
  (50 µs asked for, about 0.1 ms in Node on Linux; a worker picks a job up that much later at worst).
- **The lifter's valves broke the loops they were in.** A valve lets a long-running loop reach V8's optimizing
  compiler by calling its function again, entered at the loop. Entered at the jump back's target, a loop the
  compiler had turned round or put inside another got a second way in, which LLVM does little with: the demo's
  upscale to 1920x1080, a loop over a row's pixels, was 492 WebAssembly instructions a pixel with 40 loads and
  stores of the guest's registers and a dispatch. Valves are now where a loop is entered anyway, and it is 260 with
  none (`crates/lifter/src/main.rs`, "Valves"). This is for every lifted app, not the PS5's alone.

What is left:

- **The flip's copy.** A flip copies the 8.3 MB frame into the GPU ring, 1.6 ms here. The demo aims at 13 ms of
  rendering, so with the copy about a fifth of the frames miss their vertical blank, which is why the table says 53
  and not 60. A record that names the frame buffer instead of holding its bytes would save it.
- **Metal Blobs.** Its three marching loops (five square roots and some 25 multiply-adds on four rays a turn, 1.4
  million turns a frame at 480x270) are what V8 makes of 128-bit float code. A build that kept the guest's sixteen
  XMM registers in locals through those loops was no faster (the host has sixteen too, so V8 probably spills them
  either way). A fused multiply-add is still a multiply and an add.
- **A host with a coarse timer.** The yield was measured on Linux only. Where the host's shortest sleep is a
  millisecond or more (Windows, by default), a yield that sleeps may cost more than it saves.

## Licensing

PISCO's PS5 support (the lifter's `ps5.rs`, `avx.rs`, `rt/ps5/`, `rt/avx.h`) is GPL-2.0-or-later like the rest
of PISCO. The demo is GPL-3.0-or-later (Alexius0815, with parts from BlackBearReloaded's ps5-native-app-boilerplate)
and is not in this repository: `tools/build-ps5-raymarch.sh` downloads its release and keeps its LICENSE and
NOTICE.md beside the built app. A built `app.wasm` contains the demo's code, so it is distributed under the
demo's license. No Sony firmware, keys, SDK headers or libraries are used or needed: the PS5 functions are written
from their documented behaviour and AnyPS5 (GPL-2.0) as a reference — no AnyPS5 code is copied — and the NIDs in
`ps5_nids.txt` are computed from the public function names.
