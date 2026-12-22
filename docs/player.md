# The player: embedding it, and its messages

The player is the page that runs an app (`web/browser/`). Exported beside its images (`tools/web-export.mjs`,
[spec/image.md](spec/image.md#an-image-over-http)) it is `/play/<version>/?app=<app>`, and a page around it (the
store) puts it in a frame and talks to it with `postMessage`. This page is the contract between the two. It is
version 1 of the messages, and version 2 for a player given `state=` ([below](#the-apps-state-version-2)): version
1's messages and the state's. A message of a version the player does not speak is ignored (and said in the console).

```html
<iframe src="/play/0.2.0/?app=doom&embed=1&poster=/posters/doom.webp" allow="autoplay; fullscreen; gamepad"></iframe>
```

The frame must be of the same origin as the page around it (the player needs cross-origin isolation, and an app's
saves are kept in OPFS, which belongs to the origin), and the page around must be cross-origin isolated too (COOP
`same-origin`, COEP `require-corp`). The player sends its messages to its parent with that origin, and as a `pisco`
event on its own window (for a page that opens it in a window of its own); it takes messages from its parent only.

## Options (the query)

| Option | Means |
|---|---|
| `app=<name>` | the image `images/<name>/<the player's version>/` of the same tree |
| `image=<url>` | an image at that URL instead (a folder served by `tools/serve.mjs`, or an exported one) |
| `from=opfs` | with `app=`: the image kept in this origin's OPFS instead, `pisco-build/images/<name>/<the player's version>/` and its files in `pisco-build/files/sha256/` (the tree as exported; [building-in-the-page.md](building-in-the-page.md)). Not one file of it is fetched; an image not there ends with 125 |
| `embed=1` | only the screen, or for an app that prints, the terminal, filling the frame: no status line, no log |
| `poster=<url>` | a picture shown until the app's first frame |
| `autostart=1` | start at once. Without it the player waits for a click on its start button or a `start` message, and fetches nothing of the image before. `?image=` and `?wasm=` (the developer's page, as in 0.2.0) start at once unless `autostart=0` |
| `needs=webgpu` | the app draws (the catalogue knows it): if the browser has no WebGPU, the player says `unsupported` at once, before a click and before it fetches anything |
| `args=<words>` | the app's arguments, replacing the image's |
| `mute=1`, `volume=<0..1>` | the sound at the start |
| `state=<name>` | keep the app's state in a file in this browser ([below](#the-apps-state-version-2)); the player then speaks version 2 |
| `touch=<controls>` | experimental ([below](#touch)): the gamepad's controls to draw over the picture on a touchscreen, as the catalogue's `play` link gives them from the app's listing |
| `scale=<1..4>` | experimental ([rendering.md](rendering.md)): a Direct3D 9 or OpenGL app's frame drawn with that many texels a pixel each way, then averaged into the screen's pixels. The app sees the size it asked for. Other apps ignore it |
| `aniso=<2..16>` | experimental ([rendering.md](rendering.md#anisotropy)): anisotropic filtering of that degree wherever the app filters a texture linearly |
| `present=display` or `present=frame` | experimental ([rendering.md](rendering.md#the-frame-into-the-displays-pixels)): `display`, the canvas has the screen's own pixels and the frame is drawn into them by area (the default with `scale`); `frame`, the canvas has the frame's size and the page stretches it (the default without, as before) |

| `pipelines=wait`, `skip` or `<ms>` | experimental ([rendering.md](rendering.md#pipelines)): what a Direct3D 11 or 12 draw whose pipeline is not made yet does. `wait` (the default): the frame waits for it, the rest of the frame's pipelines asked for with it; `skip`: it is not drawn until its pipeline is there (the picture misses it meanwhile); `<ms>`: a frame waits only until that many milliseconds after the last frame, then skips. Without it, the image's recipe may set one (`[shaders] pipeline_wait`) |
| `foresight=0` | experimental ([rendering.md](rendering.md#pipelines)): no pipeline is guessed for a Direct3D 11 pixel shader when the app makes it (by default one is, in the background, so that the shader is compiled before its first draw) |
| `warmup=0` | a run as the first ([rendering.md](rendering.md#pipelines)): the pipelines of earlier runs (kept in this origin's OPFS) are not made at the start, the shaders translated in earlier runs (its Cache API) not read, and neither is kept |

The developer's options (`pace`, `hash`, `probe`, `capture`, `stats`, `without`, `SW_*`) are in the header of `web/browser/main.js`.

## What the player says

Every message is `{ player: 1, type, ... }`.

| `type` | Fields | When |
|---|---|---|
| `ready` | `version` (pisco's, or null for the developer's page), `app`, `embed` | the page has loaded (again, after `stop` and `restart`) |
| `state` | `state`, `bytes`, `total` | each change of state, and while it starts, at most ten times a second as bytes come |
| `first-frame` | `ms`; for an app that prints, `line` | its first picture (its first present), or its first line printed: `ms` from the start |
| `size` | `kind`: `screen` with `width`, `height`; `terminal` with `cols`, `rows` | the screen's size is known or changes |
| `sound` | `state` (`running`, `suspended`), `muted`, `volume` | the app opens its sound, and each change. `suspended`: the browser waits for a click or a key in the frame |
| `keyboard` | `captured`; `why` (`esc`, `page`) when it was given back | the app has the keyboard (the frame has the focus) or no longer has it |
| `save` | `name`, `bytes`, `where` (`opfs`: this browser, for this origin) | the app saved a file, and it is written |
| `save-failed` | `message` | a file the app saved is not kept: `message` is the line the player shows over the picture, in full screen too ("The last save could not be kept: the browser's storage is full."). Said once for failures in a row, and with `message` null when all of them are kept after all |
| `exit` | `code`, `ms` | the app ended by itself (any code) |
| `crash` | `code`, `line`, `report`, `ms` | the host ended it: 120, a fault (an instruction not lifted, an import not there); 123, the module trapped or threw; 125, it could not start (no image, a module that does not compile). `line` is what went wrong in one line; `report` is text to copy into an issue (the version, the app, the browser, the GPU, the last lines printed) |
| `unsupported` | `what` (`isolation`, `webgpu`, `jspi`), `message` | the browser lacks what the app needs (below) |

`state` is one of:

| `state` | Means |
|---|---|
| `idle` | waiting for a start; nothing of the image fetched |
| `checking` | what the app needs is checked: for an image, its three documents (`index.json`, the manifest, the config: a few kB) are fetched |
| `fetching` | its drive's index and its modules |
| `compiling` | the browser compiles its code |
| `starting` | its threads start; the files it reads come now (Doom's WAD) |
| `running` | after its first frame |
| `ended`, `crashed`, `unsupported` | after `exit`, `crash`, `unsupported` |

`bytes` counts what the page and its workers have read, uncompressed: the documents, the modules, and every file
the app reads (a worker's synchronous request, which a page around cannot see: Doom's 28.8 MB WAD). `total` is the
most it can read: the modules and every file of its drive (null until the drive's index is read, and for an image
without `drive.json`). An app may read less than `total` (cowsay reads a few of perl's 2,300 files), and `bytes`
keeps growing after `running` if it reads more later.

### What the browser lacks, before anything is fetched

`isolation` (no shared memory: the page was served without COOP and COEP) is said at once. `webgpu` is said at once
when the page around passed `needs=webgpu`; otherwise on start, once the config is read, if the app draws: only the
three documents are fetched, never the modules or the files. An app draws unless it is a Linux app or the machine's
(`os` `linux`, `microvm`: they print; an Android app on the machine, `base/android-x64`, draws) or a Windows
program without `run.display` (a console program, hello32); the Atari's and the PS5's apps draw with no `display`
of their own. `jspi` (WebAssembly's JS
promise integration, for a machine's app: `base/microvm-x64`) likewise.

## What the player takes

Every message is `{ player: 1, type, ... }`, from the parent frame of the same origin.

| `type` | Fields | Does |
|---|---|---|
| `start` | `args` (optional: words, or a string) | starts the app, as its start button does |
| `stop` | | ends the app, what it saved written first, and loads the page again: `ready`, then `idle` |
| `restart` | `args` (optional) | the same, then starts again |
| `args` | `args` | the arguments for the next start or restart |
| `release-keyboard` | | gives the keyboard back (and the pointer, and leaves full screen): `keyboard` with `why: page` |
| `mute` | `muted` (default true) | mutes or unmutes the app's sound |
| `volume` | `volume`, 0 to 1 | sets its volume |

`stop` and `restart` load the frame again rather than tearing the app down in place: every worker, and the GPU's
work, ends with the page.

## The keyboard

The app has the keyboard while its frame has the focus: a click in the frame gives it, and the player says
`keyboard` `captured: true`. One rule for Esc:

- **A short Esc is the app's.** It reaches the app as a key. Under pointer lock (a Windows app's mouse) the browser
  takes the first Esc to leave the lock, and the player passes it on to the app as its Esc key.
- **Esc held for a second gives the keyboard back**: the player leaves pointer lock and full screen, gives up the
  focus, and says `keyboard` `captured: false, why: esc`. The page around should then put the focus on its own
  controls.
- **In full screen**, a browser leaves full screen on a short Esc unless the page locks the keyboard
  (`navigator.keyboard.lock(['Escape'])`, Chrome and Edge). The player does that when it is the top page. A frame
  cannot (Chrome allows it to the top page only), so the page around, when it puts the player in full screen, calls
  `navigator.keyboard.lock(['Escape'])` itself, and `unlock()` when it leaves. Chrome then leaves full screen when
  Esc is held for two seconds, after the player's one.

## Touch

**Experimental: the option and what is drawn may change in any pull request.** It is not part of version 1 of the
messages, and the player says nothing of it to the page around.

`touch=left-stick:Move,right-stick:Turn,b:Fire,a:Use,x:Run,menu:Menu` names the controls of a gamepad the app uses,
each with the word to draw on it (a control, a colon, its label; commas between them). They are the listing's
`[touch]` ([spec/catalogue.md](spec/catalogue.md#touch)); the catalogue's `play` link carries them.

- The player draws them over the picture when the device's pointer is a finger (`any-pointer: coarse`), or from the
  first touch on a device that did not say so. With a mouse only, nothing is drawn.
- What is touched is the app's first gamepad, in the standard mapping: the runtime reads it as it reads a real one
  (the input block, [spec/host.md](spec/host.md)). An app that takes no gamepad gets nothing from it.
- A real gamepad, when one is connected, takes its place, and the controls are hidden.
- Each control follows one finger, so two thumbs can hold a stick and a button at once.
- The code is `web/browser/touch.js`, loaded only when the option is there.

Beside it, for a phone's browser: the app's memory may be at most what the browser will set aside (4 GiB, then 2,
1 and 0.5 GiB are tried; the player says in its console which it got), and sound starts when a finger is lifted,
not when it lands (a browser counts that as the click).

## Sound

A browser starts sound only after a click or a key. The click on the page around counts for the frame when the frame
has `allow="autoplay"` (checked in headless Chrome: the click on the page around, then `sound` `state: running`).
Otherwise the player's sound starts at the first click or key in the frame, and says `sound` `state: suspended`
until then.

## The app's state (version 2)

With `state=<name>` (or `state=1`: the app's own name) the player keeps the app's state in one file in OPFS,
`pisco-<name>.db`: an AgentFS database, as `SW_STATE` keeps one in Node
([linux.md](linux.md#what-it-took-k15-the-machines-state-in-a-file-node)). A machine's app (`base/microvm-x64`)
keeps its snapshots there and goes on from the last one when the page loads again; any other app keeps its saves
there (`/saves/<app>/`) instead of the OPFS folder. Without `state=` the player loads nothing of it (checked by
`tests/player.mjs`). The player's code for it (`web/browser/state.js`) needs AgentFS and Turso's wasm build, one
module of 16 MB (`npm/agentfs-browser.js` beside `browser/`: `tools/setup-agentfs.sh page`, then
`tools/web-export.mjs --state`, or `tools/serve.mjs`, which serves `out/npm` at `/npm/`). Where it is not served
(`pisco serve`), the player says `no-state` and runs the app without a state file.

More options, for a machine: `fresh=1` (it boots, whatever the file holds), `at=<id>` (it goes on from that
snapshot), `autosave=<seconds>` (a snapshot that often, the newest `autosave_keep=<n>`, 30, kept),
`snapshot_on=<text>` (a snapshot when the console prints it). `fresh` and `at` are taken once: the player drops
them from its address, so that a reload goes on from the last snapshot.

With `state=` every message the player says is `{ player: 2, type, ... }`, and it takes messages of version 1 and 2.
It says, besides version 1's:

| `type` | Fields | When |
|---|---|---|
| `snapshot` | `id`, `chunks` (the memory's chunks copied), `ms` (how long the machine waited), `auto` | a snapshot is written in the file |
| `restored` | `id`, `ms` (from reading the file to the CPU going on) | the machine went on from a snapshot |
| `snapshots` | `head` (the last snapshot), `list`: each `id`, `parent`, `created`, `host`, `auto` | asked |
| `no-state` | `why`; `asked`, when it answers a message | there is no state file in this run (no bundle served, a machine built before snapshots, a file of another image), or what was asked does not apply (an app that is not a machine has no snapshots) |

`save` says `where: 'state'` for a save kept in the file.

It takes, besides version 1's (each `{ player: 2, type, ... }`):

| `type` | Fields | Does |
|---|---|---|
| `snapshot` | | asks the machine for a snapshot: it is taken at the next point it can be (a few ms), and said as `snapshot` |
| `snapshots` | | says `snapshots` |
| `restore` | `id` (optional) | loads the page again, going on from that snapshot (`at=<id>`); without `id`, booting afresh (`fresh=1`). What was saved is written first |

## The network

A machine's app that may have a network (`permissions.network` in its config) gets one when the page is asked
for it, `&SW_NET=1`, as `pisco run` gives one only with `SW_NET=1`. A page cannot open TCP connections, so the
guest's frames go into the same user-mode network stack as in Node (unkernel's, `web/net-ring.mjs`) on the page's
thread, and its connections and lookups go to the server the page came from (`web/net-ws.mjs`), which makes them
from its computer:

| Path | Is |
|---|---|
| `/net/tcp?host=<a.b.c.d>&port=<n>` | a WebSocket a connection: the server sends `open` once connected, then what it reads (binary), `end` when the other side has no more to send; the page sends what to write (binary), `end`, `pause` and `resume` (the guest's window full, then with room). A close of either closes the connection |
| `/net/lookup?name=<name>` | the name's IPv4 addresses as a JSON list; `404` when there is no such name |

`tools/serve.mjs` (`tools/net-relay.mjs`, its connections through `SW_NET_SOCKS` when given) and `pisco serve` /
`pisco open` (crates/pisco/src/relay.rs) are such servers, on `127.0.0.1` only. They take a WebSocket only from a
page of their own origin, which a browser always says: another site's page could otherwise reach this computer's
network through a page's visitor. No server on the web relays (the hosted player has no network).

## Checked by

`tests/relay.mjs` (`tests/run.sh relay`): both servers' relays, to a TCP echo server and back, another origin
refused, names looked up. `tests/player.mjs` (in `tests/run.sh web`): a page around the player (`tests/player/index.html`) drives it in
headless Chrome through every state, and checks each message: without WebGPU (`unsupported`, and nothing of the
image fetched), Doom from the click on the page around to its first picture, the keyboard, the sound, `stop`, Doom
started again and quit from its menu (`exit` 0), a program's arguments, its exit and `restart`, a save and a crash
(an image made by the test whose module saves a file, then traps), an app that is not there; that none of it
fetched anything of the state, and `state=1` where the bundle is not served (`no-state`, the app runs as without).
With `STATE_IMAGE=<a machine's image>` (and `STATE_MORE`, more options for it), a snapshot asked, listed and gone on
from in the page loaded again. Not checked there:
`isolation` (the test's server always sends the headers), full screen and the keyboard lock (headless Chrome), a
gamepad.

The picture's options (`scale`, `aniso`, `present`) are checked by `tests/gfx/picture.sh` (`tests/run.sh picture`), on a
Direct3D 9 program of our own ([rendering.md](rendering.md#checked-by)).

Touch is checked by `tests/gfx/doomtouch-chrome.mjs` (in `tests/run.sh doominput`): Doom with its listing's controls
on a phone's screen in headless Chrome (844 by 390, touch emulation), touched with DevTools touch events, and what
the game did read from its `-probe` lines: one press of Fire is one shot, Fire held fires until the finger lifts, the
left stick moves, the right stick turns, a stick and Fire with two fingers do both, a gamepad that connects takes
the controls' place and they come back when it goes, and a pointer that never ends is replaced by the next press.

By hand, once (2026-12-05): an iPhone on iOS 26.7 in Chrome for iOS (WebKit), from a tree `tools/web-export.mjs`
wrote. Doom ran at 57 to 59 frames a second with sound, the memory's 4 GiB maximum was accepted, and iOS cancelled
3 of 73 touches. Not checked: an Android phone, Safari itself, an older iPhone.

Known: when the page is hidden (another tab, another app) the browser takes the GPU device away (on that iPhone,
about 11 s later) and the picture stops. The player logs `gpu: device lost` and says nothing else yet.
