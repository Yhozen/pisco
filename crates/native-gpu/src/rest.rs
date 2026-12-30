// SPDX-License-Identifier: MIT
//! A short rest of a thread that has nothing to do. An app's threads wait for each other in loops of yields, and one that
//! came back at once kept its core at full power: on a laptop that power is taken from the GPU's.
use napi_derive::napi;
use std::time::{Duration, Instant};

/// `us` microseconds, or a little more. The core waits in a light sleep of its own where it has one (`tpause`: Intel's
/// since 2020), without the system: its shortest sleep is far longer. Else the thread yields until the time is over.
#[napi]
pub fn rest(us: u32) {
    N.fetch_add(1, std::sync::atomic::Ordering::Relaxed);   // TRACE
    #[cfg(target_arch = "x86_64")]
    if let Some(rate) = ticks() {
        // SAFETY: the instructions are there (ticks), and touch no memory
        unsafe {
            let end = std::arch::x86_64::_rdtsc() + us as u64 * rate;
            // (it may wake before: an interrupt, or the longest rest the system allows)
            while std::arch::x86_64::_rdtsc() < end {
                std::arch::asm!(".byte 0x66, 0x0f, 0xae, 0xf1", in("ecx") 0, in("edx") (end >> 32) as u32, inout("eax") end as u32 => _, options(nomem, nostack));   // (tpause ecx: 0, the deeper of the two)
            }
        }
        return;
    }
    let end = Instant::now() + Duration::from_micros(us as u64);
    loop { std::thread::yield_now(); if Instant::now() >= end { return; } }
}

/// The time stamp counter's ticks a microsecond, on a CPU with `tpause`
#[cfg(target_arch = "x86_64")]
fn ticks() -> Option<u64> {
    static TICKS: std::sync::OnceLock<Option<u64>> = std::sync::OnceLock::new();
    *TICKS.get_or_init(|| {
        use std::arch::x86_64::{__cpuid, __cpuid_count, _rdtsc};
        if __cpuid(0).eax < 7 || __cpuid_count(7, 0).ecx & 1 << 5 == 0 { return None; }
        let (t, at) = unsafe { (Instant::now(), _rdtsc()) }; while t.elapsed() < Duration::from_micros(500) { std::hint::spin_loop(); }
        Some((unsafe { _rdtsc() } - at) * 1000 / t.elapsed().as_nanos().max(1) as u64).filter(|n| *n > 0)
    })
}
/// The system's clock for sleeps, as fine as an app has it that asks (`timeBeginPeriod(1)`): Windows' own is of 15.6 ms, and
/// a sleep of 1 ms took that long. For this process, also while its window is covered. Elsewhere sleeps are fine already.
pub fn fine_sleeps() {
    #[cfg(windows)]
    // SAFETY: two calls that take numbers and a structure of three
    unsafe {
        #[link(name = "winmm")] unsafe extern "system" { fn timeBeginPeriod(ms: u32) -> u32; }
        #[link(name = "kernel32")] unsafe extern "system" { fn GetCurrentProcess() -> *mut std::ffi::c_void; fn SetProcessInformation(h: *mut std::ffi::c_void, class: i32, p: *const [u32; 3], n: u32) -> i32; }
        timeBeginPeriod(1);
        SetProcessInformation(GetCurrentProcess(), 4, &[1, 4, 0], 12);   // (ProcessPowerThrottling: version, IGNORE_TIMER_RESOLUTION, never)
    }
}

static N: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);   // TRACE
#[napi] pub fn rested() -> u32 { N.load(std::sync::atomic::Ordering::Relaxed) }   // TRACE
