# Sessions, and what "the app works" means

A **session** is what a player does, written down: keys, clicks, mouse motion, waits, and where to take a
screenshot. The same file drives the oracle (the platform's real system: Wine, or QEMU) and a PISCO host, so that
what the two show can be compared. A session describes the player, never a host.

Sessions are JSON, in a recipe's `sessions/` folder.

```json
{ "schema": 1, "app": "narbacular-drop", "about": "the menu, then the first level",
  "steps": [ {"wait": 40000}, {"focus": true}, {"shot": "menu"},
             {"move": [-208, -95], "ms": 600}, {"click": "left"}, {"key": "w", "ms": 2000} ] }
```

## The keys

<!-- session-keys -->
| Key | Type | Required | Means |
|---|---|---|---|
| `schema` | integer | yes | 1 |
| `app` | string | yes | the `name` of the app it is for |
| `about` | string | no | for a person: what it does |
| `steps` | list | yes | the steps, played in order |
| `random` | list of strings | no | the values the app's random source answers first (hex), so that a random world is the oracle run's |
<!-- /session-keys -->

A reader must refuse a session whose schema it does not know, a key not in this table, and a step not in the next.

## Steps

Each step is an object with one of these keys, and the others its row allows:

<!-- session-steps -->
| Step | With | Means |
|---|---|---|
| `wait` | | let this many milliseconds of the app's time pass |
| `focus` | | give the app the input focus (`true`) |
| `move` | `ms` | move the mouse by `[dx, dy]`, spread over `ms` |
| `click` | `ms` | press and release `left` or `right` (held for `ms`) |
| `button` | `down` | press (`down: true`) or release a mouse button only |
| `key` | `ms`, `down` | a key by its X keysym name (or `space`, `enter`, `esc`, `up`, ...): pressed and released (held for `ms`), or with `down`, pressed or released only |
| `shot` | | a checkpoint: take a screenshot named so, and note the frame |
<!-- /session-steps -->

## Time

On the oracle, time is the wall's. On a host, a session should be played on a **virtual clock**: the app's clock
starts at a fixed date and moves by a fixed step when a frame is presented and by what it asks for when it sleeps,
so that a `wait` counts frames and two runs are the same. A host must say which clock a run used.
A step that was due more than a second of the app's time before the frame that reaches it (no frame came in that
time, as when a game loads its world) begins at that frame: a `key` or a `click` then lasts its frames.

With threads, the thread that presents frames is the **frame thread**: the last one that presented, and the app's
first thread until one has. On the Windows platforms:

- A sleep on the frame thread moves the clock at once (a frame limiter). A sleep on another thread does not move it:
  the thread waits until the clock reaches the time it asked for. A sleep of 0 yields and moves nothing.
- A wait with a time-out (an object, a condition variable, an address) ends when the clock reaches the time-out, on
  any thread.
- A wait for a sound device's next period (WASAPI's event) is a sleep to that period: at once on the frame thread,
  waited for on another thread.
- A thread that waits or blocks (on an object, a lock another thread holds, a thread's end, or the clock) is
  counted. When every thread of the app is counted and the host has no work a thread waits for (a GPU fence), no
  thread can move the clock: it moves to the earliest time a thread waits for, and again, until a thread goes on.
- A thread that sleeps 0 in a loop (64 times since the clock last moved; the frame thread too) is counted while it
  goes on doing so: after every change of the other threads' waits it must sleep 0 twice more before the clock may
  move. Between the two it has looked again at what it waits for. So a thread that found work and computes is not
  counted, and neither is one that asks the host in a loop whether its work is done (a Direct3D 11 query's
  `GetData`) while the answer is no.
- A read of the clock moves nothing, but for an app that waits for time by reading it in a loop: when the frame
  thread has read the clock 16,384 times since the clock last moved for another reason, every 64th read moves it on
  by a millisecond. A look at a DirectSound buffer's status or position, or its volume set, counts as a read: an app
  waits for a sound thread by going over its sounds. Another thread's reads never move it, and do not count the thread as waiting.
- The sound is mixed as the clock moves, by the thread that moves it. XAudio2 2.9 then calls no callback, neither its
  engine's nor a voice's: a program that submits its sound from one plays nothing on this clock. XAudio2 2.7
  (`base/windows-x86`'s `xaudio2`) calls them, on the thread that moved the clock, which
  counts as at work until it waits again.
- When the frame thread ends, every sleep moves the clock at once, whichever thread sleeps, and a wait's time-out
  is the host's, until a thread presents a frame.
- The one case decided by the host's time: the frame thread waits, another thread waits for the clock or reads it,
  and nothing changes for a second of the host's time (a thread spins on memory or on the clock, or computes
  without waiting). Then the clock moves to the earliest time a thread waits for (by a millisecond when none
  does and another thread reads the clock: a thread that waits so, without a yield, gets a millisecond for each second of
  the host's time). The run's log must say so; that run may differ from the next.
- A wait of an hour or more (3,590 s: the clock may have moved a little as it starts) stands for ever, and the clock
  does not jump to its end while a thread is at work or watches the clock. How long it is counts when it starts, or
  when its timer is set again. Beside one, a thread that computes is waited for, and one that reads the clock gets its
  millisecond, as if nobody waited. When every other thread waits and one sleeps 0 in a loop, the clock moves by a
  millisecond at a time: a wait of hours beside such a loop does end, but slowly. When every thread is blocked, the
  clock goes to its end at once.

A known limit: a movie that Bink 2 plays through DirectSound loses sound on a virtual clock. Measured on 2026-12-21
with a movie of Rise of the Tomb Raider: about a second was missing, at other places in each run, also when the app
presented frames as a game does. On the host's clock nothing was missing. The cause is not known. So a recorded run's
sound cannot be compared where such a movie plays.

A step longer than a program's own piece of sound loses sound. SDL 2 on DirectSound writes 10 ms at a time, only the
piece after the one that plays: with a step of 16.667 ms its recording is not the tune, with 8.333 ms it is
([vvvvvv.md](../vvvvvv.md#sound)). Loudness alone does not show it.

On the other platforms every sleep moves the clock at once, whichever thread sleeps, and the rule for reads holds
for every thread.

## Levels

What it means for an app to work, from the least to the most:

| Level | Holds when | Checked by |
|---|---|---|
| **builds** | the recipe's inputs give the app's files, and their tree digest is the lock's ([recipe.md](recipe.md#the-lock)) | the builder |
| **starts** | the app reaches its first frame (or, without a screen, prints what it prints on the oracle), with nothing it imports left unanswered | the app's start session, or its trace |
| **plays** | a session's checkpoints are reached at their frames, and its screenshots are close to the oracle's (the thresholds are the app's, beside its sessions) | the app's sessions against the oracle's run |

A recipe says how far it has been checked in [docs/status.md](../status.md#levels) (one row a recipe). An app's
level is the platform's oracle's: Wine for the Windows platforms, the same program run on the
Linux that built it for a Linux app.
