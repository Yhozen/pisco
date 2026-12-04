<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# The store: journeys, map, and what it asks of the engineering (2026-12-04)

PISCO's claim is "run anything, anywhere". Today proving it takes a terminal, a release and a recipe. The store
proves it in one click: an app runs in the tab, or is one click away, on the first screen. The mocks are in
[store/](store/README.md), with real PISCO 0.2.0 apps running in them. What was looked at first is in
[inspiration.md](inspiration.md).

It is one interface in two places. **On the web** it is the catalogue, and the apps that run from a link. **On a
person's computer** the same pages are served by PISCO, with a library of what they built. A small mark in the
toolbar says which one you are in ("On the web", "On this computer"); everything else is the same.

## Who it is for

Someone who wants to play an old game, or run an old program again, or show one to a friend with a link. They do
not know what WebAssembly, a recipe, a base or sha256 is, and never need to. The words they meet: *app, play, run,
your file, build*. Machines are named as a person names them: "Xbox Series", "Windows, 32-bit", "Atari 2600".

## Principles

1. **The running program is the picture.** The home page's first screen is a stage with a real app on it, and a
   play button. Doom's frame and the three Linux programs' output are ours, so they are shown. A game we do not
   build from our own sources gets a title card: its name set in type on the colour of its machine, never its art.
2. **A click costs what it says.** Nothing is fetched before the click, and the button says what the click
   fetches and how soon the first picture came when we measured it ("31 MB · first picture 1.6 s after the
   click, here").
3. **Three kinds, said without jargon.** Every app is *Runs here* (we build it from its source and publish it),
   *Free download* (from its maker's own site, built on your computer), or *Your copy* (you give PISCO the file).
   The mark is a dot: filled, half, empty.
4. **How far it is checked, at a glance.** Three bars, as a signal: *Plays*, *Starts*, *Builds*, each with one
   sentence in Steam Deck's voice, and what it was checked against (Wine, Linux, Stella, QEMU). "Not checked" is
   not in the store.
5. **Files are said once, plainly, where they matter.** "We never host a game, and a file you give PISCO never
   leaves your computer." It is on the home page, on the file check, and in each app's "What it can do". The
   fingerprint is shown to whoever looks; it is never the first thing.
6. **Programs are first-class.** fastfetch, neofetch and cowsay sit beside the games, under "Programs", with their
   real output as their picture, a terminal as their player, and "Run" where a game says "Play". The cow says what
   you type.
7. **Never frightening.** A build names each step in a person's words, says how long each took and how long is
   left, and says before it starts that stopping is safe. The 408 s of compiling that `pisco` spends in silence
   today has a bar, piece by piece.
8. **The keyboard is lent, not taken.** Clicking a game gives it the keyboard and says so in the player's bar.
   Holding Esc for a second gives it back (a short Esc is the game's), as Chrome says it in full screen with
   Keyboard Lock.

## The map

```
On the web (rung 1, nothing installed)                On this computer (rung 2, served by PISCO)
  /                Home: the stage, apps, the machines      /library        Your library: apps, building, saves, space used
  /apps            Catalogue: kind, games or programs,      /build?app=     A build, step by step
                   machine, search (/)                      (and every page of the web, with "On this computer")
  /app?app=        An app's page, by its kind
  /check           Do you have the file?
  /get             PISCO on your computer
  /build?where=web Building in the tab (rung 3, an experiment)
```

## The journeys

### Rung 1: nothing installed

1. **A link from a friend** (`/app?app=doom`). The app's page: the stage with Doom's frame and a play button; to
   the right, what the click costs (31 MB, 1.6 s) and "Copy the link to share". The keyboard and the controls are
   below.
2. **Play.** The stage names three steps as they happen: *Getting Doom* (31 MB), *Preparing its code for this
   computer*, *Starting the game*. Then the program fades in over its picture. Measured in the mock, with the
   real page: the first picture 1.1 to 1.9 s after the click (4 runs, idle CPU).
3. **Running.** The bar keeps out of the way: running, the time to the first picture, who has the keyboard,
   start again, full screen, stop. A save is a short note ("Saved. Doom's save is kept in this browser.").
4. **It ends, or crashes.** Ended: how long it ran, the same button to play again, Share. Crashed: one line of
   what happened, "Start again", "Copy the report". No stack on the surface.
5. **The browser lacks something.** No WebGPU: one sentence on what to do (which browsers have it), and a
   recording of Doom instead, said to be one. A program that prints shows what it printed when we ran it.
6. **Browsing.** `/apps`: three groups by kind, filters for games or programs and for the machine, search with `/`.
   Test programs are folded away at the end. Apps that run but have no recipe for everyone yet (Daggerfall, the
   PS5 demo) say so under their card.
7. **"Do you have the file?"** `/check`: drop anything anywhere on the page. A fingerprint is computed in the tab
   (sha256, with a bar) and matched against what the recipes name. Three answers: *This is Tag: The Power of Paint,
   2008*, and what happens next; *This looks like Tag's file, but it is not the same file*, and where to get the
   right one; *PISCO does not know this file yet*, and "Ask for it" (a GitHub issue with the name, size and
   fingerprint; never the file).

### Rung 2: one install, no terminal

1. **From the web.** An app that needs building says so on its page: "Free from DigiPen · 58 MB · ~12 min", and
   "Get Tag with PISCO". That leads to `/get?app=tag`: "To get Tag, install PISCO first."
2. **Get PISCO** (`/get`). On a Mac, one download (proposed: an app; today it is a command) and "Open it". The
   line that works today is beside it, with a copy button. "One folder: ~/.pisco. Removing it removes it all."
3. **Your library** (`/library`, served by PISCO from the computer). Games and programs, each with Play; the
   build in progress with its bar; the space used, by what (apps 182 MB, the compiler 633 MB, its cache 224 MB,
   your installers 82 MB: measured). Drop an installer on it to build.
4. **Building** (`/build?app=narbacular-drop`). The steps of a real install from nothing: getting the compiler
   (once, 192 MB, 7.3 s), downloading from DigiPen (27 MB, 0.3 s), checking it (0.4 s), unpacking (2.7 s),
   reading its code (2.9 s), compiling (408.5 s, 16 pieces), adding the Windows it expects (7.7 s), putting it
   together (0.5 s): 430.7 s on 4 cores shared with a browser. A tool missing (cabextract, which stopped Tag's
   first build here) is a step that waits and says how to get it, with the download kept.
5. **The result.** "Narbacular Drop is ready", Play, and the command for a terminal.

### Rung 3: nothing installed, your own file

The same build page in the tab (`/build?where=web`), with what would change beside it: nothing to install;
a compiler for the tab (an estimate, ~60 MB) kept by the browser; building takes longer and the tab must stay
open (an estimate: 2.5× the native compile, ~17 min); the app is kept in this browser only. The numbers in amber
are estimates the experiment would replace. This is so the owner can judge what the experiment would buy.

## The direction

Three were drawn as real screens, the home page and an app page each, from the same markup
([screenshots](store/shots/directions/)):

- **A, Index** (chosen). Paper and ink; the system's sans for the interface, its serif for an app's name (New
  York on a Mac), its mono for what was measured. One accent, the power light, only for "play" and "running".
  The stage is always dark, as a screen is.
- **B, Phosphor.** A terminal: dark only, monospace everywhere, amber. Honest to the project, but it reads as a
  developer's tool, which is the problem the store exists to solve. Title cards all look alike.
- **C, Cabinet.** Cartridges on a shelf: thick outlines, the machine's colour on every card, heavy type. Friendly,
  and close to the launchers people know. It wants box art to carry it, and we have none to show for most apps.

A, because it lets the content carry the page: a running program and measured facts. It needs no box art: a
title card in type looks intended, not missing. It reads as calm and trustworthy to someone who is not a
developer, and it carries over to the library on a person's computer without change.

## Components

Each is named as in `store.js` and `store.css`. The state is styled through the Effect UI kit's data attributes,
so a port keeps the CSS: **SiteBar** (Toolbar), **TabBar**, **Button** (`data-disabled`), **SystemDot**,
**KindBadge**, **LevelMeter** (Meter), **Poster** (frame, text, title card; a stand-in frame variant),
**AppCard**, **Stage** with **Player** (its states, below), **Tabs** (`data-active`), **ToggleGroup** and chips
(`data-pressed`), **Search** (Autocomplete's input), **FileDrop** (`data-drag-over`, a trigger button for the
keyboard), **Progress** (`data-progressing`, `data-complete`, `data-indeterminate`), **BuildStep**, **Facts**,
**Command**, **Promise**, **Collapsible** (`details`), **Dialog**, **Toast** (`data-ending-style`). Colours,
type, space and motion are custom properties in `tokens.css`.

## Motion

Per Emil Kowalski's and Apple's rules: strong ease-out (`cubic-bezier(0.23, 1, 0.32, 1)`) for what arrives,
nothing over 300 ms but toasts (Sonner's 400 ms `ease`), nothing on a keyboard action, hover gated to fine
pointers, `@starting-style` for entrances, and reduced motion, transparency and contrast honoured in
`tokens.css`. An audit of the mocks, after the fixes made while drawing them:

| Before | After | Why |
|---|---|---|
| The program swapped in over its poster at once | `opacity` 200 ms ease-out, the poster hidden after | A hard cut from picture to running program reads as a glitch; a fade keeps it the same object |
| Tabs on the stage could animate on arrow keys | No animation on a keyboard action; the switch is instant | Keyboard actions are repeated and must feel direct |
| Card lift on hover everywhere | `translateY(-2px)` only under `(hover: hover) and (pointer: fine)` | Touch screens fire hover on tap |
| Spinner and pulsing dots keep moving | Stopped under `prefers-reduced-motion` (the bar becomes a still, half-tone line) | Motion that loops is the first thing to go |
| Progress indicator animates `width` | Kept: the kit sets `width` inline, and the bar is 4 px tall | Noted, not changed: a port could use `scaleX` |

Not changed, and to judge on a real device: the 200 ms fade on a slow GPU, and the full-screen hint's timing.

## The player's states

Idle; the browser lacks something; a recording; fetching; preparing its code; starting; running; full screen; a
save was kept; it ended; it crashed. For a program: idle with its recorded output, running in a terminal, and
the output we recorded when it cannot run. All are on one sheet: [store/player.html](store/player.html).

## What the mocks ask of the engineering

### What the catalogue's `index.json` does not have

`index.json` today has, per app: `name`, `display_name`, `version`, `platform`, `needs`, `level`, each input's
`sha256`, `url`, `size` and `where`, and `install`. The screens also need:

| Field | For | Notes |
|---|---|---|
| `type`: game, program or test | the catalogue's groups, "Play" or "Run" | the hellos are tests |
| `title` and `subtitle`, apart | every card | `display_name` mixes them: "Doom (doomgeneric with Freedoom)", "Montezuma's Revenge (Atari 2600)" |
| `year`, `maker`, `publisher` | cards, "Free from DigiPen" | |
| `blurb` (one line), `about` (two short paragraphs) | cards, app page | in a person's words |
| `where`, for a person, and the page to get it from | "Your copy", the file check | today's `where` is for developers: "the demo's download, mohaaspdemo.zip (docs/mohaa.md)" |
| `poster` | every card | a frame from our own run for apps of our own sources; for a program, its output. `publish.yml` already runs each image once and checks what it prints: keep that output |
| `recording` (video with sound, or output text) | the player without WebGPU | `tools/serve.mjs --capture` makes it; 20 s of Doom with its sound is 1.6 MB at 640×400 (drawn at about 19 frames a second on SwiftShader) |
| `controls`, `inputs` (keyboard, mouse, gamepad) | the app page, the player | |
| `saves` | the app page, the player's note | where they go, in the tab and on the computer |
| `needs_gpu` | the player's check before fetching | derivable from the config's `run.display` |
| `download`: bytes the page fetches, and compressed | the play button | Doom's image is 31.3 MB; the page fetched 31.3 MB, 11 MB if gzip-compressed (the WAD 28.8 → 10.4 MB, the module 1.85 → 0.58 MB) |
| `installed_size`, `build_seconds` on a named machine | "Free download · 58 MB · ~6 min" | Narbacular Drop: 51.6 MB, 430.7 s; Tag: 113.8 MB, 705 s (4 cores, shared) |
| `first_frame_seconds`, measured per release | the play button | Doom 1.1 to 1.9 s; done: fastfetch 1.6 to 2.0 s, cowsay 3.7 s, neofetch 8.2 s (Chrome 158, 4 cores, SwiftShader, served from the same machine) |
| `licences`: each part's SPDX, and its sources | "Where it comes from" | today in `THIRD_PARTY.md` and the docs |
| `level` apart from its note, the oracle, and the date | "How far it is checked" | `level` today is "plays (into level 2)" |
| `history`: dated entries | the app page | release added, level changes |
| Daggerfall, the PS5 demo, Stockfish | the catalogue | they run, but have no recipe in the catalogue |

### What the player must tell the page around it, and take from it

The mocks embed `web/browser/index.html` of pisco 0.2.0 in an iframe, and read its console and its text to know
its state, which only works on the same origin. The player should say it with `postMessage`:

- **Out:** `state` (`checking`, `fetching` with bytes and total, `compiling`, `starting`, `running`), `first-frame`
  (ms; for a program, its first line), `exit` (code, ms run), `crash` (code, the last line, a report to copy),
  `save` (name, bytes, where), `keyboard` (captured or released), `unsupported` (`webgpu`, `isolation`, ...),
  and the screen's size.
- **In:** `stop`, `restart`, `release-keyboard`, `args` (the cow's words), mute and volume.
- **An embed mode** (`&embed=1`): only the screen or the terminal, filling the frame; no status line, no log.
  The mocks inject CSS into the frame to get this.
- **Check before fetching.** Today the page fetches the image, then says "no WebGPU device" when the app first
  draws. It should say so before fetching 31 MB.
- **Bytes read by workers count.** Doom's 28.8 MB WAD is read by a worker's synchronous request, which the page
  around it cannot see; the `fetching` total must include it.
- **The keyboard.** Holding Esc for ~1 s releases it (the mock does this from outside the frame). In full screen,
  `navigator.keyboard.lock()` so a short Esc reaches the game. A Windows app's Esc today both leaves pointer lock
  and is sent to the game: one rule for both.
- **Sound.** The click is on the page around the player; the frame needs `allow="autoplay"`, or the player's own
  first click must resume its AudioContext.
- **Serving.** `tools/serve.mjs` sends `.css`, `.png` and `.mp4` as `application/octet-stream` and does no ranges,
  so the mocks have a small server of their own (`store/serve.mjs`). It should also compress (Doom: 31 → 11 MB).

### What `pisco` must do for rung 2

- **`pisco open` with no app**: serve the store and the library from this computer.
- **One port, always.** `pisco open` takes a free port each time, and the page keeps saves in OPFS, which belongs
  to an origin, port included: a save made in one session is not found in the next. A fixed port (or a host name)
  for the local store.
- **Progress a page can read**: `pisco install --json`, one event per step and one per compiled file. Today the
  408 s of compiling print nothing.
- **No tool left to the person.** cabextract has no binary from its publisher, and Tag's first build here stopped
  for it. Ship one for each machine, as innoextract is.
- **No terminal.** A Mac app that starts `pisco open` and opens the browser; no Node to install (the Bun host, or a
  native host).
- **From the web to the computer.** A link that hands an app to a local PISCO (`pisco://install/tag`), or a page
  that finds the local store. Chrome's Private Network Access blocks a public page from reaching `127.0.0.1`
  unless the local server answers its preflight.

### For rung 1 to be hosted at all

- **GitHub Pages sends no COOP/COEP headers** (checked: only `access-control-allow-origin: *`). Without them the
  page has no shared memory and no app can run. Host it where headers can be set, or add them with a service
  worker (coi-serviceworker), which takes a reload on the first visit.
- **ghcr.io cannot be read from a page**: it wants a token and sends no CORS headers (checked: 401, no
  `access-control-*`). The published images' files (about 135 MB for the seven apps) must be copied to a static
  host that sends CORS and CORP.

### For rung 3, the experiment

What it must measure: the size of clang and wasm-ld built for the browser, and how long Narbacular Drop's 16
pieces take to compile in a tab against 408.5 s natively; the tab's peak memory; whether innoextract and
cabextract run in the tab; whether a build can resume after the tab is closed.

### Questions only the owner can answer

1. Where does the web store live, given GitHub Pages' headers and ghcr.io's lack of CORS?
2. Are these the words: *Runs here, Free download, Your copy*; *Plays, Starts, Builds*?
3. A frame from our own run of a game we do not build (Tag, MOHAA): title cards only, or frames? The app page
   has a switch that shows both, with a stand-in picture.
4. Should the test programs be in the store at all? They are folded away at the end of the catalogue.
5. For a "Your copy" app that is free elsewhere (DESI:Re on itch.io, Daggerfall on Steam): link to where to get
   it, as the mocks do?
6. Rung 2: a Mac app, or `pisco open` in the browser? The mocks work for both.
7. "Ask for it" opens a GitHub issue with a file's name, size and fingerprint, if the person clicks. Acceptable?
8. Analytics: none, and say so in one line, as Heroic does?
9. Windows for rung 2: when, and through what (WSL or a native kit)?
