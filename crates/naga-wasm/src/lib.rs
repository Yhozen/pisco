// SPDX-License-Identifier: GPL-2.0-or-later
//! naga as WebAssembly for a page that translates Direct3D 12 shaders: bytes in, text out, through the module's memory.
//! take(n) gives n bytes of room, wgsl_of and wgsl_check read them (and free them); the answer's text lies at said() and is
//! said_len() bytes long, until the next call. They return 1, or 0 when the text says what is wrong.
#[path = "../../native-gpu/src/wgsl.rs"]
mod wgsl;
use std::cell::RefCell;
thread_local! { static SAID: RefCell<String> = const { RefCell::new(String::new()) }; }

#[unsafe(no_mangle)]
pub extern "C" fn take(n: usize) -> *mut u8 { Box::into_raw(vec![0u8; n].into_boxed_slice()) as *mut u8 }
fn answer(r: Result<String, String>) -> u32 { let ok = r.is_ok(); SAID.with(|s| *s.borrow_mut() = r.unwrap_or_else(|e| e)); ok as u32 }
/// # Safety
/// `at` and `n` are a take()'s
unsafe fn given(at: *mut u8, n: usize) -> Box<[u8]> { unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(at, n)) } }
/// # Safety
/// as given()
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wgsl_of(at: *mut u8, n: usize) -> u32 { answer(wgsl::of(&unsafe { given(at, n) })) }
/// # Safety
/// as given()
#[unsafe(no_mangle)]
pub unsafe extern "C" fn wgsl_check(at: *mut u8, n: usize) -> u32 { answer(wgsl::check(&unsafe { given(at, n) }).map(|()| String::new())) }
#[unsafe(no_mangle)]
pub extern "C" fn said() -> *const u8 { SAID.with(|s| s.borrow().as_ptr()) }
#[unsafe(no_mangle)]
pub extern "C" fn said_len() -> usize { SAID.with(|s| s.borrow().len()) }
