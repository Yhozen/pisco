#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# instrument.py <lifted.c> <out.c> [--skip-stack]: the memory-cost experiment (docs/research/memory-costs.md).
# Renames every guest-memory access the lifted C assigns to (M8(..)=, M32(..)|=, MV(..)= and so on) from M* to
# S*, the store macros of tests/memcost/cpu-patch.h, so a build can mark what a store dirtied. --skip-stack leaves
# stores whose address starts at rsp or rbp as they are (a frame's locals and spills).
import re, sys
ACC = re.compile(r'\bM(8|16|32|64|F32|F64|V)\(')
ASSIGN = re.compile(r'\s*(=(?!=)|\+=|-=|\|=|&=|\^=|<<=|>>=|\+\+|--)')
STACK = re.compile(r'^\(?R\[(4|5|RSP)\]')
def main():
    src = open(sys.argv[1]).read(); skip = '--skip-stack' in sys.argv
    out, pos, n, kept = [], 0, 0, 0
    for m in ACC.finditer(src):
        i = m.end(); depth = 1
        while depth:   # the matching parenthesis
            ch = src[i]; depth += (ch == '(') - (ch == ')'); i += 1
        if not ASSIGN.match(src, i): continue
        if skip and STACK.match(src[m.end():i - 1]): kept += 1; continue
        out.append(src[pos:m.start()]); out.append('S' + m.group(1) + '('); pos = m.end(); n += 1
    out.append(src[pos:])
    open(sys.argv[2], 'w').write(''.join(out))
    print('%d stores marked, %d stack stores left' % (n, kept), file=sys.stderr)
main()
