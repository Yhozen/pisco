---
name: embed-the-player
description: Put PISCO's player (web/browser, /play/<version>/) in a store page and follow its messages. Use when you build the Stage or the Player component, handle the player's states, the keyboard, sound or full screen, or show what to do when the browser lacks something.
---

# Embed the player

The player is not a component of ours. It is the page of `web/browser/`, served at `/play/<version>/?app=<app>`,
in an iframe of the same origin, spoken to with `postMessage`. Its contract is [docs/player.md](../../../../docs/player.md):
read it whole before writing code. Its states, drawn, are `docs/design/store/player.html`.

## Rules

- **Same origin, cross-origin isolated.** The store, the player and the apps' files are one origin
  (`cloud/README.md`: every response carries COOP, COEP, CORP). A frame of another origin cannot keep saves or
  share memory.
- **Nothing before the click.** The frame is not created until the person clicks Play: the poster is a picture of
  ours (`Poster`), not the player. Then `?embed=1&poster=<url>` and, when the catalogue says the app draws,
  `&needs=webgpu`, so the player says `unsupported` before it fetches anything.
- **Messages are facts.** Each message from the frame becomes one of the Stage's Messages
  (`PlayerReportedState`, `PlayerReportedFirstFrame`, `PlayerCrashed`, `PlayerReleasedKeyboard`...), decoded with
  a Schema of docs/player.md's tables, `{ player: 1, type, ... }`. A message of another version, or from another
  window or origin, is dropped. The listener is a Subscription; posting `stop`, `restart`, `args`, `mute` is a
  Command.
- **The Stage's state is a tagged union** of the player's states (`idle`, `checking`, `fetching` with bytes and
  total, `compiling`, `starting`, `running`, `ended`, `crashed`, `unsupported`), plus `poster` before the frame
  exists. Never booleans.
- **The fade.** The frame fades in over the poster (`opacity`, 200 ms ease-out) on `first-frame`, then the poster
  is hidden. No motion on a keyboard action; none under reduced motion (`docs/design/store.md`, Motion).
- **The keyboard.** The frame has it while focused. On `keyboard` `captured: false`, put the focus on the
  Stage's own controls. For full screen, the page around calls `navigator.keyboard.lock(['Escape'])` and
  `unlock()` when it leaves.
- **Sound.** The iframe has `allow="autoplay; fullscreen; gamepad"`, so the click on the page starts its sound.
- **When it cannot run.** On `unsupported`, say what is missing in a person's words and show the recording (Doom's
  video, a program's output) from the catalogue. Nothing of the app was fetched; the network panel must show it.

## Test it

- A Story for the Stage's `update`: every state, in the order docs/player.md allows, and a message out of order.
- A Scene for what each state shows, by role (the Play button, the progress, the alert of a crash).
- The decoder against messages written out by hand from docs/player.md, and one of another version.
- In a deployed preview: Doom plays from the home page; with WebGPU off (`--disable-features=WebGPU`) the stage says
  so and the network panel shows no request under `/images/doom/`.
