---
title: Research: registers across calls, memory costs, and the GPU on a Mac
---
Three research notes with the experiments behind them. Nothing in the lifter, the runtime or the GPU back end changes.

- **Registers across calls** ([register-summaries.md](https://github.com/Yhozen/pisco/blob/main/docs/research/register-summaries.md), `tests/regsum`): passing only the registers a function needs, with multivalue returns, made calls 2 to 2.7 times faster; measured on an older commit.
- **Memory** ([memory-costs.md](https://github.com/Yhozen/pisco/blob/main/docs/research/memory-costs.md), `tests/memcost`, `tests/spinwait`): a software page table costs 25 to 70 % on code that touches memory; a lifted spin-wait never returns, and `tests/spinwait/run.sh` shows it.
- **The GPU on a Mac** ([gpu-paths.md](https://github.com/Yhozen/pisco/blob/main/docs/research/gpu-paths.md), `tests/gpucost`): on an M1 a draw through Chrome costs 0.85 microseconds and an upload 0.24 ms a MiB; the back end uploads every buffer a draw uses on every submission.
