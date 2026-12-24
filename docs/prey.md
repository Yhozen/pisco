# Prey, the retail Windows game (2026-12-21)

The Windows CD release of Prey (Human Head Studios, 2006) with the official 1.4 update, on `base/windows-x86:1`.
[The demo](prey-demo.md) came first and its page says how the engine runs here: the census, the oracle, OpenGL. This
page has what is different: the full game's executable, its thirteen packs and its own game DLL, lifted again.

## Build

Install the CD release, then `SetupPreyPt1.4.exe`, the official 1.4 update. The recipe takes the installed folder:

```sh
target/release/pisco build recipes/prey --input game=/path/to/Prey --out out/images/prey
target/release/pisco run out/images/prey
target/release/pisco open out/images/prey
```

- `input.files` selects `prey.exe` and the packs: `base/game00.pk4` to `game03.pk4`, `pak000.pk4` to `pak006.pk4`,
  `pak020.pk4` and `pak040.pk4`. Nothing else of the folder is hashed, copied or read: keys, saves, settings, logs
  and PunkBuster stay out. The recipe pins the digest of the selection.
- A `cab` step takes `gamex86.dll` out of `game03.pk4`, the copy the engine loads.
- `prey.exe` is 6,275,072 bytes, sha256 `0de3c58a82b6b1ef9c04160dcdf68a763345a0b8c12a88a11bb4b8783c278711`. Another
  edition needs a selection and a digest of its own.
- The first build takes 32 minutes on 4 cores: 39,758 functions, 2,173,828 instructions, 42 of them not lifted (none
  reached so far). The image is 1.7 GB, nearly all of it the packs.

Not done: a recipe that reads the CD's image and applies the update itself.

## The key

The 1.4 update removes the disc check; the game still asks for its key. The recipe gives none and leaves the game's
own check as it is: the key goes in the game's dialog, and the engine writes it to `base/preykey`, kept with the
app's saves and apart from the image ([Windows](spec/platforms/windows.md#what-is-kept)).

## Progress

- **In Node**, strict, on the virtual clock, the `start` session reaches the game key dialog over the menu, with no key
  and every record consistent (`tests/run.sh prey`, `PREY_DIR` the installed folder). With a key in the saves folder
  and the host's clock, New Game and Normal load `game/roadhouse` ("Map Loaded Successfully", 1,057 entities), and
  the level runs, every record consistent.
- **In Chrome**: played by hand on a Mac (Metal) from the Roadhouse into the Sphere's first levels, saving and loading;
  no fault seen. On SwiftShader the menu and the key dialog draw; the level is too slow to play there, so its picture
  is checked from one frame's GPU records (below).
- **Against Wine**: the first view of `game/roadhouse`, the mirror in the washroom. Our frame is captured in Node
  (`SW_GPU_CAPTURE`) and replayed in Chrome on SwiftShader (658 draws, no WebGPU error); Wine 11.22's is a screenshot of
  the same installed folder, 1024x768, at the same settings. Outside the mirror, where the player's reflection moves,
  the two are 1.1 of 255 apart on average: 92 % of the values within 2, and 0.5 % more than 8 apart, at the edges of
  the tiles and of the mirror's clips.
- **The textures' quality.** That comparison found the plaster on the wall smooth where Wine's had its cracks. The
  engine asks Windows Management how much memory the video adapter has, once, at its first start; with no answer it
  took 64 MB, its lowest quality, and textures cut to 128 texels. The runtime now answers 1 GiB
  ([spec](spec/base.md#the-video-memory-a-windows-program-sees)) and the engine takes its high quality: the GPU's
  records of that frame, textures included, are 153 MiB where they were 81. The page downloads no more for it: to reach
  the level the game reads 369 pieces of 1 MiB, and 370 at the lowest quality. Settings already saved are left as they
  are: the game's Options change them.
- **The television in the bar** stopped the game for a second or more when it was used, on a page served from another
  machine. It is a film inside a pack (`video/picnic.roq`, 9.7 MB, 100 s), read 64 KB at a time while it plays, and
  each new piece of 1 MiB was a request that the game's thread waited for. The page now reads such a file ahead
  ([images.md](images.md#large-apps)).
- **What the engine asked that the demo's does not**: three functions of Windows Sockets by wsock32's ordinals,
  `getservbyname` (55), `getservbyport` (56) and `WSASetLastError` (112). There is no services database here, so no
  entry: `WSANO_DATA`, as Wine answers (`tests/run.sh win32api`).

Next: a later level against Wine's, with lights that move; the sound, listened to only by hand so far. The engine's
console once said "idPacketServer::PacketServerInterrupt: bad wait return" in Chrome, and the game went on: not looked
into.
