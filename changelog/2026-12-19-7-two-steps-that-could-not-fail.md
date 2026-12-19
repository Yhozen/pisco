---
title: "Two test steps that could not fail"
---
`tests/run.sh d3d11pools` and `d3d11cbs` printed FAIL and ended with exit code 0, so the run said ok whatever they
found.

- **They end with their verdict now**, as the other Direct3D 11 steps do.
- **The failure it hid was the test's own.** `pools32 --late` writes a buffer without telling Direct3D, to see that
  `SW_GPU_VERIFY` says so. It wrote at the third frame, when a slow back end may not have sent the buffer yet: the
  new value then went with the rest and there was nothing to say. It writes at the sixth now.
