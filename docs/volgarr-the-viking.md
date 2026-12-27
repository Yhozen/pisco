# Volgarr the Viking (2026-12-25)

A 32-bit Windows action game of 2013 (Crazy Viking Studios), Steam's build. This page is its census and how far it
runs. The game's files, lifted code and logs stay outside the repository: this page holds names, counts, sizes and
hashes only.

Where it stands: **it builds, and has not been seen to start.** Its image is made by `pisco build` and every instruction of
its exe is lifted. At its start the game asks whether Steam lets it run, and PISCO passes that question to the Steam client
the person is signed in to. Where there is none, as on the machine this was done on, the answer is no and the game exits with
status 1 before it makes a window. It has not been run beside a Steam that says yes, so no picture of it has been seen.

## The files

| File | Bytes | sha256 |
|---|---|---|
| `Volgarr.exe` (linked 2022-09-21) | 2,584,576 | `88c08323744921d324d20d09ba50ff9b973ea56262dc6d0d3e41265069e631cb` |
| `SDL2.dll` (2015) | 1,043,456 | `5bb644b26da44222d289d82d7ad88e9137f6f88bc45523f14d69af3296b42dd9` |
| `steam_api.dll` (Valve's, 2015) | 191,168 | `3648e216ecf0c6a474b07e79d39394911bfb9b5c85a52c20886aec1e9709f82d` |
| `main.pak` | 172,870,382 | `586b961a5a33b3d17a974002d77387827baf088fd5b49dd5da3d44632ddc6d92` |

Steam has a build each for Windows, Linux and the Mac; these are the Windows one's files (depot 247241, whose size is
exactly their sum). On Linux and a Mac Steam installs the other two, so the recipe names that depot for Steam's console.
While one of those is installed, `pisco` finds its folder before the downloaded depot, and it has no `Volgarr.exe`: give the
depot's folder with `--input game=<path>` there.

The exe has four ordinary sections and no wrapper around its code. `main.pak` is a PopCap framework's archive: 1,079
files (568 PNG, 388 WAV, 94 maps, 20 Ogg Vorbis, 8 text, 1 XML), each byte XORed with 0xF7.

| | |
|---|---|
| Lifted | the exe and, as a DLL the game loads itself, `SDL2.dll`; no instruction of the exe's 450,271 distinct ones is refused. `steam_api.dll` is not run ([below](#steam)) |
| Imports | 496 of the two images, 17 not implemented ([below](#what-the-runtime-lacks)) |
| `app.wasm` | 15 MB; 3 and a half minutes on 4 cores the first time |
| Libraries | `opengl32`, `d3d9`, `dinput8` (for `dinput.dll`), `dsound`, `steam` |

What it draws with is not known from a run. The exe has three renderers, by its own texts and its imports: OpenGL 1.3
(`glBegin` and textures), Direct3D 9 and DirectDraw with Direct3D 7. It has two sound players: SDL 2 (`SDL_OpenAudio`,
`SDL_LoadWAV_RW`) and DirectSound, whose `dsound.dll` it loads at run time (0x4f613f). Gamepads it reads through SDL 2
(`SDL_Joystick...`, `SDL_Haptic...`), DirectInput and `xinput1_3.dll`.

## Steam

`WinMain` does this before anything of the game (0x51064e to 0x510673):

1. `SteamAPI_RestartAppIfNecessary(247240)`: true ends the program with status 1.
2. `SteamAPI_Init()`: false ends the program with status 1.

The library `steam` answers both, and answers nothing of its own: it asks the Steam client signed in on the same computer,
and only that client's yes is one ([research/steam.md](research/steam.md#a-game-that-asks-steam)). The recipe names the
app beside the sha256 of the game's files. With no Steam, strict, with no call unanswered on the way:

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
| Methods, by slot | user: 2 `GetSteamID`; statistics: 6 `GetAchievement`, 7 `SetAchievement`, 10 `StoreStats`, and the leaderboards' 22, 23, 25 and 28 to 31; friends: 7 `GetFriendPersonaName`, 29 `ActivateGameOverlayToUser`; screenshots: 0 `WriteScreenshot`, 3 `HookScreenshots`. Read at the call sites: one called another way may be missing, and would stop the run with its name |

After a yes the game is as offline: no achievements and no leaderboards. GOG also
[sells it](https://www.gog.com/en/game/volgarr_the_viking) as DRM-free; that build was not seen here.

## What the runtime lacks

Counted from the import tables, not met in a run. Once the game starts it will likely need the exe's:

| From | Not implemented |
|---|---|
| the exe, 9 | `DirectInputCreateEx`; `lstrcpynA`; user32's `CreateCursor`, `DestroyCursor`, `GetWindowInfo`, `OffsetRect`, `SendInput`, `SetCaretPos`, `wsprintfW` |
| `SDL2.dll`, 8 | gdi32's `CombineRgn`, `CreatePen`, `CreateRectRgn`, `GetTextExtentPoint32W`; `DrawTextW`, `IsDBCSLeadByteEx`, `__mb_cur_max`, `waveOutGetErrorTextW` |

The exe also asks OpenGL for functions at run time that `opengl32` does not have:

- `glActiveTexture` and `glMultiTexCoord2f`: the OpenGL renderer does not start without them (0x4a8d72: "Required OpenGL
  functions not available on this system!"). `opengl32` has both under their older names, with `ARB` at the end. This renderer
  waits for the OpenGL 2.1 of SteamWorld Dig's port (changelog 95), which brings them.
- `glGenFramebuffersEXT` and its kin.

A 32-bit app has no controller yet: XInput says none is connected, and DirectInput lists none. VV3's gamepad waits for that.

## The plan

| # | Milestone | State |
|---|---|---|
| VV0 | The census (above) | done |
| VV1 | Its image, by `pisco build` from an installed folder | done, on one copy of the files |
| VV2 | It starts: its first frame | waits for a run on a computer with a signed-in Steam that has the game ([above](#steam)), and likely for the functions the exe lacks |
| VV3 | The menu and the first level, in Chrome, with sound and a gamepad | after VV2 |
| VV4 | Played, its saves kept, its pictures against Wine's | after VV3 |

## Running it

```sh
target/release/pisco build recipes/volgarr-the-viking --input game="<...>/steamapps/common/Volgarr"
SW_STRICT=1 SW_CLOCK=16667 target/release/pisco run out/images/volgarr-the-viking   # without Steam: the lines above, and status 1
```
