# The machine: `microvm-x64` (experimental)

**Experimental: this page may change in any pull request, without a new schema.** A builder must say, when it
builds an app of this base, that the base is experimental.

`base/microvm-x64` is a small x86-64 machine (long mode, page tables, a local APIC, a serial port, virtio's disk and network), so
that the app is an operating system's kernel and the programs it runs: Linux 6.18 and busybox today
([docs/linux.md](../../linux.md)).

## `[run]`

| Key | Type | Required | Means |
|---|---|---|---|
| `kernel` | string | yes | the kernel the machine boots: an ELF on the drive (`/vmlinux`) |
| `initrd` | string | no | the kernel's initramfs, on the drive (`/initramfs.cpio`) |
| `cmdline` | string | no | the kernel's command line |
| `memory` | integer | no | its RAM in MiB, 32 to 3072 (256 when not said): `SW_MEMORY` from the config, written there only when the recipe says it |

## The drive

The app's files are the machine's boot files (the kernel, the initramfs), not a file system the app sees: the kernel
sees the initramfs, and a disk if the host gives it one. Programs the kernel runs are found in the initramfs.

An app that may use the machine's network device says `[permissions] network = true`
([recipe.md](../recipe.md#permissions)); a host gives the device to no other.

## Not in the specification

What `pisco` does for this base is its own: `[hints.pisco] programs`, `modules` and `lifted` (programs compiled ahead of time
into the kernel's module, or into modules of their own), lifting a program when it first runs, the disk
(`SW_DISK`), how the network is given (`SW_NET`). [docs/linux.md](../../linux.md) describes them.

## The machine's state (Node only)

A host may keep the machine in a state file, an AgentFS database, and go on from it in another process. Without
`SW_STATE` none of this happens: the machine never asks for a snapshot and has no 9P device.

- **Host functions**: `snapshot(pc)` (the machine's memory, kept by the host; it goes on at `pc`), `p9(req, len,
  reply, cap)` and `p9_open(fids, n, msize)` (a virtio-9p share) ([host.md](../host.md)). A host that keeps no state
  answers `snapshot` with 0 and every 9P message with `Rlerror`, as the page does.
- **Exports**: `rt_snapshot_word` (a word the host sets to ask for a snapshot), `rt_snapshot_plan(chunk, all)` (which
  chunks of the memory changed since the last one), `rt_snapshot_ram` (where the guest's RAM is), `rt_restore(pc)`
  (called on a new instance once a snapshot's memory is back in it, its programs' modules loaded first in the same
  order).
- **Variables** (Node, `web/run-node.mjs`): `SW_STATE=<file>`, `SW_SNAPSHOT_ON`, `SW_SNAPSHOT_AT`, `SW_FRESH`,
  `SW_AUTOSAVE`, `SW_AUTOSAVE_KEEP`, `SW_9P=<folder>` ([host.md](../host.md)). What the file holds is
  `web/state.mjs`'s, and may change with it.
- **Not kept**: a machine with a network (its peers' connections are the host's), a run that lifted a program while
  the machine ran (its module is not in the image).
