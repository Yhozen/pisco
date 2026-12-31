// SPDX-License-Identifier: GPL-2.0-or-later
// What pisco and pisco-steam ask Windows for: a text of the registry (where Steam says it is), and Windows' own folder.
// Both come from the system, not from a variable of whoever started the program
#![allow(dead_code)] // (pisco and pisco-steam each use a part)
use std::path::PathBuf;

const CURRENT_USER: isize = 0x8000_0001_u32 as i32 as isize;
#[link(name = "advapi32")] unsafe extern "system" {
    fn RegGetValueW(key: isize, sub: *const u16, name: *const u16, flags: u32, kind: *mut u32, data: *mut u16, bytes: *mut u32) -> i32;
}
#[link(name = "kernel32")] unsafe extern "system" { fn GetSystemWindowsDirectoryW(at: *mut u16, size: u32) -> u32; }

pub fn wide(s: &str) -> Vec<u16> { s.encode_utf16().chain([0]).collect() }
/// A text (REG_SZ) below HKEY_CURRENT_USER
pub fn text(sub: &str, name: &str) -> Option<String> {
    let (sub, name, mut buf, mut bytes) = (wide(sub), wide(name), vec![0u16; 1024], 2048u32);
    // SAFETY: both names end in a zero, and `bytes` is the buffer's size; Windows writes a zero at the text's end
    let r = unsafe { RegGetValueW(CURRENT_USER, sub.as_ptr(), name.as_ptr(), 2 /* RRF_RT_REG_SZ */, std::ptr::null_mut(), buf.as_mut_ptr(), &mut bytes) };
    if r != 0 { return None; }
    let n = buf.iter().position(|c| *c == 0)?;
    String::from_utf16(&buf[..n]).ok().filter(|s| !s.is_empty())
}
/// C:\Windows: a program started with an empty environment needs it (SystemRoot) to load the system's libraries
pub fn windows() -> PathBuf {
    let mut b = [0u16; 260];
    // SAFETY: the buffer has the size given
    let n = unsafe { GetSystemWindowsDirectoryW(b.as_mut_ptr(), b.len() as u32) } as usize;
    PathBuf::from(String::from_utf16_lossy(&b[..n.min(b.len())]))
}
