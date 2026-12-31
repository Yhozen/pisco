# Volgarr the Viking (2026-12-25)

A 32-bit Windows action game of 2013 (Crazy Viking Studios), Steam's build. This page is its census and how far it
runs. The game's files, lifted code and logs stay outside the repository: this page holds names, counts, sizes and
hashes only.

Where it stands: **it plays, beside its owner's Steam.** At its start the game asks whether Steam lets it run, and PISCO
passes that question to the Steam client the person is signed in to. With that client's yes (2026-12-31) it went, in Windows'
Chrome on a graphics card, through its title and menu, its first steps, which teach the keys, and into the first world, by
keys sent step by step. Where there is no Steam the answer is no, and the game exits with status 1 before it makes a window.
No person has played it yet.

## The files

| File | Bytes | sha256 |
|---|---|---|
| `Volgarr.exe` (linked 2022-09-21) | 2,584,576 | `88c08323744921d324d20d09ba50ff9b973ea56262dc6d0d3e41265069e631cb` |
| `SDL2.dll` (2015) | 1,043,456 | `5bb644b26da44222d289d82d7ad88e9137f6f88bc45523f14d69af3296b42dd9` |
| `steam_api.dll` (Valve's, 2015) | 191,168 | `3648e216ecf0c6a474b07e79d39394911bfb9b5c85a52c20886aec1e9709f82d` |
| `main.pak` | 172,870,382 | `586b961a5a33b3d17a974002d77387827baf088fd5b49dd5da3d44632ddc6d92` |

Steam has a build each for Windows, Linux and the Mac; these are the Windows one's files (depot 247241, whose size is
exactly their sum). On Linux and a Mac Steam installs the other two, so the recipe names that depot for Steam's console;
`pisco` passes over an installed folder without `Volgarr.exe`.

The exe has four ordinary sections and no wrapper around its code. `main.pak` is a PopCap framework's archive: 1,079
files (568 PNG, 388 WAV, 94 maps, 20 Ogg Vorbis, 8 text, 1 XML), each byte XORed with 0xF7.

| | |
|---|---|
| Lifted | the exe and, as a DLL the game loads itself, `SDL2.dll`; no instruction of the exe's 450,591 distinct ones is refused. `steam_api.dll` is not run ([below](#steam)) |
| Imports | 415 (those of `steam_api.dll`, which is not run, are not counted), 4 not implemented ([below](#what-it-asked-for)) |
| `app.wasm` | 15 MB; 3 and a half minutes on 4 cores the first time |
| Libraries | `opengl32`, `d3d9`, `dinput8` (for `dinput.dll`), `dsound`, `steam` |

It draws with Direct3D 9 here, at 800x600 in a window, and plays its sound with DirectSound. The exe has two more
renderers, by its own texts and its imports: OpenGL 1.3 (`glBegin` and textures) and DirectDraw with Direct3D 7; they were not
tried. It has two sound players: SDL 2 (`SDL_OpenAudio`,
`SDL_LoadWAV_RW`) and DirectSound, whose `dsound.dll` it loads at run time (0x4f613f). Gamepads it reads through SDL 2
(`SDL_Joystick...`, `SDL_Haptic...`), DirectInput and `xinput1_3.dll`.

## Steam

`WinMain` does this before anything of the game (0x51064e to 0x510673):

1. `SteamAPI_RestartAppIfNecessary(247240)`: true ends the program with status 1.
2. `SteamAPI_Init()`: false ends the program with status 1.

The library `steam` answers both, and answers nothing of its own: it asks the Steam client signed in on the same computer,
and only that client's yes is one ([research/steam.md](research/steam.md#a-game-that-asks-steam)). The recipe names the
app beside the sha256 of the game's files. With a yes both calls say so in the log (`Steam: app 247240: accepted`,
twice each start). With no Steam, strict, with no call unanswered on the way:

```
Steam: app 247240: no: no Steam client is installed for this user
steam_api: the game was told to end and let Steam start it: the Steam client on this computer did not accept it
exit 1
```

Valve's own `steam_api.dll`, lifted and run as shipped, said no as well (it looks for Steam in the registry and for
`steamclient.dll`). It is not run now, but it stays beside the exe: the game was built with an SDK of 2015, and the library
reads in that file which version of each interface it gives.

| | |
|---|---|
| Interfaces | `SteamUser018`, `SteamFriends015`, `STEAMUSERSTATS_INTERFACE_VERSION011`, `STEAMSCREENSHOTS_INTERFACE_VERSION002` |
| Methods, by slot | user: 2 `GetSteamID`; statistics: 6 `GetAchievement`, 7 `SetAchievement`, 10 `StoreStats`, 16 `RequestUserStats`, and the leaderboards' 22, 23, 25 and 28 to 31; friends: 7 `GetFriendPersonaName`, 29 `ActivateGameOverlayToUser`; screenshots: 0 `WriteScreenshot`, 3 `HookScreenshots`. Read at the call sites, also those that keep the interface's function in a register (16 was missed so at first, and stopped the second run) |

After a yes the game is as offline: no achievements and no leaderboards. GOG also
[sells it](https://www.gog.com/en/game/volgarr_the_viking) as DRM-free; that build was not seen here.

## What it asked for

Four runs beside Steam, each past what stopped the one before:

1. **Two forms of a `switch`** that the lifter left open. Visual C++ compares `edi - 4` in another register and reads its
   index table by `edi`: what the compare says was lost on the way back. And where the source says a default never comes there
   is no compare; the table then goes up to its index table, which lies right behind it. The first stopped the game before
   its window (0x4cc636). Four of the exe's jumps are found so. The lifter asks for these forms only where its older rules
   have no answer. Of eleven other programs compared only Strife's code changes by them, by one jump.
2. **`RequestUserStats`** of Steam's SDK of 2015: a call that failed, as the 64-bit library answers it.
3. **DirectSound's `DuplicateSoundBuffer`**: one more buffer on the same bytes, for an effect that sounds twice at once
   (`tests/run.sh dsound3d` hears it).

Of its imports four have no answer: `CreatePen`, `IsDBCSLeadByteEx`, `__mb_cur_max` and `_iob`. No run was seen to need one;
the runs were not strict.

## Seen

| Measured on an RTX 5080 Laptop, Windows' Chrome, 800x600, the real clock, 2026-12-31 | |
|---|---|
| Speed | 59.6 and 60.0 frames a second over 28 s in the first steps and 26 s of fights in the first world |
| WebGPU errors, draws left out | none |
| From the page to the title | about 10 seconds |

By keys: the menu, its options and the table of controls; a chest opened, a lizard killed, two ledges climbed on spears thrown
into the wall, the roll into the first world, coins, a death, and the start again at the crystal.

**What is kept.** The game keeps its settings and its progress in the registry; no file was saved in these runs. By its code
(0x482560, 0x482de0) the progress is seven numbers, each written only once it is set, and read back at the start, where the
larger one counts. What each of them counts is not known. Seen: the first (`Volgarr`, 0) was written as the first world began,
and it was there after a restart. That start shows the title, as the first did. **Not seen:** that the game goes on from a
later world, since no run reached one. Other places in its code that write files were not followed.

A gamepad was not tried. In the loop over its buttons (0x4c8cb0) the lifter's older rules know one of a switch's 25 cases,
the first; the next one goes on in a function of its own (0x4c8db0), where all 25 are known. The table of controls names one's buttons, and `xinput1_3.dll` answers for the first gamepad.

## The plan

| # | Milestone | State |
|---|---|---|
| VV0 | The census (above) | done |
| VV1 | Its image, by `pisco build` from an installed folder | done, on one copy of the files |
| VV2 | It starts: its first frame | done, beside its owner's Steam |
| VV3 | The menu and the first level, in Chrome, with sound and a gamepad | under way: the menu and the first world's beginning, by keys. Its sound was recorded in a film and not compared; no gamepad |
| VV4 | Played by a person, its saves kept, its pictures against Wine's | after VV3 |

## Running it

```sh
target/release/pisco build recipes/volgarr-the-viking --input game="<...>/steamapps/common/Volgarr"
target/release/pisco open out/images/volgarr-the-viking   # beside a signed-in Steam that has the game; without one it ends with status 1
```

The question goes through `pisco`'s own server: a page from another server is always told no. Keys: the arrows, Z jumps (twice:
a spin), X strikes, S throws a spear, A rolls, Esc opens the menu.
