---
title: "Waitable timers"
---
FMOD, inside Rise of the Tomb Raider's exe, paces its mixer with a waitable timer. The Windows runtimes, 32-bit and
64-bit, now have `CreateWaitableTimerA` and `W`, `SetWaitableTimer` and `CancelWaitableTimer`:

- **Signalled by its time**, at a date or from now, once or every period, manual or auto reset, alone or among other
  handles. On a virtual clock (`SW_CLOCK`) the time is that clock's.
- **A wait with no timer among its handles** does what it did.
- **A completion routine is not called**; the log says so once.
- `tests/run.sh waits` has eight lines more on them, the same on Windows itself.
