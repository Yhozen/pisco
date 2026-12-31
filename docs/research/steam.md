---
date: 2026-12-06, 2026-12-25 (a game that asks Steam)
status: A (a game in the person's Steam library as an input) is built (ST0). A game that asks Steam at its start is answered by the person's own Steam client (ST2), built for Windows games of 32 and 64 bits. B (a publisher lets owners run PISCO's build without building) is a design, not built (ST1): it waits for a publisher who wants it
checked:
  A: tests/store.sh section 13 and crates/pisco/src/steam.rs's tests, against a Steam laid out by the test (two libraries, an app manifest, a depot downloaded with the console). No real Steam, on any system
  Daggerfall's depot: api.steamcmd.net, 2026-12-06 (app 1812390, depot 1812391, public manifest 3944349210736834596, build 8808522)
  ST2: asked by a probe with the same calls, on Linux x86-64 with a signed-in Steam (2026-12-25): two games of the account accepted, one of them not installed, and a game it does not have refused both times. pisco-steam itself was then run there: the game the account has accepted, one it does not have refused. On Windows and from WSL (2026-12-30): 17 games of the account accepted, two it does not have refused. Without Steam and against a stand-in: its unit tests (on Linux, and by hand on Windows), tests/run.sh steam. Not on a Mac
---

# Steam: a game you own, run with PISCO

The question (the owner, 2026-12-06): if a person owns a game on Steam, can they run PISCO's precompiled version of it
directly, without building it?

**Not without the publisher.** What a person owns on Steam is a licence from the game's publisher to them. It gives
PISCO no right to hand anyone the game, and a precompiled image is the game: its data, and its code translated to
WebAssembly. [spec/distribution.md](../spec/distribution.md#what-may-be-published) says so already: what is built
from a person's files is `local-only`, and nothing may send it anywhere. So there are two things to build, of which
only the first is ours to decide:

- **A: Steam as an input.** PISCO finds the game in the person's own Steam library and builds it on their computer.
  No path to type, nothing hosted. Built (ST0).
- **B: a publisher's opt-in.** A publisher who wants it lets owners run PISCO's build directly. Designed below, not
  built (ST1).

## Why owning it is not enough

- **The licence.** Steam's subscriber agreement licenses a game to the account. Redistribution, even to another
  owner, is the publisher's to allow. The services that do run a person's Steam games elsewhere went through the
  publishers: GOG Connect, and GeForce NOW, which moved to publishers opting in after its 2020 disputes. Source
  ports that make old games run (ScummVM, OpenMW, Daggerfall Unity) ship no game data at all, which is what PISCO
  does today.
- **Checking ownership.** Steam's sign-in (OpenID) proves which account a person has, nothing more. A list of the
  account's games (`IPlayerService/GetOwnedGames`) needs the profile's game details to be public, or the person's
  own key. The real check, `ISteamUser/CheckAppOwnership`, needs a publisher's Web API key for that app. So even a
  check of ownership needs the publisher.
- **The rule we wrote.** An image's `app` layer, `shaders` layer and modules are the person's files and are never
  published ([spec/image.md](../spec/image.md#files)). Changing that for an app is a change to the specification,
  and it should say whose permission it takes.

## A: Steam as an input (built)

A recipe whose input a Steam app ships says which, beside the input
([spec/recipe.md](../spec/recipe.md#steam)):

```toml
steam = { app = 1812390, depot = 1812391, manifest = "3944349210736834596", path = "DF/DAGGER" }
```

`pisco` (crates/pisco/src/steam.rs) then:

1. **Finds Steam's folders**: on Linux `~/.local/share/Steam`, `~/.steam/steam` and `~/.steam/root`, Flatpak's and
   Snap's; on a Mac `~/Library/Application Support/Steam`; on Windows the folder Steam has written in the person's
   registry; or `PISCO_STEAM`.
2. **Reads the libraries** each one's `steamapps/libraryfolders.vdf` names (Steam's KeyValues text, both its newer
   and its older form), and in each library `steamapps/appmanifest_<app>.acf`: the app's folder, its build, whether
   Steam has all of it, and each installed depot's manifest.
3. **Looks for a downloaded depot** too. Steam does not install a Windows game on a Mac, nor on Linux without Steam
   Play. A person who owns it can still download it with Steam's console: `download_depot <app> <depot> [<manifest>]`
   (`steam://open/console`). With the recipe's manifest that is exactly the version the recipe was checked with.
   The console writes `app_<app>/depot_<depot>/` below Steam's client, in a place that differs by system:
   `steamapps/content/` (Windows), `ubuntu12_32/steamapps/content/` (Linux),
   `Steam.AppBundle/Steam/Contents/MacOS/steamapps/content/` (Mac). These are what is known of the console, not
   checked on each system here.
4. **Takes the best copy**: an app Steam has all of, then a downloaded depot, then one Steam is still installing (and
   says so). It says when the installed depot's manifest is not the recipe's, and the input is then checked as any
   input is: a pinned one by its sha256.

`pisco install daggerfall` then needs no `--input`. `pisco steam` lists the libraries and, for each recipe whose
input Steam ships, whether Steam has it and where; with nothing found it prints the `steam://install/<app>` link and
the console's `download_depot` line. The local server says the same to a page of its own origin (`GET /v1/steam`,
[spec/local.md](../spec/local.md)), so the store on a person's computer (S5) can show "In your Steam library" with
one button that installs (`POST /v1/install` with the app's name). The catalogue carries `steam` on each input, and
the store's app page says that PISCO finds the folder by itself, with a link that opens the game in Steam.

What `pisco` never does: start Steam, read its login or its cookies, talk to Steam's servers itself, answer in Steam's
place, or read more of the game's folder than the input. Steam's own files are read, nothing is written to them. It asks
the Steam client on the computer one question, and only when a game asks it: [below](#a-game-that-asks-steam).

**What it costs.** The build, once, on the person's computer (Narbacular Drop: 93 s on 4 threads since LP). An app
is kept after that.

**Not checked yet:**

- A real Steam: every check is against a layout the test makes from what Steam is known to write.
- That Steam's copy of Daggerfall has `DF/DAGGER` (found without regard to case): `docs/daggerfall.md`'s image was
  built from the 1996 CD's files. Steam's `installdir` for it is `The Elder Scrolls Daggerfall` (api.steamcmd.net),
  not the `The Elder Scrolls II Daggerfall` the docs had; `pisco` reads it from the app manifest, so neither is typed.
- `download_depot` today, on each system, and where it writes.

**Next, for A:**

- The store's local mode (S5) reading `GET /v1/steam`.
- Pinning Daggerfall: Steam's DOSBox writes saves into the same folder, so the input is `unpinned`. A `files` list
  of the game's own files, measured on Steam's copy of manifest 3944349210736834596, would pin it and give it a lock.
- More recipes of games on Steam. The Elder Scrolls: Arena is free there too.

## A game that asks Steam

Some games ask Steam's API at their start whether they may run, and end when it does not start (`SteamAPI_Init`). Until
2026-12-25 the rule here left two ways, both ruled out: to answer in Steam's place, or to change the game. The owner
asked for a third: proof of ownership that opens no door for copies. The one who can give it is on the person's computer
already, the Steam client they are signed in to. So `pisco` may ask it this one question, and passes on the answer (ST2).

**The rule.**

1. When a game asks Steam whether it may start, `pisco` asks the Steam client running on the same computer, the way
   Steam's own DLL does. Only its yes is a yes. A refusal, an error and no reply are a no, and the game is told so.
   Some games ask twice: before `SteamAPI_Init` it calls `SteamAPI_RestartAppIfNecessary`, whether it must end so
   that Steam can start it. That goes to the same client, and only its yes gives "no need": saying so unasked would claim
   that Steam started the game. After a no the game ends there. `pisco` does not have Steam start it.
2. No option, variable or file gives a yes or names another place to ask, and no yes is kept: each start of the API asks
   again, and so does each question before it. `pisco`'s own variables that name other files, pages or another host
   (`SW_ROOT`, `PISCO_HOST`, `PISCO_LAUNCHER`, `PISCO_STORE_PAGES`) stop such a game instead. The host gets a short list
   of variables, and the program that asks none, so those that load code (`LD_PRELOAD`, `NODE_OPTIONS`, `PISCO_NPM`)
   reach neither.
3. The app is the one the game's recipe names beside the sha256 of the game's files
   ([spec/recipe.md](../spec/recipe.md#a-game-that-asks-steam)). It is not read from the game's folder or the command line.
4. Only on the player's computer: `pisco run` and `pisco open`. The public site has nobody to ask, and its answer is no.
5. Achievements, the Workshop, Steam's cloud and the overlay stay off. The game is told it is offline.
6. `pisco` still never reads a login or a cookie, never talks to Steam's servers, never starts Steam, and never answers
   for it. No account name or id is shown, kept or given to the game.

**How Steam answers.** `pisco-steam` (crates/pisco/src/bin/pisco-steam.rs) loads the client library of the person's own
Steam, as `steam_api.dll` does, and connects to the signed-in user as the app (`ISteamClient::ConnectToGlobalUser`, with
`SteamAppId` set). The client gives no user when it refuses the app for the account. It is then asked which app it took
the program for (`ISteamUtils::GetAppID`), which must be the same. `ISteamApps::BIsSubscribedApp` is not used: on a real
Steam it said yes to an app id that does not exist. Valve's Proton passes a Windows game's calls to the Linux client in
the same way (`lsteamclient`). It is a program of its own because Steam ties an app to a process, and because the Linux
release of `pisco` is linked statically and cannot load a library.

**On Windows** the calls, their places in the interfaces and the rules are the same. The library is the
`steamclient64.dll` that the running Steam names in the person's registry, where `steam_api64.dll` finds it too; what it
needs is looked for beside it and in the system's folder, not in `PATH`. Tried on 2026-12-30 with a signed-in Steam:
17 games of the account were accepted, none of them installed; two games it does not have were refused, one of them
also with an owned game's id left in `SteamAppId`; app 480 was a no. In WSL the Linux program passes the question to a `pisco-steam.exe` beside
it, which the person puts there: no kit has both yet. Steam counts each question as a start of the game: it shows the game as played today, to friends too, and one
asked about before it was installed stood as installed in Steam's window until it was installed from Steam's console
(`app_install <app>`).

**What a yes says.** That Steam lets this account play the app now. That is the check the game itself makes, and it may
be true through Family Sharing or a free weekend, not only a purchase.

**What it does not stop.** PISCO is open source, and the program that asks runs on the person's computer. Someone who
changes PISCO, puts another program in the place of `pisco-steam`, of `node` (`PATH` finds it) or of Steam's library,
loads a library into `pisco` itself, writes another library's path into Steam's registry entry on Windows, or changes the page in their own browser, can make it say yes, as someone who replaces `steam_api.dll` beside the original game can. So can
someone who writes a recipe or an image of their own that names an app they do have for a game they do not: the app is
the recipe's word, and only official recipes are reviewed. No check on a person's own computer can prevent these. What
the rule gives is that PISCO as we ship it has no such switch, ships no such file, and says no when it is not sure. The
game's files are still the person's to bring.

**Known limits.** Windows games only, with the interfaces four 32-bit games and one 64-bit game use, and only for a program
that imports Steam's DLL, not one that loads it by itself. Steam from Flatpak or Snap is not looked
for. The Linux program needs a glibc of 2.34 or later, unlike `pisco`. On a Mac it is not tried yet.

## B: a publisher's opt-in (designed, not built)

What a person would see: on an app's page, **"You own this on Steam: play it here"**, and the game starts in the tab
with nothing built, as the apps made from our own sources do now. Two ways to get there; both need the publisher to
say yes in writing.

### B1. The site serves it to owners

1. **Sign in with Steam** (OpenID 2.0 at `steamcommunity.com/openid`): the Worker learns the account's 64-bit id,
   nothing else, and no password passes through PISCO.
2. **Ownership**: the Worker asks `ISteamUser/CheckAppOwnership` (Steam's partner API) with the publisher's Web API
   key, kept as a Worker secret, for that app and that id.
3. **A short session**: a signed cookie (an HMAC of the id and the app, an hour or so), no database. The Steam id
   need not be stored.
4. **The image** sits under a private prefix of the bucket (`/owned/<app>/<version>/`), served only with a valid
   cookie, never cached by the edge for others (`Cache-Control: private`), never named in the public catalogue's
   `play`. The catalogue gains a field (say `play_owned`) that the store shows behind the sign-in.
5. **The build**: from the publisher's own files (a depot they open to PISCO's CI, or their build sent to us), by the
   same recipe, in CI, with each release.

It is the first server of ours with sign-in, keys and access rules, which the plan has avoided so far.

### B2. The publisher ships it on Steam

The publisher adds PISCO's build of their game to their own app: a depot, or a beta branch. Steam then does the
gating: only owners download it. `pisco` already finds a depot in Steam's files (A); a recipe or listing would say
that the depot holds an image, and `pisco install` would adopt it with no build. No server of ours, no accounts, no
keys. It runs on the person's computer (`pisco open`), not from a link.

### What stands in the way

- **The host interface is version 0** ([spec/host.md](../spec/host.md)): an image runs with the host of the `pisco`
  that built it. Today every release rebuilds every image. A publisher's depot (B2), or our private copy (B1), would
  have to be rebuilt each release, until the host interface is stable. B2 waits on that more than B1 does.
- **The specification**: distribution.md has to say who may lift `local-only` (the publisher, in writing), and how
  an image says it (a field in its config, its licence, a link to the permission).
- **Steam's terms** for its Web API and for its partner API, which a publisher accepts, not us. To read before B1.
- **One agreement per publisher.** The natural first one is a small studio that wants its Windows game playable in
  a browser, or DigiPen for the student games already in the catalogue (they are given away, so they need none of
  this: they are fetched and built today).

**Recommendation**: B2 first, with one willing publisher, once the host interface is stable; B1 when the store wants
"play from a link" for a game we do not build, and there is a publisher to ask.

## C: a locked image (not built)

The compiled code published encrypted, with a key derived from the game's own files, so that only a person who has
them can open it: no accounts, no server. It works technically, but it is still PISCO distributing a translation of
the publisher's code. Not without a lawyer's opinion that it is allowed; not planned.

## Ruled out

- **Building in our cloud from the person's Steam account**: it means holding their Steam login or their files,
  which breaks "a person's file never leaves their computer".
- **Downloading from Steam ourselves** (a Steam client library in `pisco`): it would mean asking for the person's
  login. Steam's own console does it for them, and `pisco` reads what it wrote.
