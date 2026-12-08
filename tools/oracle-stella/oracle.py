# SPDX-License-Identifier: GPL-2.0-or-later
# oracle.py: an Atari 2600 cartridge on Stella, as the reference PISCO's runs of it are compared with. Stella runs
# through Farama's Arcade Learning Environment (ale-py, GPL-2.0-only: a tool, never linked; tools/setup-toolchain.sh
# stella installs it in ~/tools/ale-venv). Run it with that venv's python, isolated (-I).
#   oracle.py play <rom> <frames> <seed> <ram.txt> <keys.json> [<screen.rgb>]
#       plays the cartridge for <frames> frames: 60 frames of nothing, then joystick moves and the button held for 1
#       to 40 frames each, chosen from <seed> (the same seed, the same game; seed 0: nothing at all). Writes Stella's RAM at each frame
#       (128 bytes as hex, a line a frame, up to the game's end, where ALE stops) to <ram.txt>, and the same play as
#       key presses for web/run-node.mjs's SW_KEYS to <keys.json>; with <screen.rgb>, Stella's picture at each frame too
#       (ALE's getScreenRGB: 160 x 210, RGB, a frame after another)
#   oracle.py session <rom> <session.json> <ram.txt> <screen.rgb>
#       plays a session (docs/spec/sessions.md) as PISCO's runtime plays it (rt/input.c: its steps on the frames'
#       virtual clock), each frame's keys as ALE's joystick (the arrows, space; F2 is ALE's own reset): Stella's RAM and
#       picture at each frame, as play writes them. The keys held once PISCO's frame n is presented steer its next
#       one: Stella's frame i takes those of PISCO's i + 68
#   oracle.py compare <ram.txt> <pisco.log>
#       sets the RAM PISCO logged (SW_TRACE=3: `ram <frame> <hex>` at the end of each VSYNC) against Stella's,
#       frame by frame; exits 1 at the first frame that differs, saying which bytes
#   oracle.py compare-screen <screen.rgb> <pisco.rgba>
#       sets the pictures PISCO presented (SW_DUMP_RAW: 160 x 210, RGBA, a frame after another) against Stella's,
#       frame by frame (the same frames as the RAM's); exits 1 at the first that differs, saying how many pixels
# How the two runs line up. ALE powers the console on and holds RESET before its first frame; PISCO is given F2
# (RESET) for frames 64 to 67 (PLAY_RESET, RESET_FRAMES), and Stella's frame i is then PISCO's frame i + 69
# (FRAME_OFFSET, as `ram <frame>` numbers them). A key given at a frame's time is read when that frame has been
# presented and steers the game's next one, whose RAM is logged when its VSYNC ends: it is given KEY_LEAD frames early.
import json, random, sys

PLAY_RESET, RESET_FRAMES, FRAME_OFFSET, KEY_LEAD, LEAD = 64, 4, 69, 2, 60
MS = lambda frame: frame * 16667 // 1000   # SW_CLOCK=16667: a frame's time in ms

def play(rom, frames, seed, ram_path, keys_path, screen_path=None):
    from ale_py import ALEInterface, Action
    keys = {Action.NOOP: [], Action.RIGHT: ["ArrowRight"], Action.LEFT: ["ArrowLeft"], Action.UP: ["ArrowUp"], Action.DOWN: ["ArrowDown"],
            Action.FIRE: ["Space"], Action.RIGHTFIRE: ["ArrowRight", "Space"], Action.LEFTFIRE: ["ArrowLeft", "Space"]}
    r = random.Random(seed); acts = [Action.NOOP] * LEAD
    while len(acts) < frames: a = r.choice(list(keys)) if seed else Action.NOOP; acts += [a] * r.randint(1, 40)
    acts = acts[:frames]
    ale = ALEInterface(); ale.setInt("random_seed", 0); ale.setFloat("repeat_action_probability", 0.0)
    ale.loadROM(rom)
    played = 0
    screen = open(screen_path, "wb") if screen_path else None
    with open(ram_path, "w") as f:
        for a in acts:
            ale.act(a); f.write(bytes(ale.getRAM()).hex() + "\n"); played += 1
            if screen: screen.write(ale.getScreenRGB().tobytes())
            if ale.game_over(): break
    ev = [[MS(PLAY_RESET), "F2", 0, 1], [MS(PLAY_RESET + RESET_FRAMES), "F2", 0, 0]]; held = set()
    for i, a in enumerate(acts[:played] + [Action.NOOP]):
        want, t = set(keys[a]), MS(i + FRAME_OFFSET - KEY_LEAD) + 1
        ev += [[t, k, 0, 0] for k in sorted(held - want)] + [[t, k, 0, 1] for k in sorted(want - held)]
        held = want
    json.dump(ev, open(keys_path, "w"))
    print(f"stella: {played} frames{' to the game over' if played < frames else ''}; pisco runs {played + FRAME_OFFSET + 1} frames")

W, H = 160, 210
FRAME_US = 16667   # SW_CLOCK=16667

def session_keys(path):
    # the keys held when each frame has been presented (frame 1, 2, ...), as rt/input.c's session_frame plays the steps
    steps = json.load(open(path))["steps"]
    def dur(st):
        if "wait" in st: return st["wait"] * 1000
        if "key" in st and "down" not in st: return (st.get("ms") or 120) * 1000
        return 0
    held, out, at, started, start, frame = set(), [None], 0, False, FRAME_US, 1
    while at < len(steps):
        now = frame * FRAME_US   # the virtual clock once frame `frame` has been presented; the session starts there
        while at < len(steps):
            st = steps[at]
            if not started:
                started = True
                if "key" in st and st.get("down", True): held.add(st["key"])
                elif "key" in st: held.discard(st["key"])
            if now - start < dur(st): break
            if "key" in st and "down" not in st: held.discard(st["key"])
            start += dur(st); at += 1; started = False
        out.append(frozenset(held)); frame += 1
    return out   # out[n]: the keys held once frame n has been presented

def session(rom, path, ram_path, screen_path):
    from ale_py import ALEInterface, Action
    held = session_keys(path)
    def action(keys):
        name = ("UP" if "Up" in keys else "DOWN" if "Down" in keys else "") + ("RIGHT" if "Right" in keys else "LEFT" if "Left" in keys else "") + ("FIRE" if "space" in keys else "")
        return getattr(Action, name or "NOOP")
    ale = ALEInterface(); ale.setInt("random_seed", 0); ale.setFloat("repeat_action_probability", 0.0)
    ale.loadROM(rom)
    n = len(held) - 1 - FRAME_OFFSET   # the frames after the reset whose RAM PISCO logs (it ends as the last is presented)
    with open(ram_path, "w") as f, open(screen_path, "wb") as screen:
        for i in range(max(n, 0)):
            k = i + FRAME_OFFSET - 1
            ale.act(action(held[k] if 0 < k < len(held) else frozenset()))
            f.write(bytes(ale.getRAM()).hex() + "\n"); screen.write(ale.getScreenRGB().tobytes())
    print(f"stella: {max(n, 0)} frames of the session; pisco presents {len(held) - 1}")

def compare_screen(screen_path, dump_path):
    stella, ours = open(screen_path, "rb").read(), open(dump_path, "rb").read()
    n = len(stella) // (W * H * 3)
    for i in range(n):
        want = stella[i * W * H * 3:(i + 1) * W * H * 3]
        k = i + FRAME_OFFSET - 1   # PISCO's frame i + 69 is the 69th it presented after the first
        got = ours[k * W * H * 4:(k + 1) * W * H * 4]
        if len(got) < W * H * 4: print(f"pisco presented no picture for frame {k + 1} (Stella's {i})"); sys.exit(1)
        got = bytes(b for j, b in enumerate(got) if j % 4 != 3)
        if got != want:
            bad = sum(got[j:j + 3] != want[j:j + 3] for j in range(0, W * H * 3, 3))
            print(f"the picture differs from Stella's at its frame {i} (PISCO's {k + 1}): {bad} pixels"); sys.exit(1)
    print(f"{n} frames, the picture Stella's at every one")

def compare(ram_path, log_path):
    stella = [bytes.fromhex(l.strip()) for l in open(ram_path) if l.strip()]
    ours = {}
    for l in open(log_path, errors="replace"):
        p = l.split()
        if len(p) == 4 and p[0] == "pisco:" and p[1] == "ram": ours[int(p[2])] = bytes.fromhex(p[3])
    for i, want in enumerate(stella):
        got = ours.get(i + FRAME_OFFSET)
        if got is None: print(f"pisco logged no RAM for frame {i + FRAME_OFFSET} (Stella's {i})"); sys.exit(1)
        if got != want:
            diff = ", ".join(f"{0x80 + k:02x}: {want[k]:02x} on Stella, {got[k]:02x} here" for k in range(128) if got[k] != want[k])
            print(f"the RAM differs from Stella's at its frame {i} (PISCO's {i + FRAME_OFFSET}): {diff}"); sys.exit(1)
    print(f"{len(stella)} frames, the RAM Stella's at every one")

if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["play"] and len(a) in (6, 7): play(a[1], int(a[2]), int(a[3]), a[4], a[5], a[6] if len(a) == 7 else None)
    elif a[:1] == ["session"] and len(a) == 5: session(a[1], a[2], a[3], a[4])
    elif a[:1] == ["compare-screen"] and len(a) == 3: compare_screen(a[1], a[2])
    elif a[:1] == ["compare"] and len(a) == 3: compare(a[1], a[2])
    else: print(__doc__ or "usage: oracle.py play <rom> <frames> <seed> <ram.txt> <keys.json> | compare <ram.txt> <pisco.log>"); sys.exit(2)
