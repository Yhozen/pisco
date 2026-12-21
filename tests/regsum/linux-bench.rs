// SPDX-License-Identifier: GPL-2.0-or-later
// fixtures/bench's five workloads and tests/regsum/work.rs's helper in a loop, as a static Linux x86-64 program
// with no C library (tests/regsum/linux.sh lifts it with the Linux runtime).
#![no_std]
#![no_main]
#[path = "../../fixtures/bench/src/work.rs"] mod work;
use core::arch::asm;
#[panic_handler] fn panic(_: &core::panic::PanicInfo) -> ! { unsafe { sys(231, 99, 0, 0, 0, 0, 0) }; loop {} }
unsafe fn sys(n: usize, a: usize, b: usize, c: usize, d: usize, e: usize, f: usize) -> usize {
    let r; asm!("syscall", inlateout("rax") n => r, in("rdi") a, in("rsi") b, in("rdx") c, in("r10") d, in("r8") e, in("r9") f, lateout("rcx") _, lateout("r11") _, options(nostack)); r }
fn out(s: &[u8]) { unsafe { sys(1, 1, s.as_ptr() as usize, s.len(), 0, 0, 0) }; }
fn num(mut v: u64) { let mut b = [0u8; 20]; let mut i = 20; loop { i -= 1; b[i] = b'0' + (v % 10) as u8; v /= 10; if v == 0 { break; } } out(&b[i..]); }
fn hex(v: u64) { let mut b = [0u8; 16]; for i in 0..16 { let d = (v >> (60 - 4 * i)) & 15; b[i] = if d < 10 { b'0' + d as u8 } else { b'a' + d as u8 - 10 }; } out(&b); }
fn now() -> u64 { let mut ts = [0u64; 2]; unsafe { sys(228, 1, ts.as_mut_ptr() as usize, 0, 0, 0, 0) }; ts[0] * 1_000_000 + ts[1] / 1000 }
unsafe fn alloc<T>(n: usize) -> &'static mut [T] { let p = sys(9, 0, n * core::mem::size_of::<T>(), 3, 0x22, usize::MAX, 0); core::slice::from_raw_parts_mut(p as *mut T, n) }
#[inline(never)] fn mix(h: u64, x: u64) -> u64 { (h ^ x).wrapping_mul(0x100000001b3).rotate_left(17) }
#[inline(never)] fn loop_mix(n: u64) -> u64 { let mut h = 0xcbf29ce484222325u64; for i in 0..n { h = mix(h, i); } h }
fn line(name: &[u8], us: u64, r: u64) { out(name); out(b"  "); num(us / 1000); out(b" ms  checksum "); hex(r); out(b"\n"); }
// the kernel enters _start with rsp on a 16-byte boundary; a function expects it 8 past one
core::arch::global_asm!(".globl _start", "_start:", "xor ebp, ebp", "and rsp, -16", "call bench_main", "ud2");
#[no_mangle] pub unsafe extern "C" fn bench_main() -> ! {
    let mut m = work::Mem { bytes: alloc(work::BYTES), words: alloc(work::WORDS), table: alloc(work::TABLE), vecs: alloc(work::VECS) };
    for k in 0..5 { let t = now(); let r = work::run(k, &mut m); line(work::NAMES[k].as_bytes(), now() - t, r); }
    let t = now(); let r = loop_mix(core::hint::black_box(100_000_000)); line(b"helper  mix in a loop 100M", now() - t, r);
    sys(231, 0, 0, 0, 0, 0, 0); loop {}
}
#[no_mangle] pub unsafe extern "C" fn memcpy(d: *mut u8, s: *const u8, n: usize) -> *mut u8 { let mut i = 0; while i < n { core::ptr::write_volatile(d.add(i), *s.add(i)); i += 1; } d }
#[no_mangle] pub unsafe extern "C" fn memmove(d: *mut u8, s: *const u8, n: usize) -> *mut u8 { if (d as usize) < (s as usize) { memcpy(d, s, n) } else { let mut i = n; while i > 0 { i -= 1; core::ptr::write_volatile(d.add(i), *s.add(i)); } d } }
#[no_mangle] pub unsafe extern "C" fn memset(d: *mut u8, c: i32, n: usize) -> *mut u8 { let mut i = 0; while i < n { core::ptr::write_volatile(d.add(i), c as u8); i += 1; } d }
#[no_mangle] pub unsafe extern "C" fn memcmp(a: *const u8, b: *const u8, n: usize) -> i32 { let mut i = 0; while i < n { let (x, y) = (core::ptr::read_volatile(a.add(i)), *b.add(i)); if x != y { return x as i32 - y as i32; } i += 1; } 0 }
#[no_mangle] pub extern "C" fn rust_eh_personality() {}   // libcore's unwind tables name it; nothing unwinds (panic=abort)
