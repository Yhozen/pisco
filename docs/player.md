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
| `embed=1` | only the screen, or for an app that prints, the terminal, filling the frame: no status line, no log |
| `poster=<url>` | a picture shown until the app's first frame |
| `autostart=1` | start at once. Without it the player waits for a click on its start button or a `start` message, and fetches nothing of the image before. `?image=` and `?wasm=` (the developer's page, as in 0.2.0) start at once unless `autostart=0` |
| `needs=webgpu` | the app draws (the catalogue knows it): if the browser has no WebGPU, the player says `unsupported` at once, before a click and before it fetches anything |
| `args=<words>` | the app's arguments, replacing the image's |
| `mute=1`, `volume=<0..1>` | the sound at the start |
| `state=<name>` | keep the app's state in a file in this browser ([below](#the-apps-state-version-2)); the player then speaks version 2 |

The developer's options (`pace`, `hash`, `probe`, `capture`, `SW_*`) are in the header of `web/browser/main.js`.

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
(`os` `linux`, `microvm`: they print) or a Windows program without `run.display` (a console program, hello32); the
Atari's and the PS5's apps draw with no `display` of their own. `jspi` (WebAssembly's JS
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

## Checked by

`tests/player.mjs` (in `tests/run.sh web`): a page around the player (`tests/player/index.html`) drives it in
headless Chrome through every state, and checks each message: without WebGPU (`unsupported`, and nothing of the
image fetched), Doom from the click on the page around to its first picture, the keyboard, the sound, `stop`, Doom
started again and quit from its menu (`exit` 0), a program's arguments, its exit and `restart`, a save and a crash
(an image made by the test whose module saves a file, then traps), an app that is not there; that none of it
fetched anything of the state, and `state=1` where the bundle is not served (`no-state`, the app runs as without).
With `STATE_IMAGE=<a machine's image>` (and `STATE_MORE`, more options for it), a snapshot asked, listed and gone on
from in the page loaded again. Not checked there:
`isolation` (the test's server always sends the headers), full screen and the keyboard lock (headless Chrome), a
gamepad.
