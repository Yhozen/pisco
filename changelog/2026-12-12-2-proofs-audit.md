---
title: The proof store is audited every Sunday
---
The nightly proofs take a CBMC answer from the store when what CBMC would read is unchanged
(`tools/proofs/cache.py`). Equal keys had been checked against CBMC's own program on two units only. Now Sunday's
run takes nothing from the store: `PROOFS_FRESH=1` proves every unit again and compares each answer with the one kept.

- **A leg fails** when a unit kept as proved now fails or gives another count of properties, or one kept as not
  finished now fails; `fresh-differs.txt` in the leg's artifact names them.
- **Checked** with a store forged to say `alu_0` is proved while a carry in `rt/cpu.h` was made wrong: without the
  audit the leg said 40 forms proved; with it, the 7 add and adc forms fail and the forged answer is named.
- A slower machine not finishing what was proved is said, not failed.
