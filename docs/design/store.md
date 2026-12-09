<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# The store: journeys, map, and what it asks of the engineering (2026-12-04)

PISCO's claim is "run anything, anywhere". Today proving it takes a terminal, a release and a recipe. The store
proves it in one click: an app runs in the tab, or is one click away, on the first screen. The mocks are in
[store/](store/README.md), with real PISCO 0.2.0 apps running in them. What was looked at first, a survey of
23 other sites, is [folded](../folded.md#store-inspiration).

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

The same build page in the tab (`/build?where=web`), with what changes beside it: nothing to install; the
person drops every file the recipe names (a page cannot fetch from the makers' sites); a compiler for the tab,
about 30 MB fetched once and kept by the browser (25.7 MB measured); up to 7 GB of memory while it builds, about
2.5 GB for a small app, more for a large game (all of Chrome: 4.8 GB for Tag, 6.9 GB for Stockfish; this replaces
the owner's 1 to 2 GiB, for the owner to confirm); a game took about as long as a build on the computer, a small app
10 to 12 s more in Chrome and 12 to 14 s more in Firefox, and the tab stays open; the app is kept in this browser
only, in "Built in this browser" on `/library`, and played by the same player. Not for phones. It is offered as an
experiment, from `/check`'s answer and an app's page. It is built: [building-in-the-page.md](../building-in-the-page.md)
(the store's S6 was its BP6), with its results by app and browser; what X0 measured is in
[research/builder-in-the-page.md](../research/builder-in-the-page.md).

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

Each is named as in `store.js` and `store.css`. The state is styled through the Effect UI kit's data attributes
(the store writes the same look as Tailwind classes that read them, `cloud/apps/store/src/ui/style.ts`): **SiteBar** (Toolbar), **TabBar**, **Button** (`data-disabled`), **SystemDot**,
**KindBadge**, **LevelMeter** (Meter), **Poster** (frame, text, title card; a stand-in frame variant),
**AppCard**, **Stage** with **Player** (its states, below), **Tabs** (`data-active`), **ToggleGroup** and chips
(`data-pressed`), **Search** (Autocomplete's input), **FileDrop** (`data-drag-over`, a trigger button for the
keyboard), **Progress** (`data-progressing`, `data-complete`, `data-indeterminate`), **BuildStep**, **Facts**,
**Command**, **Promise**, **Collapsible** (`details`), **Dialog**, **Toast** (`data-ending-style`). Colours,
type, space and motion are custom properties in `tokens.css` (in the store, Tailwind's theme:
`cloud/apps/store/src/theme.css`).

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

Everything the mocks asked of the engineering is built. Where it lives now: the catalogue's fields
and each recipe's `listing.toml` in [spec/catalogue.md](../spec/catalogue.md) (C3). The player's messages, its embed
mode, the Esc rule and sound in [player.md](../player.md) (W1). Serving with ranges and compression in
[spec/image.md](../spec/image.md#an-image-over-http) and `tools/serve.mjs` (W0). The local server on one port, its
events, installers read inside `pisco`, and how a page on the web finds it (Private Network Access) in
[spec/local.md](../spec/local.md) (U0, U1); `pisco open` needs no Node (W2). The site, with its isolation headers, on Cloudflare in
[cloud/](../../cloud/README.md) (C0, C2). Building in the tab, measured, in
[research/builder-in-the-page.md](../research/builder-in-the-page.md) (X0), and built as
[building-in-the-page.md](../building-in-the-page.md) says. The store and the library
served by `pisco serve` from this computer (S5, [cloud/apps/store/](../../cloud/apps/store/AGENTS.md)), and a Mac
app that starts PISCO (question 6: PISCO Play, [launcher/README.md](../../launcher/README.md)). The full list of asks and its numbers: [folded](../folded.md#store-engineering-asks).

### Questions only the owner can answer

1. Where does the web store live, given GitHub Pages' headers and ghcr.io's lack of CORS? Answered: at
   https://pisco.rccpr.tech, a Worker and R2 on Cloudflare (C0, C2 in [plan.md](../plan.md)).
2. Are these the words: *Runs here, Free download, Your copy*; *Plays, Starts, Builds*?
3. A frame from our own run of a game we do not build (Tag, MOHAA): title cards only, or frames? The app page
   has a switch that shows both, with a stand-in picture.
4. Should the test programs be in the store at all? They are folded away at the end of the catalogue.
5. For a "Your copy" app that is free elsewhere (DESI:Re on itch.io, Daggerfall on Steam): link to where to get
   it, as the mocks do?
6. Rung 2: a Mac app, or `pisco open` in the browser? The mocks work for both. **Answered (2026-12-08): for games, an
   app of its own, PISCO Play ([launcher/README.md](../../launcher/README.md)), an Electron window on the same local
   API; the store's general library (S5) stays a page served by `pisco`, and shares its parts.**
7. "Ask for it" opens a GitHub issue with a file's name, size and fingerprint, if the person clicks. Acceptable?
8. Analytics: none, and say so in one line, as Heroic does?
9. Windows for rung 2: when, and through what (WSL or a native kit)?
