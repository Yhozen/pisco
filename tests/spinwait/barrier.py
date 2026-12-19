#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# barrier.py <lifted.c> <out.c>: puts a barrier at the head of every loop of the lifted C, i.e. after each label a
# later `goto` in the same function jumps back to. The barrier, __atomic_signal_fence, emits no instruction; it
# tells clang that memory may have changed, so a guest load is not moved out of the loop.
import re, sys
LABEL = re.compile(r'^(L_[0-9a-f]+):;'); GOTO = re.compile(r'goto (L_[0-9a-f]+);')
def main():
    lines = open(sys.argv[1]).read().split('\n'); start, n = 0, 0
    for end in [i for i, l in enumerate(lines) if l == '}'] + [len(lines)]:   # one function at a time
        at = {m.group(1): i for i in range(start, end) if (m := LABEL.match(lines[i]))}
        heads = {t for i in range(start, end) for t in GOTO.findall(lines[i]) if t in at and at[t] <= i}
        for t in heads: lines[at[t]] += '__atomic_signal_fence(__ATOMIC_SEQ_CST);'; n += 1
        start = end + 1
    open(sys.argv[2], 'w').write('\n'.join(lines))
    print('%d loop heads' % n, file=sys.stderr)
main()
