---
title: "A semaphore Windows would refuse is refused"
---
Rise of the Tomb Raider stopped for good some seconds into its first level, and in its benchmark. It asks for a
semaphore whose maximum is -1. Windows makes none for that, so the game's wait on no handle fails at once and it looks
at its work again. Here it got a semaphore: each release failed, being over the maximum, and one wait never ended.

- **`CreateSemaphore`**, all four forms: a maximum below 1, or a first count below 0 or over the maximum, gives no
  handle and `ERROR_INVALID_PARAMETER`.
- `CreateSemaphoreExA` is new.
- **`tests/run.sh waits`** has these counts, a release past the maximum, and a wait on no handle, for 32 and 64 bits;
  the same program runs on Windows in CI.
