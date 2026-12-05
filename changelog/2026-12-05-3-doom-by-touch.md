---
title: Doom by touch, on a phone
video: doom-touch-2026-12-05
---
Doom played on an iPhone, in the browser, with two sticks and four buttons drawn over the picture. It is a tracer
bullet: one thin path from an app's listing to a phone's screen. The picture is the owner's phone (iOS 26.7, Chrome
for iOS, which is WebKit): 57 to 59 frames a second, with sound, no errors, and the full 4 GiB of address space
accepted. The green line at the top left is the test's own diagnostics, not the player's.

- **The listing says what, not where**: an experimental `[touch]` in `recipes/doom/listing.toml` names the gamepad's
  controls Doom uses and a word for each (Move, Turn, Fire, Use, Run, Menu). The catalogue's `play` link carries
  them. Where each is drawn is the player's choice.
- **The app sees a gamepad**: what is touched is written where a real gamepad's state is. The recipe, the image and
  the runtime do not change, and a real gamepad, when connected, takes the controls' place.
- **Off means off**: `web/browser/touch.js` is loaded only when the link has `&touch=`.
- **For a phone's browser**: the memory's maximum falls back when the browser refuses 4 GiB, sound starts when a
  finger lifts, and a finger the system takes away (iOS cancelled three touches in one session) no longer leaves a
  control dead.
- **Checked**: `tests/run.sh doominput` plays Doom by touch in headless Chrome (a phone's screen, DevTools touch
  events) and reads what the game did: shots, moves, turns, two fingers at once, a lost finger.
- **Found, not fixed**: a page that is hidden loses its GPU device after about 11 s, and the picture then stops
  without a word. Apps that take only a keyboard and a mouse have no touch controls.

The details are in [docs/player.md](https://github.com/Yhozen/pisco/blob/main/docs/player.md#touch) and
[docs/spec/catalogue.md](https://github.com/Yhozen/pisco/blob/main/docs/spec/catalogue.md#touch).
