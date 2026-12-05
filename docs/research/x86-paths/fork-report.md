# Report to the x86-64 fork of unkernel

For issue 92 of `pithings/unkernel` (the fork, `JeremySu0818/unkernel`, has its issues turned off). Not posted yet:
this workspace's GitHub token cannot comment outside its own repository, so the text below is to be pasted by hand.
The links point to this repository at a fixed commit.

---

Thanks for the x86-64 front end. We ran release `v0.2.0-261127-3b71fa5-x64.2` (`unkernel.wasm`, sha256 `3ae536ee…51be`) on the upstream SDK `unkernel@0.2.0-261127-3b71fa5` under Node 24, one CPU, and it booted unchanged. Our process and libc tests printed what they print natively: fork, pipes, exec, signals, and a longjmp across a fork.

Our instruction tests found two bugs and some slow paths. Each comes with a small static test program built with musl. The expected output is what the program prints on an x86-64 CPU.

**1. Scalar SSE and AVX arithmetic with a memory operand reads 16 bytes, not 4 or 8.**
When the operand is the last bytes of a mapping and the next page is unmapped, these instructions fault with SIGSEGV at the next page. This happens with the JIT on and with it off:

`addss`, `subss`, `mulss`, `divss`, `minss`, `maxss`, `sqrtss`, `addsd`, `mulsd`, `divsd`, `sqrtsd`, `cvtss2sd`, `cvtsd2ss`, `vaddss`, `vfmadd231ss`

These read correctly: `movss`, `movsd`, `movd`, `movq`, `comiss`, `ucomisd`, `cvttss2si`, `pinsrd`, `vbroadcastss`.

A `malloc` buffer that ends on a page boundary is enough: a loop summing floats faults at the last element.
- [ssemem.c](https://github.com/Yhozen/pisco/blob/473f0a2287d615035d7a611f22f91bb5bcaaa5ac/tools/x64/repro/ssemem.c): 24 instructions, each with its operand at the end of a mapping. It prints each result, or the signal.
- [float.c](https://github.com/Yhozen/pisco/blob/473f0a2287d615035d7a611f22f91bb5bcaaa5ac/tools/x64/repro/float.c): a 4x4 transform over 1024 vectors, then a sum. On a fault it prints the address and the registers.

**2. `vdpps` and `vtestps` raise SIGILL**, although `/proc/cpuinfo` lists AVX2, so programs built for that CPU take those paths (`_mm_dp_ps`, `_mm256_testc_ps`).
[avx-each.sh](https://github.com/Yhozen/pisco/blob/473f0a2287d615035d7a611f22f91bb5bcaaa5ac/tools/x64/avx-each.sh) runs our 120 AVX/AVX2/FMA/BMI checks ([avx.c](https://github.com/Yhozen/pisco/blob/473f0a2287d615035d7a611f22f91bb5bcaaa5ac/fixtures/avx/avx.c), built with `-march=znver2`) one at a time. The other 118 match the CPU exactly.

**3. Slow paths.** Times on 4 MiB, against the upstream aarch64 kernel from the same SDK:

| Command | x86-64 (this release) | aarch64 (upstream) |
| --- | --- | --- |
| `sha256sum` | 4.1 s | 0.2 s |
| `sha1sum` | 2.1 s | 0.23 s |
| `head -c 4M /dev/zero > file` | about 2.2 s | under 0.1 s |
| `md5sum` | 0.36 s | 0.13 s |

busybox takes the SHA-NI path because `sha_ni` is advertised. Plain integer code (fib, FNV-1a, heapsort, random loads) otherwise runs at 1.4 to 2.8 times aarch64's time.

The harness that runs all of this and compares each program with its native run is [tests/x64.sh](https://github.com/Yhozen/pisco/blob/473f0a2287d615035d7a611f22f91bb5bcaaa5ac/tests/x64.sh). Happy to rerun it on a newer build.
