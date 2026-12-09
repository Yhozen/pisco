---
title: The proofs run every night
---
`.github/workflows/proofs.yml` runs the proofs and the longer tests against the CPU at 02:23 UTC, and on a pull
request that touches what they read
([tools/proofs/README.md](https://github.com/Yhozen/pisco/blob/main/tools/proofs/README.md#the-nightly)).

- **The four legs**: x86, RV64, AArch64 (CBMC; RV64 and AArch64 also run in Unicorn, which CI skipped before) and the
  GPU ring's TLA+ model, one job each. The proof store is cached per leg, so a run proves only what changed.
- **Deeper tests**: 20,000 states a form instead of 2,000, and 2,000 random sequences from a seed of the date.
- **Lean and Rocq** on Sundays.
- **A failed night** comments on the issue "nightly proofs", or opens it, with the failing jobs and the seed; a green
  one closes it.
