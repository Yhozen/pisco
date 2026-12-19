// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/a64interp: a bytecode interpreter, the shape of a script engine without its JIT (a switch that clang
// compiles to a jump table, so each bytecode is a br through a register to a block of the same function). work(0)
// runs a 36-bytecode loop 3 million times, work(1) 30000 times (a frame's worth). With msgsend.S of
// fixtures/a64bench for _start
typedef unsigned char u8; typedef unsigned int u32; typedef unsigned long long u64;
enum { PUSH, ADD, SUB, MUL, XOR, DUP, SWAP, DROP, JNZ, DEC, LOAD, STORE, SHL, SHR, AND, OR, HALT };
static u64 mem[16];
__attribute__((noinline)) u64 run_vm(const u8 *code, u64 n) {
  u64 st[64]; int sp = 0; u32 pc = 0; st[sp++] = n;
  for (;;) {
    u8 op = code[pc++];
    switch (op) {
    case PUSH: st[sp++] = code[pc++]; break;
    case ADD: sp--; st[sp - 1] += st[sp]; break;
    case SUB: sp--; st[sp - 1] -= st[sp]; break;
    case MUL: sp--; st[sp - 1] *= st[sp]; break;
    case XOR: sp--; st[sp - 1] ^= st[sp]; break;
    case DUP: st[sp] = st[sp - 1]; sp++; break;
    case SWAP: { u64 t = st[sp - 1]; st[sp - 1] = st[sp - 2]; st[sp - 2] = t; break; }
    case DROP: sp--; break;
    case JNZ: { u8 t = code[pc++]; if (st[--sp]) pc = t; break; }
    case DEC: st[sp - 1]--; break;
    case LOAD: st[sp - 1] = mem[st[sp - 1] & 15]; break;
    case STORE: sp -= 2; mem[st[sp + 1] & 15] = st[sp]; break;
    case SHL: sp--; st[sp - 1] <<= st[sp] & 63; break;
    case SHR: sp--; st[sp - 1] >>= st[sp] & 63; break;
    case AND: sp--; st[sp - 1] &= st[sp]; break;
    case OR: sp--; st[sp - 1] |= st[sp]; break;
    case HALT: return st[sp - 1] ^ mem[0] ^ mem[1];
    default: return ~0ull;
    }
  }
}
// loop: counter on the stack; mem[0] = mem[0] * 31 + counter ^ (mem[1] >> 3); mem[1] += counter << 2
static const u8 prog[] = {
  /*0*/ DUP, PUSH, 0, LOAD, PUSH, 31, MUL, ADD, PUSH, 1, LOAD, PUSH, 3, SHR, XOR, PUSH, 0, STORE,
  /*18*/ DUP, PUSH, 2, SHL, PUSH, 1, LOAD, ADD, PUSH, 1, STORE,
  /*29*/ DEC, DUP, JNZ, 0, PUSH, 7, HALT };
u64 work(u64 k) {
  switch (k) {
  case 0: return run_vm(prog, 3000000);
  case 1: return run_vm(prog, 30000);
  }
  return ~0ull;
}
