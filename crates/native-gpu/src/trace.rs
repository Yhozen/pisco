// temporary: a timeline and a sampler
use std::{sync::{Mutex, OnceLock, atomic::{AtomicU32, AtomicBool, Ordering::Relaxed}}, time::Instant};
use napi_derive::napi;
static T0: OnceLock<Instant> = OnceLock::new(); pub static ON: AtomicBool = AtomicBool::new(false); static SPANS: Mutex<Vec<(u8, String, f64, f64)>> = Mutex::new(vec![]);
pub fn now() -> f64 { T0.get_or_init(Instant::now).elapsed().as_nanos() as f64 / 1e6 }
pub fn span(lane: u8, what: String, a: f64, b: f64) { if ON.load(Relaxed) { SPANS.lock().unwrap().push((lane, what, a, b)); } }
#[napi] pub fn trace_now() -> f64 { now() }
#[napi] pub fn trace_on(on: bool) { ON.store(on, Relaxed); }
#[napi] pub fn trace_take() -> String { serde_json::json!(std::mem::take(&mut *SPANS.lock().unwrap())).to_string() }
pub static TID: AtomicU32 = AtomicU32::new(0);
const DEEP: usize = 48;
static SAMPLES: Mutex<Vec<[u64; DEEP]>> = Mutex::new(vec![]);
#[cfg(windows)]
mod w {
    use std::ffi::c_void;
    #[repr(C, align(16))] pub struct Ctx(pub [u8; 1232]);
    #[link(name = "kernel32")] unsafe extern "system" {
        pub fn GetCurrentThreadId() -> u32; pub fn OpenThread(a: u32, i: i32, t: u32) -> *mut c_void; pub fn SuspendThread(h: *mut c_void) -> u32; pub fn ResumeThread(h: *mut c_void) -> u32;
        pub fn GetThreadContext(h: *mut c_void, c: *mut Ctx) -> i32; pub fn RtlLookupFunctionEntry(pc: u64, base: *mut u64, t: *mut c_void) -> *mut c_void;
        pub fn RtlVirtualUnwind(k: u32, base: u64, pc: u64, f: *mut c_void, c: *mut Ctx, d: *mut *mut c_void, e: *mut u64, p: *mut c_void) -> *mut c_void;
        pub fn GetModuleHandleExW(f: u32, a: *const u16, h: *mut *mut c_void) -> i32; pub fn GetModuleFileNameW(h: *mut c_void, s: *mut u16, n: u32) -> u32;
    }
}
#[cfg(windows)] pub fn here() { TID.store(unsafe { w::GetCurrentThreadId() }, Relaxed); }
#[cfg(not(windows))] pub fn here() {}
#[cfg(not(windows))] #[napi] pub fn sample(_ms: u32) {}
#[cfg(not(windows))] #[napi] pub fn samples() -> String { String::new() }
#[cfg(windows)] #[napi]
pub fn sample(ms: u32) {
    std::thread::spawn(move || unsafe {
        let h = w::OpenThread(0x5A, 0, TID.load(Relaxed)); let end = now() + ms as f64; let mut c = Box::new(w::Ctx([0; 1232])); let mut out: Vec<[u64; DEEP]> = Vec::with_capacity(200000);
        let get = |c: &w::Ctx, o: usize| u64::from_le_bytes(c.0[o..o + 8].try_into().unwrap());
        while now() < end && out.len() < 200000 {
            let mut s = [0u64; DEEP]; let t = Instant::now(); while t.elapsed().as_micros() < 250 { std::hint::spin_loop(); }
            if w::SuspendThread(h) == u32::MAX { break; }
            c.0[0x30..0x34].copy_from_slice(&0x10000Bu32.to_le_bytes());
            if w::GetThreadContext(h, &mut *c) != 0 {
                for k in 0..DEEP {
                    let pc = get(&c, 0xF8); if pc == 0 { break; } s[k] = pc; let mut base = 0u64; let f = w::RtlLookupFunctionEntry(pc, &mut base, std::ptr::null_mut());
                    if f.is_null() { let sp = get(&c, 0x98); if sp == 0 { break; } let ret = *(sp as *const u64); c.0[0xF8..0x100].copy_from_slice(&ret.to_le_bytes()); c.0[0x98..0xA0].copy_from_slice(&(sp + 8).to_le_bytes()); if k > 0 { break; } continue; }
                    let (mut d, mut e) = (std::ptr::null_mut(), 0u64); w::RtlVirtualUnwind(0, base, pc, f, &mut *c, &mut d, &mut e, std::ptr::null_mut());
                }
            }
            w::ResumeThread(h); out.push(s);
        }
        *SAMPLES.lock().unwrap() = out;
    });
}
#[cfg(windows)] #[napi]
pub fn samples() -> String {
    let mut names = std::collections::HashMap::<u64, String>::new(); let mut o = String::new();
    for s in SAMPLES.lock().unwrap().iter() {
        for pc in s.iter().take_while(|p| **p != 0) { unsafe {
            let mut h = std::ptr::null_mut(); w::GetModuleHandleExW(6, *pc as *const u16, &mut h);
            let n = names.entry(h as u64).or_insert_with(|| { let mut b = [0u16; 512]; let n = w::GetModuleFileNameW(h, b.as_mut_ptr(), 512); String::from_utf16_lossy(&b[..n as usize]).rsplit('\\').next().unwrap_or("").to_string() });
            o += &format!("{}+{:x};", n, pc.wrapping_sub(h as u64)); } }
        o += "\n";
    }
    o
}

#[cfg(not(windows))] #[napi] pub fn sample_all(_ms: u32) -> String { String::new() }
#[cfg(windows)]
mod all {
    use std::ffi::c_void;
    #[repr(C)] pub struct Entry { pub size: u32, pub usage: u32, pub tid: u32, pub pid: u32, pub pri: i32, pub d: i32, pub flags: u32 }
    #[link(name = "kernel32")] unsafe extern "system" {
        pub fn CreateToolhelp32Snapshot(f: u32, p: u32) -> *mut c_void; pub fn Thread32First(h: *mut c_void, e: *mut Entry) -> i32; pub fn Thread32Next(h: *mut c_void, e: *mut Entry) -> i32; pub fn GetCurrentProcessId() -> u32;
        pub fn QueryThreadCycleTime(h: *mut c_void, c: *mut u64) -> i32; pub fn GetThreadDescription(h: *mut c_void, s: *mut *mut u16) -> i32;
    }
}
/// every thread: its cycles, and where it is when it runs: { name: [cycles, { module: samples }] }
#[cfg(windows)] #[napi]
pub fn sample_all(ms: u32) {
    std::thread::spawn(move || unsafe {
        let me = w::GetCurrentThreadId(); let mut list = vec![]; let snap = all::CreateToolhelp32Snapshot(4, 0); let mut e = all::Entry { size: 28, usage: 0, tid: 0, pid: 0, pri: 0, d: 0, flags: 0 }; let pid = all::GetCurrentProcessId();
        let mut ok = all::Thread32First(snap, &mut e); while ok != 0 { if e.pid == pid && e.tid != me { let h = w::OpenThread(0x5A | 0x800, 0, e.tid); if !h.is_null() {
            let mut p = std::ptr::null_mut(); let name = if all::GetThreadDescription(h, &mut p) >= 0 && !p.is_null() { let mut n = 0; while *p.add(n) != 0 { n += 1; } String::from_utf16_lossy(std::slice::from_raw_parts(p, n)) } else { String::new() };
            let mut c = 0; all::QueryThreadCycleTime(h, &mut c); list.push((h, format!("{} {}", e.tid, name), c, c, std::collections::HashMap::<String, u32>::new())); } } ok = all::Thread32Next(snap, &mut e); }
        let end = now() + ms as f64; let mut c = Box::new(w::Ctx([0; 1232])); let get = |c: &w::Ctx, o: usize| u64::from_le_bytes(c.0[o..o + 8].try_into().unwrap()); let mut names = std::collections::HashMap::<u64, String>::new();
        while now() < end {
            for (h, name_of, _, last, by) in list.iter_mut() {
                let mut y = 0; all::QueryThreadCycleTime(*h, &mut y); let ran = y.wrapping_sub(*last); *last = y; if ran < 200000 { continue; }
                if w::SuspendThread(*h) == u32::MAX { continue; } c.0[0x30..0x34].copy_from_slice(&0x10000Bu32.to_le_bytes()); let mut st = [0u64; 24]; let deep = list_deep(name_of); let most = if deep { 24 } else { 6 };
                if w::GetThreadContext(*h, &mut *c) != 0 { for k in 0..most { let pc = get(&c, 0xF8); if pc == 0 { break; } st[k] = pc; let mut base = 0u64; let f = w::RtlLookupFunctionEntry(pc, &mut base, std::ptr::null_mut());
                    if f.is_null() { break; } let (mut d, mut e) = (std::ptr::null_mut(), 0u64); w::RtlVirtualUnwind(0, base, pc, f, &mut *c, &mut d, &mut e, std::ptr::null_mut()); } }
                w::ResumeThread(*h);
                let mut key = String::new(); for (k, pc) in st.iter().take_while(|p| **p != 0).enumerate() { let mut m = std::ptr::null_mut(); let got = w::GetModuleHandleExW(6, *pc as *const u16, &mut m); let n = if got == 0 { "JIT".to_string() } else { names.entry(m as u64).or_insert_with(|| { let mut b = [0u16; 512]; let n = w::GetModuleFileNameW(m, b.as_mut_ptr(), 512); String::from_utf16_lossy(&b[..n as usize]).rsplit('\\').next().unwrap_or("").to_string() }).clone() };
                    if k == 0 { key = if n == "ntdll.dll" || n == "win32u.dll" || (n == "nvoglv64.dll" && st[1] != 0 && { let mut q = std::ptr::null_mut(); w::GetModuleHandleExW(6, st[1] as *const u16, &mut q); q != m || true }) { format!("{n}+{:x}", pc - m as u64) } else { n }; } else if !key.ends_with(&n) { key += " < "; key += &n; if key.len() > 70 { break; } } }
                if deep { let line: Vec<String> = st.iter().take_while(|p| **p != 0).map(|pc| { let mut m = std::ptr::null_mut(); let got = w::GetModuleHandleExW(6, *pc as *const u16, &mut m); if got == 0 { "JIT+0".into() } else { let mut b = [0u16; 512]; let n = w::GetModuleFileNameW(m, b.as_mut_ptr(), 512); let f = String::from_utf16_lossy(&b[..n as usize]); format!("{}+{:x}", f.rsplit('\\').next().unwrap_or(""), pc - m as u64) } }).collect();
                    STACKS.lock().unwrap().push_str(&format!("{} {}#{}\n", name_of, ran / 1000, line.join(";"))); }
                *by.entry(key).or_default() += ran as u32 / 1000;
            }
            std::thread::sleep(std::time::Duration::from_micros(500));
        }
        let out: Vec<_> = list.iter().map(|(h, n, a, _, by)| { let mut y = 0; all::QueryThreadCycleTime(*h, &mut y); serde_json::json!([n, (y - a) / 1000, by]) }).collect(); *ALL.lock().unwrap() = serde_json::json!([ms, out]).to_string();
    });
}
static ALL: Mutex<String> = Mutex::new(String::new());
#[napi] pub fn sampled_all() -> String { ALL.lock().unwrap().clone() }

#[cfg(not(windows))] #[napi] pub fn eco(_names: String, _on: bool) -> u32 { 0 }
/// threads whose name begins with one of these: run on the efficient cores
#[cfg(windows)] #[napi]
pub fn eco(names: String, on: bool) -> u32 {
    #[link(name = "kernel32")] unsafe extern "system" { fn SetThreadInformation(h: *mut std::ffi::c_void, c: i32, p: *const [u32; 3], n: u32) -> i32; }
    unsafe {
        let mut n = 0; let snap = all::CreateToolhelp32Snapshot(4, 0); let mut e = all::Entry { size: 28, usage: 0, tid: 0, pid: 0, pri: 0, d: 0, flags: 0 }; let pid = all::GetCurrentProcessId();
        let mut ok = all::Thread32First(snap, &mut e); while ok != 0 { if e.pid == pid { let h = w::OpenThread(0x20 | 0x800 | 0x40, 0, e.tid); if !h.is_null() {
            let mut p = std::ptr::null_mut(); let name = if all::GetThreadDescription(h, &mut p) >= 0 && !p.is_null() { let mut n = 0; while *p.add(n) != 0 { n += 1; } String::from_utf16_lossy(std::slice::from_raw_parts(p, n)) } else { String::new() };
            if names.split(',').any(|x| if x.is_empty() { name.is_empty() } else { name.starts_with(x) }) && SetThreadInformation(h, 3, &[1, 1, on as u32], 12) != 0 { n += 1; } } } ok = all::Thread32Next(snap, &mut e); }
        n
    }
}

#[cfg(windows)] fn list_deep(n: &str) -> bool { n.contains("gpu") }
static STACKS: Mutex<String> = Mutex::new(String::new());
#[napi] pub fn sampled_stacks() -> String { std::mem::take(&mut *STACKS.lock().unwrap()) }
