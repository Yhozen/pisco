---
title: The nightly speed check compares with a newer commit
---
The nightly's speed check compared with pisco 0.4.0. After the null GPU back end's fix, Narbacular Drop's level ran
11 to 17 % under that, so a new slowdown of that size would have passed unseen. It now compares with the commit that
merged the fix. What was left of the tutorial's drift against 0.4.0 (two of three runs at +7 to +8 %, under its 10 %
floor, not explained) is accepted with the move (`docs/speed.md`).
