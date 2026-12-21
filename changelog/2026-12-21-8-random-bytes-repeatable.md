---
title: "Random bytes from advapi32, from the base's repeatable generator"
---
Rise of the Tomb Raider's crash reporter asks `RtlGenRandom` for random bytes at its start, and stops when it gets
none. Neither Windows base answered it, nor `CryptGenRandom`.

- **`RtlGenRandom` (`SystemFunction036`) and `CryptGenRandom`** give their bytes from the generator `rand_s` already
  uses: `SW_RANDOM`'s values first, then a generator seeded by `SW_SEED`. They never take the host's random numbers.
  So a run can be repeated, and set against Wine's. Both return `TRUE`. `CryptGenRandom` fails with `NTE_BAD_UID`
  for a provider that `CryptAcquireContext` did not give.
- **The spec says so**: docs/spec/platforms/windows.md has a section on random numbers. They are repeatable by design
  and not for secrets.
- **`tests/run.sh win64api`** checks both functions. Each returns `TRUE`, writes the bytes asked for and none after
  them, and gives other bytes on the next call.
