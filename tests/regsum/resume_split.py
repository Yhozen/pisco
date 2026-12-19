#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# resume_split.py <lifted.c> <out.c>: the second experiment of docs/research/register-summaries.md.
#
# A Linux title's function can be entered at a return address (c->resume: a forked process, a signal, a longjmp),
# so the lifter starts it with `switch(c->resume){case <return address>: goto L_<return address>; ...}`. Each case
# is a second way into whatever loop holds that call. clang then sees a loop with two entries, which its loop
# passes skip: the registers the loop uses are stored to and loaded from the Cpu struct on every iteration.
#
# This moves the switch into a cold copy of the function, fr_<addr>, and leaves f_<addr> with one entry:
#   void f_X(Cpu*c){ if (c->resume) { fr_X(c); return; } ...the body, entered at its start only... }
# A function that calls nothing has no cases and is left alone.
import re, sys
HEAD = re.compile(r'^void f_([0-9a-f]+)\(Cpu\*__restrict c\)\{Flags f=\{0\};\(void\)f;(if\(__builtin_expect\(c->resume!=0,0\)\)\{u64 at=c->resume;c->resume=0;switch\(at\)\{(.*?)\}rt_unimpl\(at\);\})(goto L_[0-9a-f]+;)$')
def main():
    out, cur, n = [], None, 0
    for line in open(sys.argv[1]).read().split('\n'):
        m = HEAD.match(line)
        if m and m.group(3):
            cur = {'addr': m.group(1), 'head': line, 'goto': m.group(4), 'body': []}; continue
        if cur is None: out.append(line); continue
        cur['body'].append(line)
        if line == '}':
            a, body = cur['addr'], '\n'.join(cur['body'])
            out.append('static __attribute__((cold,noinline)) ' + cur['head'].replace('void f_%s(' % a, 'void fr_%s(' % a, 1) + '\n' + body)
            out.append('void f_%s(Cpu*__restrict c){Flags f={0};(void)f;if(__builtin_expect(c->resume!=0,0)){fr_%s(c);return;}%s\n%s' % (a, a, cur['goto'], body))
            cur = None; n += 1
    open(sys.argv[2], 'w').write('\n'.join(out))
    print('%d functions split' % n, file=sys.stderr)
main()
