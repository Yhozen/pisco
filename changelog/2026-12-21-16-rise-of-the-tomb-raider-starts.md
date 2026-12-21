---
title: "Rise of the Tomb Raider starts, as far as its swap chain"
---
Rise of the Tomb Raider's start runs in Node, strict, from the installed game: GOG's build, unmodified, with
`-nolauncher`.
- GOG's Steam API wrapper calls Galaxy, and the sign-in fails as it does without a client. The game goes on.
- Tobii's client finds no tracker.
- The engine makes its Direct3D 11 device and a 1920x1080 swap chain.
- It stops at the first function nothing answers, `hid.dll!HidD_GetHidGuid`.

The recipe names the base's two libraries, `galaxy` and `tobii`. `tests/run.sh rottr` now starts the game after
building it, and checks each of these steps and where the run stops. The start takes about a second.
`docs/rise-of-the-tomb-raider.md` says what the start does in order, and what it needed.
