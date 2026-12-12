// SPDX-License-Identifier: GPL-2.0-or-later
// Call-heavy guest code for the register-summary experiment (docs/research/register-summaries.md).
// Built three ways from this one file: an x86-64 ELF to lift, a wasm32 module (wasm as a compiler would write
// it), and a native program (`--cfg native`), each timed by tests/regsum/run.sh.
#![cfg_attr(not(native), no_std)]
#[inline(never)] pub fn fib(n: u32) -> u64 { if n < 2 { n as u64 } else { fib(n - 1) + fib(n - 2) } }
// a small helper called from a hot loop, the shape of the non-inlined vector and hash helpers of game code
#[inline(never)] pub fn mix(h: u64, x: u64) -> u64 { (h ^ x).wrapping_mul(0x100000001b3).rotate_left(17) }
#[inline(never)] #[no_mangle] pub extern "C" fn loop_mix(n: u64) -> u64 {
    let mut h = 0xcbf29ce484222325; let mut i = 0; while i < n { h = mix(h, i); i += 1; } h }
#[inline(never)] #[no_mangle] pub extern "C" fn run_fib(n: u32) -> u64 { fib(n) }
#[cfg(not(native))] #[panic_handler] fn panic(_: &core::panic::PanicInfo) -> ! { loop {} }
#[cfg(native)] fn main() {
    let a: Vec<u64> = std::env::args().skip(1).map(|s| s.parse().unwrap()).collect();
    let time = |f: &dyn Fn() -> u64| { let mut best = f64::MAX; let mut r = 0;
        for _ in 0..5 { let t = std::time::Instant::now(); r = f(); best = best.min(t.elapsed().as_secs_f64() * 1e3); } (r, best) };
    let (r, ms) = time(&|| run_fib(std::hint::black_box(a[0] as u32))); println!("fib {r:x} {ms:.1}");
    let (r, ms) = time(&|| loop_mix(std::hint::black_box(a[1]))); println!("mix {r:x} {ms:.1}");
}
