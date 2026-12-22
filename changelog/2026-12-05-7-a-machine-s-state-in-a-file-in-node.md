---
title: a machine's state in a file, in Node
---
`SW_STATE=<file>` keeps a lifted Linux in one AgentFS file
([docs/linux.md](https://github.com/Yhozen/pisco/blob/7f4474159e06/docs/linux.md#what-it-took-k15-the-machines-state-in-a-file-node)).
The first piece of the state research back on `main`, Node only.

- **Ctrl-] keeps the machine in the file**, and the next run goes on from it: a shell's files, variables and a
  counter in the background went on in another process.
- **Autosaves copy only what changed**: after the first (131.8 ms), the machine waited 2.6 to 20.0 ms.
- **A 9P share**: `SW_9P=<folder>` mounts that folder of the file in the guest. A loop writing to it went on across
  a snapshot, its lines in order.
- **Off means off**: without `SW_STATE` or `SW_9P`, Node loads none of it (`tests/run.sh microvm` checks it).
