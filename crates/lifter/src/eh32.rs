// SPDX-License-Identifier: GPL-2.0-or-later
//! The exception tables of 32-bit Windows code (docs/how-it-works.md, "Exceptions"). A 32-bit image has no unwind
//! table: a function that handles exceptions links a registration (next, handler) into the chain at `fs:[0]`, and
//! what its handler does is in tables its own code names:
//! - MSVC's C++ handler (`__CxxFrameHandler`, FH3): the function's handler is a thunk, `mov eax, offset FuncInfo;
//!   jmp __CxxFrameHandler3`. The FuncInfo lists the unwind actions and, per try block, the catch blocks. Each is
//!   a funclet the C++ runtime calls with EBP set to the function's frame; a catch block returns in EAX where the
//!   function goes on (`mov eax, offset continuation; ret`).
//! - C's `__try` (`_except_handler3`, `_except_handler4`): the function stores the address of a scope table in its
//!   registration. A record is (enclosing level, filter, handler): with a filter the handler is the `__except`
//!   block, which the C runtime jumps to (it begins by loading ESP from the frame); without one it is a
//!   `__finally` block, which is called.
//! Where a function goes on after an exception, a continuation or an `__except` block, is a landing pad: the
//! lifted function that holds it registers a landing (rt/cpu.h LANDING), and a jump there from the C runtime's
//! code resumes in that function's own call (rt/windows-x86/seh32.c rt_land32). This module finds the tables.
use super::Image;
use iced_x86::{Decoder, DecoderOptions, FlowControl, Instruction, Mnemonic, OpKind, Register};
use std::collections::{BTreeMap, BTreeSet, HashMap};
use std::sync::{Arc, Mutex};

/// An FH3 FuncInfo: magic (0x19930520 to 22 in its low 29 bits), max state, unwind map, try blocks, their map,
/// IP map entries and map (unused on x86), then with the later magics the exception specification and flags.
#[derive(Default)]
pub struct FuncInfo {
    /// the unwind map's actions (destructors of the function's locals)
    pub unwind: Vec<u64>,
    /// the catch blocks
    pub handlers: Vec<u64>,
    /// where the catch blocks return to
    pub pads: Vec<u64>,
    pub tries: usize,
}
/// A scope table of `_except_handler3` (records only) or `_except_handler4` (a 16-byte header of cookie offsets first).
#[derive(Default)]
pub struct Scope {
    pub eh4: bool,
    /// the filters and the `__finally` blocks: called
    pub funclets: Vec<u64>,
    /// the `__except` blocks: jumped to
    pub pads: Vec<u64>,
}
pub struct Eh32 {
    pub infos: BTreeMap<u64, FuncInfo>,
    pub scopes: BTreeMap<u64, Scope>,
    /// every landing pad
    pub pads: BTreeSet<u64>,
    /// every funclet (catch blocks, unwind actions, filters, `__finally` blocks), and the start of every function
    /// with DWARF landing pads: entries, whatever else is known of them
    pub funclets: BTreeSet<u64>,
    /// the handler thunks seen by a sweep of the code (`mov eax, offset FuncInfo; jmp`), for the census
    pub thunks: usize,
    /// calls of `_CxxThrowException` (the import or a lifted DLL's export) seen by the sweep
    pub throws: usize,
    /// DWARF (`.eh_frame`, a MinGW image's): function start -> the landing pads its call-site table names
    pub dwarf: BTreeMap<u64, Vec<u64>>,
    thunk_of: Mutex<HashMap<u64, Option<u64>>>,
}

fn u32_at(img: &Image, a: u64) -> Option<u64> { img.u32(a).map(u64::from) }
fn in_image(img: &Image, a: u64) -> bool { img.bytes(a).is_some() }

/// FuncInfo at `at`, if what is there is one: every field must make sense.
fn func_info(img: &Image, at: u64) -> Option<FuncInfo> {
    let magic = u32_at(img, at)? & 0x1FFF_FFFF;
    if !(0x1993_0520..=0x1993_0522).contains(&magic) { return None; }
    let (max_state, unwind_map, tries, try_map) = (u32_at(img, at + 4)?, u32_at(img, at + 8)?, u32_at(img, at + 12)?, u32_at(img, at + 16)?);
    if max_state > 0x4000 || tries > 0x1000 { return None; }
    if (max_state != 0) != (unwind_map != 0) || (tries != 0) != (try_map != 0) { return None; }
    let mut fi = FuncInfo { tries: tries as usize, ..Default::default() };
    for k in 0..max_state {
        let (to, action) = (u32_at(img, unwind_map + 8 * k)? as u32 as i32, u32_at(img, unwind_map + 8 * k + 4)?);
        if to < -1 || to >= max_state as i32 { return None; }
        if action != 0 { if !img.is_code(action) { return None; } fi.unwind.push(action); }
    }
    for k in 0..tries {
        let e = try_map + 20 * k;
        let (low, high, catch_high, n, handlers) = (u32_at(img, e)?, u32_at(img, e + 4)?, u32_at(img, e + 8)?, u32_at(img, e + 12)?, u32_at(img, e + 16)?);
        if low > high || high > catch_high || catch_high >= max_state.max(1) || n == 0 || n > 256 || !in_image(img, handlers) { return None; }
        for j in 0..n {
            let h = u32_at(img, handlers + 16 * j + 12)?;
            let ty = u32_at(img, handlers + 16 * j + 4)?;
            if !img.is_code(h) || (ty != 0 && !in_image(img, ty)) { return None; }
            fi.handlers.push(h);
        }
    }
    Some(fi)
}

/// A call that does not return, as far as the image says: to `_CxxThrowException` (an import, or the export of a
/// DLL lifted with the app), or one the compiler put an `int3` behind.
fn is_throw(img: &Image, i: &Instruction) -> bool {
    let named = |a: u64| img.exports.iter().any(|(n, _, t)| *t == a && n == "_CxxThrowException");
    let slot = |s: u64| img.imports.iter().any(|(a, n)| *a == s && n.ends_with("!_CxxThrowException"));
    match i.op0_kind() {
        OpKind::NearBranch32 => {
            let t = i.near_branch_target();
            if named(t) { return true; }
            // a thunk: `jmp [slot]`
            let Some(b) = img.bytes(t) else { return false };
            b.len() >= 6 && b[0] == 0xFF && b[1] == 0x25 && slot(u64::from(u32::from_le_bytes([b[2], b[3], b[4], b[5]])))
        }
        OpKind::Memory => i.memory_base() == Register::None && i.memory_index() == Register::None && slot(i.memory_displacement64()),
        _ => false,
    }
}

/// Where the catch block at `handler` returns to: the code addresses it loads into EAX right before a `ret`
/// (`mov eax, offset continuation`, then at most the stack's own bookkeeping: clang pops its frame after it).
fn continuations(img: &Image, handler: u64) -> Vec<u64> {
    let mut out = Vec::new();
    let mut seen = BTreeSet::new();
    let mut work = vec![handler];
    let mut budget = 8192;
    while let Some(start) = work.pop() {
        let (mut ip, mut eax) = (start, None);
        while budget > 0 && seen.insert(ip) && img.is_code(ip) {
            budget -= 1;
            let Some(b) = img.bytes(ip) else { break };
            let i = Decoder::with_ip(32, &b[..b.len().min(16)], ip, DecoderOptions::NONE).decode();
            if i.is_invalid() { break; }
            let keeps = match i.mnemonic() {
                Mnemonic::Add | Mnemonic::Sub | Mnemonic::Lea => i.op0_kind() == OpKind::Register && i.op0_register() == Register::ESP,
                Mnemonic::Pop => i.op0_kind() == OpKind::Register && i.op0_register() != Register::EAX,
                Mnemonic::Nop => true,
                _ => false,
            };
            if i.mnemonic() == Mnemonic::Mov && i.op0_kind() == OpKind::Register && i.op0_register() == Register::EAX && i.op1_kind() == OpKind::Immediate32 && img.is_code(u64::from(i.immediate32())) {
                eax = Some(u64::from(i.immediate32()));
            } else if i.flow_control() == FlowControl::Return {
                if let Some(p) = eax { if !out.contains(&p) { out.push(p); } }
                break;
            } else if !keeps {
                eax = None;
            }
            match i.flow_control() {
                FlowControl::Next => {}
                FlowControl::Call | FlowControl::IndirectCall => { if is_throw(img, &i) || img.u8(i.next_ip()) == Some(0xCC) { break; } }
                FlowControl::ConditionalBranch => work.push(i.near_branch_target()),
                FlowControl::UnconditionalBranch if super::is_near(&i) => { work.push(i.near_branch_target()); break; }
                _ => break,
            }
            ip = i.next_ip();
        }
    }
    out
}

/// The scope table at `at`, if what is there is one. `next`: where the next known table starts (an
/// `_except_handler3` table has no count: it ends there, or at the first record that is none).
fn scope(img: &Image, at: u64, next: u64) -> Option<Scope> {
    let w = |k: u64| u32_at(img, at + 4 * k);
    let small = |v: u64| { let s = v as u32 as i32; s == -2 || (-0x10_0000..0x10_0000).contains(&s) && s % 4 == 0 };
    // _except_handler4: GS cookie offset (-2: none) and its xor offset, EH cookie offset and its xor offset
    let eh4 = w(0)? != 0xFFFF_FFFF && small(w(0)?) && small(w(1)?) && small(w(2)?) && small(w(3)?) && w(4)? == 0xFFFF_FFFE;
    let (first, top) = if eh4 { (at + 16, 0xFFFF_FFFEu64) } else { (at, 0xFFFF_FFFFu64) };
    let mut s = Scope { eh4, ..Default::default() };
    for k in 0..4096u64 {
        let r = first + 12 * k;
        if k > 0 && r >= next { break; }
        let (Some(level), Some(filter), Some(handler)) = (u32_at(img, r), u32_at(img, r + 4), u32_at(img, r + 8)) else { break };
        if !(level == top || level < k) || !(filter == 0 || img.is_code(filter)) || !img.is_code(handler) { break; }
        if k == 0 && level != top { break; }
        if filter == 0 { s.funclets.push(handler); continue; }
        // an __except block loads ESP from the frame first, `mov esp, [ebp-18h]`; what does not is no record (an
        // _except_handler3 table has no count, and other data follows it)
        if !img.bytes(handler).is_some_and(|b| b.starts_with(&[0x8B, 0x65, 0xE8])) { break; }
        s.funclets.push(filter);
        s.pads.push(handler);
    }
    if s.funclets.is_empty() { None } else { Some(s) }
}

/// A pointer of `.eh_frame` in a 32-bit image: `enc` is its DW_EH_PE_ encoding, `va` where it is.
fn dw_pointer(d: &[u8], at: &mut usize, enc: u8, va: u64) -> Option<u64> {
    let field = va + *at as u64;
    let take = |at: &mut usize, n: usize| -> Option<u64> { let b = d.get(*at..*at + n)?; *at += n; let mut x = [0u8; 8]; x[..n].copy_from_slice(b); Some(u64::from_le_bytes(x)) };
    let v = match enc & 0x0F {
        0x00 | 0x03 => take(at, 4)?,
        0x01 => super::uleb(d, at)?,
        0x02 => take(at, 2)?,
        0x0A => take(at, 2)? as i16 as i64 as u64,
        0x0B => take(at, 4)? as i32 as i64 as u64,
        _ => return None,
    };
    match enc & 0x70 {
        0x00 => Some(v & 0xFFFF_FFFF),
        0x10 => Some(field.wrapping_add(v) & 0xFFFF_FFFF),
        _ => None,
    }
}
/// The DWARF unwind tables of a MinGW image (`.eh_frame`: the section that begins with a CIE): for each function
/// with a call-site table (its LSDA), the landing pads, where the unwinder jumps to run a cleanup or a catch.
fn dwarf_pads(img: &Image) -> BTreeMap<u64, Vec<u64>> {
    let mut out = BTreeMap::new();
    for (va, d, _) in &img.sections {
        let word = |k: usize| d.get(k..k + 4).map(|b| u32::from_le_bytes(b.try_into().unwrap()) as usize);
        // a CIE first: a length, the id 0, version 1 or 3, an augmentation that is empty or begins with 'z'
        let (Some(len), Some(0)) = (word(0), word(4)) else { continue };
        if !(8..0x100).contains(&len) || !matches!(d.get(8), Some(1 | 3)) || !matches!(d.get(9), Some(0 | b'z')) || img.is_code(*va) { continue; }
        let mut cies: HashMap<usize, (u8, u8)> = HashMap::new();   // at -> (the FDEs' pointer encoding, their LSDA's)
        let mut at = 0usize;
        while let Some(len) = word(at) {
            if len == 0 || len > d.len() - at - 4 { break; }
            let (body, end) = (at + 4, at + 4 + len);
            let Some(id) = word(body) else { break };
            let mut p = body + 4;
            if id == 0 {
                let version = d[p]; p += 1;
                let aug: Vec<u8> = d[p..end].iter().copied().take_while(|&c| c != 0).collect();
                p += aug.len() + 1;
                let ok = (|| {
                    super::uleb(d, &mut p)?; super::uleb(d, &mut p)?;   // the alignment factors (the second is signed: one byte here)
                    if version == 1 { p += 1; } else { super::uleb(d, &mut p)?; }
                    let (mut fde, mut lsda) = (0u8, 0xFFu8);
                    if aug.first() == Some(&b'z') {
                        super::uleb(d, &mut p)?;
                        for c in &aug[1..] {
                            match c {
                                b'R' => { fde = *d.get(p)?; p += 1; }
                                b'L' => { lsda = *d.get(p)?; p += 1; }
                                b'P' => { let e = *d.get(p)?; p += 1; dw_pointer(d, &mut p, e, *va)?; }
                                b'S' => {}
                                _ => return None,
                            }
                        }
                    }
                    Some((fde, lsda))
                })();
                if let Some(e) = ok { cies.insert(at, e); }
            } else if let Some(&(fde, lsda)) = body.checked_sub(id).and_then(|c| cies.get(&c)) {
                (|| {
                    let begin = dw_pointer(d, &mut p, fde, *va)?;
                    let range = dw_pointer(d, &mut p, fde & 0x0F, *va)?;
                    super::uleb(d, &mut p)?;
                    if lsda == 0xFF || !img.is_code(begin) { return None; }
                    let table = dw_pointer(d, &mut p, lsda, *va)?;
                    if table == 0 { return None; }
                    let pads = super::gcc_lsda(img, table, begin, begin + range)?;
                    if !pads.is_empty() { out.insert(begin, pads); }
                    Some(())
                })();
            }
            at = end;
        }
    }
    out
}

/// The tables of a 32-bit image (the merged view of every image lifted together), found once.
pub fn eh32(img: &Image) -> Arc<Eh32> {
    static CACHE: Mutex<Vec<((u64, usize), Arc<Eh32>)>> = Mutex::new(Vec::new());
    let key = (img.text.first().map_or(0, |t| t.0), img.sections.len());
    let mut c = CACHE.lock().unwrap();
    if let Some((_, r)) = c.iter().find(|(k, _)| *k == key) { return r.clone(); }
    let mut eh = Eh32 { infos: BTreeMap::new(), scopes: BTreeMap::new(), pads: BTreeSet::new(), funclets: BTreeSet::new(), thunks: 0, throws: 0, dwarf: BTreeMap::new(), thunk_of: Mutex::new(HashMap::new()) };
    let debug = std::env::var_os("LIFTER_DEBUG").is_some();
    if img.bits == 32 && !img.elf && !img.dos && !img.machine {
        // FuncInfos: by their magic number, at any aligned place (MSVC keeps them in .rdata or .xdata; an image may
        // merge that into its code section)
        for (va, d, _) in &img.sections {
            let skip = ((4 - va % 4) % 4) as usize;
            for (k, w) in d.get(skip..).unwrap_or(&[]).chunks_exact(4).enumerate() {
                let v = u32::from_le_bytes(w.try_into().unwrap()) & 0x1FFF_FFFF;
                if !(0x1993_0520..=0x1993_0522).contains(&v) { continue; }
                let at = va + skip as u64 + 4 * k as u64;
                if let Some(mut fi) = func_info(img, at) {
                    for &h in &fi.handlers.clone() {
                        let c = continuations(img, h);
                        if c.is_empty() && debug { eprintln!("catch block 0x{h:x} (FuncInfo 0x{at:x}): no continuation found"); }
                        for p in c { if !fi.pads.contains(&p) { fi.pads.push(p); } }
                    }
                    eh.infos.insert(at, fi);
                }
            }
        }
        // The code, byte by byte (code sections hold data too, which puts a decoder out of step): the scope tables it
        // names as an immediate (`push offset table`, `mov [ebp-8], offset table`), the handler thunks
        // (`mov eax, offset FuncInfo; jmp`), the throws (a call to _CxxThrowException: through its import slot,
        // a thunk of it, or to the export of a DLL lifted with the app).
        let slots: BTreeSet<u64> = img.imports.iter().filter(|(_, n)| n.ends_with("!_CxxThrowException")).map(|(a, _)| *a).collect();
        let mut targets: BTreeSet<u64> = img.exports.iter().filter(|(n, _, _)| n == "_CxxThrowException").map(|(_, _, t)| *t).collect();
        let code: Vec<(u64, &[u8])> = img.text.iter().filter_map(|&(lo, hi)| img.bytes(lo).map(|b| (lo, &b[..b.len().min((hi - lo) as usize)]))).collect();
        let word = |b: &[u8], k: usize| u64::from(u32::from_le_bytes([b[k], b[k + 1], b[k + 2], b[k + 3]]));
        for (lo, b) in &code {
            for k in 2..b.len().saturating_sub(3) { if b[k - 2] == 0xFF && b[k - 1] == 0x25 && slots.contains(&word(b, k)) { targets.insert(lo + k as u64 - 2); } }
        }
        let mut starts = BTreeSet::new();
        for (lo, b) in &code {
            for k in 1..b.len().saturating_sub(3) {
                let v = word(b, k);
                let before = |n: usize| if k >= n { b[k - n] } else { 0 };
                if before(1) == 0xE8 && targets.contains(&((lo + k as u64 + 4).wrapping_add(v) & 0xFFFF_FFFF)) { eh.throws += 1; }
                if before(1) == 0x15 && before(2) == 0xFF && slots.contains(&v) { eh.throws += 1; }
                if !in_image(img, v) { continue; }
                if before(1) == 0xB8 && eh.infos.contains_key(&v) && matches!(b.get(k + 4), Some(0xE9 | 0xFF | 0xEB)) { eh.thunks += 1; }
                // push imm32; mov reg, imm32; mov [modrm (sib) (disp8 or disp32)], imm32
                let operand = before(1) == 0x68 || (0xB8..=0xBF).contains(&before(1)) || [2, 3, 4, 6, 7].iter().any(|&n| before(n) == 0xC7);
                if operand && !starts.contains(&v) && scope(img, v, u64::MAX).is_some() { starts.insert(v); }
            }
        }
        for &at in &starts {
            let next = starts.range(at + 1..).next().copied().unwrap_or(u64::MAX);
            if let Some(s) = scope(img, at, next) { eh.scopes.insert(at, s); }
        }
        eh.dwarf = dwarf_pads(img);
        for (start, pads) in &eh.dwarf { eh.pads.extend(pads); eh.funclets.insert(*start); }   // (a function with pads is an entry)
        for fi in eh.infos.values() { eh.pads.extend(&fi.pads); eh.funclets.extend(&fi.unwind); eh.funclets.extend(&fi.handlers); }
        for s in eh.scopes.values() { eh.pads.extend(&s.pads); eh.funclets.extend(&s.funclets); }
        let pads = eh.pads.clone();
        eh.funclets.retain(|f| !pads.contains(f));
    }
    let r = Arc::new(eh);
    c.push((key, r.clone()));
    r
}

impl Eh32 {
    /// The FuncInfo of the handler thunk at `at`: within a few instructions in a straight line (MSVC checks the
    /// frame's cookies first, with calls), `mov eax, offset FuncInfo` and a jump.
    pub fn thunk(&self, img: &Image, at: u64) -> Option<u64> {
        if self.infos.is_empty() { return None; }
        if let Some(r) = self.thunk_of.lock().unwrap().get(&at) { return *r; }
        let mut found = None;
        let mut ip = at;
        for _ in 0..16 {
            let Some(b) = img.bytes(ip) else { break };
            let i = Decoder::with_ip(32, &b[..b.len().min(16)], ip, DecoderOptions::NONE).decode();
            if i.is_invalid() || !matches!(i.flow_control(), FlowControl::Next | FlowControl::Call) { break; }
            if i.mnemonic() == Mnemonic::Mov && i.op0_kind() == OpKind::Register && i.op0_register() == Register::EAX && i.op1_kind() == OpKind::Immediate32 && self.infos.contains_key(&u64::from(i.immediate32())) {
                let n = img.bytes(i.next_ip()).map(|b| Decoder::with_ip(32, &b[..b.len().min(16)], i.next_ip(), DecoderOptions::NONE).decode());
                if n.is_some_and(|n| n.mnemonic() == Mnemonic::Jmp) { found = Some(u64::from(i.immediate32())); }
                break;
            }
            ip = i.next_ip();
        }
        self.thunk_of.lock().unwrap().insert(at, found);
        found
    }
    /// The landing pads a function whose code holds the immediate `v` takes into its body: where the catch blocks
    /// of the FuncInfo behind the handler thunk at `v` go on, or the `__except` blocks of the scope table at `v`.
    /// (Nothing else may lead there: a try block that always throws has no other way to what follows its catch.
    /// The catch blocks themselves stay functions of their own, as every funclet.)
    pub fn roots(&self, img: &Image, v: u64) -> Vec<u64> {
        if let Some(s) = self.scopes.get(&v) { return s.pads.clone(); }
        if !img.is_code(v) { return Vec::new(); }
        self.thunk(img, v).and_then(|a| self.infos.get(&a)).map(|fi| fi.pads.clone()).unwrap_or_default()
    }
}
