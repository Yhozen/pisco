# SPDX-License-Identifier: GPL-2.0-or-later
"""The Atari 800XL platform's oracle: the atari800 emulator (libatari800, tools/oracle-atari800/setup.sh) running a cartridge.

oracle.py <cartridge> <frames> <out dir> [session.json]

Plays the cartridge for <frames> frames from power-on (an 800XL with the AltirraOS, NTSC, no BASIC, POKEY's random
numbers from 0), with a session's keys (docs/spec/sessions.md, on a clock of 16,667 us a frame: SW_CLOCK=16667) as
the joystick and the console's keys, and writes <out dir>/ram.raw (each frame's $0000-$7FFF) and frames.raw (each
frame's 384x240 colour bytes).
"""
import json
import os
import subprocess
import sys
from pathlib import Path

FRAME_US = 16667
STICK = {"up": 1, "Up": 1, "w": 1, "down": 2, "Down": 2, "s": 2, "left": 4, "Left": 4, "a": 4, "right": 8, "Right": 8, "d": 8}
TRIGGER = {"space", "z", "ctrl", "Control_L"}
CONSOLE = {"F2": 1, "F3": 2, "F4": 4}


def schedule(session):
    """(start ms, end ms or None, key) for each key the session presses; (name, ms) for its shots"""
    t, presses, held, shots = 0.0, [], {}, []
    for step in session["steps"]:
        if "wait" in step:
            t += step["wait"]
        elif "key" in step:
            k = step["key"]
            if "down" in step:
                if step["down"]:
                    held[k] = t
                else:
                    presses.append((held.pop(k), t, k))
            else:
                ms = step.get("ms", 120)
                presses.append((t, t + ms, k))
                t += ms
        elif "shot" in step:
            shots.append((step["shot"], t))
        elif "focus" not in step:
            sys.exit(f"oracle.py: a step this oracle does not play: {step}")
    presses += [(s, None, k) for k, s in held.items()]
    return presses, shots


def main():
    cart, frames, out = sys.argv[1], int(sys.argv[2]), Path(sys.argv[3])
    session = json.loads(Path(sys.argv[4]).read_text()) if len(sys.argv) > 4 else {"steps": []}
    presses, shots = schedule(session)
    out.mkdir(parents=True, exist_ok=True)
    harness = Path(os.environ.get("A800_DIR", Path.home() / "tools/atari800")) / "harness"
    lines = []
    for f in range(frames):
        # the keys held while frame f runs: a host plays the session after each frame it presents, its time starting
        # at the first (frame 0), and the keys it presses then are read before the next frame
        ms = (f - 1) * FRAME_US / 1000
        keys = {k for s, e, k in presses if s <= ms and (e is None or ms < e)}
        stick = sum({STICK[k] for k in keys if k in STICK})
        lines.append(f"{stick} {int(bool(keys & TRIGGER))} {sum({CONSOLE[k] for k in keys if k in CONSOLE})}\n")
    r = subprocess.run([str(harness), cart, "2", str(out)], input="".join(lines), text=True, capture_output=True)
    if r.returncode:
        sys.exit(f"oracle.py: the harness failed: {r.stderr.strip()}")
    for name, t in shots:
        print(f"checkpoint {name} frame {-(-round(t * 1000) // FRAME_US) + 1}")


if __name__ == "__main__":
    main()
