---
date: 2026-11-28
read:
  turso: https://github.com/tursodatabase/turso v0.8.4 (72eafab): cli/sync_server.rs, sync/engine/src (database_sync_operations.rs, database_replay_generator.rs)
  libsql: https://github.com/tursodatabase/libsql a1d031c (2026-11-07): libsql-server/src/http/user/mod.rs
  npm: "@tursodatabase/sync 0.8.4, @tursodatabase/sync-wasm 0.8.4, agentfs-sdk 0.6.4"
status: research (S2), done, against a sync server on this machine; Turso's cloud not checked. The code is at the tag `research/state-stack` (commit `3fe81caa`, the top of pull requests #85 to #90); nothing of it is in web/, rt/ or crates/ on main
---

# A machine's state file on several devices: Turso's sync, its conflicts, and branches

S0 ([folded](../folded.md#state-as-a-file-s0)) made a running machine one AgentFS file and wired Turso's cloud replicas
without running them. This page runs them, against a sync server on this machine, and reports what broke and what the
file's format became so that two devices can both go on from one snapshot.

> **Research, not on `main`.** The code this page names (`web/state.mjs`, `web/browser/state.js`, `rt/microvm-x64/snapshot.c`,
> the `tests/run.sh` steps) was written in pull requests #85 to #90 and is kept at the tag `research/state-stack`
> (commit `3fe81caa`). None of it is on `main`; read a path here as a path at that tag. What was measured
> there is [folded](../folded.md#state-on-the-machine). Saves in the state file came back to `main` since
> ([player.md](../player.md#the-apps-state-version-2)); the machine whose snapshots it held was removed
> ([folded](../folded.md#microvm-removed)).

## Short answer

- **A sync server runs here without credentials**: `tursodb --sync-server`, Turso's own CLI (0.8.4), speaks the
  protocol `@tursodatabase/sync` and `sync-wasm` use. `tools/setup-turso.sh` installs its release binary into
  `out/tools/tursodb`. The cloud itself was not used: none was at hand.
- **S0's sync could not have worked.** agentfs-sdk calls `db.prepare(sql)` and uses the statement it returns; the sync
  builds' `prepare` returns a promise. `forAgentFS(db)` (web/state.mjs) gives the SDK the local statement.
- **Sync resolves a conflict by the last push, row by row, silently.** A push replays each changed row on the server
  as an upsert by its primary key. AgentFS numbers its inodes, directory entries and log rows by `AUTOINCREMENT`, so
  two replicas that go on from one file give their new rows the same numbers. With S0's format, device B's push
  overwrote device A's second snapshot: its manifest and its three new chunk files were gone from both files.
- **The format then numbered every row by what it is**: a file's inode and directory entry by the hash of its path (the
  same chunk on two devices is the same row, written alike), a log row at random. Two devices' snapshots from one
  parent are two branches, both kept. The snapshots are a tree by their parents; its leaves are the branches.
- **The file stays portable.** A replica exports to one plain `.db` (sync's three tables dropped, its side files left
  behind) that SQLite, AgentFS's CLI, Node and the page open with no account and no network; a plain `.db` imports
  back into a replica. `tests/run.sh sync` makes the round trip: server, plain file, a snapshot offline, server.
- **Only what changed moves.** A second snapshot with 3 of 64 chunks changed pushed 59 KiB (the first: 987 KiB), and
  the other replica's pull fetched 108 KiB.

## The server

| Server | Push (`POST /v2/pipeline`, Hrana JSON) | Pull (`POST /pull-updates`, protobuf) | Here |
|---|---|---|---|
| `tursodb --sync-server <addr> [<db>]` (Turso 0.8.4) | yes | yes: pages of the WAL, or MVCC's logical log | used |
| `tursodb --sync-server <addr> --sync-dir <dir>` | the same, one database per name: `<url>/db/<name>` | yes | used by `tests/run.sh sync` |
| sqld / libsql-server (what `turso dev` runs) | `/v2/pipeline` is there | no `/pull-updates` route | cannot serve a pull |
| Turso's cloud | yes (the SDKs are made for it) | yes | not checked: it needs a database URL and a token |

- **tursodb's server** has no authentication, answers every origin (`Access-Control-Allow-Origin: *`, so the page may
  push to it), and serves one request at a time, each on its own connection.
- **Its release binary needs glibc 2.35** for one symbol, `hypot` (2.35 gave it a new version). Amazon Linux 2023 has
  2.34, so `tools/setup-turso.sh` rewrites that one version need to `GLIBC_2.2.5`, the old `hypot`, in the binary's
  `.gnu.version_r`. Building from source was not needed.

```sh
tools/setup-turso.sh                                     # out/tools/tursodb (sha256 pinned)
node tools/serve.mjs 8000 web out/images/linux --sync out/states/sync/      # the page, and /sync/db/<name>: tursodb below it
SW_STATE=http://127.0.0.1:8000/sync/db/linux target/release/pisco run out/images/linux   # a device: a replica in ~/.cache/pisco/states
SW_STATE=out/states/b.db SW_STATE_URL=http://127.0.0.1:8000/sync/db/linux node web/run-node.mjs out/images/linux   # another, its own file
# the page: http://127.0.0.1:8000/browser/index.html?image=/files/0/&turso=http://127.0.0.1:8000/sync/db/linux
```

### One setting: this machine's server or Turso's cloud

Every client takes one URL, and a token with it when the server wants one: Node as `SW_STATE_URL` and
`SW_STATE_TOKEN` (or `SW_STATE=<url>`, which `pisco run --state <url>` sets), `tools/state.mjs` the same, and the
page as `&turso=<url>`. Nothing names the local server: `/sync` is only where tools/serve.mjs puts what its `--sync`
says.

| | This machine's tursodb | Turso's cloud |
|---|---|---|
| the URL | `http://<host>:<port>` (one database), `.../db/<name>` (`--sync-dir`) | `libsql://<db>-<org>.turso.io` (the clients make it `https://`) |
| auth | none | `Authorization: Bearer <token>` (`SW_STATE_TOKEN`; the page asks once and keeps it in localStorage) |
| the path | below the host as given: the clients add `/v2/pipeline` and `/pull-updates` to the URL as it is | the database is the host; nothing below it |
| through tools/serve.mjs | `--sync <file.db>` or `--sync <dir>/`: it starts tursodb, `/sync/...` is proxied to it | `--sync libsql://...` with `SW_STATE_TOKEN` in its environment: `/sync` is proxied to the cloud and the token is added there, so the page and Node use `https://<preview>/sync` with no token of their own |

- **A path below a host works**, for `sync` in Node and `sync-wasm` in Chrome: `tests/run.sh sync` runs every
  client through `http://127.0.0.1:<port>/sync/db/<name>`, the page's from another origin (the proxy keeps tursodb's
  `Access-Control-Allow-Origin: *` and answers `Cross-Origin-Resource-Policy: cross-origin`). The URL must not end in
  `/` (the clients would ask for `//v2/pipeline`); `syncUrl` (web/state.mjs) trims it.
- **The proxy streams both ways** and sets no time limit, as a pull with `longPollTimeoutMs` may wait.
- **Not checked against the cloud**: the cloud's CORS for a page that reaches it directly, and its MVCC servers, whose
  pulls are logical logs rather than pages (the clients detect which on their first pull).

## The protocol, as the client speaks it

- **A replica** is the database file and, beside it, `-wal`, `-info` (the client's id and the server revision it has),
  `-changes` and `-wal-revert`. `connect({ path, url })` bootstraps from the server when the replica is new.
- **A push** reads the client's change log (CDC, every row written since the last push) and sends one Hrana pipeline:
  `BEGIN IMMEDIATE`, then each change as a statement. An insert becomes `INSERT INTO t(cols) VALUES (...) ON
  CONFLICT(pk) DO UPDATE SET` every column, then `UPDATE ... WHERE pk` and `DELETE ... WHERE pk` as they were, then
  the client's high-water mark in `turso_sync_last_change_id`, then `COMMIT`. Blobs travel as base64 in JSON.
- **A pull** asks `/pull-updates` for what changed since its revision and gets whole 4 KiB pages of the server's
  database (a page-mode server, as here). The replica's own unpushed changes are then replayed on top of them.
- **Its options** include `transform`, a callback that can rewrite or skip each row before it is pushed, which could
  turn a conflict into an error or a merge. It is not used here: the format avoids the conflicts instead.

## What breaks, and what the format became

Two replicas of one database in Node (tests/sync.mjs). Both go on from the same snapshot, each changes other chunks,
snapshots, pushes and pulls:

| Rows | S0's format | Now |
|---|---|---|
| `fs_inode`, `fs_data` of a new chunk file (S0's `writeChunkFiles`: `INSERT INTO fs_inode ... RETURNING ino`, the engine's number) | the same `ino` on both devices; the second push replaced the first's inode and its data | `ino` = 2^52 + the first 52 bits of sha256(path): the same chunk is the same row, other chunks other rows |
| `fs_dentry` of a new file | the same `id`; the second push renamed the first's entry to its own file | `id` = the inode's number |
| a snapshot's manifest | lost (A's: its inode and entry taken by B's) | its own path, its own rows |
| `tool_calls` | the same `id`; one of the three snapshots' rows lost | a random `id` in [2^52, 2^53) |
| kv `machine:head` | the last push wins | kept, as the last snapshot taken; each device has `machine:head:<device>` |

- **The numbers** are in [2^52, 2^52 + 2^51): above what AgentFS gives itself, exact as JavaScript numbers (which
  agentfs-sdk reads them as), and with 2^51 left above them, since `AUTOINCREMENT` goes on from the largest number used
  (a replica's `sqlite_sequence` showed 8.99e15 for `fs_inode` with hashes up to 2^53). An app's saves (S1,
  [game-state.md](game-state.md)) are written the same way: a file saved on two devices is one row, the last push's,
  and files saved on one device are kept on both (tests/sync.mjs). Anything else that writes AgentFS through the SDK on
  two replicas (a guest's files, say) still gets the engine's numbers and collides. A path whose number is
  taken by another file gets the next hash (`path#1`, ...). AgentFS's CLI reads such a file: `agentfs fs <file> ls`,
  `cat` of a manifest and `timeline` work.
- **The snapshots are a tree**, and a snapshot's `parent` is now the snapshot the run went on from (S0 took the head
  of the file, even after going back to another). `listBranches` lists the leaves, the newest first, each with the
  devices whose head it is and where it parts from the newest. A run goes on from the newest branch; Node's
  `SW_SNAPSHOT_AT=<id>` and the page's `&at=` pick another, and Node lists the branches when there are several.
  "Newest" is by the snapshot's `created` time, so it trusts the devices' clocks.
- **The first push of a file that is not a replica** replaces it: `connect` bootstraps from the server's database. So
  Node moves such a file aside (`<file>.local.db`) and imports its snapshots into the new replica (`importState`).
  The page gives a replica its own name in OPFS (`pisco-<name>.<the URL's hash>.db`), and its plain file stays as it
  was. S0's files stay readable as they are: they are read through directory entries, whatever their numbers.
- **`SW_STATE_DEVICE`** names the device in the file; by default it is this machine's name and a hash of the file's
  path, so two replicas on one machine are two devices. The page keeps a random `page-<hex>` in its localStorage.

## The handoff: one device runs the machine

Branches keep both devices' work; a lease says which one the machine is on now. `machine:lease = { device, until,
head }` in the kv (web/state.mjs):

- **Going on takes it** (`claimLease`): Node's run and the page's restore claim it for their device, at the snapshot
  they go on from, and push it at once. Each snapshot by the holder renews it (`until`: a day on).
- **A device that holds the state but not the lease** is told so (`leaseOf(afs, device)`: `held`, `mine`), and its
  snapshot is refused (`saveSnapshot` throws `code: 'MOVED'`, with the lease). Its choices: take it back (`claimLease`,
  which gives the head to go on from, the holder's newest) or fork (`fork`: its snapshots go on from its own head as a
  branch of its own, and the lease stays). Node: run again, or `SW_STATE_FORK=1`; the page: "moved to <device>",
  ⤺ take it back, ⑂ fork (the refused snapshot is kept then). Hosts pull before a snapshot, to see a move.
- **Where a run goes on**: the lease's head while it is held (`whereNow`), else the newest branch. `heads` lists every
  device's head, the newest first, with which holds the lease and which forked.
- **Limits**: a lease is as fresh as the last pull, and two claims at once are settled as any row is, by the last
  push. A lease not renewed for a day is nobody's. An import keeps the lease taken later.

## Portability: the file outside the server

The server is a transport and a replica, never the only home of the state. What sync adds, and what leaves:

| What | Where | In a plain export |
|---|---|---|
| `turso_cdc` (every local change: table, rowid, the row before and after, as blobs) | a table in the replica | dropped |
| `turso_cdc_version`, `turso_sync_last_change_id` (each client's last change pushed, one row a client) | tables | dropped |
| `__turso_internal_seq___turso_internal_autoincrement_turso_cdc` | a table: Turso 0.8's engine keeps each AUTOINCREMENT counter in one of these, in any file it writes, synced or not | kept, one row: Turso's engines refuse to drop it (a system table); SQLite itself can |
| `-info` (JSON: the client's unique id, the revision it has, its last push and pull), `-changes`, `-wal-revert` | files beside the database | left behind: a copy with `-info` would be a second client with the same id |
| `-wal` | beside it, in WAL mode as any of Turso's files | written into the file first (the replica's `checkpoint()`) |

- **Nothing of AgentFS's needs them**: S0's reader and AgentFS's CLI read only `fs_*`, `kv_store` and `tool_calls`. Even
  a replica's file copied as it is, after a checkpoint, opens without sync; its three tables are inert there. But
  what a plain host writes into a replica is in no change log and is never pushed, so a file leaves a replica by an
  export and comes back by an import.
- **Export**: `node tools/state.mjs export <replica> <out.db>` (with `SW_STATE_URL`, `<replica>` is pulled first, or
  made: the server's state, pulled down), which checkpoints, copies the database file alone and drops the tables
  (`stripSync`, web/state.mjs). The page's ⬇ .db of a replica does the same (`plainBytes`, web/browser/state.js, on a
  scratch file in OPFS with Turso's plain wasm build), and its ⇪ to the development server sends that plain file.
- **Import**: `node tools/state.mjs import <plain.db> <replica>` with `SW_STATE_URL`, or a run's `SW_STATE_URL` on a
  plain file (the file is moved aside to `<file>.local.db` and imported); in the page, 📂 open and `&pull=1` with
  `&turso=` (`importBytes`). `importState` copies the snapshots, their chunks, the image, the heads, and the log's rows
  (numbered anew), and the next push sends them.

Checked by `tests/run.sh sync`, on the test kernel's state: the server's state pulled down and exported as one `.db`
with no file beside it; SQLite (Python's module, 3.53.1: this machine has no `sqlite3` shell) finds it whole and
without sync's tables; `agentfs fs ls`, `agentfs timeline` and `agentfs mount` read it (a chunk file, gunzipped
through FUSE, has its name's hash); Node goes on from it with no `SW_STATE_URL` and snapshots in it; the same file is
then made a replica again, goes on from that offline snapshot, and a fresh replica finds it on the server. In headless
Chrome, the page's replica is exported as a plain `.db` with no sync tables, imported into a new replica of another
database and pulled by Node, and a plain export of Node's opens in the page's OPFS with the plain wasm build, every
chunk of its newest branch matching its hash.

## Measured

Synthetic memory (tests/sync.mjs: 64 chunks of 64 KiB, each a quarter random nibbles and the rest zeros, which gzip
to about 9 KiB, as a kernel's do), one server on this machine:

| | Data | Sent | Received |
|---|---|---|---|
| first snapshot, pushed | 64 chunks, 562 KiB gzipped | 987 KiB | |
| the other replica's first pull (its bootstrap) | | | 761 KiB |
| second snapshot, 3 chunks changed | 26 KiB gzipped | 59 KiB | |
| the other replica's pull | | | 108 KiB |
| the page (headless Chrome): its bootstrap, then a snapshot with 2 chunks changed | | 47 KiB | 1103 KiB |

- **The second push**, statement by statement: 11 `fs_data` rows (48 KiB: the 3 chunk files of 3 rows each and the
  manifest's 2), 4 inodes and 4 directory entries (7 KiB), 2 kv rows, 1 log row, and an `UPDATE` of one inode's
  `atime` (agentfs-sdk's `readFile` writes it, so every file read is a row to push).
- **A push costs about 1.75 times the data**: base64 (4/3), and each row's statement and column names in JSON.
- **A pull costs about 4 times the data**: it fetches whole pages, the B-tree pages the new rows went into.
- **A device's pull after its own push brings that push back**: the server's pages it rewrote (2.4 MiB pulled after
  a 2.4 MiB push, in a test of its own). So a host pulls right after it pushes (its "echo"), off the way of its next
  going on.

### The lifted Linux, two devices in Node, and the page

The image `pisco build recipes/linux` makes (a shell, `/tmp` written in), one server on this machine, each stage as the
hosts log it (`out/images/linux`, 4430 wasm pages, a machine busy with other builds):

| Stage | First snapshot | A snapshot after a command |
|---|---|---|
| capture (the memory's chunks copied) | 727 chunks, 1404 ms | 730 chunks, 810-1254 ms |
| save (hashed, gzipped, written) | 487 new, 8.6 MiB gzipped, 10.2 s | 56-71 new, 0.2 MiB gzipped, 423-567 ms |
| push | 13.6 MiB, 3062 ms | 0.6 MiB, 127-184 ms |
| the other device's pull | 10.2 MiB, 478 ms (its bootstrap) | 0.7 MiB, 390 ms |
| its read of the snapshot | 727 chunks, 686 ms | 730 chunks, 691 ms |
| from the pull to the machine's first output | 3.7 s | 4.8 s |

- **A hop is about 6 s here, and the network is not what takes it**: the sending device's capture and save take
  1.2-1.8 s, push and pull 0.5 s for 0.6 and 0.7 MiB, and the receiving device needs 2.5-3.7 s more after its read until
  the machine prints (its module instantiated, the memory put back, the shell scheduled again). That last stage is
  what a hop under 3 s has to cut first; then the capture (a scan of 4430 pages for the non-zero ones).
- **Over a real network** the push is the stage that grows: 0.6 MiB up is 0.5 s at 10 Mbit/s, the pull's 0.7 MiB down
  less on most links. Turso's cloud was not measured.
- **The page** (headless Chrome, `&turso=` below tools/serve.mjs's `/sync`) went on from Node's snapshot (its pull and
  read of 727 chunks: 3.0 s, the bootstrap included), ran a command, snapshotted (73 new chunks, 0.2 MiB gzipped, in
  1.6 s) and pushed 0.60 MiB; Node then went on from the page's snapshot, its first output 2.8 s after its pull began.
- The same with the smaller `linux-demo` image (380 chunks): push 0.4-0.5 MiB in 93-95 ms, pull 0.5 MiB in 191 ms,
  first output 1.3-1.7 s after the pull began.
- **Synthetic, 64 MiB of memory** (1024 chunks), 35 chunks changed (0.31 MB gzipped): save 150-480 ms, push 0.64 MiB
  in 43-128 ms, pull 0.88 MiB in 21-198 ms, the snapshot read and gunzipped in 310-1060 ms. Node's zlib gunzips a chunk
  in a fifth of the time of the streams (`useGzip`).

## What was not done

- **Turso's cloud** was not checked; the same code takes its `libsql://` URL and `SW_STATE_TOKEN`.
- **Old chunks are never deleted**, and every device pulls every snapshot of the file (sync's partial bootstrap is
  experimental and was not tried).
- **A hop under 3 s**: about 6 s for the lifted Linux here, most of it the receiving device's going on (above).
- **Snapshots are not merged**: two branches are two memories, and a host picks one.
