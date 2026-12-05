---
date: 2026-11-28
measured:
  pisco: the stack of pull requests #85 to #90, its top at commit 3fe81caa (tag research/state-stack)
  machine: the 4-core development VM, shared with other builds (times are high and vary), Linux x86-64
  node: v24.22.2
  browser: headless Chrome (the only browser measured), WebGPU on SwiftShader
  agentfs: agentfs-sdk 0.6.4 (npm), AgentFS's command at 0a014eb (v0.6.4); Turso's wasm and sync packages 0.8.4
status: research (S0 to S6), done. The code is at the tag `research/state-stack` (commit `3fe81caa`); nothing of it is in web/, rt/ or crates/ on main
---

# The state stack on the machine: what it measured

This page keeps what `docs/linux.md` said on the stack of pull requests #85 to #90 about the Microvm runtime's
state: a running Linux snapshotted into one AgentFS file (S0), synced (S2), continued elsewhere (S4), snapshotted
smaller and in the background (S3), its files shared over virtio-9p (S5), and a slim demo image (S6). The reasoning
is in [state-as-a-file.md](state-as-a-file.md), [game-state.md](game-state.md) and [state-sync.md](state-sync.md).

> **Research, not on `main`.** Every file, host function, `SW_*` variable, page parameter and `tests/run.sh` step
> below was written on the stack and is kept at the tag `research/state-stack` (commit `3fe81caa`). None of it is on
> `main` yet. The plan is to take it again from `main` in pieces, each with state off unless asked for; this page
> says what was measured, not what `main` does.

## S0: the machine's state as one file

A running machine is snapshotted into one file, an [AgentFS](https://github.com/tursodatabase/agentfs) database
(SQLite), and goes on from it in another process: in Node, in the page, or one after the other. Why this design, and
what unkernel and AgentFS taught: [state-as-a-file.md](state-as-a-file.md).

- **All the machine is in the module's memory**: its RAM, its registers (`Cpu`, `Machine`), the APIC, the 16550, virtio's
  queues, the disk's bytes, the runtime's own heap. What is not is the host stack of each kernel task (JSPI). A snapshot
  is taken where those hold nothing the guest's stacks do not (`rt/microvm-x64/snapshot.c`): at a poll at a function's
  start, or at a halt, once no task waits in a fault's handler (each level says whether a fresh host stack could go
  back where it returns: `resumable`).
- **Going on** (`rt_restore`): the memory is put back into a new instance of the same module, its programs' modules
  loaded first as they were (bash: the same table slots, the same addresses). Every host stack is dropped. The CPU
  goes on where the snapshot was taken, and every other task starts afresh on a new host stack when it is switched to,
  as a task never run does, entering the code after `__switch_to_asm`'s stack switch, its registers and return
  addresses on its kernel stack. The clock goes on from the machine's time.
- **The lifter** makes the instruction after a `hlt` an entry of lifted code, as it already did for return addresses,
  the instructions after `syscall`s and loops' heads.
- **The file** (`web/state.mjs`): `/machine/snapshots/<id>.json` (where the CPU goes on, the memory's size, its 64 KiB
  chunks by sha256, the console's last screen, the host that took it, its parent), `/machine/chunks/<sha256>` (each
  chunk gzipped, chunks of zeros left out, one file per chunk however many snapshots hold it), `machine:head` in the
  key-value store, and a log of every snapshot and restore (`tool_calls`: `agentfs timeline <file>`). It is written
  through `agentfs-sdk`: Turso's engine in Node, Turso's wasm build in the page, the file in OPFS.
- **Hosts**: Node with `SW_STATE=<file>` goes on from the file's last snapshot, and Ctrl-] in a terminal takes one and
  ends the run. The page keeps `pisco-<image>.db` in OPFS, with a panel to take a snapshot, go back to any snapshot,
  push the file to the server or pull one from it (`tools/serve.mjs --states <dir>`, the folder Node's runs read), and
  download or open the file. With `SW_STATE_URL` (Node) or `&turso=<url>` (the page) the file is a replica of a
  database on a Turso sync server: checked against `tursodb --sync-server` on this machine (S2, below), not yet
  against Turso's cloud.

```sh
tools/setup-agentfs.sh                                   # out/npm: agentfs-sdk, Turso's engines, the page's bundle
SW_STATE=out/states/pisco-linux.db SW_CMDLINE="$(cat recipes/linux/cmdline) rdinit=/bin/sh" target/release/pisco run out/images/linux
                                                         # a shell; Ctrl-] keeps it in the file; the same again goes on from it
node tools/serve.mjs 8000 web out/images/linux --states out/states   # the page: its panel pushes and pulls that same file
# http://127.0.0.1:8000/browser/index.html?image=/files/0/&SW_CMDLINE=console%3DttyS0%20rdinit%3D/bin/sh&pull=1
```

`tests/run.sh snapshot` checks it: the test kernel snapshotted in ring 3 goes on to its end in another process, as an
unbroken run prints it, and a Linux shell's file in its tmpfs, its variable, its working folder and a counter in the
background all go on in a second process.

## S2: sync between devices

The state file can be a replica of one database on a Turso sync server, on each device that runs the machine: Node
with `SW_STATE_URL`, the page with `&turso=<url>`. A snapshot is pushed when it is taken, and a run pulls first. The
protocol, its conflicts and the measurements: [state-sync.md](state-sync.md).

- **The server**: `tursodb --sync-server <addr> <db>` (Turso's CLI, `tools/setup-turso.sh`), or Turso's cloud with
  `SW_STATE_TOKEN`.
- **Branches**: each snapshot's parent is the one its run went on from, so the snapshots are a tree, and two devices
  that go on from one snapshot make two branches, both kept. A run goes on from the newest, and lists the others
  (`SW_SNAPSHOT_AT=<id>` picks one); the page's panel marks them (⑂) with the devices whose head each is.
- **Every row is numbered by what it is** (a file's inode by its path's hash), because sync pushes rows as upserts
  and the last push wins: AgentFS's own numbering made one device's snapshot overwrite the other's. An app's saves
  (S1) are numbered the same way, so a file saved on two devices is the last push's, and Node pushes after each save.

`tests/run.sh sync` checks it: two replicas in Node, the test kernel snapshotted on one device and gone on from on
another, and the page's replica in headless Chrome.

## S4: continue anywhere, one file opened where you are

What S0 makes possible, as a user meets it: a machine left in one place is opened in another and goes on.

- **The page.** Its panel (`web/browser/state.js`) says which file the page keeps (`pisco-<name>.db` in OPFS), how
  big it is, which app and image it belongs to, its snapshots, and what this run did: went on from a snapshot (which,
  by which host) or booted. The snapshots are a tree: each one's parent is the snapshot its run went on from, or that
  run's previous snapshot, and a run that booted starts a new root, so going back to an old snapshot and taking another
  makes a branch. "Continue from the last" and "Start over" are the two ways to load the page again; a click on a
  snapshot goes on from that one. A reload always goes on from the file's last snapshot: `&fresh`, `&at`, `&pull` and
  `&state_url` are used once and dropped from the address bar.
- **A file dropped on the page** (or "Open…") is read first from a copy in OPFS and described: its name, size, app,
  image, how many snapshots, the last one's time and host. A file of another image is refused, as is a file that is not
  a state file. "Continue from it" puts it in place of the page's own file, which is kept as `<file>.previous`.
- **Teleport** (`web/browser/teleport.js`): a click takes a snapshot, stops the machine, puts the file where another
  device fetches it and shows a link and its QR code, with the bytes and the seconds it took. The page that opens the
  link goes on from that snapshot and takes the machine's lease (web/state.mjs, `claimLease`); its toast says the
  bytes fetched and the seconds from the click to its first output, stage by stage. The first page then says "moved to
  <device>", with **Take back** (the holder snapshots and hands over; this page goes on from there) and **Fork here**
  (this page goes on from its own last snapshot on a branch of its own). Without `&turso` the file and a small lease
  record are the server's (`/state/room-<id>.db`, `/state/room-<id>.json`); with `&turso=<a sync server's URL>` they
  are the replica and its key-value store.
- **A link to a fixed snapshot**: `?image=<the image>&state_url=<a state file's URL>` fetches that file and goes on
  from it on any device, every time it is opened (a reload goes on from where the page got to). `tools/serve.mjs --home
  <that link>` sends `/` there, for a preview whose sign-in comes back to `/`.
- **Autosave**: a snapshot every `&autosave=<seconds>` (default 15) while the page is seen, and one when it is
  hidden, so a tab closed and opened again goes on. Only changed chunks are written: 26 to 45 of 380 for the demo
  image, 0.3 to 0.5 s.
- **The timeline** (`web/browser/timeline.js`): every snapshot along the bottom of the page, each branch a colour.
  Dragging shows the console as it was at each snapshot (the screen kept with it); letting go goes on from there.
  "Fork into a new tab" copies the file under another name (two tabs cannot hold one file in OPFS) and goes on from
  the snapshot under the handle there.
- **What the browser must have** is asked first (`web/browser/support.js`) and said plainly when it is missing: a
  secure context, cross-origin isolation, SharedArrayBuffer and, for a machine, JSPI. The machine's shared memory asks
  for its RAM (`SW_MEMORY`, 256 MiB by default) and 256 MiB more, 768 MiB at most, not 4 GiB: a phone may refuse a
  large maximum.
- **The terminal**: `pisco run <image> --state <file | a sync server's URL>` goes on from where the machine is (the
  lease's head, else the newest branch; `--at <id>`: another; `--fresh`: boot), and Ctrl-] keeps the machine in the
  file and ends the run. `pisco state <file>` prints the tree.

```sh
target/release/pisco run out/images/linux --state out/states/pisco-linux.db -- # Ctrl-] keeps it; the same again goes on
target/release/pisco state out/states/pisco-linux.db
  out/states/pisco-linux.db: 9.0 MiB, the state of linux (sha256:…), 2 snapshots
    ● 20261128T…-1f05c6  2026-11-28 20:31:02 UTC  Chromium on Linux x86_64  76.9 MiB of memory
  * └ 20261128T…-4d5067  2026-11-28 20:32:40 UTC  node v24.22.2 on linux  77.0 MiB of memory
node tools/serve.mjs 8000 web out/images/linux --states out/states
# http://127.0.0.1:8000/browser/index.html?image=/files/0/&state_url=/state/pisco-linux.db : that file, then on
```

`tests/run.sh continue` (`tests/continue.sh`) checks the round trip in headless Chrome and Node: the page boots Linux,
a shell writes a file in its tmpfs and sets a variable, the page snapshots it and pushes the file; Chrome started again
with the same profile goes on from OPFS; Node goes on from the pushed file, finds the file, the variable and the
working folder, writes a second file and snapshots; the page pulls that and finds both files.

What a real deployment would serve is three things, and only the third is new:

| What | Here | A deployment |
|---|---|---|
| the page | `tools/serve.mjs`, 127.0.0.1 | any static host with HTTPS and the cross-origin isolation headers (COOP, COEP) |
| the image | `/files/0/`, an OCI layout | the same layout on a static host or a CDN; a registry only if it answers the page's cross-origin requests (CORS) |
| the state | `/state/<file>`, a folder, no authentication | an object store: the page uploads to a signed URL and the link carries a signed, expiring URL to read it; or Turso's cloud (`&turso=`), where the link names the database and the token travels apart |

- **The link is a secret.** The file is the whole machine's memory: whatever was typed, a password too, is in it.
  Anyone with the link has the machine.
- **A phone needs HTTPS.** Shared memory needs cross-origin isolation, and that needs a secure context: a page at
  `http://<a LAN address>` has neither, so the QR code reaches a phone only through HTTPS (a deployment, or a tunnel).
  The browser also needs JSPI (Chrome 137 and later, on Android too); Safari has none yet.
- **The file must be of the same image**, checked by its digest: an image rebuilt with other code cannot go on from
  it. A share link therefore names the image by URL, and a deployment keeps old images as long as their states live.

## S6: the demo image, a slim Linux and a garden

`recipes/linux-demo` is the image the demo video shows: the same kernel, a busybox with 49 applets, and sprout
(`fixtures/linux-sprout`, our own), a garden that grows in the terminal. `/init` (`recipes/linux-demo/init`) starts
sprout at once; its `s` key drops to a busybox shell (`uptime`, `ps`, `dmesg | head` show the machine's boot), and
`sprout` there, or `exit`, goes back to the garden as it was (its state is kept in `/tmp/sprout.state`). Without
`/bin` (`rm -rf /bin`) `/init` waits for a line rather than spin.

```sh
tools/build-linux.sh                                       # out/linux: the kernel, and busybox's source
tools/build-linux-demo.sh                                  # out/linux-demo/root: busybox with few applets, sprout, the initramfs
target/release/pisco build recipes/linux-demo --out out/images/linux-demo   # 3 minutes when the kernel's lift is cached
target/release/pisco run out/images/linux-demo             # the garden in this terminal; s: a shell
node tools/serve.mjs 8000 web out/images/linux-demo --states out/states   # http://127.0.0.1:8000/browser/index.html?image=/files/0/
tests/run.sh demo                                          # 12 frames of a fresh garden, as fixtures/linux-sprout/expected.txt
```

**sprout.** A gardener (`@`) walks on the ground (left, right) and plants a seed (space); up rains on the plants
near it. Each plant grows a segment every 5 frames (2 when it rains), branches, puts out leaves and blooms; a seed
falls by itself twice a day; a sun and a moon cross the sky (a day is 240 frames, a minute); a bee wanders by day and
a firefly by night. The status line counts the frames, the days and the time since the machine booted
(`CLOCK_BOOTTIME`), so the frame that goes on after a snapshot is resumed elsewhere is the next one, and the machine's
age is the first host's. What grows depends on the keys (each plant draws from the garden's random numbers), so two
machines resumed from one snapshot and given different keys grow apart.

**Its output fits the console.** The 16550 is written a byte at a time by the kernel's 8250 driver, which moves
130 to 170 KB/s to Node's standard output and 25 to 80 KB/s into the page (`sprout --bench <n>`, timed by the guest on
the host's clock). sprout draws 4 frames a second and writes only the cells that changed: 70 bytes a frame, 280 bytes
a second. Every 20 frames it clears the screen and writes every cell that is not blank (about 1 KB), so the last 4 KB
of the console, which a host shows first when it goes on from a snapshot, always draw the whole screen.

**What the module is made of** (`out/images/linux-demo`; the full image's is 209 MB):

| | |
|---|---|
| the kernel's code | 69.7 MB: by its symbols, the network 21 % (14.7 MB), file systems and block devices 22 %, memory management 7 %, zstd, xz and crypto 4 %, perf 3 %, BPF 1 % |
| busybox | 4.5 MB with 49 applets (18.9 MB with all 401) |
| sprout, the runtime | 0.35 MB, 0.11 MB |
| the module | 76.7 MB; 12.7 MB gzipped, 9.5 MB in brotli (quality 9; 11 at a window of 2^24 took 6 minutes for 20 % less) |
| what a page downloads | the module 9.5 MB, the kernel's file 2.6 MB (13.0 MB raw), the initramfs 0.19 MB, all in brotli |

clang's `-Os` and `-Oz` make the lifted C no smaller (a busybox part: 1.381 MB at `-O2`, 1.375 at `-Os`, 1.432 at
`-Oz`). What is left to cut is the kernel: a configuration for the demo without the network, BPF, perf and the block
layer would take a third of it out, at the price of a kernel of its own (a build and a 12-minute lift).

**Memory.** `[run] memory = 48` (MiB; `run.memory` in the recipe, `SW_MEMORY` from the config): the kernel,
busybox and sprout leave 28 MiB free (32 MiB boots too, with 14 free; 24 does not hold the kernel). In headless
Chrome the page's renderer holds 303 MB of anonymous memory with sprout running; it held 589 MB at 256 MiB of RAM
and with the 32 workers the page used to start ahead of time for guest threads, which a machine's app never starts
(the page starts none for it now: 84 MB).

**Opening the page** (headless Chrome, 4 cores, loopback): the module's fetch and compile take 0.8 to 1.5 s
(`WebAssembly.compileStreaming` as it arrives; compiling from bytes takes 0.3 to 0.5 s, V8 compiles a function when
it first runs), its sha256 0.3 s, the kernel's first line comes about 2 s after the page starts and sprout's first
frame about 3 s after that. The page now fetches the image while the GPU starts (SwiftShader took up to 4.7 s), and
`tools/serve.mjs` serves blobs as immutable, compressed once. Chrome keeps the compiled code (23 MB in its code cache
after a run), but a second open in the same profile was no faster: with lazy compilation the code cache saves
little of the open.

**A snapshot** of the running garden is 297 chunks of 64 KiB (of 1,065 pages of the module's memory), 3.3 MiB
gzipped: a 4.1 MB file. Node took one at frame 80 (`SW_STATE=<file> SW_SNAPSHOT_ON="frame 0000080"`, a keyframe's
status line), and the page pulled it (`&pull=1`) and went on from frame 80 with the same plants, the same count of keys and the
same time since boot.

## S3: snapshots smaller and in the background

S3: a snapshot after the first copies only what changed, the machine waits for it a few milliseconds, and snapshots
are taken every few seconds without anyone asking (autosaves). Measured on this machine (4 cores, shared with other
builds, so the times are high and vary), Node 24 and headless Chrome.

- **The runtime marks the pages it writes** (`rt/microvm-x64/mmu.c`, `ram_dirty`): every write that is not a TLB
  hit is marked (every page it covers: a device writes a buffer of many pages with one `phys_write`), and a TLB entry lets a page be written only once it is marked, so a page read since the last snapshot
  misses once on its first write. After a snapshot the marks are cleared and the TLBs flushed; a restore does the
  same. `rt_snapshot_plan(chunk, all)` tells the host, for each chunk of the module's memory, whether it is as it was
  (RAM, no page written), zeros, or to be copied: a SIMD scan of what may have changed, and of the runtime's own memory
  always. The host keeps a snapshot as its base's chunks plus the ones it copied (`web/state.mjs`, `snapshotter`).
- **Chunks of 16 KiB** (`CHUNK`; `SW_SNAPSHOT_CHUNK=<KiB>` for another size). The manifest says its size; S0's
  manifests, which do not, are 64 KiB and are still read.
- **Autosaves**: `SW_AUTOSAVE=<seconds>` in Node, `&autosave=<seconds>` in the page (15 by default there, and one when
  the page is hidden). The newest `SW_AUTOSAVE_KEEP` (`&autosave_keep=`, 30 by default) stay; older ones go (never a
  snapshot someone took, never one a device's head or the lease is at), a child of one that goes gets its parent, and
  every chunk no snapshot holds is deleted.
- **Going back in the page without a reload** (`window.pisco.restoreAt(id)`, a message `{ restoreAt: id }` to the
  window, a click in the panel or the timeline): the machine's worker ends, a new one starts on a new memory with the
  module already compiled, and the snapshot's chunks come from memory when it was taken or gone to lately
  (`ChunkCache`, content-addressed, 512 MiB at most).
- **Writes in few statements.** Through Turso's wasm build each statement is a round trip to its worker: the chunks'
  rows are inserted 32 to 64 a statement, chunks are looked up and read 256 names a statement, and a first snapshot's
  chunks are written in transactions of 256 KiB, before the one that holds the manifest, so that no commit holds the
  page for seconds.

What a shell's snapshot is (256 MiB of RAM, `rdinit=/bin/sh`, a counter in the background): 249 MiB of RAM of which
218 MiB free, 11.6 MiB cached, all of it the initramfs's files in the rootfs (`Shmem`; nothing reclaimable). The
non-zero memory is 42 to 46 MiB: the kernel's image (7.1 MiB of text, 2 MiB of data), the rootfs, the kernel's own
structures, and the runtime's memory outside RAM (21 MiB, mostly zeros).

Chunk size, the same shell (the first snapshot, then a second run that goes on from it, runs `ls -R /` and writes a
file, and snapshots again):

| Chunk | Non-zero chunks | First, gzipped | Second: new | File after both | First: hashed and zipped, written |
|---|---|---|---|---|---|
| 64 KiB | 729 (45.6 MiB) | 8784 KiB | 126 chunks, 686 KiB | 11.6 MB | 1.8 s, 4.7 s |
| 16 KiB | 2772 (43.3 MiB) | 9188 KiB | 286 chunks, 500 KiB | 13.2 MB | 1.7 s, 3.3 s |
| 4 KiB | 10725 (41.9 MiB) | 9959 KiB | 741 chunks, 442 KiB | 19.0 MB | 4.7 s, 6.2 s |

16 KiB: a second snapshot writes 27 % less than with 64 KiB, the first 5 % more; 4 KiB saves little more and costs
four times the rows and a manifest four times as long.

Free memory as zeros, the same shell (16 KiB chunks):

| | Non-zero chunks | Distinct | Gzipped | Shell's uptime when it ran |
|---|---|---|---|---|
| as it was | 2772 | 1780 | 9188 KiB | 4.8 s |
| `init_on_free=1` | 1893 | 1749 | 9172 KiB | 5.5 s |
| `echo 3 > /proc/sys/vm/drop_caches` first | 2772 | 1780 | 9189 KiB | |

Free memory is zeros already but for the initramfs's copy, freed after it is unpacked, and its chunks are the same as
others kept anyway. `init_on_free=1` zeroes them (879 chunks fewer, 31 distinct ones) for 0.7 s more boot; dropping
the caches drops nothing, the rootfs being in memory. Neither is in the recipe (its traces are unchanged). What would
shrink a state file is leaving out what the image already has: a second snapshot of the shell writes 0.5 MiB after a
9 MiB first one, so a snapshot of the image's own boot, kept with the image, would leave a device's file under 1 MiB.

The machine's pause and the cost of each snapshot:

| | The machine waited | Copied | New | Kept in |
|---|---|---|---|---|
| S0 (all the memory scanned in JavaScript, 64 KiB) | 400 to 1400 ms | 729 | | 7.7 s |
| shell, the first (SIMD scan) | 17 to 68 ms | 891 to 1101 | 803 | 1.4 s |
| shell, an autosave a second after | 1.4 to 1.6 ms | 198 (78 of RAM) | 65 to 73 (86 to 94 KiB) | 0.1 s |
| demo image (48 MiB), Node, every 3 s | 1.3 to 1.8 ms | 158 (42 of RAM) | 40 to 48 (61 to 66 KiB) | 0.05 to 0.15 s |
| demo image, the page, every 5 s | 1.6 to 3.1 ms | 151 | 34 to 50 (51 to 60 KiB) | 0.1 to 0.4 s |
| demo image, the page, the first | 18 ms | 1093 | 794 (3.5 MiB) | 4.9 s |

Where a page's save goes is Turso's wasm build writing to OPFS: 3.5 MB of rows take 6.1 s with its page cache as it
is and 3.1 s with 64 MiB of it (the page sets that), and read back in 34 ms once cached. Hashing (WebCrypto) and
gzip (the streams' own reader and writer, eight at a time) are 0.5 s of the first snapshot. During the first, the
page's main thread stops for up to 1.3 s (3.4 s in one transaction). An autosave writes its manifest whole, 80 KB for
1093 chunks, more than its new chunks: a manifest that lists only what changed is the next saving.

Going on in the page (demo image, a 7 MB file):

| | From | To the machine running |
|---|---|---|
| another snapshot of this page (a timeline's scrub) | the click | 121 to 134 ms (no chunk read from the file; memory put back in 20 to 26 ms) |
| a file fetched from the server (`&pull=1`) | the page opened | 4.3 to 4.6 s to the first output (8.9 s before) |

The fetched file's stages: AgentFS loaded 1.6 s, the file fetched 0.2 to 0.4 s and opened 0.3 to 0.4 s, 793 chunks
read from OPFS 0.8 to 0.9 s and unzipped 0.1 s, the memory put back 0.1 to 0.2 s, the machine's first output 0.4 s
later. What made it faster: the state is opened and read while the module compiles (it waited for the module), the
machine's worker starts before the 32 workers of guest threads, the panel is drawn after, not before, the machine goes
on, the chunks are read 256 a statement (one each before), and memory a new instance has not touched is not zeroed
(only its chunks that are not zeros, by `rt_snapshot_plan`).

A tab closed between two autosaves loses what the machine did since the last one, up to `&autosave` seconds (15 by
default). The snapshot taken when the page is hidden copies in milliseconds, but its write takes 0.1 to 0.4 s, which
a closing tab may not give it.

`tests/run.sh snapshot` checks it: the first snapshot of the shell within 10 MiB gzipped; a shell autosaved every
second for 12 s, at least four autosaves, the last three each copying less than a third of what the first did, the
newest two kept and no chunk stored that no snapshot holds; the run killed between two autosaves, as a closed tab is,
and a second process goes on from the last one, its counter still counting.

## The clock after a snapshot

The machine's clock has two paces (`rt/microvm-x64/apic.c`). Where someone types (`SW_CONSOLE=tty`: a terminal, the
page) it is the host's, and an idle machine waits for its next timer. Fed from a pipe it is virtual: an idle machine
jumps to its next timer at once. Both were kept in the snapshot's memory, with the rest of the runtime's state:
`mc_paced`, set once at the start from the environment, and the console's end of input, set when the pipe that fed it
ended. A snapshot taken by a run fed from a pipe went on in a terminal or the page with the virtual clock: the guest's
uptime ran ahead of the host's by whatever the idle machine could jump. With a shell that sleeps a second at a time,
`/proc/uptime` moved 10159 to 11037 s in 10 s of the host's (three snapshots, one taken in `call_timer_fn`, one at the
halt in `default_idle`, one in busybox); with a program that draws its screen, less.

- **What the snapshot's place has to do with it**: nothing, but a virtual clock's snapshots are taken in timer code
  as often as not (of 11 autosaves of an idle shell, 3 in `hrtimer_interrupt`, `call_timer_fn` and
  `run_timer_softirq`), where a paced machine's are nearly all at the halt (21 of 23 in `default_idle`, 2 in
  `hrtimer_interrupt`). A paced machine went on at the host's pace from either place: 10 resumes, 1.001 to 1.013.
- **The pace is the host's** (`rt_restore`): the environment is read again from the host that goes on
  (`__wasilibc_initialize_environ`), `mc_paced` is decided from it as at the start (`machine_paced`), and the
  console's input is open until that host says it ended. The clock goes on from the machine's time, as before.
  Measured after it: five resumes of a virtual clock's autosaves (two in `run_timer_softirq`, one in
  `hrtimer_interrupt`, one in `default_idle`, one in busybox) ran 1.002 to 1.008 times as fast as the host; two of a
  paced run whose pipe had ended (10199 times before), 1.006 and 1.008.
- **Checked** by `tests/run.sh snapshot`: a machine fed from a pipe that ends autosaves every second; the autosave
  taken in timer code (or the last) goes on with `SW_CONSOLE=tty`, and the guest's uptime over 10 s is within 5 % of
  the host's.

## S5: the guest's files are AgentFS files

With `SW_9P=<folder>` (and a state file, `SW_STATE`), that folder of the machine's state file is the guest's too: the
machine has a virtio-9p device tagged `state`, and Linux mounts it with `mount -t 9p -o trans=virtio,version=9p2000.L
state /mnt`. What the guest writes there is AgentFS's own rows (`fs_inode`, `fs_dentry`, `fs_data` in 4 KiB chunks,
`fs_symlink`, as its `SPEC.md` and `agentfs-sdk` write them), so the host reads it with AgentFS's tools, and what the
host writes there the guest reads.

- **The kernel** gains `CONFIG_NET_9P`, `CONFIG_NET_9P_VIRTIO` and `CONFIG_9P_FS`, built in.
- **The device** (`rt/microvm-x64/p9.c`): one queue, the tag in its configuration. A request's chain is the
  T-message in the descriptors the device reads and room for the answer in those it writes; Linux's zero-copy reads
  and writes spread a message over more descriptors, and the device reads it as their concatenation.
- **The server** (`web/p9.mjs`, 9P2000.L) runs where the database is, on Node's main thread. The machine's worker
  hands it a whole message (`host_p9`) and waits on a shared word (`Atomics.wait`) until the answer is in memory. A
  JSPI import would have done too, but the wait is simpler, and a page's worker can wait the same way. Every message
  that writes is one transaction. A qid's path is the inode's number.
- **No request is in flight at a snapshot.** The device answers a request inside the guest's write to its notify
  register: `host_p9` returns with the answer before the instruction that rang the device ends. A snapshot is taken
  only at a poll or a halt (S0), so it never falls between a request and its answer, and the queue holds only
  requests already answered.
- **The fids are in the module's memory**: a table of 8192 (`P9Fid`: flags, uid, inode) that the device allocates and
  the server reads and writes. A snapshot holds them with the rest of memory. A run that goes on from it tells the
  host where the table is again (`host_p9_open`, from `rt_restore`), and the guest's open files go on: in
  `tests/run.sh p9` a descriptor opened before the snapshot reads its next line in the second process.
- **The files are not in a snapshot, and an older snapshot sees them as they are now.** A snapshot holds the guest's
  memory, its fids among it, but not the files: they are the user's, and going back to an older memory must not roll
  them back. A machine that goes on from any snapshot finds the share as the file has it then, as a machine whose
  share is on a network finds it after a pause. Linux's v9fs with its default `cache=none` keeps no file's data and
  asks for its attributes each time, so it reads what is there. A fid whose file was removed meanwhile answers
  `ESTALE`. Unkernel does the opposite for its disks (a restore refuses a disk written since): a disk is a block
  device the guest caches, a 9P share is not.

```sh
tools/setup-agentfs.sh cli                               # out/tools/agentfs: AgentFS's command, built from its source
SW_STATE=out/states/linux.db SW_9P=/files SW_CMDLINE="$(cat recipes/linux/cmdline) rdinit=/bin/sh" target/release/pisco run out/images/linux
# / # mount -t devtmpfs dev /dev; mount -t 9p -o trans=virtio,version=9p2000.L state /mnt; echo hi > /mnt/hello
out/tools/agentfs fs out/states/linux.db ls              # (after the run) files, files/hello
out/tools/agentfs fs out/states/linux.db cat /files/hello
```

Measured in Node on this machine (4 cores, shared): writing 16 MiB of zeros to the share takes 2.3 s (7.1 MB/s;
into the guest's tmpfs, 0.12 s), reading them back 0.59 s, and 200 small files are made in 0.39 s, about 2 ms each.
Each 128 KiB write is one message and one transaction of 32 chunk rows. The server was also checked against QEMU's
Linux (the same kernel, `trans=fd` over a second serial port to a TCP socket on the host): the same files, links,
renames, appends, truncation and `df`, in 1505 messages, read back by `agentfs fs <file> cat`.

`tests/run.sh p9` checks it: the guest writes a file, a folder, a symbolic link and a file of 588,895 bytes (larger
than a message), and `agentfs fs <file> cat` reads them out of the state file. A snapshot ends the run while a
descriptor is open on that file and a loop appends a line at a time to another; the host then writes a file into the
state file. In a second process the guest reads the host's file, reads the next line through the descriptor it had
open, and the loop goes on: its file holds 1 to n in order, so no write was lost or made twice across the snapshot.

Not done: the page (its worker answers every 9P message with an error: the server would run on its main thread,
where `web/browser/state.js` keeps the database), extended attributes (none), locks (always granted), and a file the
host writes while the machine runs (the CLI and the run would both have the file open; between runs it works).
Files the guest makes on two replicas of one file that have diverged do not collide: Turso's sync keeps the last
push of each row, so the server numbers a new file's inode and directory entry as `web/state.mjs` numbers its own
(S2), by the hash of the file's path (`freeRowId`; the shared folder and its parents too), not one after another as
AgentFS does. Two devices' new files at different paths are different rows, and both are kept. What is not merged is
one file changed on both: a file made at one path on both devices is the same rows, the last push's, and a file both
write is kept chunk by chunk (4 KiB rows), each the last push's, so it can hold some of each device's writes. A file
renamed on one device and made again at its old path on the other gets the next hash (`<path>#1`) there, and both
are kept.

## Limits

- In the page only programs lifted before it starts run: those of the build, and those an image carries already

## Limits it had

- Snapshots: none of a machine with a network (its peers' connections are the host's), none after a program was
  lifted while the machine ran (its module is not in the image). A snapshot holds the whole memory but its zeros and,
  after the first, what did not change.
- The guest's files over 9P in Node only: the page's worker answered every 9P message with an error.
- Turso's cloud was never used; the sync was checked against `tursodb --sync-server` on this machine.

## What it cost main, had it been merged as it was

An audit of the stack against `main` (2026-12-05), read from git: with no state asked for, the page still registered
a service worker, compiled every image with `compileStreaming`, imported the state code statically, kept a 64 KiB
copy of all output and set `window.pisco`; Node imported `state.mjs` and `p9.mjs` and copied every write to fd 1;
the Linux machine in the page had state on by default (a 16 MB bundle, autosave every 15 s); every image's config
gained `"memory": null`, so every digest changed; the kernel gained 9P and the machine three host functions. That is
why it is taken again from `main` in pieces rather than merged.

## The rungs, as the stack had them

| # | Rung | On the stack |
|---|---|---|
| S0 | the machine's state as one file: a running Linux snapshotted into an AgentFS database and gone on from it in another process, Node or the page | done (a proof of concept) |
| S1 | an app's saves in the same file: what a Windows or console app keeps, as AgentFS files under `/saves/<app>/` ([game-state.md](game-state.md)) | done |
| S2 | the file synced between devices through a Turso sync server: rows numbered by what they are, snapshots a tree of branches, a lease for the handoff, a plain `.db` exported and imported ([state-sync.md](state-sync.md)) | done (this machine's server; Turso's cloud not checked) |
| S3 | snapshots smaller and in the background: dirty pages marked by the runtime, chunks of 16 KiB, autosaves and their pruning, going back in the page without a reload | done |
| S4 | continue anywhere: the state panel, a dropped `.db`, Teleport (a link and its QR code), the timeline, autosave; `pisco run --state`, `pisco state` | done |
| S5 | the guest's files are AgentFS files: a folder of the state file over virtio-9p, open files kept across a snapshot | done (Node) |
| S6 | the demo image: the same kernel, a busybox of 49 applets and sprout, a garden, in 48 MiB of RAM; a 9.5 MB module in brotli | done |
