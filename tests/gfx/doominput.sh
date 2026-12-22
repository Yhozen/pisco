#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/doominput.sh: Doom's controls, by what the game does (not by what was sent). Builds Doom
# (fixtures/doom/build.sh) and its wasm, then plays two sessions on E1M1 in Node (fixtures/doom/input-classic.json,
# input-modern.json: keys, clicks and mouse motion through the session player, rt/input.c, into GameInput) with
# -probe: the player's ammo, weapon state, angle and position after every frame, and the pistol's sound (probe.h).
# Each session's events, as the console build gave them to Doom, are given again to native doomgeneric at the same
# calls (doom_native.c -events): its probe lines and frame hashes must be the console build's.
# IN_CHROME=1 also plays real input in headless Chrome (DevTools key and mouse events, a stand-in gamepad:
# tests/gfx/doominput-chrome.mjs): Ctrl left and right, B, the right trigger, a click under Pointer Lock, the mouse
# turning, moving while firing, and the focus lost with keys held. Then by touch (tests/gfx/doomtouch-chrome.mjs): the
# controls of Doom's listing ([touch]) drawn on a phone's screen, touched with DevTools touch events: Fire, the two
# sticks, a stick and Fire with two fingers, and a gamepad taking their place.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); d=$root/out/doom; mkdir -p "$d/input"
"$root/fixtures/doom/build.sh" > "$d/input/build.log" 2>&1
BASE=xbox-series "$root/tools/build-app.sh" "$d/game/doom.exe" "$d/wasm" > "$d/input/build-wasm.log" 2>&1
cd "$d/game"
for m in classic modern; do
  extra=(); [ $m = modern ] && extra=(-modern)
  # SW_CLOCK: half a tic a frame (Doom draws two frames a tic here), so a session's milliseconds are the game's
  SW_SESSION="$root/fixtures/doom/input-$m.json" SW_CLOCK=14286 SW_PACE=off node "$root/web/run-node.mjs" ../wasm/app.wasm doom.exe \
    -hashframes -warp 1 1 -skill 3 -probe ${extra[@]+"${extra[@]}"} > "$d/input/$m.txt" 2>&1 || { echo "$m: the session did not end (exit $?)"; tail -5 "$d/input/$m.txt"; exit 1; }
  frames=$(grep -c '^frame ' "$d/input/$m.txt")
  for i in 1 2; do   # twice: the frames that differ between the two draw pointer bytes (Doom's own, as tests/gfx/doom.sh)
    ../native/doom -iwad ../freedoom1.wad -warp 1 1 -skill 3 -probe ${extra[@]+"${extra[@]}"} -events "$d/input/$m.txt" -frames "$frames" > "$d/input/$m-native$i.txt" 2>/dev/null || true
  done
done
python3 - "$d/input" <<'PY'
import re, sys
d = sys.argv[1]
def read(path):
    """per checkpoint: the probe states, the pistol's sounds; and every probe line, every frame hash"""
    marks, cur, probes, frames = {}, None, [], []
    for l in open(path):
        l = l.rstrip('\n')
        m = re.match(r'pisco: checkpoint (\S+) frame', l)
        if m: cur = m.group(1); marks[cur] = {'states': [], 'sounds': 0}; continue
        if l.startswith('frame '): frames.append(l)
        if l.startswith('probe '): probes.append(l)
        if cur is None: continue
        if l.startswith('sound ') and l.endswith(' pistol'): marks[cur]['sounds'] += 1
        m = re.match(r'probe \d+ tic (\d+) state 0 ammo (-?\d+) weapon \d+ psp -?\d+ attack (\d) angle (\w+) x (-?\d+) y (-?\d+)', l)
        if m: marks[cur]['states'].append(dict(tic=int(m[1]), ammo=int(m[2]), attack=int(m[3]), angle=int(m[4], 16), x=int(m[5]), y=int(m[6])))
    return marks, probes, frames
def shots(mk): s = mk['states']; return s[0]['ammo'] - s[-1]['ammo'] if s else 0
def turned(mk):  # signed, in degrees, right is negative
    s = mk['states']; a = (s[-1]['angle'] - s[0]['angle']) & 0xFFFFFFFF
    return (a - (1 << 32) if a >= 1 << 31 else a) * 360 / (1 << 32)
def moved(mk, upto=None):
    s = mk['states'] if upto is None else [t for t in mk['states'] if t['tic'] <= mk['states'][0]['tic'] + upto]
    return ((s[-1]['x'] - s[0]['x']) ** 2 + (s[-1]['y'] - s[0]['y']) ** 2) ** 0.5
fails = []
def check(name, ok, what):
    print(f"{'ok  ' if ok else 'FAIL'} {name}: {what}")
    if not ok: fails.append(name)
for m in ('classic', 'modern'):
    marks, probes, frames = read(f'{d}/{m}.txt')
    _, nprobes, nframes = read(f'{d}/{m}-native1.txt')
    _, _, nframes2 = read(f'{d}/{m}-native2.txt')
    print(f'{m}: {len(frames)} frames, {len(probes)} probe lines')
    # at most 2 frames of those apart (the screen melt's last ones draw pointer bytes too, the same twice by chance:
    # tests/gfx/doom.sh allows as many)
    apart = [f.split()[1] for f, n, n2 in zip(frames, nframes, nframes2) if n == n2 and f != n]
    same = len(frames) <= len(nframes) and len(apart) <= 2
    check(f'{m} native', probes == nprobes[:len(probes)] and same and len(probes) > 300,
          f'native doomgeneric given the same events: probe lines {"equal" if probes == nprobes[:len(probes)] else "differ"}; '
          f'frames equal on the {len([1 for n, n2 in zip(nframes[:len(frames)], nframes2) if n == n2])} of {len(frames)} native draws the same twice'
          + (f', but for {", ".join(apart)}' if apart else ''))
    if m == 'classic':
        for k in ('ctrl-left', 'ctrl-right', 'click'):
            check(f'{m} {k}', shots(marks[k]) == 1 and marks[k]['sounds'] == 1, f'one press: {shots(marks[k])} shot, {marks[k]["sounds"]} pistol sound')
        for k in ('ctrl-held', 'mouse-held'):
            check(f'{m} {k}', shots(marks[k]) >= 3 and marks[k]['sounds'] == shots(marks[k]), f'held: {shots(marks[k])} shots, {marks[k]["sounds"]} pistol sounds')
        for k in ('ctrl-released', 'mouse-released'):
            s = marks[k]['states']; late = [t for t in s if t['tic'] > s[0]['tic'] + 20]
            check(f'{m} {k}', late and all(t['attack'] == 0 for t in late) and late[0]['ammo'] == late[-1]['ammo'], 'released: no attack, no ammo spent, from 20 tics on')
        check(f'{m} turn-right', turned(marks['turn-right']) < -20 and moved(marks['turn-right']) == 0, f'mouse right: turned {turned(marks["turn-right"]):.1f} degrees, moved {moved(marks["turn-right"]):.0f}')
        check(f'{m} turn-left', turned(marks['turn-left']) > 10, f'mouse left: turned {turned(marks["turn-left"]):.1f} degrees')
        mf = marks['move-fire']
        check(f'{m} move-fire', moved(mf) > 100 and shots(mf) >= 1, f'Up and Ctrl together: moved {moved(mf):.0f}, {shots(mf)} shots')
        check(f'{m} w', moved(marks['w']) == 0, f'W is not bound in the classic controls: moved {moved(marks["w"]):.0f}')
    else:
        check(f'{m} w', moved(marks['w']) > 100, f'W: moved {moved(marks["w"]):.0f}')
        for k in ('s', 'a', 'd'): check(f'{m} {k}', moved(marks[k]) > 30, f'{k.upper()}: moved {moved(marks[k]):.0f}')
        a, dd = marks['a']['states'], marks['d']['states']
        check(f'{m} strafe', turned(marks['a']) == 0 and turned(marks['d']) == 0, 'A and D step aside, without turning')
        # (what is left of D's step aside: a unit or two; the mouse's 300 pixels up would be a hundred and more)
        check(f'{m} mouse-vertical', moved(marks['mouse-vertical']) < 8, f'the mouse up does not move the player: moved {moved(marks["mouse-vertical"]):.0f}')
        check(f'{m} turn-right', turned(marks['turn-right']) < -20, f'mouse right: turned {turned(marks["turn-right"]):.1f} degrees')
        check(f'{m} click', shots(marks['click']) == 1, f'a click: {shots(marks["click"])} shot')
        check(f'{m} up', moved(marks['up']) == 0 and turned(marks['up']) == 0, 'Up arrow is not bound to moving in the modern controls (it still works in the menus)')
print('PASS' if not fails else f'FAIL: {", ".join(fails)}'); raise SystemExit(1 if fails else 0)
PY
[ -z "${IN_CHROME:-}" ] || { rc=0; node "$root/tests/gfx/doominput-chrome.mjs" || rc=1; node "$root/tests/gfx/doomtouch-chrome.mjs" || rc=1; exit $rc; }
