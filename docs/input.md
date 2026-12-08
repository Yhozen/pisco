# Input: the review, and Doom's shooting (2026-12-04)

A user asked whether shooting in Doom works. This page says what was measured, what was wrong, what changed, and
what is still missing. Measured means a run where Doom's own state (ammunition, the weapon's state, the player's
angle and position: `-probe`, [fixtures/doom/probe.h](../fixtures/doom/probe.h)) shows the result. A key mapping
that exists does not count as a result.

## Did shooting work?

**On the keyboard and the gamepad: yes, on `main` (b8692bf), measured.** Headless Chrome, the input sent as DevTools
key and mouse events (so the page's own listeners handle them), a stand-in gamepad in place of
`navigator.getGamepads`, E1M1 (`-warp 1 1 -skill 3`):

| Act | Before (main) | After |
|---|---|---|
| left Ctrl, a 150 ms press | 1 shot, 1 pistol sound | 1 shot, 1 pistol sound |
| right Ctrl, a 150 ms press | 1 shot, 1 pistol sound | 1 shot, 1 pistol sound |
| Ctrl held 2.5 s | 6 shots, then firing stops when released | 6 shots, the same |
| gamepad B; the right trigger | 1 shot each | 1 shot each |
| Up and Ctrl together | moved and fired (3 shots) | the same |
| focus lost with Up and Ctrl held | both released | both released, and the mouse's button too |
| a left click (under Pointer Lock) | **nothing: no shot** | 1 shot, 1 pistol sound |
| the mouse moved right | **nothing: no turn** | turned 22° |
| W | no movement | no movement in the classic controls; forward with `-modern` |

**Has it always worked?** The history is one import (395fd30, 2026-11-24) with the same Ctrl, B and trigger mappings
as today, and no change to the input path since. There is no regression to find: the keyboard and the gamepad fired
from the first commit, and the mouse never had a path. The first try at the table above showed a left-Ctrl press
lost. That press came while Doom was still loading (tic 1 for over a second), so the key went down and up between
two polls. A press made during play is not lost.

**Why a person may find that it does not shoot.** These are hypotheses, not measured here:

- **macOS takes Ctrl with the arrows.** Ctrl+← and Ctrl+→ switch Spaces, Ctrl+↑ opens Mission Control, Ctrl+↓
  shows the app's windows. The system takes them before the browser sees the arrow. With Doom's classic keys
  (arrows to move, Ctrl to fire), firing while moving cannot work on a Mac with these shortcuts on. The mouse's
  button (now there) and the gamepad do not have the problem.
- **A click was expected to fire.** It did nothing before this change.
- **The page around the player must give it the keyboard.** Keys reach the app only while its frame has the focus.

## What was wrong, and what changed

The path, from the browser to a shot: page listeners (`web/browser/main.js`) → shared memory → GameInput
(`rt/gdk/gameinput.c`) → the app's platform layer (`fixtures/doom/doom_xbox.c`) → doomgeneric's key events
(`i_input.c`: `DG_GetKey`, `TranslateKey` which returns the key as it is) → `G_Responder` → `G_BuildTiccmd`
(`BT_ATTACK`) → the weapon.

The first place the mouse's path broke was GameInput. **What was found, at each boundary:**

1. **GameInput had no mouse.** `GetCurrentReading(GameInputKindMouse)` found no reading, and `GetMouseState`'s
   slot (16) answered 0. The page sent nothing of the mouse to a console app either (Pointer Lock and the mouse's
   events were only for desktop apps). Now GameInput answers mouse readings with v0's `GameInputMouseState`
   (`buttons`, then `positionX`, `positionY`, `wheelX`, `wheelY` as int64; positions are the sum of every motion,
   as the GDK's reference says, kept in 64 bits so they never wrap).
2. **A console app's keyboard and mouse now come from the one state desktop apps use** (`rt/input.c`: the page's
   events, in order, through the ring `win32_input_open` opens; or a session's steps). DirectInput, user32 and
   GameInput each read it in their own terms, as Windows does with one keyboard. The page's events already had
   every key's scan code (the input block's had seven), Pointer Lock, the mouse's buttons and wheel.
   `GetKeyState` gives the scan code (0xE0xx for an extended key), the virtual key from rt/input.c's table, and a
   code point for letters, digits and Space.
3. **Sessions did not reach a console app.** The GDK's `PresentX` did not run the session player, and Node's
   `SW_KEYS` is only applied when the block is opened (the GDK has no `frame_dump`). A scripted Doom game in Node
   was not possible. `PresentX` now polls the input and plays the session as DXGI's `Present` does, and moves the
   virtual clock (`SW_CLOCK`) by a frame.
4. **The gamepad's block could be read half-written.** The page wrote the gamepad's words without telling a reader.
   Word 0 is now odd while the page writes, and GameInput takes its copy again when it sees it odd or changed.
5. **A mouse button could stay down.** For desktop apps, the page released the keys when the page lost the focus,
   but not the mouse's buttons. A button released after Pointer Lock ended (Esc, another window) was not sent
   either. Narbacular Drop, Tag and MOHAA had this too. Now every button held is released on blur and when the
   pointer is given back.
6. **Two readers of the ring could apply the same events twice** (DirectInput, user32, GameInput and a present may
   poll from different threads). One reads at a time now.

**In Doom's platform layer (the app's code, not the runtime's):**

- The mouse goes to Doom as its own `ev_mouse` event: the buttons (left fires, right strafes, middle moves forward,
  Doom's defaults) and the motion with Chocolate Doom's acceleration. `G_Responder` keeps only the last event's
  motion, so the motion Doom has not used yet is sent again with the new. The mouse is read once per round of
  `I_GetEvent`, and `D_ProcessEvents` runs between rounds.
- The gamepad presses whatever key is bound to the action now (`key_up`, `key_fire`, ...), and the d-pad and A also
  press the menus' keys. With the classic bindings these are the same keys as before.
- `-modern`: W S A D move and step aside, E uses, and the mouse only turns. The classic keys stay the default.
  Doom's bindings are changed; the runtime does not turn W into ↑. Doom's own keys (the arrows) still work in the
  menus and still turn.
- Doom's configuration file cannot override any of this. doomgeneric neither reads nor writes `default.cfg`: its
  `LoadDefaultCollection` and `SaveDefaultCollection` are under `#if ORIGCODE`, which is off.

## The checks

`tests/run.sh doominput` (`tests/gfx/doominput.sh`, about 30 s in Node, then about 2.5 min in Chrome):

- **Node, two sessions** (`fixtures/doom/input-classic.json`, `input-modern.json`) through the session player
  into GameInput, on the virtual clock: Ctrl left and right (1 shot each), Ctrl held (5 shots) and released
  (firing stops), a click (1 shot), the button held (4 shots) and released, the mouse right and left (−44° and
  +18°), Up and Ctrl together (moved 235 and 3 shots), W unbound in the classic controls. With `-modern`: W, S, A
  and D move (A and D without turning), the mouse up does not move the player, the mouse right turns, a click
  fires, ↑ does not move.
- **The same game natively.** Every event the console build gave Doom is printed with the `DG_GetKey` call that
  gave it. `doom_native.c -events` gives native doomgeneric the same events at the same calls. Its probe lines must
  be the console build's, every one (756 and 529 lines). Its frames must be too, on every frame native draws the
  same in two runs, with at most 2 exceptions (the screen melt's last frame, which draws pointer bytes, as in
  `tests/gfx/doom.sh`).
- **Chrome** (`tests/gfx/doominput-chrome.mjs`): the table above, from DevTools input, with focus loss.
  `tools/run-chrome.mjs` gained `INPUT` (DevTools commands on a timeline that starts at a console line) and
  `INIT_SCRIPT` for this.

`tests/gfx/doom.sh` (the timedemo, frame by frame against native) still passes.

## What is still missing

- **Presses shorter than a poll.** `GetCurrentReading` is the state now, as on the console. A key pressed and
  released between two of an app's polls is not seen. GameInput's history (`GetNextReading`,
  `GetPreviousReading`), which lets an app walk every reading, is not implemented (`E_NOTIMPL`).
- **No devices are announced.** `RegisterDeviceCallback` gives no device, and `GetDevice` gives none. An app that
  waits for a device before it reads would wait for ever. There is one keyboard, one mouse (always there) and the
  first gamepad.
- **Unverified against a console:** whether GameInput's `virtualKey` keeps left and right Ctrl, Shift and Alt apart
  (we give 0xA2 and 0xA3; Doom takes 0x11 too), and the 0xE0xx form of extended scan codes. Neither is in the
  GDK's reference.
- **The wheel's horizontal axis** is not sent by the page, so `wheelX` stays 0. The vertical wheel is 120 a notch,
  positive away from the user, as Win32's.
- **The browser keeps some keys.** Ctrl+W, Ctrl+T and Ctrl+N cannot be stopped by a page outside full screen. In
  full screen the page locks Escape only. With `-modern`, firing with Ctrl and moving with W closes the tab in some
  browsers: fire with the mouse's button.
- **The gamepad**: the first one only, the standard mapping only, no vibration.
- **The ring** holds 512 events; an app that does not poll for that long loses the newest.
- **The catalogue cannot pass `-modern`.** The player takes arguments (`args`); the catalogue's page has no control
  for them yet.
