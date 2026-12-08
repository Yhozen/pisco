<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# The store's mocks

Clickable mocks of PISCO's store, in direction A ("Index"), with real PISCO 0.2.0 apps running in them. The
journeys, the principles and what the mocks ask of the engineering are in [../store.md](../store.md). Static
HTML, CSS and a little plain JavaScript: no framework, no build step.

## See them

On a Mac or Linux, with Node 24 and Chrome:

```sh
curl -fsSL https://github.com/Yhozen/pisco/releases/download/v0.2.0/install.sh | sh   # pisco 0.2.0, if not there yet
docs/design/store/serve.sh                                                           # then open http://127.0.0.1:8765/store/
```

The first time, `serve.sh` installs the seven apps that run from a link (`pisco install`, about 135 MB in
`~/.pisco`, a few seconds each). It serves the mocks with the headers shared memory needs, the page that runs an
app as the 0.2.0 kit has it, and the apps (`serve.mjs`, beside it). Doom needs WebGPU: Chrome on a Mac has it.

Opened as plain files, or through a server without those headers, the pages still work. The player says it
cannot run there, and shows the recording of Doom or what a program printed when we ran it.

A few addresses are worth knowing:

- `index.html?app=cowsay`: the home page's stage on another app. `?state=running` (or `fetching`, `crashed`, ...)
  forces a state of the player.
- `?theme=dark` or `?theme=light` forces a theme. Otherwise it follows the system's, and the moon button keeps a
  choice.
- `?place=machine`: the same pages as PISCO would serve them on a person's computer (the library, building).
- `app.html?app=<name>`: any app. `&art=frame` shows a title card with a stand-in frame.
- `check.html?demo=exact|near|yours|none|reading`: the answers to a dropped file. A real file works too: Tag's
  installer from DigiPen is recognised.
- `build.html?app=tag&fail=1`, `&where=web` (rung 3), `&at=<seconds>&freeze=1`: a build at a moment.

## The files

| File | What |
|---|---|
| `tokens.css` | colours, type, space and motion, as custom properties; light and dark (the store has them as Tailwind's theme, `cloud/apps/store/src/theme.css`: change both) |
| `store.css` | the components, one block each, styled through Effect UI's kit's data attributes |
| `store.js` | the components' behaviour: SiteBar, Poster, AppCard, Stage and Player, FileDrop, the theme |
| `data.js` | the apps: index.json's fields and the ones the store needed that it lacked then ([folded](../../folded.md#store-engineering-asks)) |
| `output.js` | what fastfetch, neofetch, cowsay and hello print, recorded from the 0.2.0 images |
| `index.html` `apps.html` `app.html` `check.html` `get.html` | the web (rung 1) |
| `library.html` `build.html` | on the person's computer (rung 2); `build.html?where=web` is rung 3 |
| `player.html` | every state of the player on one sheet |
| `serve.sh`, `serve.mjs` | the one command, and its server |
| `media/` | a frame of Doom and 20 s of it with its sound, recorded by PISCO (Freedoom: BSD-3-Clause) |
| `shots/` | a screenshot of every screen: `<screen>-<desktop, tablet or phone>-<light or dark>.webp`; `directions/` holds the three directions |

The screenshots were taken in headless Chrome 158 on Linux. Inter, Source Serif 4 and JetBrains Mono stood in for
the Mac's SF Pro, New York and SF Mono, which the pages ask for first. WebGPU ran on SwiftShader, with no
graphics card.
