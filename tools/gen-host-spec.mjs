// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/gen-host-spec.mjs [--check]: docs/spec/host.md, the host interface (version 0), from the sources: every
// HOST("name") the runtime imports (rt/), the WASI functions the Node host answers (web/run-node.mjs), the rings'
// headers, and the SW_* variables with what kind of setting each is. With --check it writes nothing and fails when the
// page is not what the sources give, or when a SW_* variable of the sources has no row below (tests/run.sh spec).
import fs from 'node:fs'; import path from 'node:path';
import { leave } from '../web/leave.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const rel = (p) => path.relative(root, p);
const walk = (d) => fs.readdirSync(d, { withFileTypes: true }).flatMap((e) => e.isDirectory() ? walk(path.join(d, e.name)) : [path.join(d, e.name)]);

// ---- the SW_* variables: each one's kind, and what it does. The kinds:
//   config   the host sets it from the image's config: part of the host interface
//   process  the runtime passes it to the process an execve starts (through the host): part of the host interface
//   run      an option of one run, given by whoever runs the image (pisco run, the page's URL)
//   debug    a switch for finding a fault: not part of any interface, may change at any time
//   tool     pisco's or a script's own, not the runtime's
//   none     not a variable: a Win32 constant, a C macro
const SW = {
  SW_REGISTRY: ['config', 'the registry the app sees, from the config\'s `registry`: one value a line, `<key>\\t<name>\\tdword|sz\\t<value>`'],
  SW_EXE: ['config', 'a Linux app: the path of its program from the drive\'s root (`run.exe`), which says the root is the image\'s drive; then each execve\'s. A Windows app: its exe\'s path on C: (`run.exe`), whose folder is the title\'s folder by its own name, and its command line\'s and modules\' paths. A DOS app: its program\'s path on C: (`run.exe`), whose folder is the app\'s folder (`C:\\DAGGER` when not said)'],
  SW_BLASTER: ['config', 'a DOS app: its sound card, a Sound Blaster 16 with these settings, from the config\'s `run.blaster`: the `BLASTER` line of the app\'s environment ([dos.md](platforms/dos.md#the-sound-card)). Not said: a Sound Blaster 2.0 at `A220 I5 D1`'],
  SW_DOS_ENV: ['config', 'a DOS app: variables of its environment (`run.env`), `NAME=value`, one a line'],
  SW_ARGV0: ['process', 'the first argument of the program an execve starts'],
  SW_CMDLINE: ['process', 'a Windows program that another started: its command line, as that one gave it; the host sets it'],
  SW_PID: ['process', 'a Windows program that another started: its process number; the host sets it'],
  SW_CWD: ['process', 'a Linux app: the working folder of the program an execve starts. A Windows app: its current folder at the start, a folder of C: (default `C:\\title`); a host sets it for a folder with `SW_ROOT`'],
  SW_ENVIRON: ['process', 'the environment of the program an execve starts, or of a 64-bit Windows app (GetEnvironmentVariable), its values separated by 0x1e'],
  SW_FDS: ['process', 'the open descriptors an execve passes on'],
  SW_CLOCK: ['run', 'the virtual clock: microseconds a presented frame (a run is then the same every time)'],
  SW_SESSION: ['run', 'a session to play ([sessions.md](sessions.md)): the host turns it into SW_SESSION_STEPS'],
  SW_SESSION_STEPS: ['run', 'the steps of a session as the runtime\'s player reads them, separated by `;`'],
  SW_RANDOM: ['run', 'the values the app\'s random source answers first (a session\'s `random`)'],
  SW_SEED: ['run', 'the seed of the random source after SW_RANDOM\'s values (default 1)'],
  SW_SAVES: ['run', 'Node: the folder that keeps what the app writes (without SW_STATE)'],
  SW_DLLS: ['run', 'Node: the folder of the DLLs lifted with an app that a PC has in its system folder (Visual C++\'s libraries), where the app\'s own folder has none'],
  SW_SHADERS: ['run', 'Node, without an image: the folder of the shaders translated ahead (tools/shader-prep.mjs), when it is not `shaders/` beside the app'],
  SW_STATE: ['run', 'Node: the app\'s state file, an AgentFS database (web/state-node.mjs): what the app writes is kept there, in `/saves/<app>/`'],
  SW_STRICT: ['run', 'stop at the first call the runtime does not answer, instead of going on (one to Steam\'s API always stops)'],
  SW_PACE: ['run', '`off`: a present does not wait for the next 60 Hz frame (DXGI with an interval, the PS5) or the display\'s refresh (Direct3D 9 with an interval, DirectDraw, .NET\'s swap interval, a recipe\'s `[quirks] vsync = "forced"`)'],
  SW_EXIT_FRAMES: ['run', 'end the run after this many presents'],
  SW_MAX_FRAMES: ['run', 'PS5 and DOS: end the run after this many frames'],
  SW_GPU: ['run', 'Node: `native` draws on this machine\'s GPU ([native-host.md](../native-host.md)); without it nothing is drawn'],
  SW_GPU_BACKEND: ['run', 'with `SW_GPU=native`: `vulkan`, `dx12` or `metal`'],
  SW_GPU_NAME: ['run', 'with `SW_GPU=native`: the GPU whose name has this in it'],
  SW_WINDOW: ['run', 'with `SW_GPU=native`: a window with the picture, the keyboard, the mouse and the sound; `full`, or `<width>x<height>` in the screen\'s pixels ([native-host.md](../native-host.md))'],
  SW_DISPLAY: ['run', 'the screen a 64-bit Windows app is told of, `<w>x<h>@<Hz>` (1920x1080@60 when it is not there); `SW_WINDOW` sets it to the real one'],
  SW_GPU_MEMORY: ['run', 'the GPU\'s own memory a 64-bit Windows app is told of, in MiB (4096 when it is not there); `SW_WINDOW` sets it to the real one, on Vulkan'],
  SW_GPU_PIPELINES: ['run', 'with `SW_GPU=native`: a file that keeps the pipelines drawn with, for the next run to make while the app starts'],
  SW_SHADER_STORE: ['run', 'with `SW_GPU=native`: the folder where shaders translated while the app runs are kept for the next run (default: `shaders-made` beside the file of `SW_GPU_PIPELINES`; without either they are translated again)'],
  SW_GPU_LOAD: ['debug', 'with `SW_GPU=native`: at each shot, how long a frame since the one before kept the ring\'s reader, the add-on\'s thread and the GPU busy; `2`: and the pipelines the GPU spent most of it on. With `SW_DEBUG_RUN`, the totals since the app opened its GPU are kept in every sample of the run, and the pipelines in its last'],
  SW_GPU_HITCHES: ['debug', 'with `SW_GPU=native`: say what each frame longer than this many milliseconds waited for'],
  SW_DEBUG_RUN: ['debug', 'with `SW_GPU=native`: a new folder that how the run went is written to, each frame\'s time and the host\'s counters ([debug-runs.md](../debug-runs.md)). In a page\'s address, `1` or a run\'s name: the same run, sent as files to the server the page came from'],
  SW_DEBUG_TAGS: ['debug', 'with `SW_DEBUG_RUN`: `<name>=<value>` separated by commas, kept with the run to tell it from another'],
  SW_GPU_APART: ['debug', 'with `SW_GPU=native`: `<folder>[,<shot>[,<width>[,<targets>[,<shader>]]]]`, the frame after that shot of the session taken apart: a picture of what each pass wrote, and all that the first dispatch of the shader (the start of its digest) is bound to'],
  SW_SHADER_DUMP: ['debug', 'with `SW_GPU=native`: the folder the shaders without a translation are written to as the app makes them, for tools/shader-prep.mjs (a raytracing pipeline as `<digest>.rays`)'],
  SW_GPU_RAYS: ['debug', 'with `SW_GPU=native`: `0`, as on a GPU without ray queries'],
  SW_SHOTS: ['run', 'with `SW_GPU=native`: the folder a session\'s shots go to (default: `shots/` beside the module)'],
  SW_KEYS: ['run', 'a scripted keyboard: `[[ms, code, keyCode, down], ...]` on the virtual clock'],
  SW_TTY: ['run', 'a Linux app: the standard streams are a terminal (`1`, or `<columns>x<rows>`)'],
  SW_TZ: ['run', "a Windows app: its local time, as the TZ rule of POSIX (`STD-1DST-2,M3.5.0/2,M10.5.0/3`); empty or absent, UTC. A host gives its computer's when there is no `SW_CLOCK` ([windows.md](platforms/windows.md#local-time))"],
  SW_SCREEN: ['run', 'a React Native app: the screen\'s size and density, `<w>x<h>@<dpi>`'],
  SW_INPUT: ['test', 'a React Native app in Node: a file of input lines (`tap X Y`, `key CODE`, `text ...`) read as it grows'],
  SW_SHOT: ['test', 'a React Native app in Node: the last frame presented, as a PNG file'],
  SW_ROOT: ['run', 'without an image: a folder of this machine as a Linux app\'s root (Node), or as the root folder of a Windows app whose exe lies below it (Node, `tools/run-chrome.mjs`; the page\'s `&root=`), which is then `C:\\Game`; for pisco, the repository'],
  SW_AUDIO_WAV: ['debug', 'write what the mixer mixes to this WAV file'],
  SW_BREAK: ['debug', 'with a lift traced by pc: the registers when the block at this address is entered'],
  SW_BREAK_SKIP: ['debug', 'with SW_BREAK: the first this many times the block is entered are not logged'],
  SW_BREAK_DUMP: ['debug', 'with SW_BREAK: memory logged too, <hex address or register>[+/-<hex>],<bytes>'],
  SW_WATCH: ['debug', 'with a lift traced by pc: a guest byte checked as each block is entered; a change is logged with the blocks before it'],
  SW_SMC: ['debug', 'a DOS app: the code objects compared with what was loaded, to find code the program writes over (rt/dos)'],
  SW_OPL_LOG: ['debug', 'a DOS app: the OPL3\'s register writes from the first note on (rt/dos/opl.c)'],
  SW_DOS_DRIVER_LOG: ['debug', 'a DOS app: each call into the HMI music driver (not volume changes), its arguments and what it returned (rt/dos/blob.c)'],
  SW_CALL_STATS: ['debug', 'count every import\'s calls'],
  SW_D3D9_FRAMES: ['debug', 'Direct3D 9\'s calls of every frame'],
  SW_D3D9_PIPELINES: ['debug', '`1`: a run logs the [record](shaders.md#direct3d-9s-record) of the Direct3D 9 pipelines it drew with, as it ends'],
  SW_D3D9_SHADERS: ['debug', 'each Direct3D 9 shader bytecode\'s length and hash'],
  SW_D3D9_STATS: ['debug', 'Direct3D 9\'s calls between checkpoints'],
  SW_D3D11_STATS: ['debug', '`1`: what Direct3D 11\'s buffers take of guest memory (their own, the slabs of slots) and where the rest of guest memory is, how often dynamic vertex and index buffers are written, how often the context waited for the GPU, how often `GetData` was asked before the answer was there and slept for it, and which frame\'s copy a buffer mapped to read holds, at the end and each 1,000 frames'],
  SW_DEBUG_READ: ['debug', 'Node: every file read that finds nothing or less than asked'],
  SW_DUMP_RAW: ['debug', 'Node: every presented frame as packed RGBA, to this file'],
  SW_MONO_LOG: ['debug', 'a .NET app: the level of Mono\'s own log (`error`, `warning`, `info`, `debug`), which goes to the run\'s'],
  SW_FILES: ['debug', 'every file the app opens'],
  SW_FMOD_TRACE: ['debug', 'every FMOD call, to set against Wine\'s +snoop'],
  SW_GL_STATS: ['debug', 'OpenGL\'s calls between checkpoints, and each frame that took longer than 100 ms with what it did (a 64-bit app: its draws, vertices and pipelines every 100 frames, and the functions it looked up that are not there)'],
  SW_GPU_COUNTS: ['debug', 'the null GPU back end answers occlusion queries, with one sample a draw inside them, this many milliseconds after their list ran (every third answer three times as many; a `GPU_EXECUTE_LATE` list is answered in parts, where its targets change after 200 draws, each part that long after the part before), and writes what a `GPU_EXECUTE_LATE` list copies into a `GPU_RESOURCE_READ_LATE` buffer then too (another list\'s, Direct3D 12\'s into a read back heap, at once); without it they answer 0'],
  SW_GPU_DRAWS: ['debug', '`before`: Direct3D 9\'s and OpenGL\'s draws and the GPU ring\'s reader as they were before their rework, in the page and in Node ([rendering.md](../rendering.md#the-switch))'],
  SW_GPU_CAPTURE: ['debug', 'a folder under `out/`: the GPU ring\'s records of some frames and the guest bytes they read are written there, for `tools/gpu-replay.mjs` (`web/gpu/capture.js`), in Node and in the page (`tools/run-chrome.mjs`). It holds the app\'s data: never committed'],
  SW_GPU_CAPTURE_AT: ['debug', 'with `SW_GPU_CAPTURE`: the frames after a session\'s `shot` of this name are captured, in place of `SW_GPU_CAPTURE_FROM`: a moment of a run whose count of presents is not the same twice (the host\'s clock)'],
  SW_GPU_CAPTURE_FRAMES: ['debug', 'with `SW_GPU_CAPTURE`: the frames captured (default 1)'],
  SW_GPU_CAPTURE_FROM: ['debug', 'with `SW_GPU_CAPTURE`: the presents before them (default 0); what makes and fills objects before is kept'],
  SW_GPU_TRACE: ['debug', 'the null GPU back end: every record'],
  SW_GPU_TRACE_FRAME: ['debug', 'the null GPU back end: the records of this frame'],
  SW_GPU_VERIFY: ['debug', '`1`: what a GPU back end keeps of a buffer on the GPU is compared with guest memory at each use, and a write no record reported is said (`web/gpu/sent.js`), in the page and in Node'],
  SW_HLSL_CAPTURE: ['debug', 'D3DCompile logs each source it has no shader for (pisco\'s warm-up uses it)'],
  SW_SPIRV_CAPTURE: ['debug', 'vkCreateShaderModule logs each SPIR-V module once (pisco\'s warm-up uses it)'],
  SW_SHOT_EVERY: ['debug', 'the page saves every nth flip'],
  SW_TRACE: ['debug', 'trace system calls'],
  SW_TRACE_DLL: ['debug', 'trace the calls into these DLLs'],
  SW_NO_CARGO: ['tool', 'pisco: do not build the lifter first'],
  SW_AUDIO_CODECS: ['none', 'a C macro: the runtime is built with FFmpeg\'s decoders'],
  SW_HIDE: ['none', 'Win32\'s ShowWindow constant'],
};

// what a host function does, where its declaration's comment does not say it in one place
const NOTES = {
  audio_dump: 'the frames the mixer mixed, for SW_AUDIO_WAV',
  audio_open: 'the host starts playing the mixer\'s ring (rt/mixer.h)',
  exec: 'whether the file at a name is executable: 1, 0, or -1 when the host does not know (a Linux drive)',
  fault: 'the module stops: a fault of this kind (a table rt/rt.h has) at this address',
  frame_dump: 'a presented frame, for SW_DUMP_RAW',
  log: 'a line for the host\'s log',
  proc_spawn: 'Windows\' CreateProcess of a program in the exe\'s folder that has a module beside it (`<name>.exe.wasm`): its number (over 1), or minus Windows\' error. The settings are `NAME=value` lines parted by NUL. A page starts none ([a program beside the exe](platforms/windows.md#a-program-beside-the-exe))',
  proc_join: 'waits for that program to end: its exit code',
  steam_app: 'the image\'s Steam app when the Steam client on this computer accepts it, else 0 ([Steam](#steam))',
  now_us: 'the host\'s clock, in microseconds',
  proc_ppid: 'the number of the process that started this one',
  store_read: 'the bytes of stored file `index`',
  store_remove: 'what the app wrote at a path is gone',
  store_save: 'what the app wrote at a path: kept by the host, apart from the image',
  win32_input_open: 'the ring the page writes its keyboard and mouse to: words [0] events written (by the page), [1] events read (by the app), [2] how many it holds, [3] the pointer the page draws over the picture while it has the mouse (written by the app: 0 for none, else bit 31, y in bits 14 to 27 and x in bits 0 to 13, each in 16384ths of the picture); from word 4, four words an event: kind, a, b, 0. Kinds: 1 key (a: DirectInput scan code, b: down), 2 motion (a: dx, b: dy, in pixels), 3 button (a: 0 left, 1 right, 2 middle, 3 / 4 the side buttons; b: down), 4 wheel (a: 120 a notch, positive away from the user), 5 the person closed the window (the native host\'s: the app\'s window gets a WM_CLOSE). Node without a window has nothing to say: its ring stays empty',
};

// ---- the host functions: HOST("name") in rt/
const host = [];
for (const f of walk(path.join(root, 'rt')).filter((f) => /\.(c|h)$/.test(f)).sort()) {
  const lines = fs.readFileSync(f, 'utf8').split('\n');
  lines.forEach((line, i) => {
    const m = line.match(/HOST\("([a-z0-9_]+)"\)\s*(.*?);\s*(?:\/\/\s*(.*))?$/);
    if (!m || line.startsWith('#define')) return;
    // its note: the comment after it, or the comment lines just above it
    let note = NOTES[m[1]] || m[3] || '';
    if (!note) { const above = []; for (let j = i - 1; j >= 0 && /^\s*\/\/ /.test(lines[j]) && above.length < 3; j--) above.unshift(lines[j].replace(/^\s*\/\/ /, '')); note = above.join(' '); }
    host.push({ name: m[1], sig: m[2].replace(/__attribute__\(\(noreturn\)\)\s*/, '').trim(), note, file: rel(f) });
  });
}
const byName = new Map(); for (const h of host) { if (!byName.has(h.name)) byName.set(h.name, { ...h, files: [] }); const b = byName.get(h.name); b.files.push(h.file); b.note ||= h.note; }
const folder = (f) => { const p = f.split('/'); return p.length > 2 ? p[1] : 'core'; };

// ---- the WASI functions the Node host answers
const node = fs.readFileSync(path.join(root, 'web/run-node.mjs'), 'utf8');
const at = node.indexOf('const wasi = {'); let depth = 0, end = at;
for (let i = node.indexOf('{', at); i < node.length; i++) { if (node[i] === '{') depth++; else if (node[i] === '}' && --depth === 0) { end = i; break; } }
const wasi = [...new Set([...node.slice(at, end).matchAll(/\n\s{4}([a-z_]+)\s*:/g)].map((m) => m[1]))].sort();

// ---- the SW_* variables the sources name
const found = new Set();
for (const d of ['rt', 'web', 'crates', 'tools']) for (const f of walk(path.join(root, d)).filter((f) => /\.(c|h|mjs|js|rs|sh|py)$/.test(f) && !f.endsWith('gen-host-spec.mjs'))) for (const m of fs.readFileSync(f, 'utf8').matchAll(/\bSW_[A-Z0-9_]+\b/g)) found.add(m[0]);
const unclassed = [...found].filter((v) => !SW[v]).sort(), gone = Object.keys(SW).filter((v) => !found.has(v)).sort();

const cell = (s) => s.replace(/\|/g, '\\|');
const page = `# The host interface, version 0 (not stable)

<!-- generated by tools/gen-host-spec.mjs from the sources: do not edit; tests/run.sh spec checks it is current -->

What a host gives an app's module, and what a module asks of it. An image says which version it was built for
(\`abi\` in its config: \`pisco.host/0\`); a host must refuse one it does not know. **Version 0 may change in any pull
request**: it becomes version 1, and stable, when a second host (the native one of [docs/hosts.md](../hosts.md))
runs the same images as the browser and Node.

A module is WebAssembly with threads: it imports \`env.memory\` (shared, up to 4 GiB), \`wasi.thread-spawn\`, the
WASI functions below (\`wasi_snapshot_preview1\`) and the \`host\` functions below, and exports \`wasi_thread_start\`,
\`rt_last_pc\` and \`__heap_base\`. A host with no thread ready when \`wasi.thread-spawn\` asks for one makes the caller
wait for it, without needing the app's own code to go on meanwhile (the caller may hold a lock of the app's; the C
library holds its lock of the thread list, so no thread ends until the answer), and answers a negative number only when
none will come: an app may not ask twice.

A module built for wasm64 (a recipe's \`[hints.pisco] width = "wasm64"\`, or \`tools/build-app.sh\` with
\`WIDTH=wasm64\`: a 64-bit Windows app on \`windows-x64\` only; [docs/memory.md](../memory.md)) imports a 64-bit
\`env.memory\` instead (Memory64: shared, up to 16 GiB, the JS API's cap). Its image's config says so
(\`guest.memory64\`, [image.md](image.md#the-config)), and the import's limits in the module say it too (their flag
4): a host gives it a memory of that type, and refuses an image whose config and module disagree
([web/memory64.mjs](../../web/memory64.mjs)). Its initial size is the module's: more than 4 GiB when the runtime's data
and heap are above 4 GiB (pisco's high heap). In such a module every pointer and size the WASI functions and the
\`host\` functions take is an i64 (a \`uptr\` too: an address in the module's memory, 32 bits in a wasm32 module),
a WASI \`iovec\` is two u64s (address, length), \`args_get\`'s and \`environ_get\`'s arrays are of u64s, and a size a
WASI function writes back (\`args_sizes_get\`, \`fd_write\`'s count, \`poll_oneoff\`'s) is a u64; \`wasi_thread_start\`
takes its start argument as an i64. The other arguments are as listed below.

A 32-bit module may have more than 2 GiB (a large-address-aware Windows exe is given 4 GiB). An address or a size
above 2 GiB reaches a JavaScript host as a negative number: a host takes every pointer and size of the WASI
functions and the \`host\` functions as unsigned.

A file's name (\`read_file\`, \`stat\`, \`mtime\`, \`list\`) is a path in the app's folder, or \`c:/...\`: a path on the
image's C: drive. An app run from a folder, with no image, has no drive: a host reads \`c:/...\` below that folder
(\`c:/WINDOWS/system32/x.dll\` is \`WINDOWS/system32/x.dll\` there), the page as Node. A Windows app whose exe lies
below its root folder has a drive with that folder in it ([Windows](platforms/windows.md#the-drive)). A host that reads them
from a web server asks for a file larger than 1 MiB by pieces of 1 MiB, with a Range, as the app reads them: not the
whole file for a read of a part of it, and not a request for each read. (A file of a drive that has a \`drive.json\`
has hashes by piece above 64 MiB only, [image.md](image.md#an-image-over-http): up to that size it is fetched whole.)
A Windows app's threads read at the same time: \`read_file\` is called on several, for one file too, and one that waits
keeps no other from its files.

## Steam

A game made for Steam asks Steam's API at its start whether it may run, and ends when it may not. Some first ask
whether Steam has to start them again (\`SteamAPI_RestartAppIfNecessary\`): that is a question too. \`steam_app\` passes
that question to the one who can answer it: the Steam client running on the same computer. A host:

- asks about the app the image's config names (\`run.steam_app\`, [image.md](image.md#the-config)), never one the app or its
  files name;
- answers with that app only when the client accepted it for the account signed in to it. No Steam, nobody signed in, a
  refusal, an error, an answer about another app and no reply in time are all 0;
- keeps no answer: each call asks again;
- has no option, variable or file that gives an answer or names another program to ask, and starts the one it asks with
  an empty environment;
- asks only on the player's own computer. A page of a web site has nobody to ask, and answers 0; so does a run from a
  folder, which has no config;
- says in its log what the answer was, and nothing of the account.

On the Windows bases a function of Steam's API that the runtime does not answer stops the run, with or without \`SW_STRICT\`: a stub's 0 can be a yes
(\`SteamAPI_InitFlat\`: Steam started; \`BeginAuthSession\`: the ticket is valid).

A host that knows no Steam answers 0. \`pisco run\`'s hosts start \`pisco-steam\` ([web/steam-node.mjs](../../web/steam-node.mjs));
\`pisco open\`'s page asks the local server, which starts it ([local.md](local.md#steams-answer)). A host tells the app
what Steam said, so \`pisco\` runs and serves such an image with the hosts and pages it came with, and refuses when
\`SW_ROOT\`, \`PISCO_HOST\`, \`PISCO_LAUNCHER\`, \`PISCO_STORE_PAGES\` or the current folder names others. The Node host gets the
\`SW_*\` variables and the few any program needs (\`HOME\`, \`PATH\`, \`LANG\`, ...), and no others: many put code into a program
(\`LD_PRELOAD\`, \`NODE_OPTIONS\`, \`PISCO_NPM\`). \`PATH\` still says which \`node\` runs. Why it is so, and what it cannot prevent:
[research/steam.md](../research/steam.md#a-game-that-asks-steam).

## \`host\` functions

${byName.size} functions, by the runtime that imports them (a module imports only its base's).

| Function | Signature (C) | Imported by | Means |
|---|---|---|---|
${[...byName.values()].sort((a, b) => a.name.localeCompare(b.name)).map((h) => `| \`${h.name}\` | \`${cell(h.sig)}\` | ${[...new Set(h.files.map(folder))].join(', ')} | ${cell(h.note)} |`).join('\n')}

## WASI functions

The Node host answers these ${wasi.length} of \`wasi_snapshot_preview1\` (the page's worker the same):
${wasi.map((w) => `\`${w}\``).join(' ')}.

## Rings

The GPU, sound and input go through rings in the module's memory, which a host reads and writes from other threads:
the GPU ring ([rt/gpu_ring.h](../../rt/gpu_ring.h), its records [rt/d3d12_cmd.h](../../rt/d3d12_cmd.h); the host's back
end [web/gpu/](../../web/gpu/)), the mixer's ring ([rt/mixer.h](../../rt/mixer.h)) and the input block
([rt/input.h](../../rt/input.h)). Their layouts are those headers' and are version 0 too. A guest address in a GPU record is two words, lo and hi; a host reads it as
\`GP()\` does: in a 32-bit memory the low 32 bits, in a 64-bit one all of it (the high words were added after version 0's
records, at their ends: a record without one has 0 there).

The mixer's ring has a header of 16 words ([rt/mixer.c](../../rt/mixer.c)). The app writes word 0, the frames it has
mixed. The host writes two:

- word 1: the frames it has played. Nothing reads it yet.
- word 8: the frames the app has to mix beyond its clock, signed; 0 at the start. The host changes it slowly, so that
  the frames between the two stay as many although the sound card's clock is not the computer's. On a virtual clock
  the app does not read it.

An app that finds itself more than a second behind its clock (the browser stopped the page, the computer slept)
does not mix what it missed: its sound goes on from where it was.

An app built before 2026-12-22 does not read word 8, and a page from before does not write it. Either way the app
mixes by its clock alone, as before.

The GPU ring's header says two things about its reader. \`GPU_H_TAIL\` is how far the records were read: their room in the
ring is free, and what they ask of guest memory is written, but for one case: an execute record whose queue id has
\`GPU_EXECUTE_LATE\` (Direct3D 11's front end sets it) lets the host read on while the counts its occlusion queries resolve
are still on the GPU, and what the list writes to buffers whose record carries \`GPU_RESOURCE_READ_LATE\` (Direct3D 11's
staging buffers that the CPU reads). \`GPU_H_SETTLED\` is how far those are written too. A host that does this sets \`GPU_H_SETTLES\` to 1
before it reads the first record and then keeps \`GPU_H_SETTLED\`: never past the record at the tail, at most \`GPU_RING_BYTES\` behind the tail,
with at most \`GPU_ANSWERS_DUE\` (16; 96 in the native host, and in a page after a frame of more than 16 lists) segments of lists owed at once; at either bound it waits before it reads on. Counts and
bytes are written in the order they were asked for; the bytes of a buffer destroyed since are not, and a host whose
device is lost moves the word on without them. The runtime answers every Direct3D 11 query, every Map of such a buffer,
and every wait for the ring to be empty, by that word. So it does a Map that reads a texture: its texels are
there when the tail has passed its \`GPU_R_READ_TEXTURE\`, the answers of the queries before it when this word has (until
2026-12-25 it went by the tail, and those answers were there or not as the threads happened to run). A Map that writes a
texture waits in the same way for a read of it that is still due.

A host that sends such a list to the GPU in parts may move the word into the list's record while it reads it: to the
first word of one of the list's commands, once everything the commands before it ask is written. What a list asks early
is then there before its last part has run. The word is at the record's end only when the tail is. It stays at such a
place after the tail has left the record, until what the part from there asked is written: behind the tail it need
not be a record's beginning, so a reader compares it with a place and does not step records from it. The runtime asks
for a query by the place after its \`End\`'s commands in its batch's record, and for a Map that only reads by the place
after the last copy that used the buffer; an event query, any other use of the buffer since, and a Map that writes,
wait for the whole record (since 2026-12-25; a host that keeps the word at the ends of records answers as before, and
so does a module that asks only for those).

These were added after version 0's words, and either side works with an older one: a host that does
not know the bit has written the counts when the tail moves, and leaves \`GPU_H_SETTLES\` at 0, by which the runtime goes by
the tail; a module built before never sets the bit, and its counts are written before the tail moves. \`GPU_RESOURCE_READ_LATE\`
came later still, by the same rule: a host that does not know it has written the bytes when the tail moves, and a module
built before does not set it.

A list whose id does not have \`GPU_EXECUTE_LATE\` may write to such a buffer too: Direct3D 12's front end sets the flag on
the buffers of a read back heap. An app reads those once a fence says so. So a host may read on, and let \`GPU_H_TAIL\`
move, before the bytes and the counts the list writes there are in guest memory, but no fence that a \`GPU_R_SIGNAL\` after
the list names is written until they are, nor one of a later signal. A \`GPU_R_WAIT\` for a value that a signal before it
in the ring writes has nothing to wait for. A host that has written the bytes when the tail moves is right as well.

A buffer of a PC app's Direct3D 12 upload heap has \`GPU_RESOURCE_UPLOAD\` (since 2026-12-29). Only the CPU writes it, and no
record says when. What a list reads of it is there before the list's record is published, or, where a \`GPU_R_WAIT\` ahead
of the list is for a value that no \`GPU_R_SIGNAL\` writes, before the CPU writes that value. Bytes a list may still read are not
written. A host that sends the bytes before each list that reads them is right. One that keeps a copy may look for what
changed once for all the lists whose records are in the ring when it begins, up to such a wait.

A present that waits for the display may go by the host's refreshes: \`GPU_H_REFRESHES\` is 0 until the host counts them, then
grows by one, never to 0, and wakes who waits on it, each time the display shows a frame: about 60 times a second at most,
as the runtime tells an app of a display of 60 Hz. A host that does not know the word leaves it 0, and one that stops (a
page that is not seen) is waited for once, 50 ms past the refresh; the runtime then goes by its clock. Direct3D 9,
DirectDraw, DXGI's \`WaitForVBlank\` and a .NET app's swap interval go by the count only while it grows by 57 to 61 a second
([windows.md](platforms/windows.md#a-present-and-the-display)).

A 64-bit Windows app's Vulkan buffer that copies only write, in memory the app maps, has \`GPU_RESOURCE_READ_LATE\` as
Direct3D 12's read back heaps do (since 2026-12-29), by the same rule.

When its device is lost, the host sets \`GPU_H_LOST\` to 1 and reads the ring on: what the records after that ask of guest
memory is not written, the words, the presents and the fences move all the same, and the flag is set before they pass the first record of which that
is so. The runtime then answers: Direct3D 11's Map to read a texture or a staging buffer, and \`GetDeviceRemovedReason\`,
with \`DXGI_ERROR_DEVICE_REMOVED\` (its queries still get an answer, its Present still succeeds), and no new device is made;
Direct3D 12's \`GetDeviceRemovedReason\` and \`D3D12CreateDevice\` the same (its Present still succeeds too, and its fences count on:
Windows answers \`DXGI_ERROR_DEVICE_REMOVED\` in both APIs, and \`UINT64_MAX\` for a fence's value); Direct3D 9's \`GetRenderTargetData\`, \`Reset\` and \`CreateDevice\` with
\`D3DERR_DEVICELOST\` and \`TestCooperativeLevel\` with \`D3DERR_DRIVERINTERNALERROR\`, as the device does not come back; OpenGL's \`glReadPixels\` and \`glGetTexImage\` write nothing, and
\`glGetError\` says \`GL_CONTEXT_LOST\` once after each. A Vulkan program is not told yet, nor one of DirectDraw or Direct3D 6: a surface it locks or copies from then has old bytes. A host that does not know the word leaves it 0 (since 2026-12-25).

The host also says in the header what its device can do: \`GPU_H_FEATURES\`, set before it reads the first record.
\`GPU_FEATURE_BC\` says that textures of the block-compressed formats can be made; OpenGL's S3TC textures are sent as
their blocks where it is set, and decoded by the runtime where it is not (as with a host that does not know the word).
\`GPU_FEATURE_TIMESTAMP\` says that the host writes the GPU's own time for a \`GPU_L_TIMESTAMP\` in a list: where the work
before it in the ring is done, in nanoseconds, on one line that never goes back, whose zero is the host's choice. It is
written as a query's count is, by \`GPU_H_SETTLED\`. A timestamp with no work since the last one has the last one's time or a
later one. Without the bit, and on a virtual clock (\`SW_CLOCK\`), the runtime sends none, and a Direct3D 11 timestamp is
the CPU's time.
\`GPU_FEATURE_16BIT\` says that shaders can have 16-bit floats and integers, in what they count with and in the buffers
they read and write. Direct3D 12 then says it has 16-bit shader operations.

The ids in the GPU ring's records (resources, root signatures, pipeline states) are given by the front end that makes
them, and say which one it is: Direct3D 12's and Direct3D 9's begin at 1, Direct3D 11's at \`GPU_ID_D3D11\` (0x40000000),
Vulkan's at \`GPU_ID_VULKAN\` (0x60000000). A host may go by that, and the page does: a pipeline state in Direct3D 11's range,
from the first number up to the second, gets a pipeline layout of the page's own ([rendering.md](../rendering.md#constants)),
and a Vulkan buffer in memory the app cannot map is not sent again. So the ranges are part of version 0: a front end's ids
stay inside its own. Nothing stops a counter at the end of its range; a program would have to make a billion objects (536
million with Direct3D 11) to reach it.

A pipeline state record (\`GPU_R_PSO\`) carries each of its shaders' whole containers, at offsets in the record. A host
finds a shader's WGSL in the image by the container's digest ([recipe.md](recipe.md#shaders)); when the image has none
and the container is DXBC (an \`SHDR\` or \`SHEX\` part), the host translates it from those bytes, as \`pisco\` does when it
builds (\`web/gpu/dxbc2wgsl.js\` in the page and in Node). It may do so at once, without asking the image: the page does,
as a file is a trip to a server while the frame waits, and takes the image's for a container it cannot translate. What a translation is, and what a host does with a vertex
shader's clip distances when its device has no \`clip-distances\`: [shaders.md](shaders.md).

A shader record (\`GPU_R_SHADER_MADE\`) says that the app made a vertex or a pixel shader, with its container, before
any pipeline state carries it (Direct3D 11's front end sends one at each \`CreateVertexShader\` and
\`CreatePixelShader\`). A host may compile the shader ahead of its first draw, on a pipeline it guesses; it draws
nothing with it, and may pass over the record.

A shader of a pipeline state may be a SPIR-V module (Vulkan's), whose translation is named by the first 16 bytes of the
SHA-256 of its bytes ([recipe.md](recipe.md#shaders); \`web/gpu/spirv.js\`). Its record has a trailer, which the
desc's \`CachedPSO\` field names (\`GPU_PSO_TRAILER_GRAPHICS\`, \`GPU_PSO_TRAILER_COMPUTE\`, \`GPU_PSO_SPIRV_MAGIC\`):
each stage's entry point by name and its specialization constants (constant id, value bits), which a host gives to the
translation's overrides by \`@id\`. Its push constants are root constants at space \`GPU_PUSH_SPACE\` (9), register 0,
which the translation reads at \`@group(0) @binding(900)\`. A SPIR-V pipeline drawn with a negative-height viewport
(\`GPU_L_VIEWPORTS\`, Vulkan's flipped viewport) is drawn with the viewport made positive and the vertex shader's
override \`pisco_ysign\` at +1 (-1 otherwise). A SPIR-V translation's uniform texel buffer (a resource of its JSON with
\`texel\`) is a storage buffer of words that the shader decodes itself: a host sets the override \`texel\` names to the
DXGI format of the view bound there (the descriptor's word 2) when it makes the pipeline. A storage buffer whose
resource says \`readonly\` in every stage of the pipeline is not copied back to the guest after the work: the guest may
have written that memory since (vkQuake's visibility buffer, which \`indirect.comp\` reads).

A resource record (\`GPU_R_RESOURCE\`) may carry \`GPU_RESOURCE_SCALABLE\` in its flags: a 2D render target or depth
buffer of one level and one layer that a host may make larger than the record says, to draw it with more texels a pixel
([rendering.md](../rendering.md)). Every record still names its pixels in the size the resource was created with, so a
host that does so scales a pass's viewport and scissor, replicates what a write record brings and averages what a read
record takes. A host may ignore the flag (Node's null back end does). A front end sets it only where nothing its
shaders do depends on a target's size in texels: Direct3D 9's and OpenGL's targets have it; Direct3D 11's, Direct3D
12's and Vulkan's do not. A fragment stage of a \`GPU_R_SHADER\` that needs its pixel's place declares
\`override pisco_scale: f32 = 1.0;\` and divides by it: a host sets it, when it makes the pipeline, to the texels a pixel
of the target drawn into then.

A buffer's record may carry \`GPU_RESOURCE_REPORTED\`: every write of guest memory to its bytes is reported before work
reads them, a write of the CPU's by \`GPU_L_BUFFER_HOME\` after it (keep 0), one by the GPU's work by that work. A host
may then keep what it sent of the buffer on the GPU and send only what a report names again; without the flag a host
takes a buffer's bytes from guest memory each time work reads them, as Direct3D 12's (an app maps and writes them with
no call). Direct3D 11's buffers have it but staging ones (\`rt/windows/d3d11.c\`: at \`Unmap\` and
\`UpdateSubresource\`); a dynamic one is not \`GPU_RESOURCE_WRITE_ONLY\` (the GPU never writes it). A host that keeps
bytes may check the reports (\`SW_GPU_VERIFY\`).

A fill (\`GPU_L_MEM_FILL\`) of whole words of a buffer that is both \`GPU_RESOURCE_REPORTED\` and \`GPU_RESOURCE_WRITE_ONLY\`
(Direct3D 11's \`ClearUnorderedAccessView\` of a buffer) may be written to guest memory before the work before it in the
list has run, as long as that work gets the bytes from before the fill and later work the filled ones. Guest memory has
the fill when \`GPU_H_TAIL\` passes the record, as with any other: the runtime takes the rest of a half-written buffer from
there. The page does so (\`fillInOrder\`, \`web/gpu/backend.js\`); any other fill waits for the work before it.

A clear of a target (\`GPU_L_CLEAR_RTV\`, \`GPU_L_CLEAR_DSV\`) or of a texture's unordered access view (\`GPU_L_CLEAR_UAV\`) is of
every slice the view has: its descriptor's last word is how many, all ones to the last. A target's clear may be of parts:
after its words come the rectangles, four words each (left, top, right, bottom, signed, in the pixels of the view's
level). A host clears those of every slice and leaves the rest as it was; without rectangles it clears the whole view.

Four rules for Direct3D 12's views, which a host keeps where WebGPU's differ, and what the page does not do of each:

- A view of no resource, or of one that is gone, reads as zeros and drops what is written. Its descriptor keeps its kind
  and its other words; the resource's id is 0. Not done: what a shader writes through such a view it can read back.
- A structured or raw buffer's view may start at any element
  ([shaders.md](shaders.md#structured-and-raw-buffers-that-start-anywhere)).
- A dispatch may write one buffer through several views, as long as no two have the same bytes. The ranges the page binds
  for two views side by side can overlap, which WebGPU refuses: the smaller view is then a buffer of its own, copied there
  before the dispatch and back after it. A root view has no size: it is taken to end where the next written view of its
  buffer begins, which is said once. Not done: such views in a draw, and views that do have bytes in common. That draw or
  dispatch is left out, and said.
- A draw may read a texture through a view of all its levels while one of them is its target, as long as the shader
  does not read that one: how an app makes each level from the one above. WebGPU refuses the pair by the view, so the
  page's view ends above the target's level. Not done: reading a level below the target's (it reads the last one above,
  said once). A draw whose view begins with its target's level is left out, and said. So is one that reads other slices
  of that level through a view that has the target's too. The depth of a pass that only reads it can be read, so a
  draw that does not write depth may read its own. The same is done where a draw or dispatch writes a level through an
  unordered access view and has it in a view it reads: that view ends above the level. One that begins with it reads
  zeros, said once.

\`GPU_L_CLEAR_UAV\` also names a buffer's view (Direct3D 12's). Its bytes are the view's elements, each written with the
values as its format has them: whole numbers give their low bits, floats are converted by Direct3D's rules, and a raw view
repeats the first value in every word (a structured one too, which Direct3D 12 does not allow). The host takes them from
\`bufferClear\` (\`web/gpu/dxbc2wgsl.js\`). Two things it does not write, and says so: 8- and 16-bit elements at the view's
ends that share a word of 4 bytes with what is outside it, and a view whose format is not among the typed buffers' there
(\`TYPED\`; 5- and 4-bit colours, alpha only). The clear runs in order with the list's other work, and a buffer with guest
memory has the bytes there as after any other write of the GPU's.

A copy between textures (\`GPU_L_COPY_TEXTURE\` of two subresources, \`GPU_L_COPY_RESOURCE\`) takes the bits as they are,
whatever the two formats, as Direct3D 11 and 12 and Vulkan do between formats of the same size. What a host keeps:

- The box, and so the size, is in the source's texels; the place it goes to is in the destination's. What is copied is
  counted in blocks: a texel of \`R32G32B32A32_UINT\` is a block of BC2, BC3, BC5, BC6H and BC7, one of
  \`R16G16B16A16_UINT\` or \`R32G32_UINT\` a block of BC1 and BC4. A box of 66 x 66 texels fills 264 x 264 of a BC3
  texture. A level smaller than a block is one block.
- WebGPU copies between equal formats only (\`-srgb\` aside). The page takes other pairs through a buffer that all of them
  share, 16 MiB at the most, a larger copy in bands (\`copyThrough\`, \`web/gpu/backend.js\`). Copies within one level of
  a texture go through the buffer too. Those and a level of depths cannot go in bands: the ones over 16 MiB share a
  second buffer as large as the largest needs, which is given back after 64 presents without such a copy.
- Floats into a depth buffer of 32 bits are drawn, as WebGPU has no copy into one. This is the one case that does not keep
  all bits: a depth of 0 to 1 stays exact, a number outside of that becomes 0 or 1.
- A depth buffer and a multisampled texture are copied by whole levels only.
- An empty box copies nothing: one whose right, bottom or back is not past its left, top or front, also where the
  source is not a volume (its box is 0 to 1 in depth). What a box has outside of either texture is left out, and said once.
  Direct3D 11 leaves open what such a copy gives. WebGPU would refuse it, and with it every command of its encoder.
- Not done, and counted: a copy to or from a texture whose bits the page does not have, as it made it in another format
  (24-bit depths, a target of signed bytes made in floats, below), between the app's format and another one. This
  holds also where the page's two formats are equal: such a target of \`R16G16B16A16_UNORM\` and a texture of
  \`R16G16B16A16_FLOAT\`.

\`tests/run.sh d3d11copies d3d11copiesgfx\` checks it. \`gpu copies:\` in the page's log counts the copies between two formats.

Two DXGI formats WebGPU does not have as they are, and what a host does:

- \`DXGI_FORMAT_A8_UNORM\` (65), alpha only: a shader reads it as (0, 0, 0, alpha). The texture is \`r8unorm\`, and a
  view of it that is sampled gives red as alpha and zeros elsewhere (WebGPU's \`texture-component-swizzle\`, which the
  page asks for). On a device without it the texture reads as red, and the host says so once.
- A render target of signed bytes or of 16-bit normalized numbers (\`R8G8B8A8_SNORM\`, \`R16G16B16A16_UNORM\` and their
  kin with fewer channels): drawn into as it is where the device can (\`texture-formats-tier1\`), else made as the
  16-bit float format with the same channels, which holds every value of it but does not clamp to its range. The
  host says so once. A pipeline's target format is the view's, so the app's shaders draw into either.

## \`SW_*\` variables

Settings reach the runtime as environment variables. Their kinds: **config** (the host sets it from the image's
config) and **process** (the runtime passes it to a program an execve starts) are the interface; **run** is an option
of one run; **debug** is for finding a fault and may change at any time; **tool** is \`pisco\`'s or a script's own.

| Variable | Kind | Means |
|---|---|---|
${Object.entries(SW).filter(([, [k]]) => k !== 'none').sort(([a], [b]) => a.localeCompare(b)).map(([v, [k, t]]) => `| \`${v}\` | ${k} | ${cell(t)} |`).join('\n')}
`;
const out = path.join(root, 'docs/spec/host.md');
let bad = 0;
if (unclassed.length) { console.log(`SW_* variables with no row in tools/gen-host-spec.mjs: ${unclassed.join(' ')}`); bad = 1; }
if (gone.length) { console.log(`rows in tools/gen-host-spec.mjs for SW_* variables no source names: ${gone.join(' ')}`); bad = 1; }
if (process.argv.includes('--check')) {
  const have = fs.existsSync(out) ? fs.readFileSync(out, 'utf8') : '';
  if (have !== page) { console.log('docs/spec/host.md is not what the sources give: node tools/gen-host-spec.mjs'); bad = 1; }
  else if (!bad) console.log(`docs/spec/host.md is current: ${byName.size} host functions, ${wasi.length} WASI functions, ${Object.keys(SW).length - 2} SW_* variables, each with its kind`);
} else { fs.writeFileSync(out, page); console.log(`wrote ${rel(out)}`); }
leave(bad);
