---
date: 2026-11-28
read:
  doomgeneric: https://github.com/ozkl/doomgeneric e257a09 (fixtures/doom/build.sh's pin); Freedoom 0.13.0
measured: on the 4-core development VM, Node 24.22, other builds running (load 2 to 4)
status: research (S1), done; saves in the state file were built at the tag `research/state-stack` (commit `3fe81caa`, the top of pull requests #85 to #90), a game's full snapshot only researched. Nothing of it is in web/, rt/ or crates/ on main
---

# A game's state in the file: its saves, a snapshot, or a replay

A machine's state is one file ([folded](../folded.md#state-as-a-file-s0)): an AgentFS database with the machine's
snapshots in it. This page covers the other runtimes (Windows x86, Windows x64, Xbox Series, PS5). The first part
was built on the stack: what an app saves went into the same file. The rest of the page asks what it would take to resume a
running game, not only its saves, and compares a snapshot with replaying the user's input.

> **Research, not on `main`.** The code this page names (`web/state.mjs`, `web/browser/state.js`, `rt/microvm-x64/snapshot.c`,
> the `tests/run.sh` steps) was written in pull requests #85 to #90 and is kept at the tag `research/state-stack`
> (commit `3fe81caa`). None of it is on `main`; read a path here as a path at that tag. What was measured
> there is [folded](../folded.md#state-on-the-machine). Saves in the state file came back to `main` since
> ([player.md](../player.md#the-apps-state-version-2)); the machine whose snapshots it held was removed
> ([folded](../folded.md#microvm-removed)).

## Short answer

- **Saves were AgentFS files on the stack.** What `rt/vfs.c` keeps (S:\ for every app, and a Windows desktop app's own folder)
  goes into the state file under `/saves/<app>/<mount>/<path>`, keyed by the app's name. Node uses `SW_STATE=<file>`;
  the page uses `&state=<name>` or `&state=1` (`pisco-<name>.db` in OPFS). A machine's snapshots can share the file.
  Without a state file, `SW_SAVES` and the OPFS folder work as before.
- **A game's CPU state is small, and all of it is in memory.** Doom at the end of a 203 s demo has 513 MiB of wasm
  memory, of which 14.1 MiB is not zeros. That is 2.9 MiB gzipped, in the machine's 64 KiB chunks. What is not in
  memory is each thread's host stack, the lifted call chain in a worker.
- **Little of the GPU's state is only on the GPU.** Direct3D 12's descriptor heaps, upload and readback buffers sit in
  guest memory, and so do Direct3D 9's surfaces (their `bits`). What lives only in the back end is the objects (made
  from records the ring has already overwritten) and what the GPU itself wrote. Doom's GPU state is 5 resources,
  1 root signature (32 bytes) and 1 pipeline. Its 3 GPU-only textures are drawn again every frame.
- **Replaying the user's input reaches the same state, but costs time in proportion to the play.** In Node, with
  the null GPU, Doom replays 203 s of play in 35 s, 5.8 times real time, and two replays give the same 7,156 frame
  hashes. Tag's session runs at about 82 frames a second in Node, about 1.4 times real time. An hour of Tag would
  take some 40 minutes to replay. The input journal is tiny: Doom's demo is 28 KiB for 203 s.
- **Recommendation:** saves first (built on the stack). Then a journal of input on the virtual clock in the state file. Then
  snapshots of a running game, parked at its imports, with the GPU rebuilt from a table of live objects. Resuming
  means going on from the last snapshot and replaying the journal since it.

## Saves in the state file (S1)

| | Node | the page |
|---|---|---|
| without a state file | `SW_SAVES=<folder>` (S:\ at the top, the app's own folder in `@game/`) | OPFS `pisco/<app>/`, one file per name |
| with one | `SW_STATE=<file>`: `/saves/<app>/` in it | `&state=<name>` or `&state=1`: `pisco-<name>.db`, `/saves/<app>/` in it |
| read | at the start, into the store's list (`store_info`, `store_read`) | the same |
| written | on each `store_save` / `store_remove`, as a transaction | the same, in order |
| the last write | the app's thread waits until the main thread has written it | the page writes everything queued before it ends the app |

- **The format is `web/state.mjs`'s** (`readSaves`, `writeSave`, `removeSave`), and both hosts use it. A save is
  one AgentFS file written by the SDK, inside a transaction, so a file is either the old one or the new one. Each
  save and removal goes into `tool_calls` with the host, the app and the path, so `agentfs timeline <file>` lists
  them.
- **Keyed by the app's name, not the image's digest**, as the OPFS store is and as the recipe's `name` says
  ([spec/recipe.md](../spec/recipe.md)). A newer build of the app finds its saves. Another app opened on the same file
  has a folder of its own. A machine's snapshots stay tied to their image (`/machine/image.json`), and its saves do not.
- **The host call is synchronous and the database is not.** In Node, `store_save` runs on the app's thread (a
  worker, maybe one an app thread started), while the AgentFS handle is on the main thread. The thread posts the
  bytes on a `BroadcastChannel` with a word of shared memory, and waits on that word until the main thread has
  committed the write (up to 60 s). The process ends only after every write is in the file and the log is
  checkpointed into it. So a file the app still holds open as it quits is kept too (`vfs_sync_open`, as with
  Narbacular Drop's `system.opt`). Each save costs a round trip. The fixture's run took 0.38 s with `SW_STATE`
  (three saves and a removal, opening the database included) against 0.33 s with `SW_SAVES`. In the page the worker posts to the main thread as before, and the exit waits
  for the queue.
- **The page, the first time**, copies the OPFS folder's files into the state file when the file holds no saves for
  the app yet. It leaves the folder as it is.
- **Checked** by `tests/run.sh saves` (`tests/saves.sh`). `fixtures/saves` is a 64-bit Windows program (llvm-mingw)
  that counts its runs in `S:\runs.txt`, in `S:\notes\run-<n>.txt` (deleting the one before) and in `runs.txt` in
  its own folder, which it leaves open as it quits. It runs twice with `SW_SAVES` and twice with `SW_STATE`. Then
  the test kernel's snapshot goes into the same file and goes on from it in another process, and the app counts a
  third time. Then in Chrome the page pulls the file from the server (`&pull=1`), runs the app (run 4), and pushes
  the file back (`&push=1`). Node's next run is run 5. The file is 96 KiB.

```sh
fixtures/saves/build.sh out/saves && tools/build-app.sh out/saves/game/saves.exe out/saves/wasm
SW_STATE=out/states/pisco-saves.db node web/run-node.mjs out/saves/wasm/app.wasm out/saves/game/saves.exe   # run 1, 2, ...
node tools/serve.mjs 8000 web out/saves/wasm out/saves/game --states out/states
# http://127.0.0.1:8000/browser/index.html?wasm=/files/0/app.wasm&exe=/files/1/saves.exe&state=1&pull=1&push=1
```

## A full snapshot of a running game

What a machine needed ([folded](../folded.md#state-as-a-file-s0)) and what a game would need:

| Part | The machine (built on the stack) | A Windows or console game |
|---|---|---|
| memory | all of it, chunks of zeros left out | the same: Doom 14.1 MiB in use, 2.9 MiB gzipped, 209 distinct chunks of 225 |
| registers | in `Cpu`, in memory | the same, one `Cpu` per thread |
| host stacks | a task parks only in `__switch_to_asm`, and a fresh JSPI stack enters after it | every thread is a worker whose native stack holds the lifted call chain (no JSPI) |
| going on at a return address | every return address is an entry (`c->resume`) | Linux apps' code has it (`rt/linux-x64/start.c`, how a forked process goes on); Windows apps' code does not |
| devices | in memory | the GPU's objects in the host's back end; sound in memory |
| time | the machine's clock goes on | `SW_CLOCK`'s virtual clock is in memory; the host's clock is not |

- **Where a game's threads could park.** The machine parks its tasks at a switch. The equivalent for a game is the
  imports: a thread that waits (`Sleep`, `WaitForSingleObject`, a fence, `Present`) is in a host call made from a
  `call` instruction. Its return address is an instruction after a call. The Linux runtime's lifted code can already
  be entered there. A snapshot would wait until every thread is inside an import, or is the one taking the
  snapshot at its present. Going on means a new worker per thread, entered at the address its guest stack holds,
  with the import's result in RAX. A Windows app needs the lifter's resume entries, which an ELF already gets
  (`crates/lifter`: `f.rets`, `c->resume`). That costs code size, and the exception landings already use the same
  switch. A thread that spins without an import (a spin lock) never parks. The snapshot must then be refused, as
  the machine refuses one inside a fault's handler.
- **What the GPU holds, by kind** (`web/gpu/backend.js`, `explicit.js`, `rt/d3d12_cmd.h`). The ring has 19 kinds of
  record. Six of them make objects (`RESOURCE`, `ROOTSIG`, `PSO`, and Direct3D 9's `SHADER`, `SAMPLER`, `PIPELINE`)
  and one ends them (`DESTROY`). The rest are work, synchronisation and presents. The back end's own tables are
  resources (with views), root signatures, pipeline-state objects, shader modules, query heaps, and the caches of
  samplers, pipelines and bind groups. The caches can be rebuilt. What would have to be saved:

  | | in memory already | only in the back end |
  |---|---|---|
  | Direct3D 12 / D3D12.X | descriptor heaps, upload and readback buffers, fences, a console's GPU-visible region | the creation records of live objects; default-heap buffers and textures the GPU wrote (render targets, UAVs, copies from upload heaps) |
  | Direct3D 9 | every surface's texels (`Surface9.bits`), buffers' bytes | shaders, pipelines, samplers (records the runtime makes, cheap to make again); what passes drew into render targets |

  Doom's whole GPU state, from a trace of its first frame (`SW_GPU_TRACE`): two 640x400 BGRA back buffers and a
  frame texture (GPU-only, 1 MiB each, drawn again every frame), two 1,024,000-byte upload buffers (guest-backed),
  one root signature and one pipeline. Its creation records come to under 2 KiB (its shaders here were empty stand-ins;
  real DXIL adds a few KiB). A game with many textures in a
  default heap (most Direct3D 12 titles) would add their bytes, read back at the snapshot (`mapAsync`, as the
  page's frame read-back does) and written again on restore. That is the size of its VRAM, likely tens to hundreds
  of MiB gzipped, unless they are taken again from the files the game loaded them from. Render targets that carry
  state from frame to frame (Tag's paint) must be read back. Those drawn afresh each frame need not be.
- **What it would take on the GPU side:** a live-object table in the runtime, or in the back end, that keeps each
  live object's creation record (the ring overwrites them). Then waiting for the GPU to be idle at a snapshot
  (`GPU_H_INFLIGHT` 0), reading back the GPU-only resources, and on restore sending the records again before the
  first frame.
- **Sound** is in memory: XAudio2's voices and the mixer's ring are the runtime's (`rt/mixer.c`), and the
  AudioWorklet only plays the ring. A restore loses at most the ring's lead, a few tens of milliseconds.

## Replaying to resume

The other way to resume is to start the app again and feed it the same input on the same clock until it reaches
where the user left. The pieces exist: `SW_CLOCK` (a virtual clock that moves only on presents and sleeps,
`rt/clock.c`), `rand_s`, which never asks the host (`SW_RANDOM`, `SW_SEED`), sessions
(`SW_SESSION`: input on the app's clock for Windows desktop apps, `rt/input.c`) and `SW_KEYS` (keys on the virtual
clock, for the PS5's video out in Node). The nd step already requires a second run of Narbacular Drop's session to
give the same log.

**Measured with Doom.** Its own demo is an input journal (4 bytes a tic, at 35 tics a second), and `-hashframes` puts
it on a virtual clock. `-timedemo demo1` on the Xbox Series runtime, in Node with the null GPU, `SW_PACE=off`:

| | |
|---|---|
| the journal | `DEMO1`, 28,482 bytes: 7,117 tics, 203.3 s of play (140 bytes a second) |
| replayed in | 35.2 s from the first frame to the last (the first frame at 0.49 s): 5.8 times real time. Under a heavier load, 68 to 74 s for the whole run |
| two replays | the same 7,156 frame hashes |
| native doomgeneric (clang, one run) | the same last frame; 33 frames differ (the first 27, and 877, 1046, 1401, 1817, 5392, 5857: `tests/gfx/doom.sh` takes Doom's own nondeterminism out with three native runs) |
| the memory at the end | 513 MiB, 14.1 MiB of it not zeros, 2.9 MiB gzipped (captured and gzipped in 1.2 s) |

Doom was built without dxc for this (`DXC=` a stand-in that writes empty shaders: the null GPU in Node does not need
them), so it was not drawn in the page here.

**What replay needs, and where it falls short:**

- **The same input at the same virtual time.** Sessions do this for Windows desktop apps, and `SW_KEYS` does it for
  the PS5. For the Xbox Series runtime, `SW_KEYS` in Node is applied only when GameInput opens, and the page's
  scripted keys (`window.swKeys`) are on the wall clock. So a journal for GameInput apps needs input keyed by frame
  in the runtime, as `rt/input.c`'s player does.
- **The same order between threads.** A single-threaded game (Doom) or one whose threads only hand work back and
  forth repeats. A game whose threads race (streaming, a job system) need not. The virtual clock does not schedule
  threads, so such a game's replay can diverge without any error.
- **Time in proportion to the play.** At 5.8 times real time an hour of Doom takes 10 minutes to replay. At Tag's
  1.4 times (82 frames a second in Node, null GPU), an hour takes about 43 minutes. In the page the GPU would have
  to be the real one (its objects are needed at the end) or a null one switched over at the end, which is the GPU
  snapshot's problem again.
- **The journal is small and safe to keep.** At about 140 bytes a second, an hour of Doom is half a megabyte, a few
  rows a second in the state file. Turso's sync pushes that cheaply.

## Recommendation

1. **Saves in the file**: built on the stack (S1). It is what most games need, since they save at checkpoints
   themselves, and it is right for every runtime.
2. **An input journal in the file, on the virtual clock**: each runtime's input (DirectInput's state, window
   messages, GameInput's readings, the PS5 pad) recorded by frame number into the state file, and a player that
   feeds it back (`rt/input.c` has one for desktop apps). It costs little, it is useful for bug reports and tests on
   its own, and it can resume short sessions.
3. **Snapshots of a running game**, then: the lifter's resume entries for Windows and console code (as for ELF), a
   snapshot when every thread is in an import, a new worker per thread on restore, and a GPU live-object table with
   readback of what only the GPU wrote. Take one every few minutes or at the game's own saves. Resuming goes on from
   the last snapshot and replays the journal since it, which caps a replay at those few minutes, as rr and
   emulators' movies with save states do.

Not done here: the journal, the lifter's entries for PE code, the GPU table. Nothing of a heavy Direct3D 12 game's
VRAM was measured, since none runs here without its files.
