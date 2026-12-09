---
title: The proofs are not run again when the C has not changed
---
`tests/run.sh proofs` took 85 minutes each time. CBMC's answer depends only on the C it reads and its options, so
each run's answer is now kept under a key of that (`tools/proofs/cache.py`, in `~/.cache/pisco-proofs`), and a run
with a known key is not run again
([docs/research/formal-verification.md](https://github.com/Yhozen/pisco/blob/main/docs/research/formal-verification.md#1-instructions-from-bytes-cbmc)).

- **The x86 leg again with nothing changed**: the provers 41 s instead of 5,006 s, the leg 2 minutes instead of 85, the
  same 1,484 forms proved and 595,533 properties.
- **The key** is the C `prove()` reaches: a change to one lifted form proves one unit again, a change to a helper of
  `rt/cpu.h` the units that call it, a comment none. Anything the key's cutter is not sure of goes into every key.
- **Never kept**: a failure. A wrong carry put into `rt/cpu.h` with every answer kept still fails the 7 forms it breaks.
- `PROOFS_CACHE=off` runs everything; `PROOFS_RETRY=1` runs again what stopped at its time limit.
