<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# Inspiration, looked at live (2026-12-04)

Each page was opened in headless Chrome at 1280×800. The bytes are what the page fetched, read through Chrome's
DevTools protocol. For each: what the store should take from it, and what it should avoid. The screenshots stay
out of the repository (they are others' pages).

## It just plays in the tab

| Page | Take | Avoid |
|---|---|---|
| [Internet Archive, Prince of Persia](https://archive.org/details/msdos_Prince_of_Persia_1990) | One power button on a still of the program is the whole first screen. "Item Size 15.3M", as a plain number. | A still that weighs more than the emulator: 3.3 MB before the click, 2.06 MB of it the screenshot. The click added 1.85 MB. |
| [dos.zone, Doom](https://dos.zone/doom-dec-1993/) | Before the mouse is captured, it says "Click to capture mouse / Use Esc to unlock". | It starts with no click: 10 MB fetched in 20 s, 5.55 MB of it the game. On a first visit, a sign-in popover in Russian covers an English page. |
| [PICO-8, Celeste](https://www.lexaloffle.com/bbs/?tid=2145) | The cart waits for its play button. "Code · Embed · No License" sits next to it. A licence is stated even when there is none. | 9 MB of forum pictures (one avatar is 4.5 MB) around a tiny cart. |
| [itch.io, Celeste Classic](https://maddymakesgamesinc.itch.io/celesteclassic) | The controls are in the first sentence. A table of facts has "Inputs" and "Average session". | It boots on load. |
| [Ruffle's demo](https://ruffle.rs/demo/) | Your own file and samples side by side, with the sample's author credited. | Its file picker does not say where the file goes. Ours must. |
| [v86, FreeDOS](https://copy.sh/v86/?profile=freedos) | The link boots the machine: 1.13 MB and a prompt in 20 s. The list has a Size column and size filters. | 22 buttons above the screen ("Memory Dump") on the page a player lands on. |
| [WebVM](https://webvm.io/) | Keyboard focus is already in the terminal. It offers five commands to try. | A rail of icons with no labels. |
| [StackBlitz](https://stackblitz.com/fork/github/vitejs/vite/tree/main/packages/create-vite/template-vanilla) | It names the step it is on ("Booting WebContainer") where the app will appear. | A promotion where the app should be. |

## Bring your own file

| Page | Take | Avoid |
|---|---|---|
| [DiabloWeb](https://d07riv.github.io/diabloweb/) | The model. It names the exact file (DIABDAT.MPQ) and where to buy it. You can drop it anywhere on the page. Beside it, "Play Shareware". The page is 0.32 MB; the shareware started 6 s after the click. | The page says "50MB download" and fetched 25.85 MB. Say which size you mean. |

## A store for things that run on a layer

| Page | Take | Avoid |
|---|---|---|
| [Flathub, DOSBox Staging](https://flathub.org/apps/io.github.dosbox-staging) | One word of safety ("Medium Risk") in the row of facts. It opens a plain list, one line per permission, the good points too. Ours is short: no network, no files but yours, nothing uploaded. | "Support unknown", a fact the reader cannot act on. |
| [Steam Deck Verified](https://www.steamdeck.com/en/verified) | One sentence per grade, and "We haven't checked this game yet" as a grade of its own. The grade names what was checked (input, display, system support). | — |
| [ProtonDB](https://www.protondb.com/app/570940) | A medal you see at a glance. | A PLATINUM medal over a report of crackling sound. Show what was checked, and when, next to the grade. |
| [Lutris, Diablo II](https://lutris.net/games/diablo-ii/) | Several ways to install one game, each with its age and its script shown. | Manual steps in prose ("replace fog.dll ..."). PISCO never leaves a step to the reader. |
| [Bottles](https://usebottles.com/), [Heroic](https://heroicgameslauncher.com/) (Heroic blocked headless Chrome; read with curl) | Heroic shows a game's download size and its installed size, and a queue with live progress, pause and resume. | Bottles puts two version numbers on one screen ("66", "RELEASE 67.7"). |
| RecompLauncher (the owner's screenshot; a store of recompiled console games) | A coloured dot and the system's name under each title. The recompiled thing and the original are both named ("Savage Wind Recomp / Breath of the Wild"). Small badges say what matters: "Easy Setup", "2 Versions". | Everything rests on box art, which we cannot show. "Trending" and ranks mean little with 16 apps. |

## Getting a tool onto a machine

| Page | Take | Avoid |
|---|---|---|
| [brew.sh](https://brew.sh/) | One command and a copy button. "The script explains what it will do and then pauses." "Homebrew won't install files outside its prefix." | — |
| [skills.sh](https://skills.sh/vercel-labs/skills/find-skills) | It names each check and its result, a warning included. "First seen" is a cheap fact that earns trust. | A leaderboard as the home page. |
| [shadcn's registry directory](https://ui.shadcn.com/docs/directory) | One pattern of command at the top. One plain warning about third parties. | 9.8 MB in 341 requests for a list. Skeleton rows for a first paint. |

## Taste

| Page | Take | Avoid |
|---|---|---|
| [Linear](https://linear.app/) | The product is the picture, starting a third of the way down the first screen. One accent, thin rules. | — |
| [Vercel's docs](https://vercel.com/docs) | Tabs over a terminal card with a copy button. | The page is unstyled until late CSS arrives. |
| [Raycast's store](https://www.raycast.com/raycast/github) | A tab of version history for each item, and the number of installs. | 600 px of logos at the top. |
| [GOG, Diablo](https://www.gog.com/en/game/diablo) | A dated, plain list: "What improvements we made to this game". "Does it have DRM? No", in one line. | An age gate and a cookie wall: two clicks before anything shows. |

## What the store takes, in short

1. The running program is the picture. Nothing is fetched before the click, and the click says what it costs.
2. Bring-your-own as DiabloWeb does it: name the file, drop anywhere, and say plainly where the file goes (nowhere).
3. One word for safety and one for compatibility. Each opens a plain sentence, as Flathub and Steam Deck do.
4. Name each step of a build where the app will appear, and say before it starts what it will do.
5. A dated history for each app. Licences shown, even "not ours to share".
