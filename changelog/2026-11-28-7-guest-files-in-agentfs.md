---
title: The guest's files in the state file
---
A folder of the machine's state file is now the lifted Linux's too: the guest mounts it over virtio-9p, and what it
writes there is AgentFS files, which `agentfs fs <file> cat` reads on the host. What the host writes there, the guest
reads.

- **A virtio-9p device** on the machine (`SW_9P=/files`), and a 9P2000.L server in Node over AgentFS's own tables, one
  transaction a message.
- **It survives a snapshot**: the server's fids are in the machine's memory and no request is ever in flight at a
  snapshot, so a file the guest held open reads on in another process.
- **The files are not rolled back**: a machine that goes on from an older snapshot sees the files as they are now.

- **Two devices' files do not collide**: a new file is numbered by the hash of its path, as the snapshots' files are,
  so files the guest makes on two diverged replicas are all kept.

Still missing: the page (its worker answers 9P with an error), and merging one file both devices changed.
