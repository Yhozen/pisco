# Hammerwatch (2026-12-25)

Hammerwatch (Crackshell, 2013) is a hack and slash game seen from above. Its Steam version is a .NET Framework 4 program: the
game, its engine (TiltedEngine) and the libraries beside it are IL, with SDL2, OpenGL and FMOD 5 called by P/Invoke. It is the
first app of `base/dotnet:1` ([dotnet.md](dotnet.md)).

**It starts, shows its menus, and its first floor plays**: in Node by a scripted session, and in Chrome, steered by hand.
It has not been tried on a real GPU, nor beside the game on Windows.

## Play it

Zip the game's folder of your own Steam copy, so that `Hammerwatch.exe`, `assets.bin` and `levels` are at the zip's top. The recipe
is pinned to one zip by its sha256.

```sh
cargo build --release -p pisco
target/release/pisco build recipes/hammerwatch --input game=<hammerwatch.zip>
target/release/pisco open out/images/hammerwatch
```

The first start loads for about 20 seconds, then asks for a name. Move with W A S D, attack with the arrow keys; the
rest is in the game's options. The window is the game's own 800x600 until its options say another size.

## What was measured

By `recipes/hammerwatch/sessions/first-floor.json`, in Node on 4 cores, on the virtual clock (2026-12-25): the name,
the main menu, Single, Castle Hammerwatch with the paladin, right over the bridge, four swings of the sword, on to the
right, the pause menu.

| What | Value |
|---|---|
| The session | 1,046 frames, 218,939 draws, the same at each of its 8 checkpoints on every run; about 49 s |
| To the first screen | about 20 s, nearly all of it in Mono's interpreter |
| A level's load | 8 to 11 s |
| A frame in play | 21 ms, with a null GPU: a little under 50 frames a second at best |
| Sound | 22.7 s recorded, no silent second; nobody has listened to it |
| Chrome, on SwiftShader (no GPU) | 0.7 frames a second at 800x600; the GPU process took 184 % of a core, the app 5 % |

`tests/run.sh hammerwatch` runs the session when the zip is there (`HAMMERWATCH_ZIP`).

## What does not work, or was not tried

- **Multiplayer and the check for a new version** need the network, which the runtime has not. The check fails quietly.
- **Steam**: the game runs as without it: no achievements, no workshop ([dotnet.md](dotnet.md#steam)).
- **Not tried**: a gamepad, full screen, saving and loading a game, the second campaign, the bosses and later floors, the
  level editor.

## Next

1. Played by hand on a real GPU, its frame rate measured there.
2. Mono's ahead-of-time compiler, for the load and the frame ([dotnet.md](dotnet.md#speed)).
3. An oracle: the game's calls to SDL2, OpenGL and FMOD under Wine with Mono, against ours.
