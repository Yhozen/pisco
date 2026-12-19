---
title: "A DXGI output offers the modes of the recipe's display"
---
BioShock Remastered takes the largest mode its DXGI output offers when it first starts. The output listed 16 sizes
up to 1920x1200 whatever the recipe said, so the game drew at 1920x1200 on a display the recipe calls 1280x720.

- **`GetDisplayModeList` and `FindClosestMatchingMode`** of `base/windows-x86` offer the listed sizes that fit
  `run.display`, and the display's own size last when it is none of them. A recipe without a display gets all 16, as
  before. The game now makes its swap chain at 1280x720 and its films fill the picture.
- The recipe's size reaches the runtime as `rt_display_w` and `rt_display_h`, beside the refresh rate that was there.
- `fixtures/d3d11-formats` prints the sizes it is offered, without a recipe and with one that names a display of
  1300x760 (`tests/run.sh d3d11formats`): 640x480, 800x600, 1280x720 and 1300x760, the last the closest to 1920x1200.
- The desktop of a 32-bit app still starts at 1024x768 whatever the recipe's display is, as the oracle's does.
