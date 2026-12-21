---
title: "GOG Galaxy's SDK for 64-bit programs, with nobody signed in"
---
`base/windows-x64` has a library `galaxy`. It answers for `Galaxy64.dll` as the SDK answers on a PC where the GOG
Galaxy client is not installed, as the 32-bit one does for BioShock Remastered. Rise of the Tomb Raider ships GOG's
Steam API wrapper (`steam_api64.dll`), which is the game's own code and is lifted. The wrapper imports 13 functions
from Galaxy64.dll, and those are answered here:

- `Init`, `Shutdown` and `ProcessData`. The accessors of the nine interfaces give NULL before `Init` and after
  `Shutdown`.
- A sign-in through the client (`IUser::SignInGalaxy`) fails at the next `ProcessData`. Its listener and every
  registered AUTH listener get `OnAuthFailure(GALAXY_SERVICE_NOT_AVAILABLE)` once. `SignedIn` is false, and the
  user's id is the invalid one, 0.
- A call that needs a user (`IStats::RequestUserStatsAndAchievements`) fails with the unauthorized error.
  `GetError` gives it on that thread only, until the next call.
- `IApps::GetCurrentGameLanguage` is "english".

Every other method is a named slot that stops the run. Nothing here says that anyone is signed in, owns anything
or has an achievement.

`tests/run.sh win64libs` runs a program of ours, `fixtures/win64libs/galaxy.c`, that calls the SDK as the wrapper
does. Its 11 lines must be the SDK's documented answers. With the argument `unanswered`, it calls a method that
nothing answers, and the run must stop with that method's name.
