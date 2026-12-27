---
title: Steam's ISteamUtils is there for a game that asks for it as Steam's header does
---

Shadow Warrior Classic Redux, on a computer whose signed-in Steam has the game, was accepted and then stopped with
"indirect call or jump to 0x0". Steam's own header asks for one of its interfaces, `ISteamUtils`, without naming a user,
and the runtime gave none back. It does now: a test program of ours that asks the same way gets past it. The game has not
been run again yet. An interface asked for a user who is not there is said in the log.

The question itself is unchanged. It was tried for the first time with `pisco-steam` on a signed-in Steam, on Linux: the
game the account has was accepted, and one it does not have was refused.
