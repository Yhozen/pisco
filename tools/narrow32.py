#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/narrow32.py <app.wasm>: a peephole on the linked module (in place; needs wasm-tools). A 32-bit x86 result
# (R = (u32)(a + b)) is a 64-bit op and a mask to LLVM, which folds the C's (u64)((u32)a + (u32)b) back to it:
#   X; i64.add|sub|mul|or|xor|and; i64.const 4294967295; i64.and      (X: i64.const or local.get, the second operand)
# On x64 V8 does that as written: movabs/mov, a 64-bit op, then mov r32,r32. The same value is the op in 32 bits
# (whose result x64 zero-extends for free) on both operands wrapped:
#   i32.wrap_i64; X (as i32: i32.const, or local.get + i32.wrap_i64); i32.op; i64.extend_i32_u
# Also i64.shl by a constant below 32. Doom (site config) +2% in the guest, CoreMark neutral. The DWARF sections go
# (their code offsets would be stale: wasm-tools encodes the LEBs wasm-ld pads, the code is ~7% smaller).
# And (SPLIT128=0: not) a 16-byte copy, P1; P2; v128.load; v128.store with P a local.get or a constant, as two 8-byte
# copies: LLVM merges the copies of two 64-bit registers (a push or pop through the guest stack or c->r) into one
# v128, and a 16-byte load of two 8-byte stores just made cannot be forwarded from the store buffer (a stall of
# ~12 cycles). The value only moves, so the SSE code (whose v128 values are used) is not touched. mb/calls.c's call
# that saves 6 registers 8.0 -> 5.3 ns (C to wasm: 4.6); Doom (guest, 3 x 6 rounds) -0.7%, CoreMark +1%, gzip +1%.
import os,re,subprocess,sys
p=sys.argv[1]
L=subprocess.run(['wasm-tools','print',p],check=True,capture_output=True,text=True).stdout.split('\n')
ops={'i64.add':'i32.add','i64.sub':'i32.sub','i64.mul':'i32.mul','i64.or':'i32.or','i64.xor':'i32.xor','i64.and':'i32.and'}
split=os.environ.get('SPLIT128','1')!='0'
pure=re.compile(r'(local\.get \d+|i32\.const -?\d+|i64\.const -?\d+)')
ld=re.compile(r'v128\.load( offset=(\d+))?( align=\d+)?'); sd=re.compile(r'v128\.store( offset=(\d+))?( align=\d+)?')
out=[];i=0;n=0;ns=0
st=lambda k:L[k].strip() if k<len(L) else ''
while i<len(L):
    a,b,c,d=st(i),st(i+1),st(i+2),st(i+3)
    m1,m2=ld.fullmatch(c),sd.fullmatch(d)
    if split and m1 and m2 and pure.fullmatch(a) and pure.fullmatch(b):
        ind=L[i][:len(L[i])-len(L[i].lstrip())];x,y=int(m1.group(2) or 0),int(m2.group(2) or 0)
        # both halves loaded before either is stored (the copy may be a memmove's, of overlapping bytes)
        out+=[ind+a,ind+b,ind+'i64.load offset=%d align=1'%(x+8),ind+a,ind+b,ind+'i64.load offset=%d align=1'%x,
              ind+'i64.store offset=%d align=1'%y,ind+'i64.store offset=%d align=1'%(y+8)]
        i+=4; ns+=1; continue
    if c=='i64.const 4294967295' and d=='i64.and' and (b in ops or b=='i64.shl'):
        ind=L[i][:len(L[i])-len(L[i].lstrip())]
        m=re.fullmatch(r'i64\.const (-?\d+)',a)
        if m and (b!='i64.shl' or 0<=int(m.group(1))<32):
            v=int(m.group(1))&0xffffffff
            out+=[ind+'i32.wrap_i64',ind+'i32.const %d'%(v-(1<<32) if v>=1<<31 else v),ind+(ops.get(b) or 'i32.shl'),ind+'i64.extend_i32_u']; i+=4; n+=1; continue
        if b in ops and a.startswith('local.get '):
            out+=[ind+'i32.wrap_i64',L[i],ind+'i32.wrap_i64',ind+ops[b],ind+'i64.extend_i32_u']; i+=4; n+=1; continue
    out.append(L[i]); i+=1
t=p+'.narrow.wasm'
subprocess.run(['wasm-tools','parse','-o',t,'-'],check=True,input='\n'.join(out),text=True)
subprocess.run(['wasm-tools','strip','-d',r'^\.debug_','-o',t,t],check=True)
subprocess.run(['wasm-tools','validate','--features','all',t],check=True)
m=os.stat(p).st_mode; os.replace(t,p); os.chmod(p,m); print(f'narrow32: {n} 32-bit ops, {ns} 16-byte copies split',file=sys.stderr)
