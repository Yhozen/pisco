// SPDX-License-Identifier: GPL-2.0-or-later
// A spin-wait: the loop reads a word another thread will set, with and without the `pause` hint.
#![no_std]
use core::sync::atomic::{AtomicU32, Ordering};
#[panic_handler] fn panic(_: &core::panic::PanicInfo) -> ! { loop {} }
#[no_mangle] pub extern "C" fn wait_pause(f: &AtomicU32) -> u32 { while f.load(Ordering::Relaxed) == 0 { core::hint::spin_loop(); } f.load(Ordering::Relaxed) }
#[no_mangle] pub extern "C" fn wait_plain(f: &AtomicU32) -> u32 { while f.load(Ordering::Acquire) == 0 {} 7 }
