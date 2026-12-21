#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# locals.py <lifted.c> <out.c>: the third experiment of docs/research/register-summaries.md, and the simplest.
#
# Every lifted function keeps the sixteen registers in a local array (clang's SROA makes them SSA values) and
# copies all of them to the Cpu struct before each call that is given `c`, and back after it; before a return and
# before a trap it copies them out. No analysis, no summary, nothing left out: indirect calls, imports, system
# calls, x87 and vectors work as they do today. What it costs is 16 stores and 16 loads around each call; what it
# buys is that inside the function no guest store, loop shape or barrier can force a register into memory.
import re, sys
HEAD = re.compile(r'^((?:static )?void [fb]_[0-9a-f]+\(Cpu\*__restrict c(?:,u64 resume)?\)\{Flags f=\{0\};\(void\)f;)(.*)$')
CALL = re.compile(r'\b[A-Za-z_][A-Za-z_0-9]*\(c[,)]')
def sync_calls(line):
    out, pos = [], 0
    for m in CALL.finditer(line):
        if m.start() < pos: continue
        i = line.index('(', m.start()) + 1; depth = 1
        while depth: depth += (line[i] == '(') - (line[i] == ')'); i += 1
        out.append(line[pos:m.start()] + '(SO,' + line[m.start():i] + ',SI)'); pos = i
    return ''.join(out) + line[pos:]
def main():
    out, inside, n = [], False, 0
    for line in open(sys.argv[1]).read().split('\n'):
        m = HEAD.match(line)
        if m:   # the registers come in after the prelude's own reads of c (resume, the landing)
            out.append('#undef R\n#define R rr'); inside = True; n += 1
            out.append(m.group(1) + 'u64 rr[16];SI;' + m.group(2)); continue
        if inside and line == '}': inside = False; out.append(line); out.append('#undef R\n#define R (c->r)'); continue
        if inside:
            line = sync_calls(line)
            line = re.sub(r'\b(rt_trap|rt_unimpl)\(', r'SO,\1(', line).replace('return;', '{SO;return;}')
        out.append(line)
    src = '\n'.join(out)
    src = src.replace('#include "cpu.h"', '#include "cpu.h"\n#define SO ((void)__builtin_memcpy(c->r,rr,sizeof rr))\n#define SI ((void)__builtin_memcpy(rr,c->r,sizeof rr))', 1)
    open(sys.argv[2], 'w').write(src)
    print('%d functions keep their registers in locals' % n, file=sys.stderr)
main()
